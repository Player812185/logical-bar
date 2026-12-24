#include "bar/BarState.hpp"

#include <algorithm>
#include <limits>

namespace lbar {

std::tm GlobalBarState::currentLocalTime() const {
  if (useFixedTime)
    return fixedTime;
  std::time_t t = std::time(nullptr);
  std::tm lt{};
  localtime_r(&t, &lt);
  return lt;
}

std::string GlobalBarState::cyclePowerProfile() {
  if (powerProfile == PowerProfileKind::PowerSaver) {
    powerProfile = PowerProfileKind::Balanced;
    return "balanced";
  }
  if (powerProfile == PowerProfileKind::Balanced) {
    powerProfile = PowerProfileKind::Performance;
    return "performance";
  }
  powerProfile = PowerProfileKind::PowerSaver;
  return "power-saver";
}

BarServices::BarServices()
    : audio(runner), brightness(runner), mpris(runner), battery(runner),
      network(runner), bluetooth(runner), weather(runner), tray(runner),
      quickToggles(runner), translator(runner) {}

void BarServices::initAll() {
  cfg.init();
  sysInfo.init();
  desktop.init();
  icons.init();
  resources.init(cfg.config().resourcesUpdateInterval,
                 cfg.config().resourcesHistoryLength);
  todo.init();
  recording.init();
  hyprland.init();
  audio.init();
  brightness.init();
  mpris.init(cfg.config().mediaFilterDuplicatePlayers);
  battery.init();
  network.init();
  bluetooth.init();
  weather.configure(cfg.config().weatherEnable, cfg.config().weatherEnableGps,
                    cfg.config().weatherCity, cfg.config().weatherUseUscs,
                    cfg.config().weatherFetchInterval);
  tray.init();
  notifications.init();
  timers.configure(cfg.config().pomodoroFocus, cfg.config().pomodoroBreak,
                   cfg.config().pomodoroLongBreak,
                   cfg.config().pomodoroCyclesBeforeLongBreak);
  quickToggles.init();
  translator.init(cfg.config());

  auto notify = [this]() {
    if (onAnyChanged)
      onAnyChanged();
  };
  packages.onStateChanged = [notify](const std::string &) { notify(); };
  packages.checkInstalled("logical-ai");
  resources.onUpdated = notify;
  todo.onChanged = notify;
  recording.onChanged = notify;
  hyprland.onStateChanged = notify;
  audio.onChanged = notify;
  spectrum.onUpdated = notify;
  brightness.onChanged = notify;
  mpris.onChanged = notify;
  battery.onChanged = notify;
  network.onChanged = notify;
  bluetooth.onChanged = notify;
  weather.onChanged = notify;
  tray.onChanged = notify;
  notifications.onChanged = notify;
  timers.onChanged = notify;
  quickToggles.onChanged = notify;
  translator.onChanged = notify;
}

void BarServices::tickAll(uint64_t nowMs) {
  cfg.tick(nowMs);
  resources.tick(nowMs);
  recording.tick(nowMs);
  audio.tick(nowMs);
  spectrum.tick(nowMs);
  brightness.tick(nowMs);
  mpris.tick(nowMs);
  battery.tick(nowMs);
  network.tick(nowMs);
  bluetooth.tick(nowMs);
  weather.tick(nowMs);
  tray.tick(nowMs);
  timers.tick(nowMs);
  quickToggles.tick(nowMs);
  translator.tick(nowMs);
}

uint64_t BarServices::nextWakeupMs(uint64_t nowMs) const {
  uint64_t m = std::numeric_limits<uint64_t>::max();
  m = std::min(m, cfg.nextWakeupMs(nowMs));
  m = std::min(m, resources.nextWakeupMs(nowMs));
  m = std::min(m, recording.nextWakeupMs(nowMs));
  m = std::min(m, audio.nextWakeupMs(nowMs));
  m = std::min(m, spectrum.nextWakeupMs(nowMs));
  m = std::min(m, brightness.nextWakeupMs(nowMs));
  m = std::min(m, mpris.nextWakeupMs(nowMs));
  m = std::min(m, battery.nextWakeupMs(nowMs));
  m = std::min(m, network.nextWakeupMs(nowMs));
  m = std::min(m, bluetooth.nextWakeupMs(nowMs));
  m = std::min(m, weather.nextWakeupMs(nowMs));
  m = std::min(m, tray.nextWakeupMs(nowMs));
  m = std::min(m, timers.nextWakeupMs(nowMs));
  m = std::min(m, quickToggles.nextWakeupMs(nowMs));
  m = std::min(m, translator.nextWakeupMs(nowMs));
  return m;
}

} // namespace lbar
