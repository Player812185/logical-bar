#pragma once

#include <cstdint>
#include <functional>
#include <vector>

namespace lbar {

struct TimerState {
  // Pomodoro
  int focusTime = 1500;
  int breakTime = 300;
  int longBreakTime = 900;
  int cyclesBeforeLongBreak = 4;
  int pomodoroCycle = 0;
  bool pomodoroRunning = false;
  bool pomodoroBreak = false;
  bool pomodoroLongBreak = false;
  int pomodoroSecondsLeft = 1500;

  // Stopwatch (units: centiseconds / 10ms)
  int64_t stopwatchTime = 0;
  bool stopwatchRunning = false;
  std::vector<int64_t> stopwatchLaps;

  int pomodoroLapDuration() const {
    if (pomodoroLongBreak)
      return longBreakTime;
    if (pomodoroBreak)
      return breakTime;
    return focusTime;
  }
};

class TimerService {
public:
  TimerService() = default;

  void configure(int focusSec, int breakSec, int longBreakSec,
                 int cyclesBeforeLong);
  void tick(uint64_t nowMs);
  uint64_t nextWakeupMs(uint64_t nowMs) const;

  void togglePomodoro();
  void resetPomodoro();

  void toggleStopwatch();
  void stopwatchReset();
  void stopwatchRecordLap();

  const TimerState &state() const { return state_; }
  void setSnapshotState(const TimerState &s) { state_ = s; }

  std::function<void()> onChanged;
  std::function<void(const char *phase)> onPomodoroPhaseChanged;

private:
  void notify() {
    if (onChanged)
      onChanged();
  }

  TimerState state_{};
  uint64_t nextPomodoroTickMs_ = 0;
  uint64_t lastStopwatchMs_ = 0;
};

} // namespace lbar
