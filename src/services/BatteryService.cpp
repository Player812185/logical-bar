#include "services/BatteryService.hpp"
#include "core/Types.hpp"

#include <systemd/sd-bus.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <limits>

namespace fs = std::filesystem;

namespace lbar {

BatteryService::BatteryService(ProcessRunner &runner) : runner_(runner) {}
BatteryService::~BatteryService() { *alive_ = false; }

void BatteryService::init() {
  pollNow();
  nextPollMs_ = steadyNowMs() + 5000;
}

bool BatteryService::pollUPowerInto(BatteryState &out) {
  sd_bus *bus = nullptr;
  if (sd_bus_open_system(&bus) < 0)
    return false;

  const char *svc = "org.freedesktop.UPower";
  const char *path = "/org/freedesktop/UPower/devices/DisplayDevice";
  const char *iface = "org.freedesktop.UPower.Device";

  int type = 0;
  if (sd_bus_get_property_trivial(bus, svc, path, iface, "Type", nullptr, 'u',
                                  &type) < 0) {
    sd_bus_unref(bus);
    return false;
  }
  if (type != 2) { // 2 == Battery
    out.available = false;
    sd_bus_unref(bus);
    return true;
  }

  double pct = 100.0;
  uint32_t st = 0;
  double rate = 0.0;
  int64_t tte = 0, ttf = 0;
  double eFull = 0.0, eDesign = 0.0;
  sd_bus_get_property_trivial(bus, svc, path, iface, "Percentage", nullptr, 'd',
                              &pct);
  sd_bus_get_property_trivial(bus, svc, path, iface, "State", nullptr, 'u',
                              &st);
  sd_bus_get_property_trivial(bus, svc, path, iface, "EnergyRate", nullptr, 'd',
                              &rate);
  sd_bus_get_property_trivial(bus, svc, path, iface, "TimeToEmpty", nullptr,
                              'x', &tte);
  sd_bus_get_property_trivial(bus, svc, path, iface, "TimeToFull", nullptr, 'x',
                              &ttf);
  sd_bus_get_property_trivial(bus, svc, path, iface, "EnergyFull", nullptr, 'd',
                              &eFull);
  sd_bus_get_property_trivial(bus, svc, path, iface, "EnergyFullDesign",
                              nullptr, 'd', &eDesign);

  out.available = true;
  out.percentage = std::clamp(pct / 100.0, 0.0, 1.0);
  out.chargeState = static_cast<int>(st);
  out.isCharging = (st == 1);
  out.isPluggedIn = (st == 1 || st == 5 || st == 4);
  out.energyRate = rate;
  out.timeToEmpty = static_cast<double>(tte);
  out.timeToFull = static_cast<double>(ttf);
  out.health =
      (eDesign > 0.0) ? std::clamp(eFull / eDesign * 100.0, 0.0, 100.0) : 100.0;

  sd_bus_unref(bus);
  return true;
}

bool BatteryService::pollSysfsInto(BatteryState &out) {
  std::error_code ec;
  std::string base = "/sys/class/power_supply";
  if (!fs::is_directory(base, ec))
    return false;
  for (const auto &entry : fs::directory_iterator(base, ec)) {
    std::string name = entry.path().filename().string();
    if (name.rfind("BAT", 0) != 0)
      continue;
    auto readVal = [&](const char *file) -> std::string {
      std::ifstream f(entry.path() / file);
      std::string v;
      std::getline(f, v);
      return trimCopy(v);
    };
    std::string cap = readVal("capacity");
    std::string status = readVal("status");
    if (cap.empty())
      continue;
    try {
      out.available = true;
      out.percentage = std::clamp(std::stod(cap) / 100.0, 0.0, 1.0);
      if (status == "Charging") {
        out.chargeState = 1;
        out.isCharging = true;
        out.isPluggedIn = true;
      } else if (status == "Full") {
        out.chargeState = 4;
        out.isCharging = false;
        out.isPluggedIn = true;
      } else {
        out.chargeState = 2;
        out.isCharging = false;
        out.isPluggedIn = false;
      }
      return true;
    } catch (...) {
    }
  }
  out.available = false;
  return false;
}

void BatteryService::pollNow() {
  if (inFlight_)
    return;
  inFlight_ = true;
  auto alive = alive_;
  auto next = std::make_shared<BatteryState>();
  runner_.runJob(
      [next]() {
        if (!pollUPowerInto(*next))
          pollSysfsInto(*next);
      },
      [this, alive, next]() {
        if (!*alive)
          return;
        inFlight_ = false;
        bool changed =
            (state_.available != next->available ||
             state_.isCharging != next->isCharging ||
             state_.isPluggedIn != next->isPluggedIn ||
             state_.chargeState != next->chargeState ||
             std::abs(state_.percentage - next->percentage) > 0.001 ||
             std::abs(state_.energyRate - next->energyRate) > 0.05 ||
             state_.timeToEmpty != next->timeToEmpty ||
             state_.timeToFull != next->timeToFull);
        state_ = *next;
        if (changed && onChanged)
          onChanged();
      });
}

void BatteryService::tick(uint64_t nowMs) {
  if (nowMs >= nextPollMs_) {
    nextPollMs_ = nowMs + 5000;
    pollNow();
  }
}

uint64_t BatteryService::nextWakeupMs(uint64_t nowMs) const {
  return (nextPollMs_ <= nowMs) ? 0 : (nextPollMs_ - nowMs);
}

} // namespace lbar
