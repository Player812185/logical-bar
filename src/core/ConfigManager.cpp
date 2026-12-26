#include "core/ConfigManager.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sys/inotify.h>
#include <unistd.h>

namespace fs = std::filesystem;
using json = nlohmann::json;

#ifndef LOGICAL_BAR_SYSCONF_DIR
#define LOGICAL_BAR_SYSCONF_DIR "/etc/logical-bar"
#endif

namespace lbar {

ConfigManager::ConfigManager() {
  systemConfigFilePath_ = std::string(LOGICAL_BAR_SYSCONF_DIR) + "/config.json";
  logicalConfigDirPath_ = configDir() + "/logical";
  sharedSystemFilePath_ = logicalConfigDirPath_ + "/system.json";
  userConfigFilePath_ = logicalConfigDirPath_ + "/bar.json";

  std::string logicalColors = stateDir() + "/logical/colors.json";
  std::string usrColors = stateDir() + "/user/generated/colors.json";
  std::string qsColors = stateDir() + "/quickshell/user/generated/colors.json";
  if (fs::exists(logicalColors)) {
    colorsFilePath_ = logicalColors;
  } else if (fs::exists(usrColors)) {
    colorsFilePath_ = usrColors;
  } else if (fs::exists(qsColors)) {
    colorsFilePath_ = qsColors;
  } else {
    colorsFilePath_ = logicalColors;
  }
  colorsDirPath_ = fs::path(colorsFilePath_).parent_path().string();
  appearance_.applyBaselineScheme(true);
}

ConfigManager::~ConfigManager() {
  if (inotifyFd_ >= 0) {
    close(inotifyFd_);
    inotifyFd_ = -1;
  }
}

bool ConfigManager::init() {
  reloadAll();
  setupWatches();
  return true;
}

void ConfigManager::reloadAll() {
  reloadConfig();
  reloadTheme();
}

void ConfigManager::setupWatches() {
  if (inotifyFd_ >= 0) {
    close(inotifyFd_);
    inotifyFd_ = -1;
    wdLogicalDir_ = -1;
    wdSysConfigDir_ = -1;
    wdColorsDir_ = -1;
  }
  inotifyFd_ = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
  if (inotifyFd_ < 0)
    return;

  std::error_code ec;
  fs::create_directories(logicalConfigDirPath_, ec);
  if (fs::exists(logicalConfigDirPath_)) {
    wdLogicalDir_ = inotify_add_watch(
        inotifyFd_, logicalConfigDirPath_.c_str(),
        IN_CLOSE_WRITE | IN_MOVED_TO | IN_CREATE);
  }
  if (fs::exists(LOGICAL_BAR_SYSCONF_DIR)) {
    wdSysConfigDir_ = inotify_add_watch(
        inotifyFd_, LOGICAL_BAR_SYSCONF_DIR,
        IN_CLOSE_WRITE | IN_MOVED_TO | IN_CREATE);
  }
  if (fs::exists(colorsDirPath_)) {
    wdColorsDir_ = inotify_add_watch(
        inotifyFd_, colorsDirPath_.c_str(),
        IN_CLOSE_WRITE | IN_MOVED_TO | IN_CREATE | IN_MODIFY);
  }
}

void ConfigManager::processInotifyEvents() {
  if (inotifyFd_ < 0)
    return;
  alignas(struct inotify_event) char buf[4096];
  uint64_t now = steadyNowMs();
  while (true) {
    ssize_t len = read(inotifyFd_, buf, sizeof(buf));
    if (len <= 0)
      break;
    size_t ulen = static_cast<size_t>(len);
    for (size_t off = 0; off + sizeof(struct inotify_event) <= ulen;) {
      auto *ev = reinterpret_cast<struct inotify_event *>(buf + off);
      size_t step = sizeof(struct inotify_event) + ev->len;
      if (step > ulen - off)
        break;
      if (ev->len > 0) {
        size_t maxName = ev->len;
        std::string_view name(ev->name, strnlen(ev->name, maxName));
        if ((ev->wd == wdLogicalDir_ &&
             (name == "bar.json" || name == "system.json")) ||
            (ev->wd == wdSysConfigDir_ && name == "config.json")) {
          if (now >= suppressReloadUntilMs_) {
            reloadPending_ = true;
            reloadAtMs_ = now + 80;
          }
        } else if (ev->wd == wdColorsDir_ && name == "colors.json") {
          themeReloadPending_ = true;
          themeReloadAtMs_ = now + 100;
          themeRetryCount_ = 0;
        }
      }
      off += step;
    }
  }
}

void ConfigManager::tick(uint64_t nowMs) {
  if (reloadPending_) {
    if (reloadAtMs_ == 0) {
      reloadAtMs_ = nowMs + 80;
    } else if (nowMs >= reloadAtMs_) {
      reloadPending_ = false;
      reloadAtMs_ = 0;
      reloadConfig();
      recomputeAppearance();
      if (onConfigChanged)
        onConfigChanged();
    }
  }
  if (themeReloadPending_) {
    if (themeReloadAtMs_ == 0) {
      themeReloadAtMs_ = nowMs + 80;
    } else if (nowMs >= themeReloadAtMs_) {
      themeReloadPending_ = false;
      themeReloadAtMs_ = 0;
      reloadTheme();
      if (onThemeChanged)
        onThemeChanged();
    }
  }
}

uint64_t ConfigManager::nextWakeupMs(uint64_t nowMs) const {
  uint64_t best = std::numeric_limits<uint64_t>::max();
  auto consider = [&](bool pending, uint64_t at) {
    if (!pending)
      return;
    if (at == 0 || at <= nowMs)
      best = 0;
    else
      best = std::min(best, at - nowMs);
  };
  consider(reloadPending_, reloadAtMs_);
  consider(themeReloadPending_, themeReloadAtMs_);
  return best;
}

void ConfigManager::recomputeAppearance(double vibrancy) {
  appearance_.fontFamily.main = config_.fontMain;
  appearance_.fontFamily.numbers = config_.fontNumbers;
  appearance_.fontFamily.title = config_.fontTitle;
  appearance_.fontFamily.iconNerd = config_.fontIconNerd;
  appearance_.fontFamily.monospace = config_.fontMonospace;
  appearance_.fontFamily.reading = config_.fontReading;
  appearance_.fontFamily.expressive = config_.fontExpressive;
  appearance_.recompute(config_.extraBackgroundTint, config_.transparencyEnable,
                        config_.transparencyAutomatic,
                        config_.backgroundTransparency,
                        config_.contentTransparency, config_.cornerStyle,
                        config_.verbose, vibrancy);
}

void ConfigManager::reloadConfig() {
  config_ = BarConfig{};
  applyConfigJsonFile(systemConfigFilePath_);
  applyConfigJsonFile(sharedSystemFilePath_);
  applyConfigJsonFile(userConfigFilePath_);
}

void ConfigManager::applyConfigJsonFile(const std::string &path) {
  std::ifstream f(path);
  if (!f.is_open())
    return;
  try {
    json j = json::parse(f);
    if (!j.is_object())
      return;

    auto getBool = [](const json &obj, const char *k, bool def) {
      auto it = obj.find(k);
      return (it != obj.end() && it->is_boolean()) ? it->get<bool>() : def;
    };
    auto getInt = [](const json &obj, const char *k, int def) {
      auto it = obj.find(k);
      return (it != obj.end() && it->is_number()) ? it->get<int>() : def;
    };
    auto getDouble = [](const json &obj, const char *k, double def) {
      auto it = obj.find(k);
      return (it != obj.end() && it->is_number()) ? it->get<double>() : def;
    };
    auto getStr = [](const json &obj, const char *k, const std::string &def) {
      auto it = obj.find(k);
      return (it != obj.end() && it->is_string()) ? it->get<std::string>()
                                                  : def;
    };

    if (j.contains("policies") && j["policies"].is_object()) {
      const auto &p = j["policies"];
      config_.policyAi = getInt(p, "ai", config_.policyAi);
      config_.policyWeeb = getInt(p, "weeb", config_.policyWeeb);
    }

    if (j.contains("appearance") && j["appearance"].is_object()) {
      const auto &a = j["appearance"];
      config_.extraBackgroundTint =
          getBool(a, "extraBackgroundTint", config_.extraBackgroundTint);
      if (a.contains("transparency") && a["transparency"].is_object()) {
        const auto &t = a["transparency"];
        config_.transparencyEnable =
            getBool(t, "enable", config_.transparencyEnable);
        config_.transparencyAutomatic =
            getBool(t, "automatic", config_.transparencyAutomatic);
        config_.backgroundTransparency =
            getDouble(t, "backgroundTransparency",
                      config_.backgroundTransparency);
        config_.contentTransparency =
            getDouble(t, "contentTransparency", config_.contentTransparency);
      }
      if (a.contains("fonts") && a["fonts"].is_object()) {
        const auto &fn = a["fonts"];
        config_.fontMain = getStr(fn, "main", config_.fontMain);
        config_.fontNumbers = getStr(fn, "numbers", config_.fontNumbers);
        config_.fontTitle = getStr(fn, "title", config_.fontTitle);
        config_.fontIconNerd = getStr(fn, "iconNerd", config_.fontIconNerd);
        config_.fontMonospace = getStr(fn, "monospace", config_.fontMonospace);
        config_.fontReading = getStr(fn, "reading", config_.fontReading);
        config_.fontExpressive =
            getStr(fn, "expressive", config_.fontExpressive);
      }
    }

    if (j.contains("bar") && j["bar"].is_object()) {
      const auto &b = j["bar"];
      if (b.contains("autoHide") && b["autoHide"].is_object()) {
        const auto &ah = b["autoHide"];
        config_.autoHideEnable = getBool(ah, "enable", config_.autoHideEnable);
        config_.autoHideHoverRegionWidth = getInt(
            ah, "hoverRegionWidth", config_.autoHideHoverRegionWidth);
        config_.autoHidePushWindows =
            getBool(ah, "pushWindows", config_.autoHidePushWindows);
        if (ah.contains("showWhenPressingSuper") &&
            ah["showWhenPressingSuper"].is_object()) {
          const auto &sp = ah["showWhenPressingSuper"];
          config_.autoHideShowOnSuper =
              getBool(sp, "enable", config_.autoHideShowOnSuper);
          config_.autoHideShowOnSuperDelay =
              getInt(sp, "delay", config_.autoHideShowOnSuperDelay);
        }
      }
      config_.bottom = getBool(b, "bottom", config_.bottom);
      config_.cornerStyle = getInt(b, "cornerStyle", config_.cornerStyle);
      config_.floatStyleShadow =
          getBool(b, "floatStyleShadow", config_.floatStyleShadow);
      config_.borderless = getBool(b, "borderless", config_.borderless);
      config_.hideWhenFullscreen =
          getBool(b, "hideWhenFullscreen", config_.hideWhenFullscreen);
      config_.topLeftIcon = getStr(b, "topLeftIcon", config_.topLeftIcon);
      config_.showBackground =
          getBool(b, "showBackground", config_.showBackground);
      config_.verbose = getBool(b, "verbose", config_.verbose);
      config_.vertical = getBool(b, "vertical", config_.vertical);
      if (b.contains("screenList") && b["screenList"].is_array()) {
        config_.screenList.clear();
        for (const auto &el : b["screenList"]) {
          if (el.is_string())
            config_.screenList.push_back(el.get<std::string>());
        }
      }
      if (b.contains("layout") && b["layout"].is_object()) {
        const auto &ly = b["layout"];
        auto readZone = [&](const char *key, std::vector<std::string> &dst) {
          if (ly.contains(key) && ly[key].is_array()) {
            dst.clear();
            for (const auto &el : ly[key]) {
              if (el.is_string())
                dst.push_back(el.get<std::string>());
            }
          }
        };
        readZone("left", config_.barLayout.left);
        readZone("centerLeft", config_.barLayout.centerLeft);
        readZone("center", config_.barLayout.center);
        readZone("centerRight", config_.barLayout.centerRight);
        readZone("right", config_.barLayout.right);
      }
      if (b.contains("resources") && b["resources"].is_object()) {
        const auto &r = b["resources"];
        config_.resourcesAlwaysShowSwap =
            getBool(r, "alwaysShowSwap", config_.resourcesAlwaysShowSwap);
        config_.resourcesAlwaysShowCpu =
            getBool(r, "alwaysShowCpu", config_.resourcesAlwaysShowCpu);
        config_.memoryWarningThreshold =
            getInt(r, "memoryWarningThreshold", config_.memoryWarningThreshold);
        config_.swapWarningThreshold =
            getInt(r, "swapWarningThreshold", config_.swapWarningThreshold);
        config_.cpuWarningThreshold =
            getInt(r, "cpuWarningThreshold", config_.cpuWarningThreshold);
      }
      if (b.contains("utilButtons") && b["utilButtons"].is_object()) {
        const auto &u = b["utilButtons"];
        config_.showScreenSnip =
            getBool(u, "showScreenSnip", config_.showScreenSnip);
        config_.showColorPicker =
            getBool(u, "showColorPicker", config_.showColorPicker);
        config_.showMicToggle =
            getBool(u, "showMicToggle", config_.showMicToggle);
        config_.showKeyboardToggle =
            getBool(u, "showKeyboardToggle", config_.showKeyboardToggle);
        config_.showDarkModeToggle =
            getBool(u, "showDarkModeToggle", config_.showDarkModeToggle);
        config_.showPerformanceProfileToggle = getBool(
            u, "showPerformanceProfileToggle",
            config_.showPerformanceProfileToggle);
      }
      if (b.contains("workspaces") && b["workspaces"].is_object()) {
        const auto &w = b["workspaces"];
        config_.wsMonochromeIcons =
            getBool(w, "monochromeIcons", config_.wsMonochromeIcons);
        config_.wsShown = std::max(1, getInt(w, "shown", config_.wsShown));
        config_.wsShowAppIcons =
            getBool(w, "showAppIcons", config_.wsShowAppIcons);
        config_.wsAlwaysShowNumbers =
            getBool(w, "alwaysShowNumbers", config_.wsAlwaysShowNumbers);
        config_.wsShowNumberDelay =
            getInt(w, "showNumberDelay", config_.wsShowNumberDelay);
        config_.wsUseNerdFont =
            getBool(w, "useNerdFont", config_.wsUseNerdFont);
        if (w.contains("numberMap") && w["numberMap"].is_array()) {
          config_.wsNumberMap.clear();
          for (const auto &el : w["numberMap"]) {
            if (el.is_string())
              config_.wsNumberMap.push_back(el.get<std::string>());
          }
        }
      }
      if (b.contains("weather") && b["weather"].is_object()) {
        const auto &we = b["weather"];
        config_.weatherEnable = getBool(we, "enable", config_.weatherEnable);
        config_.weatherEnableGps =
            getBool(we, "enableGPS", config_.weatherEnableGps);
        config_.weatherCity = getStr(we, "city", config_.weatherCity);
        config_.weatherUseUscs = getBool(we, "useUSCS", config_.weatherUseUscs);
        config_.weatherFetchInterval =
            std::max(1, getInt(we, "fetchInterval", config_.weatherFetchInterval));
      }
      if (b.contains("indicators") && b["indicators"].is_object() &&
          b["indicators"].contains("notifications") &&
          b["indicators"]["notifications"].is_object()) {
        config_.notificationsShowUnreadCount = getBool(
            b["indicators"]["notifications"], "showUnreadCount",
            config_.notificationsShowUnreadCount);
      }
      if (b.contains("tooltips") && b["tooltips"].is_object()) {
        config_.tooltipsClickToShow = getBool(
            b["tooltips"], "clickToShow", config_.tooltipsClickToShow);
      }
    }

    if (j.contains("battery") && j["battery"].is_object()) {
      const auto &bat = j["battery"];
      config_.batteryLow = getInt(bat, "low", config_.batteryLow);
      config_.batteryCritical =
          getInt(bat, "critical", config_.batteryCritical);
      config_.batteryFull = getInt(bat, "full", config_.batteryFull);
      config_.batteryAutomaticSuspend =
          getBool(bat, "automaticSuspend", config_.batteryAutomaticSuspend);
      config_.batterySuspend = getInt(bat, "suspend", config_.batterySuspend);
    }

    if (j.contains("audio") && j["audio"].is_object() &&
        j["audio"].contains("protection") &&
        j["audio"]["protection"].is_object()) {
      const auto &ap = j["audio"]["protection"];
      config_.audioProtectionEnable =
          getBool(ap, "enable", config_.audioProtectionEnable);
      config_.audioMaxAllowedIncrease =
          getDouble(ap, "maxAllowedIncrease", config_.audioMaxAllowedIncrease);
      config_.audioMaxAllowed =
          getDouble(ap, "maxAllowed", config_.audioMaxAllowed);
    }

    if (j.contains("apps") && j["apps"].is_object()) {
      const auto &a = j["apps"];
      config_.appBluetooth = getStr(a, "bluetooth", config_.appBluetooth);
      config_.appNetwork = getStr(a, "network", config_.appNetwork);
      config_.appNetworkEthernet =
          getStr(a, "networkEthernet", config_.appNetworkEthernet);
      config_.appTaskManager = getStr(a, "taskManager", config_.appTaskManager);
      config_.appTerminal = getStr(a, "terminal", config_.appTerminal);
      config_.appVolumeMixer = getStr(a, "volumeMixer", config_.appVolumeMixer);
    }

    if (j.contains("resources") && j["resources"].is_object()) {
      const auto &r = j["resources"];
      config_.resourcesUpdateInterval =
          std::max(500, getInt(r, "updateInterval", config_.resourcesUpdateInterval));
      config_.resourcesHistoryLength =
          std::max(10, getInt(r, "historyLength", config_.resourcesHistoryLength));
    }

    if (j.contains("tray") && j["tray"].is_object()) {
      const auto &tr = j["tray"];
      config_.trayMonochromeIcons =
          getBool(tr, "monochromeIcons", config_.trayMonochromeIcons);
      config_.trayShowItemId =
          getBool(tr, "showItemId", config_.trayShowItemId);
      config_.trayInvertPinnedItems =
          getBool(tr, "invertPinnedItems", config_.trayInvertPinnedItems);
      config_.trayFilterPassive =
          getBool(tr, "filterPassive", config_.trayFilterPassive);
      if (tr.contains("pinnedItems") && tr["pinnedItems"].is_array()) {
        config_.trayPinnedItems.clear();
        for (const auto &el : tr["pinnedItems"]) {
          if (el.is_string())
            config_.trayPinnedItems.push_back(el.get<std::string>());
        }
      }
      if (tr.contains("itemOrder") && tr["itemOrder"].is_array()) {
        config_.trayOrder.clear();
        for (const auto &el : tr["itemOrder"]) {
          if (el.is_string())
            config_.trayOrder.push_back(el.get<std::string>());
        }
      }
    }

    if (j.contains("time") && j["time"].is_object()) {
      const auto &tm = j["time"];
      config_.timeFormat = getStr(tm, "format", config_.timeFormat);
      config_.shortDateFormat =
          getStr(tm, "shortDateFormat", config_.shortDateFormat);
      config_.dateWithYearFormat =
          getStr(tm, "dateWithYearFormat", config_.dateWithYearFormat);
      config_.dateFormat = getStr(tm, "dateFormat", config_.dateFormat);
      config_.timeSecondPrecision =
          getBool(tm, "secondPrecision", config_.timeSecondPrecision);
      if (tm.contains("pomodoro") && tm["pomodoro"].is_object()) {
        const auto &pm = tm["pomodoro"];
        config_.pomodoroFocus =
            std::max(60, getInt(pm, "focus", config_.pomodoroFocus));
        config_.pomodoroBreak =
            std::max(30, getInt(pm, "breakTime", config_.pomodoroBreak));
        config_.pomodoroLongBreak =
            std::max(60, getInt(pm, "longBreak", config_.pomodoroLongBreak));
        config_.pomodoroCyclesBeforeLongBreak = std::max(
            1, getInt(pm, "cyclesBeforeLongBreak",
                      config_.pomodoroCyclesBeforeLongBreak));
      }
    }

    if (j.contains("light") && j["light"].is_object()) {
      const auto &lt = j["light"];
      if (lt.contains("night") && lt["night"].is_object()) {
        const auto &n = lt["night"];
        config_.nightLightAutomatic =
            getBool(n, "automatic", config_.nightLightAutomatic);
        config_.nightLightFrom = getStr(n, "from", config_.nightLightFrom);
        config_.nightLightTo = getStr(n, "to", config_.nightLightTo);
        config_.nightLightColorTemp =
            getInt(n, "colorTemperature", config_.nightLightColorTemp);
      }
      if (lt.contains("antiFlashbang") && lt["antiFlashbang"].is_object()) {
        config_.antiFlashbangEnable =
            getBool(lt["antiFlashbang"], "enable", config_.antiFlashbangEnable);
      }
    }

    if (j.contains("sidebar") && j["sidebar"].is_object()) {
      const auto &sb = j["sidebar"];
      config_.keepRightSidebarLoaded =
          getBool(sb, "keepRightSidebarLoaded", config_.keepRightSidebarLoaded);
      if (sb.contains("translator") && sb["translator"].is_object()) {
        config_.translatorEnable =
            getBool(sb["translator"], "enable", config_.translatorEnable);
        config_.translatorDelay =
            getInt(sb["translator"], "delay", config_.translatorDelay);
      }
      if (sb.contains("quickToggles") && sb["quickToggles"].is_object()) {
        const auto &qt = sb["quickToggles"];
        config_.quickTogglesStyle =
            getStr(qt, "style", config_.quickTogglesStyle);
        if (qt.contains("android") && qt["android"].is_object()) {
          const auto &an = qt["android"];
          config_.androidToggleColumns =
              std::max(1, getInt(an, "columns", config_.androidToggleColumns));
          if (an.contains("toggles") && an["toggles"].is_array()) {
            config_.androidToggles.clear();
            for (const auto &el : an["toggles"]) {
              if (!el.is_object())
                continue;
              QuickToggleEntry e;
              e.type = getStr(el, "type", "");
              e.size = std::clamp(getInt(el, "size", 1), 1, 2);
              if (!e.type.empty())
                config_.androidToggles.push_back(std::move(e));
            }
          }
        }
      }
      if (sb.contains("quickSliders") && sb["quickSliders"].is_object()) {
        const auto &qs = sb["quickSliders"];
        config_.quickSlidersEnable =
            getBool(qs, "enable", config_.quickSlidersEnable);
        config_.quickSlidersShowMic =
            getBool(qs, "showMic", config_.quickSlidersShowMic);
        config_.quickSlidersShowVolume =
            getBool(qs, "showVolume", config_.quickSlidersShowVolume);
        config_.quickSlidersShowBrightness =
            getBool(qs, "showBrightness", config_.quickSlidersShowBrightness);
      }
    }

    if (j.contains("language") && j["language"].is_object()) {
      const auto &lg = j["language"];
      config_.uiLanguage = getStr(lg, "ui", config_.uiLanguage);
      if (lg.contains("translator") && lg["translator"].is_object()) {
        config_.translatorSourceLang = getStr(
            lg["translator"], "sourceLanguage", config_.translatorSourceLang);
        config_.translatorTargetLang = getStr(
            lg["translator"], "targetLanguage", config_.translatorTargetLang);
      }
    }

    if (j.contains("media") && j["media"].is_object()) {
      config_.mediaFilterDuplicatePlayers = getBool(
          j["media"], "filterDuplicatePlayers",
          config_.mediaFilterDuplicatePlayers);
    }

    if (j.contains("search") && j["search"].is_object()) {
      config_.searchEngineBaseUrl = getStr(
          j["search"], "engineBaseUrl", config_.searchEngineBaseUrl);
      if (j["search"].contains("excludedSites") &&
          j["search"]["excludedSites"].is_array()) {
        config_.searchExcludedSites.clear();
        for (const auto &el : j["search"]["excludedSites"]) {
          if (el.is_string())
            config_.searchExcludedSites.push_back(el.get<std::string>());
        }
      }
    }

    if (j.contains("interactions") && j["interactions"].is_object() &&
        j["interactions"].contains("deadPixelWorkaround") &&
        j["interactions"]["deadPixelWorkaround"].is_object()) {
      config_.deadPixelWorkaround = getBool(
          j["interactions"]["deadPixelWorkaround"], "enable",
          config_.deadPixelWorkaround);
    }

    if (j.contains("notifications") && j["notifications"].is_object()) {
      config_.notificationsTimeout = getInt(
          j["notifications"], "timeout", config_.notificationsTimeout);
    }

    if (j.contains("osd") && j["osd"].is_object()) {
      config_.osdTimeout =
          std::max(300, getInt(j["osd"], "timeout", config_.osdTimeout));
    }

    if (j.contains("sounds") && j["sounds"].is_object()) {
      config_.soundsTheme = getStr(j["sounds"], "theme", config_.soundsTheme);
      config_.soundsBattery =
          getBool(j["sounds"], "battery", config_.soundsBattery);
      config_.soundsPomodoro =
          getBool(j["sounds"], "pomodoro", config_.soundsPomodoro);
    }
  } catch (...) {
  }
}

void ConfigManager::updateThemeColor(const std::string &k,
                                     const std::string &hex) {
  Color c = Color::fromHex(hex);
  auto &m = appearance_.m3;
  if (k == "background")
    m.m3background = c;
  else if (k == "on_background")
    m.m3onBackground = c;
  else if (k == "surface")
    m.m3surface = c;
  else if (k == "surface_dim")
    appearance_.extra.m3surfaceDim = c;
  else if (k == "surface_bright")
    m.m3surfaceBright = c;
  else if (k == "surface_container_lowest")
    m.m3surfaceContainerLowest = c;
  else if (k == "surface_container_low")
    m.m3surfaceContainerLow = c;
  else if (k == "surface_container")
    m.m3surfaceContainer = c;
  else if (k == "surface_container_high")
    m.m3surfaceContainerHigh = c;
  else if (k == "surface_container_highest")
    m.m3surfaceContainerHighest = c;
  else if (k == "on_surface")
    m.m3onSurface = c;
  else if (k == "surface_variant")
    appearance_.extra.m3surfaceVariant = c;
  else if (k == "on_surface_variant")
    m.m3onSurfaceVariant = c;
  else if (k == "inverse_surface")
    m.m3inverseSurface = c;
  else if (k == "inverse_on_surface")
    m.m3inverseOnSurface = c;
  else if (k == "outline")
    m.m3outline = c;
  else if (k == "outline_variant")
    m.m3outlineVariant = c;
  else if (k == "shadow")
    m.m3shadow = c;
  else if (k == "scrim")
    appearance_.extra.m3scrim = c;
  else if (k == "surface_tint")
    appearance_.extra.m3surfaceTint = c;
  else if (k == "primary")
    m.m3primary = c;
  else if (k == "on_primary")
    m.m3onPrimary = c;
  else if (k == "primary_container")
    m.m3primaryContainer = c;
  else if (k == "on_primary_container")
    m.m3onPrimaryContainer = c;
  else if (k == "secondary")
    m.m3secondary = c;
  else if (k == "on_secondary")
    m.m3onSecondary = c;
  else if (k == "secondary_container")
    m.m3secondaryContainer = c;
  else if (k == "on_secondary_container")
    m.m3onSecondaryContainer = c;
  else if (k == "tertiary")
    m.m3tertiary = c;
  else if (k == "on_tertiary")
    m.m3onTertiary = c;
  else if (k == "tertiary_container")
    m.m3tertiaryContainer = c;
  else if (k == "on_tertiary_container")
    m.m3onTertiaryContainer = c;
  else if (k == "error")
    m.m3error = c;
  else if (k == "on_error")
    m.m3onError = c;
  else if (k == "error_container")
    m.m3errorContainer = c;
  else if (k == "on_error_container")
    m.m3onErrorContainer = c;
}

void ConfigManager::reloadTheme() {
  std::string logicalColors = stateDir() + "/logical/colors.json";
  std::string usrColors = stateDir() + "/user/generated/colors.json";
  std::string qsColors = stateDir() + "/quickshell/user/generated/colors.json";
  if (fs::exists(logicalColors)) {
    colorsFilePath_ = logicalColors;
  } else if (fs::exists(usrColors)) {
    colorsFilePath_ = usrColors;
  } else if (fs::exists(qsColors)) {
    colorsFilePath_ = qsColors;
  } else {
    themeRetryCount_ = 0;
    appearance_.applyBaselineScheme(true);
    recomputeAppearance();
    return;
  }

  json j;
  bool parsed = false;
  std::ifstream f(colorsFilePath_);
  if (f.is_open()) {
    try {
      j = json::parse(f);
      parsed = j.is_object();
    } catch (...) {
      parsed = false;
    }
  }
  if (!parsed) {
    if (themeRetryCount_ < 5) {
      ++themeRetryCount_;
      themeReloadPending_ = true;
      themeReloadAtMs_ = steadyNowMs() + 120;
    }
    return;
  }

  themeRetryCount_ = 0;
  bool parsedDark = true;
  if (j.contains("background") && j["background"].is_string()) {
    parsedDark =
        Color::fromHex(j["background"].get<std::string>()).hslLightness() < 0.5;
  }
  appearance_.applyBaselineScheme(parsedDark);
  for (auto it = j.begin(); it != j.end(); ++it) {
    if (it.value().is_string()) {
      updateThemeColor(it.key(), it.value().get<std::string>());
    }
  }
  recomputeAppearance();
}

void ConfigManager::patchJsonFile(const std::function<void(void *)> &patcher) {
  json j = json::object();
  {
    std::ifstream in(userConfigFilePath_);
    if (in.is_open()) {
      try {
        json parsed = json::parse(in);
        if (parsed.is_object())
          j = std::move(parsed);
      } catch (...) {
      }
    }
  }
  patcher(&j);
  std::error_code ec;
  fs::create_directories(logicalConfigDirPath_, ec);
  std::string tmpPath = userConfigFilePath_ + ".lbar.tmp";
  suppressReloadUntilMs_ = steadyNowMs() + 350;
  {
    std::ofstream out(tmpPath);
    if (!out.is_open())
      return;
    out << j.dump(4) << "\n";
    out.flush();
    if (!out.good()) {
      out.close();
      fs::remove(tmpPath, ec);
      return;
    }
  }
  fs::rename(tmpPath, userConfigFilePath_, ec);
}

void ConfigManager::setPinnedTrayItems(const std::vector<std::string> &items) {
  config_.trayPinnedItems = items;
  patchJsonFile([&](void *ptr) {
    auto &j = *static_cast<json *>(ptr);
    j["tray"]["pinnedItems"] = items;
  });
}

void ConfigManager::setTrayOrder(const std::vector<std::string> &order) {
  config_.trayOrder = order;
  patchJsonFile([&](void *ptr) {
    auto &j = *static_cast<json *>(ptr);
    j["tray"]["itemOrder"] = order;
  });
}

void ConfigManager::setTrayState(const std::vector<std::string> &pinnedItems,
                                 const std::vector<std::string> &order) {
  config_.trayPinnedItems = pinnedItems;
  config_.trayOrder = order;
  patchJsonFile([&](void *ptr) {
    auto &j = *static_cast<json *>(ptr);
    j["tray"]["pinnedItems"] = pinnedItems;
    j["tray"]["itemOrder"] = order;
  });
}

void ConfigManager::setAndroidToggles(
    const std::vector<QuickToggleEntry> &toggles) {
  config_.androidToggles = toggles;
  patchJsonFile([&](void *ptr) {
    auto &j = *static_cast<json *>(ptr);
    json arr = json::array();
    for (const auto &t : toggles) {
      arr.push_back({{"type", t.type}, {"size", t.size}});
    }
    j["sidebar"]["quickToggles"]["android"]["toggles"] = std::move(arr);
  });
}

void ConfigManager::setBarLayout(const BarLayoutConfig &layout) {
  config_.barLayout = layout;
  patchJsonFile([&](void *ptr) {
    auto &j = *static_cast<json *>(ptr);
    j["bar"]["layout"] = {
        {"left", layout.left},
        {"centerLeft", layout.centerLeft},
        {"center", layout.center},
        {"centerRight", layout.centerRight},
        {"right", layout.right},
    };
  });
}

void ConfigManager::setNightLight(bool automatic, int colorTemp, bool persist) {
  config_.nightLightAutomatic = automatic;
  config_.nightLightColorTemp = colorTemp;
  if (!persist)
    return;
  patchJsonFile([&](void *ptr) {
    auto &j = *static_cast<json *>(ptr);
    j["light"]["night"]["automatic"] = automatic;
    j["light"]["night"]["colorTemperature"] = colorTemp;
  });
}

void ConfigManager::setAntiFlashbang(bool enable) {
  config_.antiFlashbangEnable = enable;
  patchJsonFile([&](void *ptr) {
    auto &j = *static_cast<json *>(ptr);
    j["light"]["antiFlashbang"]["enable"] = enable;
  });
}

void ConfigManager::setTranslatorLanguages(const std::string &source,
                                           const std::string &target) {
  config_.translatorSourceLang = source;
  config_.translatorTargetLang = target;
  patchJsonFile([&](void *ptr) {
    auto &j = *static_cast<json *>(ptr);
    j["language"]["translator"]["sourceLanguage"] = source;
    j["language"]["translator"]["targetLanguage"] = target;
  });
}

} // namespace lbar
