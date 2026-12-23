#include "services/TimerService.hpp"

#include "core/Types.hpp"

#include <algorithm>
#include <limits>

namespace lbar {

void TimerService::configure(int focusSec, int breakSec, int longBreakSec,
                             int cyclesBeforeLong) {
  state_.focusTime = std::max(60, focusSec);
  state_.breakTime = std::max(30, breakSec);
  state_.longBreakTime = std::max(60, longBreakSec);
  state_.cyclesBeforeLongBreak = std::max(1, cyclesBeforeLong);
  if (!state_.pomodoroRunning && !state_.pomodoroBreak &&
      !state_.pomodoroLongBreak && state_.pomodoroCycle == 0) {
    state_.pomodoroSecondsLeft = state_.focusTime;
  }
}

void TimerService::tick(uint64_t nowMs) {
  bool dirty = false;

  if (state_.pomodoroRunning) {
    if (nextPomodoroTickMs_ == 0)
      nextPomodoroTickMs_ = nowMs + 1000;
    while (nowMs >= nextPomodoroTickMs_) {
      nextPomodoroTickMs_ += 1000;
      if (state_.pomodoroSecondsLeft > 0) {
        --state_.pomodoroSecondsLeft;
        dirty = true;
      }
      if (state_.pomodoroSecondsLeft <= 0) {
        if (!state_.pomodoroBreak && !state_.pomodoroLongBreak) {
          ++state_.pomodoroCycle;
          if (state_.pomodoroCycle >= state_.cyclesBeforeLongBreak) {
            state_.pomodoroLongBreak = true;
            state_.pomodoroBreak = true;
            state_.pomodoroSecondsLeft = state_.longBreakTime;
            if (onPomodoroPhaseChanged)
              onPomodoroPhaseChanged("Long break");
          } else {
            state_.pomodoroBreak = true;
            state_.pomodoroLongBreak = false;
            state_.pomodoroSecondsLeft = state_.breakTime;
            if (onPomodoroPhaseChanged)
              onPomodoroPhaseChanged("Break");
          }
        } else {
          if (state_.pomodoroLongBreak)
            state_.pomodoroCycle = 0;
          state_.pomodoroBreak = false;
          state_.pomodoroLongBreak = false;
          state_.pomodoroSecondsLeft = state_.focusTime;
          if (onPomodoroPhaseChanged)
            onPomodoroPhaseChanged("Focus");
        }
        dirty = true;
      }
    }
  } else {
    nextPomodoroTickMs_ = 0;
  }

  if (state_.stopwatchRunning) {
    if (lastStopwatchMs_ == 0) {
      lastStopwatchMs_ = nowMs;
    } else if (nowMs >= lastStopwatchMs_ + 10) {
      uint64_t elapsed = nowMs - lastStopwatchMs_;
      int64_t deltaCs = static_cast<int64_t>(elapsed / 10);
      lastStopwatchMs_ += static_cast<uint64_t>(deltaCs) * 10;
      state_.stopwatchTime += deltaCs;
      dirty = true;
    }
  } else {
    lastStopwatchMs_ = 0;
  }

  if (dirty)
    notify();
}

uint64_t TimerService::nextWakeupMs(uint64_t nowMs) const {
  uint64_t m = std::numeric_limits<uint64_t>::max();
  if (state_.stopwatchRunning) {
    m = std::min<uint64_t>(m, 16);
  }
  if (state_.pomodoroRunning) {
    uint64_t rem = (nextPomodoroTickMs_ == 0)
                       ? 1000
                       : ((nextPomodoroTickMs_ > nowMs)
                              ? (nextPomodoroTickMs_ - nowMs)
                              : 0);
    m = std::min(m, rem);
  }
  return m;
}

void TimerService::togglePomodoro() {
  state_.pomodoroRunning = !state_.pomodoroRunning;
  nextPomodoroTickMs_ = state_.pomodoroRunning ? (steadyNowMs() + 1000) : 0;
  notify();
}

void TimerService::resetPomodoro() {
  state_.pomodoroRunning = false;
  state_.pomodoroBreak = false;
  state_.pomodoroLongBreak = false;
  state_.pomodoroCycle = 0;
  state_.pomodoroSecondsLeft = state_.focusTime;
  nextPomodoroTickMs_ = 0;
  notify();
}

void TimerService::toggleStopwatch() {
  state_.stopwatchRunning = !state_.stopwatchRunning;
  lastStopwatchMs_ = state_.stopwatchRunning ? steadyNowMs() : 0;
  notify();
}

void TimerService::stopwatchReset() {
  state_.stopwatchRunning = false;
  state_.stopwatchTime = 0;
  state_.stopwatchLaps.clear();
  lastStopwatchMs_ = 0;
  notify();
}

void TimerService::stopwatchRecordLap() {
  if (state_.stopwatchTime <= 0 && !state_.stopwatchRunning)
    return;
  state_.stopwatchLaps.push_back(state_.stopwatchTime);
  notify();
}

} // namespace lbar
