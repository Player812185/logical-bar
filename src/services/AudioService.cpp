#include "services/AudioService.hpp"
#include "core/Types.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <sstream>

namespace lbar {

namespace {
bool deviceListsEqual(const std::vector<AudioDeviceInfo> &a,
                      const std::vector<AudioDeviceInfo> &b) {
  if (a.size() != b.size())
    return false;
  for (size_t i = 0; i < a.size(); ++i) {
    if (a[i].id != b[i].id || a[i].name != b[i].name ||
        a[i].muted != b[i].muted || a[i].isDefault != b[i].isDefault ||
        a[i].isStream != b[i].isStream ||
        std::abs(a[i].volume - b[i].volume) > 1e-4) {
      return false;
    }
  }
  return true;
}

bool audioStatesEqual(const AudioState &a, const AudioState &b) {
  return a.ready == b.ready && a.sinkMuted == b.sinkMuted &&
         a.sourceMuted == b.sourceMuted &&
         std::abs(a.sinkVolume - b.sinkVolume) <= 1e-4 &&
         std::abs(a.sourceVolume - b.sourceVolume) <= 1e-4 &&
         deviceListsEqual(a.sinks, b.sinks) &&
         deviceListsEqual(a.sources, b.sources) &&
         deviceListsEqual(a.sinkStreams, b.sinkStreams) &&
         deviceListsEqual(a.sourceStreams, b.sourceStreams);
}
} // namespace

AudioService::AudioService(ProcessRunner &runner) : runner_(runner) {}
AudioService::~AudioService() { *alive_ = false; }

void AudioService::init() {
  refresh();
  nextPollMs_ = steadyNowMs() + 2000;
}

void AudioService::parseVolumeLine(const std::string &out, double &vol,
                                   bool &muted) {
  std::istringstream ss(out);
  std::string tag, valStr, extra;
  ss >> tag >> valStr >> extra;
  if (!valStr.empty()) {
    try {
      vol = std::clamp(std::stod(valStr), 0.0, 2.0);
    } catch (...) {
    }
  }
  muted = (out.find("[MUTED]") != std::string::npos);
}

void AudioService::parseStatus(const std::string &out) {
  state_.sinks.clear();
  state_.sources.clear();
  state_.sinkStreams.clear();
  state_.sourceStreams.clear();

  enum class Sec { None, Sinks, Sources, Streams };
  Sec sec = Sec::None;
  std::istringstream ss(out);
  std::string line;
  while (std::getline(ss, line)) {
    if (line.find("├─ Sinks:") != std::string::npos ||
        (line.find("Sinks:") != std::string::npos &&
         line.find("Audio") == std::string::npos)) {
      if (line.find("Sink endpoints") == std::string::npos &&
          line.find("Video") == std::string::npos) {
        if (sec != Sec::Streams)
          sec = Sec::Sinks;
        continue;
      }
    }
    if (line.find("Sources:") != std::string::npos &&
        line.find("Source endpoints") == std::string::npos) {
      sec = Sec::Sources;
      continue;
    }
    if (line.find("Streams:") != std::string::npos) {
      sec = Sec::Streams;
      continue;
    }
    if (line.find("Video") != std::string::npos ||
        line.find("Settings") != std::string::npos) {
      sec = Sec::None;
      continue;
    }
    if (sec == Sec::None)
      continue;

    size_t dot = line.find('.');
    if (dot == std::string::npos)
      continue;
    bool isDef = (line.find('*') != std::string::npos && line.find('*') < dot);
    std::string idPart;
    for (int i = static_cast<int>(dot) - 1; i >= 0; --i) {
      char c = line[i];
      if (c >= '0' && c <= '9')
        idPart.insert(idPart.begin(), c);
      else if (!idPart.empty())
        break;
    }
    if (idPart.empty())
      continue;
    char *endPtr = nullptr;
    long parsedId = std::strtol(idPart.c_str(), &endPtr, 10);
    if (endPtr == idPart.c_str() || parsedId <= 0 ||
        parsedId > std::numeric_limits<int>::max()) {
      continue;
    }
    AudioDeviceInfo dev;
    dev.id = static_cast<int>(parsedId);
    dev.isDefault = isDef;
    dev.muted = (line.find("MUTED") != std::string::npos);

    size_t volPos = line.find("[vol:");
    if (volPos != std::string::npos) {
      dev.name = trimCopy(line.substr(dot + 1, volPos - dot - 1));
      std::string vsub = line.substr(volPos + 5);
      try {
        dev.volume = std::clamp(std::stod(vsub), 0.0, 2.0);
      } catch (...) {
      }
    } else {
      dev.name = trimCopy(line.substr(dot + 1));
    }

    if (sec == Sec::Sinks)
      state_.sinks.push_back(std::move(dev));
    else if (sec == Sec::Sources)
      state_.sources.push_back(std::move(dev));
    else if (sec == Sec::Streams && !dev.name.empty()) {
      dev.isStream = true;
      state_.sinkStreams.push_back(std::move(dev));
    }
  }
}

void AudioService::refresh() {
  if (polling_)
    return;
  polling_ = true;
  auto alive = alive_;
  runner_.runShellAsync(
      "wpctl get-volume @DEFAULT_AUDIO_SINK@; echo '---';"
      "wpctl get-volume @DEFAULT_AUDIO_SOURCE@; echo '---';"
      "wpctl status 2>/dev/null | sed -n '/^Audio/,/^Video/p'",
      [this, alive](int, std::string out) {
        if (!*alive)
          return;
        polling_ = false;
        size_t s1 = out.find("---");
        size_t s2 = (s1 != std::string::npos) ? out.find("---", s1 + 3)
                                              : std::string::npos;
        if (s1 != std::string::npos) {
          AudioState prevState = state_;
          bool wasReady = state_.ready;
          double prevVol = state_.sinkVolume;
          bool prevMuted = state_.sinkMuted;
          parseVolumeLine(out.substr(0, s1), state_.sinkVolume,
                          state_.sinkMuted);
          state_.ready = true;
          if (s2 != std::string::npos) {
            parseVolumeLine(out.substr(s1 + 3, s2 - s1 - 3),
                            state_.sourceVolume, state_.sourceMuted);
            parseStatus(out.substr(s2 + 3));
          }
          if (!audioStatesEqual(prevState, state_) && onChanged)
            onChanged();
          if (wasReady &&
              (std::abs(state_.sinkVolume - prevVol) > 0.005 ||
               state_.sinkMuted != prevMuted) &&
              onVolumeAdjusted) {
            onVolumeAdjusted();
          }
        }
      });
}

void AudioService::tick(uint64_t nowMs) {
  if (nowMs >= nextPollMs_) {
    nextPollMs_ = nowMs + 2000;
    refresh();
  }
}

uint64_t AudioService::nextWakeupMs(uint64_t nowMs) const {
  return (nextPollMs_ <= nowMs) ? 0 : (nextPollMs_ - nowMs);
}

void AudioService::incrementVolume() {
  double step = (state_.sinkVolume < 0.1) ? 0.01 : 0.02;
  setSinkVolume(std::min(1.0, state_.sinkVolume + step));
}

void AudioService::decrementVolume() {
  double step = (state_.sinkVolume < 0.1) ? 0.01 : 0.02;
  setSinkVolume(std::max(0.0, state_.sinkVolume - step));
}

void AudioService::flushSinkVolume() {
  if (sinkVolInFlight_ || !hasPendingSinkVol_)
    return;
  hasPendingSinkVol_ = false;
  sinkVolInFlight_ = true;
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%.2f", pendingSinkVol_);
  auto alive = alive_;
  runner_.runAsync({"wpctl", "set-volume", "@DEFAULT_AUDIO_SINK@", buf},
                   [this, alive](int, std::string) {
                     if (!*alive)
                       return;
                     sinkVolInFlight_ = false;
                     if (hasPendingSinkVol_)
                       flushSinkVolume();
                   });
}

void AudioService::flushSourceVolume() {
  if (sourceVolInFlight_ || !hasPendingSourceVol_)
    return;
  hasPendingSourceVol_ = false;
  sourceVolInFlight_ = true;
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%.2f", pendingSourceVol_);
  auto alive = alive_;
  runner_.runAsync({"wpctl", "set-volume", "@DEFAULT_AUDIO_SOURCE@", buf},
                   [this, alive](int, std::string) {
                     if (!*alive)
                       return;
                     sourceVolInFlight_ = false;
                     if (hasPendingSourceVol_)
                       flushSourceVolume();
                   });
}

void AudioService::flushNodeVolume(int id) {
  if (nodeVolInFlight_ || !hasPendingNodeVol_)
    return;
  hasPendingNodeVol_ = false;
  nodeVolInFlight_ = true;
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%.2f", pendingNodeVol_);
  auto alive = alive_;
  runner_.runAsync({"wpctl", "set-volume", std::to_string(id), buf},
                   [this, alive](int, std::string) {
                     if (!*alive)
                       return;
                     nodeVolInFlight_ = false;
                     if (hasPendingNodeVol_)
                       flushNodeVolume(pendingNodeId_);
                   });
}

void AudioService::setSinkVolume(double v) {
  state_.sinkVolume = std::clamp(v, 0.0, 1.0);
  pendingSinkVol_ = state_.sinkVolume;
  hasPendingSinkVol_ = true;
  flushSinkVolume();
  if (onChanged)
    onChanged();
  if (onVolumeAdjusted)
    onVolumeAdjusted();
}

void AudioService::setSourceVolume(double v) {
  state_.sourceVolume = std::clamp(v, 0.0, 1.0);
  pendingSourceVol_ = state_.sourceVolume;
  hasPendingSourceVol_ = true;
  flushSourceVolume();
  if (onChanged)
    onChanged();
}

void AudioService::toggleSinkMute() {
  state_.sinkMuted = !state_.sinkMuted;
  runner_.spawnDetachedAsync(
      {"wpctl", "set-mute", "@DEFAULT_AUDIO_SINK@", "toggle"});
  if (onChanged)
    onChanged();
  if (onVolumeAdjusted)
    onVolumeAdjusted();
}

void AudioService::toggleSourceMute() {
  state_.sourceMuted = !state_.sourceMuted;
  runner_.spawnDetachedAsync(
      {"wpctl", "set-mute", "@DEFAULT_AUDIO_SOURCE@", "toggle"});
  if (onChanged)
    onChanged();
}

void AudioService::setDefaultSink(int id) {
  auto alive = alive_;
  runner_.runAsync({"wpctl", "set-default", std::to_string(id)},
                   [this, alive](int, std::string) {
                     if (*alive)
                       refresh();
                   });
}

void AudioService::setDefaultSource(int id) {
  auto alive = alive_;
  runner_.runAsync({"wpctl", "set-default", std::to_string(id)},
                   [this, alive](int, std::string) {
                     if (*alive)
                       refresh();
                   });
}

void AudioService::setNodeVolume(int id, double v) {
  double clamped = std::clamp(v, 0.0, 1.5);
  for (auto &s : state_.sinkStreams) {
    if (s.id == id) {
      s.volume = clamped;
      break;
    }
  }
  pendingNodeId_ = id;
  pendingNodeVol_ = clamped;
  hasPendingNodeVol_ = true;
  flushNodeVolume(id);
}

void AudioService::toggleNodeMute(int id) {
  runner_.spawnDetachedAsync(
      {"wpctl", "set-mute", std::to_string(id), "toggle"});
}

} // namespace lbar
