#include "services/BrightnessService.hpp"
#include "core/Types.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fcntl.h>
#include <filesystem>
#include <limits>
#include <sstream>
#include <unistd.h>

namespace fs = std::filesystem;

namespace lbar {

namespace {
bool readSysfsDouble(const std::string &path, double &outVal) {
  int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
  if (fd < 0)
    return false;
  char buf[64];
  ssize_t n = ::read(fd, buf, sizeof(buf) - 1);
  ::close(fd);
  if (n <= 0)
    return false;
  buf[n] = '\0';
  char *endPtr = nullptr;
  double v = std::strtod(buf, &endPtr);
  if (endPtr == buf)
    return false;
  outVal = v;
  return true;
}
} // namespace

BrightnessService::BrightnessService(ProcessRunner &runner) : runner_(runner) {}
BrightnessService::~BrightnessService() { *alive_ = false; }

void BrightnessService::init() {
  detectSysfsBacklight();
  if (!sysfsActualPath_.empty() && !sysfsMaxPath_.empty()) {
    readSysfsBrightness(false);
    nextSysfsPollMs_ = steadyNowMs() + 350;
  } else {
    detectDdcMonitor();
  }
}

void BrightnessService::detectSysfsBacklight() {
  sysfsActualPath_.clear();
  sysfsMaxPath_.clear();
  std::error_code ec;
  const fs::path base("/sys/class/backlight");
  if (!fs::exists(base, ec) || !fs::is_directory(base, ec))
    return;
  for (const auto &entry : fs::directory_iterator(base, ec)) {
    fs::path act = entry.path() / "actual_brightness";
    fs::path br = entry.path() / "brightness";
    fs::path mx = entry.path() / "max_brightness";
    if (fs::exists(mx, ec)) {
      if (fs::exists(act, ec)) {
        sysfsActualPath_ = act.string();
        sysfsMaxPath_ = mx.string();
        return;
      }
      if (fs::exists(br, ec)) {
        sysfsActualPath_ = br.string();
        sysfsMaxPath_ = mx.string();
        return;
      }
    }
  }
}

void BrightnessService::readSysfsBrightness(bool allowOsd) {
  if (sysfsActualPath_.empty() || sysfsMaxPath_.empty())
    return;
  double cur = 0.0, mx = 0.0;
  if (!readSysfsDouble(sysfsActualPath_, cur) ||
      !readSysfsDouble(sysfsMaxPath_, mx) || mx <= 0.0)
    return;
  double norm = std::clamp(cur / mx, 0.0, 1.0);
  bool changed = !state_.available || std::abs(norm - state_.brightness) > 0.004;
  state_.rawMax = static_cast<int>(mx);
  state_.brightness = norm;
  state_.available = true;
  state_.isDdc = false;
  if (!initialized_) {
    initialized_ = true;
    if (onChanged)
      onChanged();
    return;
  }
  if (changed) {
    if (onChanged)
      onChanged();
    if (allowOsd && onBrightnessAdjusted)
      onBrightnessAdjusted();
  }
}

void BrightnessService::detectDdcMonitor() {
  if (ddcDetectRunning_)
    return;
  ddcDetectRunning_ = true;
  auto alive = alive_;
  runner_.runAsync(
      {"ddcutil", "detect", "--brief"},
      [this, alive](int code, std::string out) {
        if (!*alive)
          return;
        ddcDetectRunning_ = false;
        if (code != 0 || out.empty())
          return;
        std::istringstream ss(out);
        std::string line;
        std::string foundBus;
        bool inDisplay = false;
        while (std::getline(ss, line)) {
          if (line.rfind("Display ", 0) == 0) {
            inDisplay = true;
            continue;
          }
          if (inDisplay) {
            size_t pos = line.find("/dev/i2c-");
            if (pos != std::string::npos) {
              std::string bus = trimCopy(line.substr(pos + 9));
              // Take leading digits only
              size_t end = 0;
              while (end < bus.size() && bus[end] >= '0' && bus[end] <= '9')
                ++end;
              if (end > 0) {
                foundBus = bus.substr(0, end);
                break;
              }
            }
          }
        }
        if (!foundBus.empty()) {
          state_.isDdc = true;
          state_.ddcBus = foundBus;
          refreshDdcBrightness(false);
        }
      });
}

void BrightnessService::refreshDdcBrightness(bool allowOsd) {
  if (state_.ddcBus.empty() || ddcReadRunning_)
    return;
  ddcReadRunning_ = true;
  auto alive = alive_;
  runner_.runAsync({"ddcutil", "-b", state_.ddcBus, "getvcp", "10", "--brief"},
                   [this, alive, allowOsd](int code, std::string out) {
                     if (!*alive)
                       return;
                     ddcReadRunning_ = false;
    if (code != 0 || out.empty())
      return;
    // Expected: "VCP 10 C <current> <max>"
    std::istringstream ss(out);
    std::string tok, vcp, codeHex, typeStr;
    double cur = 0.0, mx = 0.0;
    if (!(ss >> vcp >> codeHex >> typeStr >> cur >> mx) || mx <= 0.0)
      return;
    double norm = std::clamp(cur / mx, 0.0, 1.0);
    bool changed =
        !state_.available || std::abs(norm - state_.brightness) > 0.004;
    state_.rawMax = static_cast<int>(mx);
    state_.brightness = norm;
    state_.available = true;
    state_.isDdc = true;
    if (!initialized_) {
      initialized_ = true;
      if (onChanged)
        onChanged();
      return;
    }
    if (changed) {
      if (onChanged)
        onChanged();
      if (allowOsd && onBrightnessAdjusted)
        onBrightnessAdjusted();
    }
  });
}

void BrightnessService::flushDdcWrite() {
  if (!ddcWritePending_ || state_.ddcBus.empty())
    return;
  ddcWritePending_ = false;
  ddcWriteAtMs_ = 0;
  runner_.spawnDetachedAsync({"ddcutil", "-b", state_.ddcBus, "setvcp", "10",
                              std::to_string(std::max(1, ddcPendingRaw_))});
}

void BrightnessService::flushBacklightWrite() {
  if (backlightInFlight_ || !hasPendingBacklight_)
    return;
  hasPendingBacklight_ = false;
  backlightInFlight_ = true;
  std::string arg =
      (pendingBacklightPct_ <= 0) ? "1"
                                  : (std::to_string(pendingBacklightPct_) + "%");
  auto alive = alive_;
  runner_.runAsync({"brightnessctl", "--class", "backlight", "s", arg, "--quiet"},
                   [this, alive](int, std::string) {
                     if (!*alive)
                       return;
                     backlightInFlight_ = false;
                     if (hasPendingBacklight_)
                       flushBacklightWrite();
                   });
}

void BrightnessService::flushGammaWrite() {
  if (gammaInFlight_ || !hasPendingGamma_)
    return;
  hasPendingGamma_ = false;
  gammaInFlight_ = true;
  auto alive = alive_;
  runner_.runAsync(
      {"hyprctl", "hyprsunset", "gamma", std::to_string(pendingGamma_)},
      [this, alive](int, std::string) {
        if (!*alive)
          return;
        gammaInFlight_ = false;
        if (hasPendingGamma_)
          flushGammaWrite();
      });
}

void BrightnessService::flushTempWrite() {
  if (tempInFlight_ || !hasPendingTemp_)
    return;
  hasPendingTemp_ = false;
  tempInFlight_ = true;
  std::vector<std::string> cmd =
      pendingTempEnable_
          ? std::vector<std::string>{"hyprctl", "hyprsunset", "temperature",
                                     std::to_string(pendingTempK_)}
          : std::vector<std::string>{"hyprctl", "hyprsunset", "identity"};
  auto alive = alive_;
  runner_.runAsync(cmd, [this, alive](int, std::string) {
    if (!*alive)
      return;
    tempInFlight_ = false;
    if (hasPendingTemp_)
      flushTempWrite();
  });
}

void BrightnessService::refresh() {
  if (!sysfsActualPath_.empty() && !sysfsMaxPath_.empty()) {
    readSysfsBrightness(initialized_);
    return;
  }
  if (state_.isDdc && !state_.ddcBus.empty()) {
    refreshDdcBrightness(initialized_);
    return;
  }
  auto alive = alive_;
  runner_.runShellAsync(
      "brightnessctl --class backlight g 2>/dev/null; echo '---'; brightnessctl --class backlight m 2>/dev/null",
      [this, alive](int code, std::string out) {
        if (!*alive || code != 0)
          return;
        size_t sep = out.find("---");
        if (sep == std::string::npos)
          return;
        try {
          double cur = std::stod(out.substr(0, sep));
          double mx = std::stod(out.substr(sep + 3));
          if (mx > 0.0) {
            double norm = std::clamp(cur / mx, 0.0, 1.0);
            bool changed =
                !state_.available || std::abs(norm - state_.brightness) > 0.004;
            state_.rawMax = static_cast<int>(mx);
            state_.brightness = norm;
            state_.available = true;
            if (!initialized_) {
              initialized_ = true;
              if (onChanged)
                onChanged();
              return;
            }
            if (changed) {
              if (onChanged)
                onChanged();
              if (onBrightnessAdjusted)
                onBrightnessAdjusted();
            }
          }
        } catch (...) {
        }
      });
}

void BrightnessService::tick(uint64_t nowMs) {
  if (ddcWritePending_ && nowMs >= ddcWriteAtMs_) {
    flushDdcWrite();
  }
  if (!sysfsActualPath_.empty() && nowMs >= nextSysfsPollMs_) {
    nextSysfsPollMs_ = nowMs + 350;
    readSysfsBrightness(true);
  }
}

uint64_t BrightnessService::nextWakeupMs(uint64_t nowMs) const {
  uint64_t wake = std::numeric_limits<uint64_t>::max();
  if (ddcWritePending_) {
    uint64_t rem = (ddcWriteAtMs_ <= nowMs) ? 0 : (ddcWriteAtMs_ - nowMs);
    wake = std::min(wake, rem);
  }
  if (!sysfsActualPath_.empty()) {
    uint64_t rem = (nextSysfsPollMs_ <= nowMs) ? 0 : (nextSysfsPollMs_ - nowMs);
    wake = std::min(wake, rem);
  }
  return wake;
}

void BrightnessService::increaseBrightness() {
  if (state_.gamma != 100) {
    setGamma(state_.gamma + 5, true);
    return;
  }
  if (!state_.available) {
    setGamma(state_.gamma + 5, true);
    return;
  }
  setBrightness(state_.brightness + 0.05);
}

void BrightnessService::decreaseBrightness() {
  if (state_.available && state_.brightness > 0.01) {
    setBrightness(state_.brightness - 0.05);
  } else {
    setGamma(state_.gamma - 5, true);
  }
}

void BrightnessService::setBrightness(double v) {
  state_.brightness = std::clamp(v, 0.0, 1.0);
  if (state_.isDdc && !state_.ddcBus.empty()) {
    int maxRaw = std::max(1, state_.rawMax);
    ddcPendingRaw_ =
        std::max(1, static_cast<int>(std::floor(state_.brightness * maxRaw)));
    ddcWritePending_ = true;
    ddcWriteAtMs_ = steadyNowMs() + 300;
  } else {
    pendingBacklightPct_ =
        static_cast<int>(std::floor(state_.brightness * 100.0));
    hasPendingBacklight_ = true;
    flushBacklightWrite();
  }
  if (onChanged)
    onChanged();
  if (onBrightnessAdjusted)
    onBrightnessAdjusted();
}

void BrightnessService::setGamma(int g, bool emitOsd) {
  int clamped = std::clamp(g, 20, 100);
  state_.gamma = clamped;
  pendingGamma_ = clamped;
  hasPendingGamma_ = true;
  flushGammaWrite();
  if (onChanged)
    onChanged();
  if (emitOsd && onGammaAdjusted)
    onGammaAdjusted();
}

void BrightnessService::toggleTemperature(bool enable, int tempK) {
  state_.tempActive = enable;
  state_.colorTemp = std::clamp(tempK, 1200, 6500);
  pendingTempEnable_ = enable;
  pendingTempK_ = state_.colorTemp;
  hasPendingTemp_ = true;
  flushTempWrite();
  if (onChanged)
    onChanged();
}

void BrightnessService::setTemperature(int tempK) {
  state_.colorTemp = std::clamp(tempK, 1200, 6500);
  if (state_.tempActive) {
    pendingTempEnable_ = true;
    pendingTempK_ = state_.colorTemp;
    hasPendingTemp_ = true;
    flushTempWrite();
  }
  if (onChanged)
    onChanged();
}

} // namespace lbar
