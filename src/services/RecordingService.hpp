#pragma once

#include <cstdint>
#include <functional>
#include <string>

namespace lbar {

struct RecordingState {
  bool active = false;
  bool paused = false;
  bool deviceAudio = false;
  bool mic = false;
  int accumulatedSeconds = 0;
  int64_t segmentStartedAt = 0;
  int pid = 0;
  int elapsedSeconds = 0;
  std::string formattedDuration = "00:00";
};

class RecordingService {
public:
  RecordingService();
  ~RecordingService();

  void init();
  void reload();
  int inotifyFd() const { return inotifyFd_; }
  void processInotifyEvents();
  void tick(uint64_t nowMs);
  uint64_t nextWakeupMs(uint64_t nowMs) const;

  void togglePause();
  void stopRecording();

  const RecordingState &state() const { return state_; }
  void setSnapshotState(const RecordingState &s) { state_ = s; }

  std::function<void()> onChanged;

private:
  void updateElapsed();
  std::string dirPath_ = "/tmp/quickshell";
  std::string filePath_ = "/tmp/quickshell/screen-record.json";
  RecordingState state_{};
  int inotifyFd_ = -1;
  int wd_ = -1;
  uint64_t nextTickMs_ = 0;
  uint64_t nextLivenessMs_ = 0;
};

} // namespace lbar
