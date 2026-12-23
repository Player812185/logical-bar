#include "services/RecordingService.hpp"
#include "core/Types.hpp"
#include "services/ProcessRunner.hpp"

#include <nlohmann/json.hpp>

#include <cerrno>
#include <csignal>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sys/inotify.h>
#include <unistd.h>

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace lbar {

RecordingService::RecordingService() = default;

RecordingService::~RecordingService() {
  if (inotifyFd_ >= 0) {
    close(inotifyFd_);
    inotifyFd_ = -1;
  }
}

void RecordingService::init() {
  std::error_code ec;
  fs::create_directories(dirPath_, ec);
  reload();
  inotifyFd_ = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
  if (inotifyFd_ >= 0) {
    wd_ = inotify_add_watch(inotifyFd_, dirPath_.c_str(),
                            IN_CLOSE_WRITE | IN_MOVED_TO | IN_CREATE);
  }
}

void RecordingService::processInotifyEvents() {
  if (inotifyFd_ < 0)
    return;
  char buf[2048] __attribute__((aligned(__alignof__(struct inotify_event))));
  bool changed = false;
  while (true) {
    ssize_t len = read(inotifyFd_, buf, sizeof(buf));
    if (len <= 0)
      break;
    for (char *ptr = buf; ptr < buf + len;) {
      auto *ev = reinterpret_cast<struct inotify_event *>(ptr);
      if (ev->wd == wd_ && ev->len > 0 &&
          std::string_view(ev->name) == "screen-record.json") {
        changed = true;
      }
      ptr += sizeof(struct inotify_event) + ev->len;
    }
  }
  if (changed) {
    reload();
    if (onChanged)
      onChanged();
  }
}

void RecordingService::reload() {
  std::ifstream f(filePath_);
  if (!f.is_open()) {
    state_ = {};
    return;
  }
  try {
    json j = json::parse(f);
    state_.active = j.value("active", false);
    state_.paused = j.value("paused", false);
    state_.deviceAudio = j.value("deviceAudio", j.value("sound", false));
    state_.mic = j.value("mic", false);
    state_.accumulatedSeconds = j.value("accumulatedSeconds", 0);
    state_.segmentStartedAt = j.value("segmentStartedAt", int64_t{0});
    state_.pid = j.value("pid", 0);
    updateElapsed();
    uint64_t now = steadyNowMs();
    nextTickMs_ = now + 1000;
    nextLivenessMs_ = now + 3000;
  } catch (...) {
  }
}

void RecordingService::updateElapsed() {
  if (!state_.active) {
    state_.elapsedSeconds = 0;
    state_.formattedDuration = "00:00";
    return;
  }
  if (state_.paused || state_.segmentStartedAt <= 0) {
    state_.elapsedSeconds = std::max(0, state_.accumulatedSeconds);
  } else {
    int64_t nowSec = static_cast<int64_t>(std::time(nullptr));
    state_.elapsedSeconds =
        state_.accumulatedSeconds +
        static_cast<int>(std::max<int64_t>(0, nowSec - state_.segmentStartedAt));
  }
  state_.formattedDuration = formatDurationMmSs(state_.elapsedSeconds);
}

void RecordingService::tick(uint64_t nowMs) {
  if (!state_.active || state_.paused)
    return;
  if (nowMs >= nextTickMs_) {
    nextTickMs_ = nowMs + 1000;
    updateElapsed();
    if (onChanged)
      onChanged();
  }
  if (state_.pid > 0 && nowMs >= nextLivenessMs_) {
    nextLivenessMs_ = nowMs + 3000;
    if (kill(state_.pid, 0) < 0 && errno == ESRCH) {
      stopRecording();
      state_ = {};
      if (onChanged)
        onChanged();
    }
  }
}

uint64_t RecordingService::nextWakeupMs(uint64_t nowMs) const {
  if (!state_.active || state_.paused)
    return std::numeric_limits<uint64_t>::max();
  return (nextTickMs_ <= nowMs) ? 0 : (nextTickMs_ - nowMs);
}

void RecordingService::togglePause() {
  ProcessRunner::spawnDetached(
      {"qs", "-c", "logical-snip", "ipc", "call", "record", "togglePause"});
}

void RecordingService::stopRecording() {
  ProcessRunner::spawnDetached(
      {"qs", "-c", "logical-snip", "ipc", "call", "record", "stop"});
}

} // namespace lbar
