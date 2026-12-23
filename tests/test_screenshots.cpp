#include "bar/BarPopups.hpp"
#include "bar/BarState.hpp"
#include "bar/BarWindowRender.hpp"
#include "core/Types.hpp"
#include "media/MediaControls.hpp"
#include "osd/OnScreenDisplay.hpp"
#include "sidebar_left/SidebarLeftRender.hpp"
#include "sidebar_right/SidebarRightRender.hpp"
#include "ui/BarPrimitives.hpp"

#include <algorithm>
#include <array>
#include <cairo/cairo.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#define CHECK(expr)                                                            \
  do {                                                                         \
    if (!(expr)) {                                                             \
      std::cerr << "FAIL at line " << __LINE__ << ": " #expr "\n";             \
      std::exit(1);                                                            \
    }                                                                          \
  } while (0)

namespace fs = std::filesystem;

namespace {

const std::string kSnapDir =
    "/home/fb24m/Project/all_the_logical/logical-bar/build/snapshots";

void applyUserColorsToAppearance(lbar::AppearancePalette &ap, bool dark) {
  ap.applyBaselineScheme(dark);
  if (dark) {
    // Exact colors from ~/.local/state/quickshell/user/generated/colors.json
    ap.m3.m3background = lbar::Color::fromHex("#121318");
    ap.m3.m3onBackground = lbar::Color::fromHex("#e3e1e9");
    ap.m3.m3surface = lbar::Color::fromHex("#121318");
    ap.m3.m3surfaceBright = lbar::Color::fromHex("#38393f");
    ap.m3.m3surfaceContainerLowest = lbar::Color::fromHex("#0d0e13");
    ap.m3.m3surfaceContainerLow = lbar::Color::fromHex("#1b1b21");
    ap.m3.m3surfaceContainer = lbar::Color::fromHex("#1f1f25");
    ap.m3.m3surfaceContainerHigh = lbar::Color::fromHex("#292a2f");
    ap.m3.m3surfaceContainerHighest = lbar::Color::fromHex("#34343a");
    ap.m3.m3onSurface = lbar::Color::fromHex("#e3e1e9");
    ap.m3.m3onSurfaceVariant = lbar::Color::fromHex("#c6c5d0");
    ap.m3.m3inverseSurface = lbar::Color::fromHex("#e3e1e9");
    ap.m3.m3inverseOnSurface = lbar::Color::fromHex("#303036");
    ap.m3.m3outline = lbar::Color::fromHex("#90909a");
    ap.m3.m3outlineVariant = lbar::Color::fromHex("#45464f");
    ap.m3.m3primary = lbar::Color::fromHex("#b9c3ff");
    ap.m3.m3onPrimary = lbar::Color::fromHex("#212c61");
    ap.m3.m3primaryContainer = lbar::Color::fromHex("#384379");
    ap.m3.m3onPrimaryContainer = lbar::Color::fromHex("#dde1ff");
    ap.m3.m3secondary = lbar::Color::fromHex("#c3c5dd");
    ap.m3.m3onSecondary = lbar::Color::fromHex("#2c2f42");
    ap.m3.m3secondaryContainer = lbar::Color::fromHex("#424659");
    ap.m3.m3onSecondaryContainer = lbar::Color::fromHex("#dfe1f9");
    ap.m3.m3tertiary = lbar::Color::fromHex("#e5bad8");
    ap.m3.m3onTertiary = lbar::Color::fromHex("#44263e");
    ap.m3.m3tertiaryContainer = lbar::Color::fromHex("#5c3c55");
    ap.m3.m3onTertiaryContainer = lbar::Color::fromHex("#ffd7f3");
    ap.m3.m3error = lbar::Color::fromHex("#ffb4ab");
    ap.m3.m3onError = lbar::Color::fromHex("#690005");
    ap.m3.m3errorContainer = lbar::Color::fromHex("#93000a");
    ap.m3.m3onErrorContainer = lbar::Color::fromHex("#ffdad6");
  }
}

void setupRefBarFixture(lbar::BarServices &svc, bool dark = true) {
  auto &cfg = svc.cfg.mutableConfig();
  cfg = lbar::BarConfig{};
  cfg.topLeftIcon = "spark";
  cfg.verbose = true;
  cfg.showBackground = true;
  cfg.cornerStyle = 0;
  cfg.borderless = false;
  cfg.bottom = false;
  cfg.showScreenSnip = false;
  cfg.showColorPicker = false;
  cfg.showKeyboardToggle = true;
  cfg.showMicToggle = true;
  cfg.showDarkModeToggle = true;
  cfg.showPerformanceProfileToggle = false;
  cfg.weatherEnable = true;
  cfg.weatherCity = "syzran";
  cfg.notificationsShowUnreadCount = true;
  cfg.wsShown = 10;
  cfg.wsShowAppIcons = true;
  cfg.wsMonochromeIcons = true;
  cfg.wsAlwaysShowNumbers = false;
  cfg.trayMonochromeIcons = true;
  cfg.trayInvertPinnedItems = true;
  cfg.trayPinnedItems = {"Fcitx"};
  cfg.dateFormat = "ddd, dd/MM";
  cfg.timeFormat = "hh:mm";

  applyUserColorsToAppearance(svc.cfg.mutableAppearance(), dark);
  svc.cfg.recomputeAppearance();

  svc.icons.init();
  svc.desktop.init();

  // Fixed clock: Sun, 20 Dec 2026 01:02
  svc.state.useFixedTime = true;
  svc.state.fixedTime = {};
  svc.state.fixedTime.tm_year = 126;
  svc.state.fixedTime.tm_mon = 11;
  svc.state.fixedTime.tm_mday = 20;
  svc.state.fixedTime.tm_wday = 0; // Sun
  svc.state.fixedTime.tm_hour = 1;
  svc.state.fixedTime.tm_min = 2;

  lbar::ResourceUsageData res;
  res.memoryTotalKB = 32.0 * 1024 * 1024;
  res.memoryUsedKB = res.memoryTotalKB * 0.65;
  res.memoryFreeKB = res.memoryTotalKB - res.memoryUsedKB;
  res.memoryUsedPct = 0.65;
  res.swapTotalKB = 8.0 * 1024 * 1024;
  res.swapUsedKB = res.swapTotalKB * 0.61;
  res.swapFreeKB = res.swapTotalKB - res.swapUsedKB;
  res.swapUsedPct = 0.61;
  res.cpuUsage = 0.05;
  res.uptimeFormatted = "4h, 22m";
  svc.resources.setSnapshotData(res);

  lbar::MprisState mp;
  mp.hasPlayer = true;
  mp.isPlaying = true;
  mp.trackTitle = "Тамара Игоревна и другие | Серия 1 | Уральские пельмени";
  mp.positionSec = 105.0;
  mp.lengthSec = 300.0;
  svc.mpris.setSnapshotState(mp);

  lbar::AudioState au;
  au.ready = true;
  au.sinkVolume = 0.65;
  au.sinkMuted = false;
  au.sourceVolume = 0.8;
  au.sourceMuted = true;
  svc.audio.setSnapshotState(au);

  lbar::NetworkState net;
  net.wifi = true;
  net.wifiEnabled = true;
  net.wifiStatus = "connected";
  net.networkName = "HomeWiFi";
  net.networkStrength = 80;
  svc.network.setSnapshotState(net);

  lbar::BluetoothState bt;
  bt.available = true;
  bt.enabled = true;
  bt.connected = true;
  bt.firstActiveDeviceName = "WH-1000XM5";
  svc.bluetooth.setSnapshotState(bt);

  lbar::WeatherData wd;
  wd.temp = "-4°C";
  wd.tempFeelsLike = "-9°C";
  wd.city = "Syzran";
  wd.wCode = "227";
  wd.uv = "0";
  wd.humidity = "84%";
  wd.windDir = "SW";
  wd.wind = "14 km/h";
  wd.precip = "0.6 mm";
  wd.visib = "6 km";
  wd.press = "1014 hPa";
  wd.sunrise = "08:25";
  wd.sunset = "16:12";
  wd.lastRefresh = "01:00 • 20/12/2026";
  wd.valid = true;
  svc.weather.setSnapshotData(wd);

  svc.battery.setSnapshotState({}); // desktop by default

  std::vector<lbar::HyprMonitorInfo> mons = {
      {0, "DP-1", 2, "", 0, 0, 3440, 1440, 1.0}};
  std::vector<lbar::HyprWorkspaceInfo> wss = {
      {1, "1", "DP-1", 0, 1, false},
      {2, "2", "DP-1", 0, 2, false},
      {3, "3", "DP-1", 0, 5, false},
      {4, "4", "DP-1", 0, 1, false},
  };
  std::vector<lbar::HyprClientInfo> cls = {
      {"0x1", "v2rayN", "v2rayN", "v2rayN", 1, 0, 800, 600, 0},
      {"0x2", "google-chrome", "google-chrome",
       "Тамара Игоревна и другие | Серия 1 | Уральские пельмени - YouTube - Google Chrome",
       2, 0, 1600, 1000, 0},
      {"0x3", "kitty", "kitty", "bash", 3, 0, 1200, 800, 0},
      {"0x4", "dev.zed.Zed", "dev.zed.Zed", "logical-bar", 4, 0, 1400, 900, 0},
  };
  lbar::HyprActiveWindow aw{"0x2", "google-chrome",
                            "Тамара Игоревна и другие | Серия 1 | Уральские пельмени - YouTube - Google Chrome",
                            true};
  lbar::HyprXkbState xkb{{"us", "ru"}, "Russian", "ru"};
  svc.hyprland.setSnapshotState(mons, wss, cls, aw, xkb);

  std::vector<lbar::TrayItemInfo> tr;
  lbar::TrayItemInfo t1;
  t1.id = "chrome";
  t1.title = "Chrome";
  t1.iconName = "google-chrome";
  t1.hasMenu = true;
  tr.push_back(t1);
  lbar::TrayItemInfo t2;
  t2.id = "telegram";
  t2.title = "Telegram";
  t2.iconName = "org.telegram.desktop-symbolic";
  t2.hasMenu = true;
  tr.push_back(t2);
  lbar::TrayItemInfo t3;
  t3.id = "v2ray";
  t3.title = "v2rayN";
  t3.useSymbolFallback = true;
  t3.fallbackSymbol = "vpn_key";
  t3.hasMenu = true;
  tr.push_back(t3);
  svc.tray.setSnapshotItems(std::move(tr));

  svc.todo.setSnapshotItems({
      {"Finish logical-bar top panel", false},
      {"Inspect screenshot tests", false},
      {"Write API_TODO.md", false},
      {"Check light theme contrast", true},
  });
}

void saveSurface(cairo_surface_t *surf, const std::string &name) {
  std::error_code ec;
  fs::create_directories(kSnapDir, ec);
  std::string path = kSnapDir + "/" + name;
  CHECK(cairo_surface_write_to_png(surf, path.c_str()) == CAIRO_STATUS_SUCCESS);
}

uint32_t samplePx(cairo_surface_t *surf, int x, int y) {
  cairo_surface_flush(surf);
  int w = cairo_image_surface_get_width(surf);
  int h = cairo_image_surface_get_height(surf);
  CHECK(x >= 0 && x < w && y >= 0 && y < h);
  int stride = cairo_image_surface_get_stride(surf);
  const auto *data = cairo_image_surface_get_data(surf);
  return reinterpret_cast<const uint32_t *>(data + y * stride)[x];
}

void assertMatchesColor(uint32_t px, const lbar::Color &c, int tol = 4) {
  int a = (px >> 24) & 0xFF;
  int r = (px >> 16) & 0xFF;
  int g = (px >> 8) & 0xFF;
  int b = px & 0xFF;
  int er = static_cast<int>(std::round(c.r * c.a * 255.0));
  int eg = static_cast<int>(std::round(c.g * c.a * 255.0));
  int eb = static_cast<int>(std::round(c.b * c.a * 255.0));
  int ea = static_cast<int>(std::round(c.a * 255.0));
  CHECK(std::abs(a - ea) <= tol && std::abs(r - er) <= tol &&
        std::abs(g - eg) <= tol && std::abs(b - eb) <= tol);
}

size_t countOpaquePixels(cairo_surface_t *surf) {
  cairo_surface_flush(surf);
  int w = cairo_image_surface_get_width(surf);
  int h = cairo_image_surface_get_height(surf);
  int stride = cairo_image_surface_get_stride(surf);
  const auto *data = cairo_image_surface_get_data(surf);
  size_t cnt = 0;
  for (int y = 0; y < h; ++y) {
    const auto *row = reinterpret_cast<const uint32_t *>(data + y * stride);
    for (int x = 0; x < w; ++x) {
      if ((row[x] >> 24) > 10)
        ++cnt;
    }
  }
  return cnt;
}

void testCoreHelpers() {
  CHECK(lbar::cleanMusicTitle("[MV] Hello World") == "Hello World");
  CHECK(lbar::cleanMusicTitle("(Official) Song") == "Song");
  CHECK(lbar::formatDurationMmSs(84) == "01:24");
  CHECK(lbar::formatDurationMmSs(3665) == "1:01:05");
  CHECK(lbar::formatUptime(3661) == "1h, 1m");
  CHECK(lbar::abbreviateLayoutCode("ru") == "ru");
  CHECK(lbar::abbreviateLayoutCode("us-intl:ru") == "us\nru");

  std::tm tm{};
  tm.tm_year = 126;
  tm.tm_mon = 11;
  tm.tm_mday = 20;
  tm.tm_wday = 0;
  tm.tm_hour = 1;
  tm.tm_min = 2;
  CHECK(lbar::formatTimeFromQtPattern(tm, "hh:mm") == "01:02");
  CHECK(lbar::formatTimeFromQtPattern(tm, "ddd, dd/MM") == "Sun, 20/12");
  CHECK(lbar::formatTimeFromQtPattern(tm, "dddd, MMMM dd, yyyy") ==
        "Sunday, December 20, 2026");
  CHECK(lbar::weatherIconForCode("227") == "cloudy_snowing");
  CHECK(lbar::weatherIconForCode("113") == "clear_day");
  lbar::AppearanceSizes sz;
  CHECK(sz.barVisualEdge(0) == 40.0);
  CHECK(sz.barVisualEdge(1) == 45.0);
  // Bar-relative 8px panel margin math (Hug=40->48, Float=45->53, Closed=0->8/10)
  CHECK(sz.panelGapFromBar == 8.0);
  CHECK(sz.panelMarginFromBar(true, 0, 8.0) == 40);
  CHECK(sz.panelMarginFromBar(true, 0, 10.0) == 38);
  CHECK(sz.panelMarginFromBar(true, 1, 8.0) == 45);
  CHECK(sz.panelMarginFromBar(true, 1, 10.0) == 43);
  CHECK(sz.panelMarginFromBar(false, 0, 8.0) == 0);
  CHECK(sz.panelMarginFromBar(false, 0, 10.0) == 0);
  CHECK(sz.barActiveExclusiveZone(true, 0, false, false, false) == 40);
  CHECK(sz.barActiveExclusiveZone(true, 1, false, false, false) == 45);
  CHECK(sz.barActiveExclusiveZone(false, 0, false, false, false) == 0);
  CHECK(sz.barActiveExclusiveZone(true, 0, true, false, false) == 0);

  // Material 3 Expressive spring physics: spatial overshoots, effects never overshoot
  auto checkSpring = [](lbar::SpringSpec spec, bool expectOvershoot) {
    lbar::SpringValue sp(0.0);
    sp.animateTo(1.0, spec, 0);
    double maxVal = 0.0;
    for (uint64_t t = 16; t <= 1200; t += 16) {
      sp.update(t);
      maxVal = std::max(maxVal, sp.value());
    }
    CHECK(std::abs(sp.value() - 1.0) < 0.01);
    if (expectOvershoot)
      CHECK(maxVal > 1.005);
    else
      CHECK(maxVal <= 1.0001);
  };
  checkSpring(lbar::motion::spatialFast(), true);
  checkSpring(lbar::motion::spatialDefault(), true);
  checkSpring(lbar::motion::effectsFast(), false);
  checkSpring(lbar::motion::effectsDefault(), false);

  // motion::driveSpring returns true on every frame until settled
  {
    lbar::SpringValue sp(0.0);
    double maxVal = 0.0;
    bool sawTrue = false;
    bool settled = false;
    for (uint64_t t = 0; t <= 1200; t += 16) {
      bool dirty =
          lbar::motion::driveSpring(sp, 1.0, lbar::motion::spatialDefault(), t);
      maxVal = std::max(maxVal, sp.value());
      if (dirty)
        sawTrue = true;
      else if (t > 0) {
        settled = true;
        break;
      }
    }
    CHECK(sawTrue && settled);
    CHECK(std::abs(sp.value() - 1.0) < 0.01);
    CHECK(maxVal > 1.005);
  }

  // QuickTileManifest 3-tier merge, array/object forms, override & enabled:false masking
  {
    std::string base = "/tmp/lbar_test_manifests";
    std::error_code ec;
    fs::remove_all(base, ec);
    std::string vendorDir = base + "/vendor";
    std::string etcDir = base + "/etc";
    std::string userDir = base + "/user";
    fs::create_directories(vendorDir, ec);
    fs::create_directories(etcDir, ec);
    fs::create_directories(userDir, ec);
    auto writeText = [](const std::string &path, const std::string &body) {
      FILE *fp = std::fopen(path.c_str(), "w");
      CHECK(fp != nullptr);
      std::fwrite(body.data(), 1, body.size(), fp);
      std::fclose(fp);
    };
    writeText(vendorDir + "/kitty.json",
              R"({"name":"Kitty Vendor","icon":"terminal","kind":"action","command":"kitty"})");
    writeText(etcDir + "/01-overrides.json",
              R"({"tiles":[{"id":"kitty","name":"Terminal Sys","showInClassic":true},{"id":"vpn","name":"Corp VPN","icon":"vpn_lock","kind":"toggle","defaultSize":2,"command":"nmcli con up corp"}]})");
    writeText(userDir + "/mask.json",
              R"([{"id":"gameMode","enabled":false},{"id":"vpn","name":"My VPN","statusOn":"Up","statusOff":"Down"}])");

    lbar::BarServices svc;
    svc.quickToggles.loadManifestsFromDirs({vendorDir, etcDir, userDir});
    const auto &avail = svc.quickToggles.availableTypes();
    const auto &classic = svc.quickToggles.classicTypes();
    CHECK(std::find(avail.begin(), avail.end(), "kitty") != avail.end());
    CHECK(std::find(avail.begin(), avail.end(), "vpn") != avail.end());
    CHECK(std::find(avail.begin(), avail.end(), "gameMode") == avail.end());
    CHECK(std::find(classic.begin(), classic.end(), "kitty") != classic.end());
    CHECK(svc.quickToggles.defaultSizeFor("vpn") == 2);
    auto km = svc.quickToggles.modelFor("kitty", svc);
    CHECK(km.name == "Terminal Sys" && km.icon == "terminal");
    auto vm = svc.quickToggles.modelFor("vpn", svc);
    CHECK(vm.name == "My VPN" && vm.hasStatusText && vm.statusText == "Down");
    fs::remove_all(base, ec);
  }

  // SysTrayService::disambiguateItemIds separates Chrome & Yandex Browser sharing chrome_status_icon_1
  {
    std::vector<lbar::TrayItemInfo> dup;
    lbar::TrayItemInfo ch;
    ch.service = ":1.10/StatusNotifierItem";
    ch.id = "chrome_status_icon_1";
    ch.title = "Google Chrome";
    ch.iconName = "google-chrome";
    dup.push_back(ch);

    lbar::TrayItemInfo ya;
    ya.service = ":1.11/StatusNotifierItem";
    ya.id = "chrome_status_icon_1";
    ya.title = "Yandex Browser";
    ya.iconName = "yandex-browser";
    dup.push_back(ya);

    lbar::TrayItemInfo tg;
    tg.service = ":1.12/StatusNotifierItem";
    tg.id = "telegram";
    tg.title = "Telegram";
    dup.push_back(tg);

    lbar::SysTrayService::disambiguateItemIds(dup, {"chrome", "yandex_browser", "telegram"});
    CHECK(dup[0].id == "chrome_status_icon_1:chrome");
    CHECK(dup[1].id == "chrome_status_icon_1:yandex_browser");
    CHECK(dup[0].id != dup[1].id);
    CHECK(dup[2].id == "telegram");

    lbar::ProcessRunner runner;
    lbar::SysTrayService tray(runner);
    std::string chId = dup[0].id;
    std::string yaId = dup[1].id;
    std::string tgId = dup[2].id;
    tray.setSnapshotItems(std::move(dup));

    // Verify independent ordering: Chrome, Telegram, Yandex
    auto ordered = tray.pinnedItems({}, true, true, {chId, tgId, yaId});
    CHECK(ordered.size() == 3);
    CHECK(ordered[0]->id == chId);
    CHECK(ordered[1]->id == tgId);
    CHECK(ordered[2]->id == yaId);

    // Verify independent pinning (invert=true hides only Yandex)
    auto filtered = tray.pinnedItems({yaId}, true, true, {chId, tgId, yaId});
    CHECK(filtered.size() == 2);
    CHECK(filtered[0]->id == chId && filtered[1]->id == tgId);
    auto ov = tray.unpinnedItems({yaId}, true, true, {chId, tgId, yaId});
    CHECK(ov.size() == 1 && ov[0]->id == yaId);
  }
  std::cout << "[PASS] testCoreHelpers\n";
}

lbar::bar::BarLayoutMetrics renderBarSnap(lbar::BarServices &svc, int w, int h,
                                          const lbar::bar::BarAnimSnapshot &anim,
                                          const std::string &filename) {
  auto *surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
  cairo_t *cr = cairo_create(surf);
  lbar::bar::BarLayoutMetrics layout;
  lbar::bar::renderBar(cr, svc, "DP-1", w, h, anim, &layout);
  cairo_destroy(cr);
  CHECK(countOpaquePixels(surf) > static_cast<size_t>(w * 30));
  saveSurface(surf, filename);
  cairo_surface_destroy(surf);
  return layout;
}

void testBarSnapshotsAndRefCompare() {
  // 1. Exact live ref_bar.png replica (3440x63)
  {
    lbar::BarServices svc;
    setupRefBarFixture(svc, true);
    lbar::bar::BarAnimSnapshot anim;
    anim.wsIdx1 = 1.0;
    anim.wsIdx2 = 1.0;
    auto *surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 3440, 63);
    cairo_t *cr = cairo_create(surf);
    lbar::bar::BarLayoutMetrics layout;
    lbar::bar::renderBar(cr, svc, "DP-1", 3440, 63, anim, &layout);
    cairo_destroy(cr);

    // Check top bar color and concave corner geometry
    assertMatchesColor(samplePx(surf, 10, 10),
                       svc.cfg.appearance().colors.colLayer0);
    // Top-left concave wedge corner pixel (0, 40) is opaque bar bg
    CHECK(((samplePx(surf, 0, 40) >> 24) & 0xFF) == 255);
    // Center below concave arc (100, 55) is completely transparent
    CHECK(((samplePx(surf, 100, 55) >> 24) & 0xFF) == 0);
    // Middle section is centered horizontally
    CHECK(std::abs((layout.middleRect.x + layout.middleRect.w * 0.5) - 1720.0) <
          1.5);

    // Sidebar click zones must stay strictly outside all non-sidebar widgets
    CHECK(layout.leftAreaRect.x == 0.0);
    CHECK(layout.leftAreaRect.x + layout.leftAreaRect.w <=
          layout.activeWindowRect.x + 0.5);
    CHECK(layout.rightAreaRect.x + layout.rightAreaRect.w == 3440.0);
    CHECK(layout.rightAreaRect.x >=
          layout.trayBoundsRect.x + layout.trayBoundsRect.w - 0.5);
    CHECK(layout.rightSidebarBtnRect.w < 300.0);
    CHECK(layout.rightSidebarBtnRect.x > 3100.0);
    CHECK(lbar::bar::hitTestBar(layout, 4.0, 20.0).kind ==
          lbar::bar::BarHitKind::LeftArea);
    CHECK(lbar::bar::hitTestBar(layout, layout.activeWindowRect.x + 20.0, 20.0)
              .kind == lbar::bar::BarHitKind::ActiveWindow);
    CHECK(lbar::bar::hitTestBar(layout, layout.clockRect.x + 20.0, 20.0).kind ==
          lbar::bar::BarHitKind::Clock);
    CHECK(lbar::bar::hitTestBar(layout, layout.rightSidebarBtnRect.x + 10.0,
                                20.0)
              .kind == lbar::bar::BarHitKind::RightSidebarBtn);
    CHECK(lbar::bar::hitTestBar(
              layout,
              layout.rightSidebarBtnRect.x + layout.rightSidebarBtnRect.w + 2.0,
              20.0)
              .kind == lbar::bar::BarHitKind::RightArea);
    CHECK(layout.showWeather);
    CHECK(lbar::bar::hitTestBar(layout, layout.weatherGroupRect.x + 10.0, 20.0)
              .kind == lbar::bar::BarHitKind::Weather);
    CHECK(layout.showTray && layout.pinnedTray.size() == 3);
    CHECK(layout.trayBoundsRect.w > 0.0);
    // Inter-icon gap inside tray returns TrayArea, not RightArea
    CHECK(lbar::bar::hitTestBar(
              layout,
              layout.trayItemRects[0].x + layout.trayItemRects[0].w + 4.0, 20.0)
              .kind == lbar::bar::BarHitKind::TrayArea);
    // Empty interior gap between weather and tray returns None, not RightArea
    double emptyMidX = 0.5 * (layout.weatherGroupRect.x +
                              layout.weatherGroupRect.w +
                              layout.trayBoundsRect.x);
    CHECK(lbar::bar::hitTestBar(layout, emptyMidX, 20.0).kind ==
          lbar::bar::BarHitKind::None);
    for (size_t i = 0; i < layout.trayItemRects.size(); ++i) {
      const auto &tr = layout.trayItemRects[i];
      CHECK(tr.w == 20.0 && tr.h == 20.0);
      CHECK(tr.x >= 0.0 && tr.x + tr.w <= 3440.0);
      if (i > 0)
        CHECK(tr.x >= layout.trayItemRects[i - 1].x +
                          layout.trayItemRects[i - 1].w);
      auto thit =
          lbar::bar::hitTestBar(layout, tr.x + tr.w * 0.5, tr.y + tr.h * 0.5);
      CHECK(thit.kind == lbar::bar::BarHitKind::TrayItem &&
            thit.index == static_cast<int>(i));
    }

    // Issue 4: layout indicator geometry & visibility inside rightSidebarBtnRect
    CHECK(layout.layoutIndicatorRect.w >= 16.0);
    CHECK(layout.layoutIndicatorRect.h > 15.0);
    CHECK(layout.layoutIndicatorRect.x >= layout.rightSidebarBtnRect.x);
    CHECK(layout.layoutIndicatorRect.x + layout.layoutIndicatorRect.w <=
          layout.rightSidebarBtnRect.x + layout.rightSidebarBtnRect.w);
    CHECK(layout.rightSidebarBtnRect.x + layout.rightSidebarBtnRect.w <=
          3440.0);

    // Ensure zero-sized BarLayoutMetrics never matches (0, 0)
    lbar::bar::BarLayoutMetrics emptyLayout;
    CHECK(lbar::bar::hitTestBar(emptyLayout, 0.0, 0.0).kind ==
          lbar::bar::BarHitKind::None);

    saveSurface(surf, "bar_hug_3440.png");

    // Quantitative check against live ref_bar.png if present
    const std::string refPath =
        "/home/fb24m/.gemini/antigravity-cli/brain/efabb1f8-5bd4-4874-89d2-55b17ef7517a/scratch/ref_bar.png";
    if (fs::exists(refPath)) {
      cairo_surface_t *ref =
          cairo_image_surface_create_from_png(refPath.c_str());
      if (cairo_surface_status(ref) == CAIRO_STATUS_SUCCESS &&
          cairo_image_surface_get_width(ref) == 3440 &&
          cairo_image_surface_get_height(ref) >= 63) {
        cairo_surface_flush(surf);
        cairo_surface_flush(ref);
        int s1 = cairo_image_surface_get_stride(surf);
        int s2 = cairo_image_surface_get_stride(ref);
        const auto *d1 = cairo_image_surface_get_data(surf);
        const auto *d2 = cairo_image_surface_get_data(ref);
        double absSum = 0.0;
        size_t count = 0;
        for (int y = 0; y < 40; ++y) {
          const auto *r1 = reinterpret_cast<const uint32_t *>(d1 + y * s1);
          const auto *r2 = reinterpret_cast<const uint32_t *>(d2 + y * s2);
          for (int x = 0; x < 3440; ++x) {
            int dr = std::abs(int((r1[x] >> 16) & 0xFF) -
                              int((r2[x] >> 16) & 0xFF));
            int dg = std::abs(int((r1[x] >> 8) & 0xFF) -
                              int((r2[x] >> 8) & 0xFF));
            int db = std::abs(int(r1[x] & 0xFF) - int(r2[x] & 0xFF));
            absSum += (dr + dg + db) / 3.0;
            ++count;
          }
        }
        double mae = absSum / static_cast<double>(count);
        std::cout << "[INFO] Mean absolute RGB error vs ref_bar.png (top 40px): "
                  << mae << "\n";
      }
      cairo_surface_destroy(ref);
    }
    cairo_surface_destroy(surf);
  }

  // 2. Hug 1920
  {
    lbar::BarServices svc;
    setupRefBarFixture(svc, true);
    lbar::bar::BarAnimSnapshot anim;
    anim.wsIdx1 = anim.wsIdx2 = 1.0;
    auto l = renderBarSnap(svc, 1920, 63, anim, "bar_hug_1920.png");
    CHECK(l.useShortenedForm == 0);
    CHECK(l.rightAreaRect.x >= l.trayBoundsRect.x + l.trayBoundsRect.w - 0.5);
    CHECK(l.rightAreaRect.x + l.rightAreaRect.w == 1920.0);
    CHECK(l.rightSidebarBtnRect.w < 300.0);
    CHECK(l.rightSidebarBtnRect.x > 1600.0);
    CHECK(l.showTray && l.pinnedTray.size() == 3);
    CHECK(l.layoutIndicatorRect.w >= 16.0);
    double emptyMid1920 = 0.5 * (l.weatherGroupRect.x + l.weatherGroupRect.w +
                                 l.trayBoundsRect.x);
    CHECK(lbar::bar::hitTestBar(l, emptyMid1920, 20.0).kind ==
          lbar::bar::BarHitKind::None);
    // Verify rendered pixels actually contain visible ink in tray & layout rects
    auto *surf1920 = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1920, 63);
    cairo_t *cr1920 = cairo_create(surf1920);
    lbar::bar::renderBar(cr1920, svc, "DP-1", 1920, 63, anim, nullptr);
    cairo_destroy(cr1920);
    auto hasBrightInk = [&](const lbar::Rect &r) {
      int x0 = std::max(0, static_cast<int>(std::floor(r.x)));
      int x1 = std::min(1919, static_cast<int>(std::ceil(r.x + r.w)));
      int y0 = std::max(0, static_cast<int>(std::floor(r.y)));
      int y1 = std::min(62, static_cast<int>(std::ceil(r.y + r.h)));
      for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
          uint32_t px = samplePx(surf1920, x, y);
          int lum = ((px >> 16) & 0xFF) + ((px >> 8) & 0xFF) + (px & 0xFF);
          if (lum > 180)
            return true;
        }
      }
      return false;
    };
    CHECK(hasBrightInk(l.layoutIndicatorRect));
    for (const auto &tr : l.trayItemRects) {
      CHECK(hasBrightInk(tr));
    }
    cairo_surface_destroy(surf1920);
  }

  // 3. Shortened 1200 & Hella-shortened 1000
  {
    lbar::BarServices svc;
    setupRefBarFixture(svc, true);
    lbar::bar::BarAnimSnapshot anim;
    anim.wsIdx1 = anim.wsIdx2 = 1.0;
    auto l1 = renderBarSnap(svc, 1200, 63, anim, "bar_shortened_1200.png");
    CHECK(l1.useShortenedForm == 1);
    CHECK(!l1.showActiveWindow);
    auto l2 = renderBarSnap(svc, 1000, 63, anim, "bar_hella_shortened_1000.png");
    CHECK(l2.useShortenedForm == 2);
    CHECK(!l2.showMedia);
  }

  // 4. Float style 1920
  {
    lbar::BarServices svc;
    setupRefBarFixture(svc, true);
    svc.cfg.mutableConfig().cornerStyle = 1;
    svc.cfg.recomputeAppearance();
    lbar::bar::BarAnimSnapshot anim;
    anim.wsIdx1 = anim.wsIdx2 = 1.0;
    renderBarSnap(svc, 1920, 73, anim, "bar_float_1920.png");
  }

  // 5. Borderless 1920
  {
    lbar::BarServices svc;
    setupRefBarFixture(svc, true);
    svc.cfg.mutableConfig().borderless = true;
    lbar::bar::BarAnimSnapshot anim;
    anim.wsIdx1 = anim.wsIdx2 = 1.0;
    renderBarSnap(svc, 1920, 63, anim, "bar_borderless_1920.png");
  }

  // 6. Bottom bar 1920
  {
    lbar::BarServices svc;
    setupRefBarFixture(svc, true);
    svc.cfg.mutableConfig().bottom = true;
    lbar::bar::BarAnimSnapshot anim;
    anim.wsIdx1 = anim.wsIdx2 = 1.0;
    renderBarSnap(svc, 1920, 63, anim, "bar_bottom_1920.png");
  }

  // 7. Battery + Recording + Unread + Super numbers + Left/Right scroll hints
  {
    lbar::BarServices svc;
    setupRefBarFixture(svc, true);
    lbar::BatteryState bat;
    bat.available = true;
    bat.percentage = 0.72;
    bat.chargeState = 1;
    bat.isCharging = true;
    bat.isPluggedIn = true;
    bat.energyRate = 18.4;
    bat.timeToFull = 2700;
    bat.health = 94.2;
    svc.battery.setSnapshotState(bat);

    lbar::RecordingState rec;
    rec.active = true;
    rec.paused = false;
    rec.deviceAudio = true;
    rec.mic = true;
    rec.formattedDuration = "01:24";
    svc.recording.setSnapshotState(rec);

    svc.notifications.setSnapshotState({}, 3, false);
    svc.state.leftAiPing = true;

    lbar::bar::BarAnimSnapshot anim;
    anim.wsIdx1 = anim.wsIdx2 = 1.0;
    anim.superNumberFrac = 1.0;
    anim.leftAreaHover = 1.0;
    anim.rightAreaHover = 1.0;
    anim.rightBtnToggled = 1.0;
    renderBarSnap(svc, 1920, 63, anim, "bar_battery_recording_1920.png");
  }

  // 8. Light mode 1920
  {
    lbar::BarServices svc;
    setupRefBarFixture(svc, false);
    lbar::bar::BarAnimSnapshot anim;
    anim.wsIdx1 = anim.wsIdx2 = 1.0;
    renderBarSnap(svc, 1920, 63, anim, "bar_light_1920.png");
  }

  // 9. Special workspace blur mid & full snapshots
  {
    lbar::BarServices svc;
    setupRefBarFixture(svc, true);
    auto mons = svc.hyprland.monitors();
    if (!mons.empty())
      mons[0].specialWorkspaceName = "magic";
    svc.hyprland.setSnapshotState(mons, svc.hyprland.workspaces(),
                                  svc.hyprland.clients(),
                                  svc.hyprland.activeWindow(),
                                  svc.hyprland.xkb());
    lbar::bar::BarAnimSnapshot animMid;
    animMid.wsIdx1 = animMid.wsIdx2 = 1.0;
    animMid.specialBlurFrac = 0.5;
    renderBarSnap(svc, 1920, 63, animMid, "bar_special_ws_mid.png");

    lbar::bar::BarAnimSnapshot animFull;
    animFull.wsIdx1 = animFull.wsIdx2 = 1.0;
    animFull.specialBlurFrac = 1.0;
    renderBarSnap(svc, 1920, 63, animFull, "bar_special_ws_full.png");

    // Expressive pill spring mid-entrance and overshoot frames
    lbar::bar::BarAnimSnapshot animSpring;
    animSpring.wsIdx1 = animSpring.wsIdx2 = 1.0;
    animSpring.specialBlurFrac = 0.5;
    animSpring.specialPillFrac = 0.65;
    animSpring.specialPillAlpha = 0.80;
    renderBarSnap(svc, 1920, 63, animSpring, "bar_special_ws_spring.png");

    lbar::bar::BarAnimSnapshot animOver;
    animOver.wsIdx1 = animOver.wsIdx2 = 1.0;
    animOver.specialBlurFrac = 0.95;
    animOver.specialPillFrac = 1.04;
    animOver.specialPillAlpha = 1.0;
    renderBarSnap(svc, 1920, 63, animOver, "bar_special_ws_overshoot.png");

    // Slight negative exit spring overshoot must not trigger unset sentinel
    lbar::bar::BarAnimSnapshot animNeg;
    animNeg.wsIdx1 = animNeg.wsIdx2 = 1.0;
    animNeg.specialBlurFrac = 0.25;
    animNeg.specialPillFrac = -0.02;
    animNeg.specialPillAlpha = 0.25;
    renderBarSnap(svc, 1920, 63, animNeg, "bar_special_ws_exit.png");
  }

  // 10. Reorderable bar widgets layout test
  {
    lbar::BarServices svc;
    setupRefBarFixture(svc, true);
    lbar::BatteryState bat;
    bat.available = true;
    bat.percentage = 0.82;
    svc.battery.setSnapshotState(bat);

    auto &lay = svc.cfg.mutableConfig().barLayout;
    lay.centerLeft = {"media", "resources"};
    lay.centerRight = {"battery", "clock", "utilButtons"};
    lay.right = {"spacer", "tray", "weather", "recording", "sidebarRight"};

    lbar::bar::BarAnimSnapshot anim;
    anim.wsIdx1 = anim.wsIdx2 = 1.0;
    auto l = renderBarSnap(svc, 1920, 63, anim, "bar_reordered_1920.png");
    CHECK(l.mediaRect.x + l.mediaRect.w <= l.resourcesRect.x + 0.5);
    CHECK(l.batteryRect.x + l.batteryRect.w <= l.clockRect.x + 0.5);
    CHECK(l.showWeather);
    CHECK(l.weatherGroupRect.x + l.weatherGroupRect.w <=
          l.rightSidebarBtnRect.x + 0.5);
    CHECK(lbar::bar::hitTestBar(l, l.mediaRect.x + 12.0, 20.0).kind ==
          lbar::bar::BarHitKind::Media);
    CHECK(lbar::bar::hitTestBar(l, l.resourcesRect.x + 12.0, 20.0).kind ==
          lbar::bar::BarHitKind::Resources);
    CHECK(lbar::bar::hitTestBar(l, l.batteryRect.x + 10.0, 20.0).kind ==
          lbar::bar::BarHitKind::Battery);
    CHECK(lbar::bar::hitTestBar(l, l.weatherGroupRect.x + 10.0, 20.0).kind ==
          lbar::bar::BarHitKind::Weather);
  }

  std::cout << "[PASS] testBarSnapshotsAndRefCompare\n";
}

void testPopupSnapshots() {
  lbar::BarServices svc;
  setupRefBarFixture(svc, true);
  lbar::BatteryState bat;
  bat.available = true;
  bat.percentage = 0.72;
  bat.chargeState = 1;
  bat.isCharging = true;
  bat.energyRate = 18.42;
  bat.timeToFull = 2700;
  bat.health = 94.2;
  svc.battery.setSnapshotState(bat);

  lbar::RecordingState rec;
  rec.active = true;
  rec.paused = false;
  rec.deviceAudio = true;
  rec.mic = true;
  rec.formattedDuration = "01:24";
  svc.recording.setSnapshotState(rec);

  lbar::TrayItemInfo ti;
  ti.id = "chrome";
  ti.title = "Google Chrome";
  std::vector<lbar::TrayMenuEntry> menu = {
      {1, "New window", "open_in_new", true, true, false, false, "", -1, {}},
      {2, "Incognito", "visibility_off", true, true, false, false, "", -1, {}},
      {3, "", "", true, true, true, false, "", -1, {}},
      {4, "Run in background", "", true, true, false, false, "checkmark", 1, {}},
      {5, "More tools", "build", true, true, false, true, "", -1,
       {{6, "Task manager", "", true, true, false, false, "", -1, {}}}},
      {7, "Quit", "power_settings_new", true, true, false, false, "", -1, {}},
  };

  auto snapPopup = [&](lbar::bar::PopupKind kind, const std::string &file,
                       const lbar::TrayItemInfo *item = nullptr,
                       const std::vector<lbar::TrayMenuEntry> *m = nullptr) {
    auto *tmp = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1, 1);
    cairo_t *tcr = cairo_create(tmp);
    lbar::Vec2 sz = lbar::bar::BarPopups::measurePopupSnapshot(
        tcr, svc, kind, "", item, m);
    cairo_destroy(tcr);
    cairo_surface_destroy(tmp);

    int w = static_cast<int>(std::ceil(sz.x + 24.0));
    int h = static_cast<int>(std::ceil(sz.y + 24.0));
    auto *surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    cairo_t *cr = cairo_create(surf);
    lbar::bar::BarPopups::renderPopupSnapshot(
        cr, svc, kind, {12.0, 12.0, sz.x, sz.y}, "", item, m, false, 1);
    cairo_destroy(cr);
    CHECK(countOpaquePixels(surf) > 500);
    saveSurface(surf, file);
    cairo_surface_destroy(surf);
  };

  snapPopup(lbar::bar::PopupKind::Resources, "popup_resources.png");
  snapPopup(lbar::bar::PopupKind::Clock, "popup_clock.png");
  snapPopup(lbar::bar::PopupKind::Battery, "popup_battery.png");
  snapPopup(lbar::bar::PopupKind::Weather, "popup_weather.png");
  snapPopup(lbar::bar::PopupKind::Recording, "popup_recording.png");
  snapPopup(lbar::bar::PopupKind::TrayMenu, "popup_systray_menu.png", &ti,
            &menu);
  // Also snapshot TrayMenu with Pin/Unpin + DBusMenu and TrayOverflow grid
  {
    auto &cfg = svc.cfg.mutableConfig();
    cfg.trayInvertPinnedItems = true;
    cfg.trayPinnedItems = {"telegram", "v2ray"};
    cfg.trayOrder = {"v2ray", "telegram", "chrome"};

    auto pinned = svc.tray.pinnedItems(
        cfg.trayPinnedItems, cfg.trayInvertPinnedItems, cfg.trayFilterPassive,
        cfg.trayOrder);
    CHECK(pinned.size() == 1 && pinned[0]->id == "chrome");
    auto unpinned = svc.tray.unpinnedItems(
        cfg.trayPinnedItems, cfg.trayInvertPinnedItems, cfg.trayFilterPassive,
        cfg.trayOrder);
    CHECK(unpinned.size() == 2 && unpinned[0]->id == "v2ray" &&
          unpinned[1]->id == "telegram");

    snapPopup(lbar::bar::PopupKind::TrayMenu, "popup_tray_menu.png", &ti,
              &menu);
    snapPopup(lbar::bar::PopupKind::TrayOverflow, "popup_tray_overflow.png");

    // Restore fixture default
    cfg.trayPinnedItems = {"Fcitx"};
    cfg.trayOrder.clear();
  }
  std::cout << "[PASS] testPopupSnapshots\n";
}

void testSidebarRightSnapshots() {
  lbar::BarServices svc;
  setupRefBarFixture(svc, true);

  // Enable quick sliders and configure rich toggles/notifications/network/audio
  auto &cfg = svc.cfg.mutableConfig();
  cfg.quickTogglesStyle = "android";
  cfg.quickSlidersEnable = true;
  cfg.quickSlidersShowBrightness = true;
  cfg.quickSlidersShowVolume = true;
  cfg.quickSlidersShowMic = true;
  cfg.androidToggleColumns = 5;
  cfg.androidToggles = {
      {"network", 2},   {"bluetooth", 2}, {"idleInhibitor", 1},
      {"mic", 1},       {"audio", 2},     {"nightLight", 2},
  };

  lbar::BrightnessState br;
  br.available = true;
  br.brightness = 0.72;
  br.gamma = 100;
  br.colorTemp = 4600;
  br.tempActive = true;
  svc.brightness.setSnapshotState(br);

  lbar::NetworkState net = svc.network.state();
  net.wifiScanning = true;
  net.wifiNetworks = {
      {"HomeWiFi_5G", "aa:bb:cc:dd:ee:01", "WPA2", 86, 5180, true, true, false},
      {"Neighbor_2.4", "aa:bb:cc:dd:ee:02", "WPA2", 62, 2437, false, false, false},
      {"CafeGuest", "aa:bb:cc:dd:ee:03", "", 40, 2412, false, false, false},
  };
  svc.network.setSnapshotState(net);

  lbar::BluetoothState bt = svc.bluetooth.state();
  bt.available = true;
  bt.enabled = true;
  bt.discovering = true;
  bt.connected = true;
  bt.firstActiveDeviceName = "BT Keyboard";
  bt.devices = {
      {"/org/bluez/hci0/dev_11_22_33_44_55_01", "BT Keyboard",
       "11:22:33:44:55:01", "input-keyboard", true, true, true, 100},
      {"/org/bluez/hci0/dev_11_22_33_44_55_02", "PBS-80",
       "11:22:33:44:55:02", "audio-headphones", true, true, true, 70},
      {"/org/bluez/hci0/dev_11_22_33_44_55_03", "JBL TUNE520BT",
       "11:22:33:44:55:03", "audio-headphones", true, true, false, -1},
  };
  svc.bluetooth.setSnapshotState(bt);

  lbar::AudioState au = svc.audio.state();
  au.sinks = {
      {42, "Starship/Matisse HD Audio (Analog Stereo)", 0.65, false, true, false},
      {43, "WH-1000XM5 (Bluetooth A2DP)", 0.50, false, false, false},
  };
  au.sinkStreams = {
      {101, "Google Chrome", 0.80, false, false, true},
      {102, "Telegram Desktop", 0.45, true, false, true},
  };
  svc.audio.setSnapshotState(au);

  svc.notifications.setSnapshotState(
      {
          {1, "Telegram", "org.telegram.desktop-symbolic", "Alex",
           "Sent you the new screenshot tests for logical-bar!", "Normal", 0, {}},
          {2, "System", "", "Battery Saver",
           "Switched to balanced power profile.", "Low", 0, {}},
      },
      2, false);

  lbar::TimerState ts;
  ts.pomodoroCycle = 1;
  ts.pomodoroRunning = true;
  ts.pomodoroSecondsLeft = 1085;
  ts.stopwatchTime = 4273;
  ts.stopwatchLaps = {1240, 2815, 4273};
  svc.timers.setSnapshotState(ts);

  auto snapSr = [&](const std::string &file, lbar::sr::SidebarRightViewState &vs,
                    int w = 460, int h = 1000) {
    auto *surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    cairo_t *cr = cairo_create(surf);
    lbar::sr::renderSidebarRight(cr, svc, w, h, vs, 0);
    cairo_destroy(cr);
    CHECK(countOpaquePixels(surf) > 50000);
    CHECK(!vs.hits.empty());
    saveSurface(surf, file);
    cairo_surface_destroy(surf);
  };

  {
    lbar::sr::SidebarRightViewState vs;
    snapSr("sidebar_right_default.png", vs);
  }
  {
    lbar::sr::SidebarRightViewState vs;
    vs.bottomTab = 1;
    snapSr("sidebar_right_todo.png", vs);
  }
  {
    lbar::sr::SidebarRightViewState vs;
    vs.bottomTab = 2;
    vs.timerTab = 0;
    snapSr("sidebar_right_pomodoro.png", vs);
  }
  {
    lbar::sr::SidebarRightViewState vs;
    vs.bottomTab = 2;
    vs.timerTab = 1;
    vs.bottomExpanded = true;
    snapSr("sidebar_right_expanded.png", vs);
  }
  {
    lbar::sr::SidebarRightViewState vs;
    vs.editMode = true;
    vs.bottomCollapsed = true;
    snapSr("sidebar_right_edit_mode.png", vs);
  }
  // Live-animated edit mode fully open (assert no bright 1px border on active tile)
  {
    lbar::sr::SidebarRightViewState vs;
    vs.useLiveAnims = true;
    vs.editMode = true;
    vs.editModeFrac = 1.0;
    vs.bottomCollapsed = true;
    auto *surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 460, 1000);
    cairo_t *cr = cairo_create(surf);
    lbar::sr::renderSidebarRight(cr, svc, 460, 1000, vs, 0);
    cairo_destroy(cr);
    saveSurface(surf, "sidebar_right_edit.png");
    // Sample left vertical edge of inactive 1x tile "idleInhibitor" (must NOT have bright border)
    auto it = vs.lastTileRects.find("idleInhibitor");
    CHECK(it != vs.lastTileRects.end());
    uint32_t edgePx = samplePx(
        surf, static_cast<int>(std::round(it->second.x)),
        static_cast<int>(std::round(it->second.y + it->second.h * 0.5)));
    int er = (edgePx >> 16) & 0xFF;
    int eg = (edgePx >> 8) & 0xFF;
    int eb = edgePx & 0xFF;
    CHECK(er < 100 && eg < 100 && eb < 120);
    cairo_surface_destroy(surf);
  }
  {
    lbar::sr::SidebarRightViewState vs;
    vs.activeDialog = lbar::RightDialogKind::Wifi;
    vs.dialogExpandedKey = "HomeWiFi_5G";
    snapSr("sidebar_right_wifi_dialog.png", vs);
  }
  {
    lbar::sr::SidebarRightViewState vs;
    vs.activeDialog = lbar::RightDialogKind::Wifi;
    vs.dialogExpandedKey = "Neighbor_2.4";
    vs.wifiPassFocused = true;
    vs.wifiPassInput.setText("secret123", true);
    snapSr("sidebar_right_wifi_dialog_password.png", vs);
  }
  {
    lbar::sr::SidebarRightViewState vs;
    vs.activeDialog = lbar::RightDialogKind::Bluetooth;
    vs.dialogExpandedKey = "/org/bluez/hci0/dev_11_22_33_44_55_01";
    snapSr("sidebar_right_bluetooth_dialog.png", vs);
  }
  {
    lbar::sr::SidebarRightViewState vs;
    vs.activeDialog = lbar::RightDialogKind::AudioOutput;
    snapSr("sidebar_right_volume_dialog.png", vs);
  }
  // White quick-tiles regression test: dragging brightness slider shows tooltip
  // and must NOT paint AndroidQuickPanel background white.
  {
    lbar::sr::SidebarRightViewState vs;
    vs.draggingSlider = true;
    vs.draggedSliderKind = lbar::sr::SrHitKind::SliderBrightness;
    vs.dragSliderValue = 0.65;
    auto *surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 460, 1000);
    cairo_t *cr = cairo_create(surf);
    lbar::sr::renderSidebarRight(cr, svc, 460, 1000, vs, 0);
    cairo_destroy(cr);
    // Sample dark card background gap near top-right corner of AndroidQuickPanel
    int px = static_cast<int>(vs.androidPanelRect.x + vs.androidPanelRect.w - 6.0);
    int py = static_cast<int>(vs.androidPanelRect.y + 4.0);
    uint32_t bgPx = samplePx(surf, px, py);
    int r = (bgPx >> 16) & 0xFF;
    int g = (bgPx >> 8) & 0xFF;
    int b = bgPx & 0xFF;
    CHECK(r < 80 && g < 80 && b < 90);
    saveSurface(surf, "sidebar_right_brightness_drag.png");
    cairo_surface_destroy(surf);
  }
  // Mid-morph Android Tile -> Dialog Container Transform
  {
    lbar::sr::SidebarRightViewState vs;
    // First pass populates lastTileRects
    {
      auto *tmp = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 460, 1000);
      cairo_t *tcr = cairo_create(tmp);
      lbar::sr::renderSidebarRight(tcr, svc, 460, 1000, vs, 0);
      cairo_destroy(tcr);
      cairo_surface_destroy(tmp);
    }
    vs.activeDialog = lbar::RightDialogKind::Wifi;
    vs.renderedDialog = lbar::RightDialogKind::Wifi;
    vs.dialogFrac = 0.58;
    vs.dialogOriginType = "network";
    vs.dialogOriginRect = vs.lastTileRects["network"];
    vs.dialogOriginRadius = vs.lastTileRadii["network"];
    vs.dialogOriginColor = vs.lastTileColors["network"];
    vs.dialogOriginIcon = "wifi";
    vs.dialogOriginTitle = "Internet";
    snapSr("sidebar_right_dialog_morph.png", vs);
  }
  // Expanded notification group with action buttons & DND active
  {
    svc.notifications.setSnapshotState(
        {
            {1, "Telegram", "org.telegram.desktop-symbolic", "Alex",
             "Sent you the new screenshot tests for logical-bar! Check out the "
             "container transform and wavy progress bar.",
             "Normal", 0,
             {{"reply", "Reply"}, {"mark-read", "Mark read"}}},
            {2, "Telegram", "org.telegram.desktop-symbolic", "Anna",
             "Also added drag-and-drop quick tiles reordering.", "Normal", 0,
             {}},
            {3, "System", "", "Battery Saver",
             "Switched to balanced power profile.", "Low", 0, {}},
        },
        3, true);
    lbar::sr::SidebarRightViewState vs;
    vs.bottomCollapsed = true;
    vs.notifGroupExpanded["Telegram"] = true;
    vs.dndToggledFrac = 1.0;
    vs.dndBounceFrac = 0.6;
    snapSr("sidebar_right_notif_expanded.png", vs);
  }
  // Edit-mode drag-and-drop preview with dashed slot & lifted floating tile
  {
    lbar::sr::SidebarRightViewState vs;
    vs.editMode = true;
    vs.bottomCollapsed = true;
    vs.editDragging = true;
    vs.editDragType = "bluetooth";
    vs.editDragSize = 2;
    vs.editDragOverUnused = false;
    vs.editPreviewToggles = {
        {"idleInhibitor", 1}, {"bluetooth", 2}, {"network", 2},
        {"mic", 1},           {"audio", 2},     {"nightLight", 2},
    };
    vs.editDragGrabX = 55.0;
    vs.editDragGrabY = 28.0;
    vs.editDragX = 210.0;
    vs.editDragY = 240.0;
    snapSr("sidebar_right_edit_drag.png", vs);
  }
  // Android quick tile press expansion (hover keeps exact size, press expands, inactive stays circular)
  {
    struct TileInkMetrics {
      int width = 0;
      int height = 0;
      bool cornerFilled = false;
    };
    auto measureTileInk = [&](lbar::sr::SidebarRightViewState &vs,
                              const std::string &tileType,
                              const std::string &saveName) {
      auto *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 460, 1000);
      cairo_t *cr = cairo_create(s);
      lbar::sr::renderSidebarRight(cr, svc, 460, 1000, vs, 0);
      cairo_destroy(cr);
      auto rit = vs.lastTileRects.find(tileType);
      CHECK(rit != vs.lastTileRects.end());
      lbar::Rect tr = rit->second;
      // Sample Layer1 panel bg inside top padding and tile fill away from center icon
      int bgPxX = static_cast<int>(
          std::round(vs.androidPanelRect.x + vs.androidPanelRect.w * 0.5));
      int bgPxY = static_cast<int>(std::floor(vs.androidPanelRect.y + 3.0));
      uint32_t bgPx = samplePx(s, bgPxX, bgPxY);
      auto diffFromBg = [&](int px, int py) {
        uint32_t p = samplePx(s, px, py);
        int dr = std::abs(int((p >> 16) & 0xFF) - int((bgPx >> 16) & 0xFF));
        int dg = std::abs(int((p >> 8) & 0xFF) - int((bgPx >> 8) & 0xFF));
        int db = std::abs(int(p & 0xFF) - int(bgPx & 0xFF));
        return std::max({dr, dg, db});
      };
      int cy = static_cast<int>(std::round(tr.y + tr.h * 0.5));
      int cx = static_cast<int>(std::round(tr.x + tr.w * 0.5));
      int fillX = static_cast<int>(std::round(tr.x + 12.0));
      int fillDelta = std::max(2, diffFromBg(fillX, cy));
      int thresh = std::max(2, (fillDelta + 1) / 2);
      int x0 = std::max(0, static_cast<int>(std::floor(tr.x)) - 10);
      int x1 = std::min(459, static_cast<int>(std::ceil(tr.x + tr.w)) + 10);
      int leftX = static_cast<int>(std::round(tr.x + 10.0));
      while (leftX > x0 && diffFromBg(leftX - 1, cy) >= thresh)
        --leftX;
      int rightX = static_cast<int>(std::round(tr.x + tr.w - 10.0));
      while (rightX < x1 && diffFromBg(rightX + 1, cy) >= thresh)
        ++rightX;
      int y0 = std::max(0, static_cast<int>(std::floor(tr.y)) - 5);
      int y1 = std::min(999, static_cast<int>(std::ceil(tr.y + tr.h)) + 5);
      int topY = static_cast<int>(std::round(tr.y + 8.0));
      while (topY > y0 && diffFromBg(cx, topY - 1) >= thresh)
        --topY;
      int botY = static_cast<int>(std::round(tr.y + tr.h - 8.0));
      while (botY < y1 && diffFromBg(cx, botY + 1) >= thresh)
        ++botY;
      // Corner pixel inside r=18.5 rounded square yet outside r=28 circle relative to drawn bounds
      int cornerX = std::clamp(leftX + 6, 0, 459);
      int cornerY = std::clamp(topY + 6, 0, 999);
      bool cornerFilled = (diffFromBg(cornerX, cornerY) >= thresh);
      if (!saveName.empty())
        saveSurface(s, saveName);
      cairo_surface_destroy(s);
      return TileInkMetrics{rightX - leftX + 1, botY - topY + 1, cornerFilled};
    };

    lbar::sr::SidebarRightViewState vsBase;
    auto restM = measureTileInk(vsBase, "idleInhibitor", "");
    int idleAnimId = 0;
    for (const auto &h : vsBase.hits) {
      if (h.kind == lbar::sr::SrHitKind::ToggleTile &&
          h.strData == "idleInhibitor") {
        idleAnimId = h.animId;
        break;
      }
    }
    CHECK(idleAnimId != 0);
    // Resting radius is pure circle (28px) -> corner stays background
    CHECK(vsBase.lastTileRadii["idleInhibitor"] >= 27.9);
    CHECK(!restM.cornerFilled);

    // Hovered tile must NOT expand
    lbar::sr::SidebarRightViewState vsHov;
    vsHov.hoverAnims.setHovered(idleAnimId, 0);
    vsHov.hoverAnims.tick(500);
    auto hovM = measureTileInk(vsHov, "idleInhibitor", "");
    CHECK(hovM.width == restM.width && hovM.height == restM.height);

    // Pressed tile MUST expand ONLY horizontally and remain circular (no decorative press corner rounding)
    lbar::sr::SidebarRightViewState vsPrs;
    vsPrs.hoverAnims.setPressed(idleAnimId, true, 0);
    for (uint64_t t = 16; t <= 600; t += 16)
      vsPrs.hoverAnims.tick(t);
    auto prsM =
        measureTileInk(vsPrs, "idleInhibitor", "sidebar_right_tile_pressed.png");
    CHECK(prsM.width >= restM.width + 6);
    CHECK(prsM.height == restM.height);
    CHECK(vsPrs.lastTileRadii["idleInhibitor"] >= 27.9);
    CHECK(!prsM.cornerFilled);

    // Active tile morphs to rounder rounded square (18.5px) -> corner fills in
    auto oldExtra = svc.quickToggles.extraState();
    auto activeExtra = oldExtra;
    activeExtra.idleInhibitor = true;
    svc.quickToggles.setSnapshotExtraState(activeExtra);
    lbar::sr::SidebarRightViewState vsAct;
    auto actM = measureTileInk(vsAct, "idleInhibitor", "");
    CHECK(vsAct.lastTileRadii["idleInhibitor"] >= 18.0 &&
          vsAct.lastTileRadii["idleInhibitor"] <= 19.0);
    CHECK(actM.cornerFilled);
    svc.quickToggles.setSnapshotExtraState(oldExtra);
  }
  // Custom manifest tile renders inside SidebarRight
  {
    std::string base = "/tmp/lbar_test_sr_manifest";
    std::error_code ec;
    fs::remove_all(base, ec);
    fs::create_directories(base, ec);
    FILE *fp = std::fopen((base + "/demo.json").c_str(), "w");
    CHECK(fp != nullptr);
    const char *body =
        R"({"id":"customApp","name":"DemoApp","icon":"rocket_launch","kind":"toggle","defaultSize":2,"statusOn":"Running","statusOff":"Idle"})";
    std::fwrite(body, 1, std::strlen(body), fp);
    std::fclose(fp);
    svc.quickToggles.loadManifestsFromDirs({base});
    auto oldToggles = svc.cfg.mutableConfig().androidToggles;
    svc.cfg.mutableConfig().androidToggles.push_back({"customApp", 2});
    lbar::sr::SidebarRightViewState vs;
    snapSr("sidebar_right_manifest_tile.png", vs);
    CHECK(vs.lastTileRects.count("customApp") == 1);
    svc.cfg.mutableConfig().androidToggles = oldToggles;
    fs::remove_all(base, ec);
  }
  std::cout << "[PASS] testSidebarRightSnapshots\n";
}

void testOsdAndMediaSnapshots() {
  lbar::BarServices svc;
  setupRefBarFixture(svc, true);

  // OSD snapshots (200x76)
  auto snapOsd = [&](const std::string &file, lbar::osd::OsdViewState vs) {
    auto *surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 200, 76);
    cairo_t *cr = cairo_create(surf);
    lbar::osd::renderOsd(cr, svc, 200, 76, vs);
    cairo_destroy(cr);
    CHECK(countOpaquePixels(surf) > 4000);
    saveSurface(surf, file);
    cairo_surface_destroy(surf);
  };
  snapOsd("osd_brightness.png",
          {lbar::osd::OsdKind::Brightness, 0.72, 0.72, 0.0, false, false, 1.0,
           ""});
  snapOsd("osd_gamma.png",
          {lbar::osd::OsdKind::Gamma, 0.65, 0.65, 0.20, false, true, 1.0, ""});
  snapOsd("osd_volume.png",
          {lbar::osd::OsdKind::Volume, 0.48, 0.48, 0.0, false, false, 1.0, ""});

  // MediaControls snapshots (using synthetic green album cover matching uploaded_media_2)
  std::string greenArtPath = kSnapDir + "/test_green_cover.png";
  {
    std::error_code ec;
    fs::create_directories(kSnapDir, ec);
    auto *art = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 200, 200);
    cairo_t *acr = cairo_create(art);
    cairo_set_source_rgb(acr, 0.08, 0.62, 0.14);
    cairo_paint(acr);
    cairo_set_source_rgb(acr, 0.18, 0.85, 0.25);
    cairo_arc(acr, 100, 100, 58, 0, 6.28318);
    cairo_fill(acr);
    cairo_set_source_rgb(acr, 0.03, 0.22, 0.06);
    cairo_arc(acr, 100, 100, 28, 0, 6.28318);
    cairo_fill(acr);
    cairo_destroy(acr);
    CHECK(cairo_surface_write_to_png(art, greenArtPath.c_str()) ==
          CAIRO_STATUS_SUCCESS);
    cairo_surface_destroy(art);
  }
  auto makeGreenArtCache = [&]() {
    lbar::media::CoverArtCacheEntry e;
    e.art = cairo_image_surface_create_from_png(greenArtPath.c_str());
    e.blurred = cairo_image_surface_create_from_png(greenArtPath.c_str());
    e.dominant = lbar::Color{0.08, 0.62, 0.14, 1.0};
    e.loaded = (e.art != nullptr);
    return e;
  };
  {
    lbar::MprisState p1;
    p1.hasPlayer = true;
    p1.isPlaying = true;
    p1.canSeek = true;
    p1.dbusName = "org.mpris.MediaPlayer2.spotify";
    p1.identity = "Spotify";
    p1.artUrl = "file://" + greenArtPath;
    p1.trackTitle = "OXXXYMIRON — miXXXtape III";
    p1.trackArtist = "oxxxymironofficial";
    p1.positionSec = 1466.0;
    p1.lengthSec = 3927.0;
    svc.mpris.setSnapshotPlayers({p1});

    // Test AudioSpectrumService cava frame parsing and decay to zero
    {
      lbar::AudioSpectrumService specTest;
      std::string line;
      for (size_t i = 0; i < lbar::AudioSpectrumService::kNumBands; ++i) {
        if (i > 0)
          line += ';';
        int val = (i % 4 == 0) ? 1000 : ((i % 2 == 0) ? 500 : 250);
        line += std::to_string(val);
      }
      CHECK(specTest.parseCavaLineForTest(line));
      uint64_t t0 = lbar::steadyNowMs();
      for (int step = 0; step < 10; ++step)
        specTest.tick(t0 + static_cast<uint64_t>(step * 16));
      CHECK(specTest.hasEnergy());
      CHECK(specTest.bands()[0] > 0.7 && specTest.bands()[0] <= 1.0);
      CHECK(specTest.bands()[1] > 0.15 && specTest.bands()[1] < 0.35);
      // Wait past silence timeout (250ms) and verify smooth decay to exact 0
      uint64_t tSilent = t0 + 400;
      for (int step = 0; step < 60; ++step)
        specTest.tick(tSilent + static_cast<uint64_t>(step * 30));
      CHECK(!specTest.hasEnergy());
      for (double v : specTest.bands())
        CHECK(v == 0.0);
    }

    // Populate real-shaped snapshot spectrum bands for media_controls_playing.png
    std::vector<double> playingBands(lbar::AudioSpectrumService::kNumBands, 0.0);
    for (size_t i = 0; i < playingBands.size(); ++i) {
      double u = static_cast<double>(i) /
                 static_cast<double>(playingBands.size() - 1);
      playingBands[i] =
          std::clamp(0.75 * std::exp(-3.2 * (u - 0.18) * (u - 0.18)) +
                         0.45 * std::exp(-18.0 * (u - 0.62) * (u - 0.62)),
                     0.0, 1.0);
    }
    svc.spectrum.setSnapshotBands(playingBands);

    lbar::media::MediaControlsViewState vs;
    vs.openFrac = 1.0;
    vs.wavePhase = 1.2;
    vs.artCache[p1.artUrl] = makeGreenArtCache();
    auto *surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 440, 160);
    cairo_t *cr = cairo_create(surf);
    lbar::media::renderMediaControls(cr, svc, 440, 160, vs, 0);
    cairo_destroy(cr);
    CHECK(countOpaquePixels(surf) > 30000);
    CHECK(!vs.hits.empty());
    // Assert green-adapted card background (G > R && G > B)
    uint32_t bgPx = samplePx(surf, 320, 72);
    CHECK(((bgPx >> 8) & 0xFF) > ((bgPx >> 16) & 0xFF));
    CHECK(((bgPx >> 8) & 0xFF) > (bgPx & 0xFF));
    saveSurface(surf, "media_controls_playing.png");

    // Verify silence (all-zero bands) draws completely flat / zero wave
    std::vector<double> silentBands(lbar::AudioSpectrumService::kNumBands, 0.0);
    svc.spectrum.setSnapshotBands(silentBands);
    auto *surfSilent = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 440, 160);
    cairo_t *crSilent = cairo_create(surfSilent);
    lbar::media::renderMediaControls(crSilent, svc, 440, 160, vs, 0);
    cairo_destroy(crSilent);
    CHECK(samplePx(surf, 260, 138) != samplePx(surfSilent, 260, 138));
    // Verify changing wavePhase with silent bands produces identical bottom pixels (no fake sin animation)
    vs.wavePhase = 5.7;
    auto *surfSilent2 = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 440, 160);
    cairo_t *crSilent2 = cairo_create(surfSilent2);
    lbar::media::renderMediaControls(crSilent2, svc, 440, 160, vs, 0);
    cairo_destroy(crSilent2);
    CHECK(samplePx(surfSilent, 260, 138) == samplePx(surfSilent2, 260, 138));
    CHECK(samplePx(surfSilent, 310, 138) == samplePx(surfSilent2, 310, 138));
    cairo_surface_destroy(surfSilent);
    cairo_surface_destroy(surfSilent2);
    cairo_surface_destroy(surf);
  }
  {
    lbar::MprisState p1;
    p1.hasPlayer = true;
    p1.isPlaying = false;
    p1.canSeek = true;
    p1.dbusName = "org.mpris.MediaPlayer2.chromium";
    p1.identity = "Chromium";
    p1.artUrl = "file://" + greenArtPath;
    p1.trackTitle = "OXXXYMIRON — miXXXtape III";
    p1.trackArtist = "oxxxymironofficial";
    p1.positionSec = 1466.0;
    p1.lengthSec = 3927.0;
    svc.mpris.setSnapshotPlayers({p1});

    lbar::media::MediaControlsViewState vs;
    vs.openFrac = 1.0;
    vs.wavePhase = 0.8;
    vs.artCache[p1.artUrl] = makeGreenArtCache();
    auto *surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 440, 160);
    cairo_t *cr = cairo_create(surf);
    lbar::media::renderMediaControls(cr, svc, 440, 160, vs, 0);
    cairo_destroy(cr);
    CHECK(countOpaquePixels(surf) > 30000);
    // Card background must be green-tinted
    uint32_t bgPx = samplePx(surf, 320, 72);
    CHECK(((bgPx >> 8) & 0xFF) > ((bgPx >> 16) & 0xFF));
    CHECK(((bgPx >> 8) & 0xFF) > (bgPx & 0xFF));
    // Paused Play circle (center-ish ring away from triangle icon) must be green-tinted, not purple-gray
    uint32_t btnPx = samplePx(surf, 395, 74);
    CHECK(((btnPx >> 8) & 0xFF) > ((btnPx >> 16) & 0xFF));
    CHECK(((btnPx >> 8) & 0xFF) > (btnPx & 0xFF));
    saveSurface(surf, "media_controls_paused_green.png");
    cairo_surface_destroy(surf);
  }
  {
    svc.mpris.setSnapshotPlayers({});
    lbar::media::MediaControlsViewState vs;
    vs.openFrac = 1.0;
    auto *surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 440, 116);
    cairo_t *cr = cairo_create(surf);
    lbar::media::renderMediaControls(cr, svc, 440, 116, vs, 0);
    cairo_destroy(cr);
    CHECK(countOpaquePixels(surf) > 20000);
    saveSurface(surf, "media_controls_empty.png");
    cairo_surface_destroy(surf);
  }

  std::cout << "[PASS] testOsdAndMediaSnapshots\n";
}

void testSidebarLeftSnapshots() {
  lbar::BarServices svc;
  setupRefBarFixture(svc, true);

  auto &cfg = svc.cfg.mutableConfig();
  cfg.policyAi = 1;
  cfg.translatorEnable = true;
  cfg.policyWeeb = 1;
  svc.ai.init(cfg);

  auto snapSl = [&](const std::string &file, lbar::sl::SidebarLeftViewState &vs,
                    int w = 460, int h = 1000) {
    auto *surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    cairo_t *cr = cairo_create(surf);
    lbar::sl::renderSidebarLeft(cr, svc, w, h, vs, 0);
    cairo_destroy(cr);
    CHECK(countOpaquePixels(surf) > 50000);
    CHECK(!vs.hits.empty());
    saveSurface(surf, file);
    cairo_surface_destroy(surf);
  };

  // 1. Empty AI chat placeholder
  {
    svc.ai.setSnapshotState({}, "gemini-2.5-flash", "functions", 0.5, {}, false);
    lbar::sl::SidebarLeftViewState vs;
    snapSl("sidebar_left_ai_empty.png", vs);
  }

  // 2. Populated AI chat with <think>, Markdown table, code block, LaTeX
  std::vector<lbar::AiMessageEntry> msgs = {
      {1, "user", "gemini-2.5-flash", "Compare Quickshell and logical-bar", "",
       true, true, true, true},
      {2, "assistant", "gemini-2.5-flash",
       "<think>\nBoth render Material 3 panels; highlight toolkit, language, "
       "and math rendering cleanly.\n</think>\n"
       "## Overview\n"
       "Here is a quick comparison with **Markdown**, `code`, and LaTeX:\n\n"
       "| Feature | Quickshell | logical-bar |\n"
       "|---|---|---|\n"
       "| Toolkit | Qt Quick | Cairo + Pango |\n"
       "| Lang | QML | C++20 |\n\n"
       "```cpp\n"
       "std::cout << \"Fast startup!\\n\";\n"
       "```\n\n"
       "Formula: $e^{i\\pi} + 1 = 0$",
       "", true, true, true, true},
  };
  svc.ai.setSnapshotState(msgs, "gemini-2.5-flash", "functions", 0.7,
                          {142, 318, 460}, true);

  {
    lbar::sl::SidebarLeftViewState vs;
    snapSl("sidebar_left_ai.png", vs);
  }

  // 3. Extended width (750px)
  {
    lbar::sl::SidebarLeftViewState vs;
    vs.extended = true;
    vs.aiInput.setText("/model gem", true);
    snapSl("sidebar_left_extended.png", vs, 750, 1000);
  }

  // 4. Translator tab
  {
    svc.translator.setSnapshotState(
        "auto", "ru", "Привет, мир! Панель отлично работает.",
        {"auto", "en", "ru", "de", "fr", "ja"});
    lbar::sl::SidebarLeftViewState vs;
    vs.activeTabIndex = 1;
    vs.transInput.setText("Hello, world! The bar works great.", true);
    snapSl("sidebar_left_translator.png", vs);
  }

  std::cout << "[PASS] testSidebarLeftSnapshots\n";
}

void testClockFontAndMidAnimations() {
  lbar::BarServices svc;
  setupRefBarFixture(svc, true);
  const auto &ap = svc.cfg.appearance();

  // 1. Verify measureUiText(nullptr, ...) matches valid cairo_t* with zero GLib/Pango criticals
  auto *tmp = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 220, 40);
  cairo_t *tcr = cairo_create(tmp);
  {
    lbar::Vec2 ruCr =
        lbar::ui::measureUiText(tcr, "ru", ap.fontFamily.main, ap.fontSize.small,
                                450);
    lbar::Vec2 ruNull = lbar::ui::measureUiText(
        nullptr, "ru", ap.fontFamily.main, ap.fontSize.small, 450);
    lbar::Vec2 usCr =
        lbar::ui::measureUiText(tcr, "us", ap.fontFamily.main, ap.fontSize.small,
                                450);
    lbar::Vec2 usNull = lbar::ui::measureUiText(
        nullptr, "us", ap.fontFamily.main, ap.fontSize.small, 450);
    CHECK(ruNull.x > 10.0 && std::abs(ruNull.x - ruCr.x) < 0.01);
    CHECK(usNull.x > 10.0 && std::abs(usNull.x - usCr.x) < 0.01);
  }
  // 2. Verify "01:28 • Sun, 20/12" width matches Qt (122px ± 3px) and generate side-by-side crop
  double tw = lbar::ui::measureUiText(tcr, "01:28", ap.fontFamily.main,
                                      ap.fontSize.large, 450)
                  .x;
  double bw = lbar::ui::measureUiText(tcr, "•", ap.fontFamily.main,
                                      ap.fontSize.small, 450)
                  .x;
  double dw = lbar::ui::measureUiText(tcr, "Sun, 20/12", ap.fontFamily.main,
                                      ap.fontSize.small, 450)
                  .x;
  double totClockW = tw + 4.0 + bw + 4.0 + dw;
  std::cout << "[INFO] Clock measured width ('01:28 • Sun, 20/12'): "
            << totClockW << " (time=" << tw << ", sep=" << bw << ", date=" << dw
            << ")\n";

  // Sample Qt row background from uploaded_media_2_1797715719625.png if present
  const std::string qtPath =
      "/home/fb24m/.gemini/antigravity-cli/brain/efabb1f8-5bd4-4874-89d2-55b17ef7517a/.user_uploaded/uploaded_media_2_1797715719625.png";
  lbar::Color bg = ap.colors.colLayer1;
  cairo_surface_t *qtSurf = nullptr;
  if (fs::exists(qtPath)) {
    qtSurf = cairo_image_surface_create_from_png(qtPath.c_str());
    if (cairo_surface_status(qtSurf) == CAIRO_STATUS_SUCCESS) {
      uint32_t p = samplePx(qtSurf, 4, 18);
      bg = lbar::Color{((p >> 16) & 0xFF) / 255.0, ((p >> 8) & 0xFF) / 255.0,
                       (p & 0xFF) / 255.0, 1.0};
    } else {
      cairo_surface_destroy(qtSurf);
      qtSurf = nullptr;
    }
  }
  lui::setColor(tcr, bg);
  cairo_paint(tcr);
  double sx = (220.0 - totClockW) * 0.5;
  lbar::ui::UiTextOptions topts;
  topts.family = ap.fontFamily.main;
  topts.sizePx = ap.fontSize.large;
  topts.weight = 450;
  topts.elideRight = false;
  lbar::ui::drawUiText(tcr, "01:28", ap.colors.colOnLayer1,
                       lbar::Rect{sx, 0.0, tw + 2.0, 40.0}, topts);
  topts.sizePx = ap.fontSize.small;
  lbar::ui::drawUiText(tcr, "•", ap.colors.colOnLayer1,
                       lbar::Rect{sx + tw + 4.0, 0.0, bw + 2.0, 40.0}, topts);
  lbar::ui::drawUiText(
      tcr, "Sun, 20/12", ap.colors.colOnLayer1,
      lbar::Rect{sx + tw + 4.0 + bw + 4.0, 0.0, dw + 2.0, 40.0}, topts);
  cairo_destroy(tcr);

  auto measureBbox = [&](cairo_surface_t *s, int x0, int x1, int y0, int y1) {
    cairo_surface_flush(s);
    int st = cairo_image_surface_get_stride(s);
    const auto *d = cairo_image_surface_get_data(s);
    int br = int(std::round(bg.r * 255.0));
    int bgr = int(std::round(bg.g * 255.0));
    int bb = int(std::round(bg.b * 255.0));
    int minx = x1, maxx = x0, miny = y1, maxy = y0;
    for (int y = y0; y < y1; ++y) {
      const auto *row = reinterpret_cast<const uint32_t *>(d + y * st);
      for (int x = x0; x < x1; ++x) {
        int dr = std::abs(int((row[x] >> 16) & 0xFF) - br);
        int dg = std::abs(int((row[x] >> 8) & 0xFF) - bgr);
        int db = std::abs(int(row[x] & 0xFF) - bb);
        if (std::max({dr, dg, db}) > 25) {
          minx = std::min(minx, x);
          maxx = std::max(maxx, x);
          miny = std::min(miny, y);
          maxy = std::max(maxy, y);
        }
      }
    }
    return std::array<int, 4>{minx, maxx, miny, maxy};
  };

  auto ourBox = measureBbox(tmp, 0, 220, 0, 40);
  int ourW = ourBox[1] - ourBox[0] + 1;
  int ourH = ourBox[3] - ourBox[2] + 1;
  std::cout << "[INFO] Ours clock inked bbox: w=" << ourW << " h=" << ourH
            << " x=[" << ourBox[0] << ".." << ourBox[1] << "] y=[" << ourBox[2]
            << ".." << ourBox[3] << "]\n";

  if (qtSurf) {
    int qw = cairo_image_surface_get_width(qtSurf);
    auto qtBox = measureBbox(qtSurf, 0, qw, 0, 38);
    int qtW = qtBox[1] - qtBox[0] + 1;
    int qtH = qtBox[3] - qtBox[2] + 1;
    std::cout << "[INFO] Qt clock inked bbox:   w=" << qtW << " h=" << qtH
              << " x=[" << qtBox[0] << ".." << qtBox[1] << "] y=[" << qtBox[2]
              << ".." << qtBox[3] << "]\n";

    // Write 3x zoomed stacked comparison crop: Top = Qt, Bottom = Ours
    int scale = 3;
    int ow = 220, oh = 82;
    auto *cmp = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, ow * scale,
                                           oh * scale);
    cairo_t *ccr = cairo_create(cmp);
    cairo_scale(ccr, scale, scale);
    lui::setColor(ccr, bg);
    cairo_paint(ccr);

    cairo_save(ccr);
    cairo_rectangle(ccr, 0, 0, ow, 40);
    cairo_clip(ccr);
    cairo_pattern_t *pq = cairo_pattern_create_for_surface(qtSurf);
    cairo_pattern_set_filter(pq, CAIRO_FILTER_NEAREST);
    cairo_translate(ccr, (ow - qw) * 0.5, 0.0);
    cairo_set_source(ccr, pq);
    cairo_paint(ccr);
    cairo_pattern_destroy(pq);
    cairo_restore(ccr);

    cairo_set_source_rgba(ccr, 1.0, 1.0, 1.0, 0.16);
    cairo_rectangle(ccr, 0, 40, ow, 2);
    cairo_fill(ccr);

    cairo_save(ccr);
    cairo_rectangle(ccr, 0, 42, ow, 40);
    cairo_clip(ccr);
    cairo_pattern_t *po = cairo_pattern_create_for_surface(tmp);
    cairo_pattern_set_filter(po, CAIRO_FILTER_NEAREST);
    cairo_translate(ccr, 0.0, 42.0);
    cairo_set_source(ccr, po);
    cairo_paint(ccr);
    cairo_pattern_destroy(po);
    cairo_restore(ccr);

    cairo_destroy(ccr);
    const std::string cmpPath =
        "/home/fb24m/.gemini/antigravity-cli/brain/efabb1f8-5bd4-4874-89d2-55b17ef7517a/scratch/qt_vs_ours_clock.png";
    cairo_surface_write_to_png(cmp, cmpPath.c_str());
    cairo_surface_destroy(cmp);
    cairo_surface_destroy(qtSurf);
  }
  cairo_surface_destroy(tmp);

  CHECK(std::abs(totClockW - 122.0) <= 3.0);

  // 2. Verify mid-animation renders for SidebarRight and SidebarLeft
  {
    auto *s1 = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 460, 1000);
    auto *s2 = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 460, 1000);
    lbar::sr::SidebarRightViewState vs1, vs2;
    vs1.bottomTab = 0;
    vs2.bottomTab = 1;
    vs2.railIndicatorIdx = 0.5;
    vs2.bottomTabFade = 0.5;
    vs2.bottomTabSlideY = 6.0;
    vs2.bottomHeightPx = 220.0;
    vs2.centerOpacity = 0.5;
    vs2.editModeFrac = 0.5;
    vs2.activeDialog = lbar::RightDialogKind::Wifi;
    vs2.renderedDialog = lbar::RightDialogKind::Wifi;
    vs2.dialogFrac = 0.5;

    cairo_t *cr1 = cairo_create(s1);
    lbar::sr::renderSidebarRight(cr1, svc, 460, 1000, vs1, 0);
    cairo_destroy(cr1);
    cairo_t *cr2 = cairo_create(s2);
    lbar::sr::renderSidebarRight(cr2, svc, 460, 1000, vs2, 0);
    cairo_destroy(cr2);
    CHECK(countOpaquePixels(s2) > 50000);
    CHECK(samplePx(s1, 230, 500) != samplePx(s2, 230, 500));
    cairo_surface_destroy(s1);
    cairo_surface_destroy(s2);
  }
  {
    auto *s1 = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 760, 1000);
    lbar::sl::SidebarLeftViewState vs;
    vs.cardWidthPx = 605.0;
    vs.hasTabIndicator = true;
    vs.tabIndicatorRelX = 60.0;
    vs.tabIndicatorW = 140.0;
    vs.statusScrollAnimating = true;
    vs.statusScrollFrac = 0.5;
    vs.activeTabIndex = 1;
    vs.showLangDialog = true;
    vs.langDialogAnimating = true;
    vs.langDialogFrac = 0.5;
    cairo_t *cr1 = cairo_create(s1);
    lbar::sl::renderSidebarLeft(cr1, svc, 760, 1000, vs, 0);
    cairo_destroy(cr1);
    CHECK(countOpaquePixels(s1) > 50000);
    CHECK(vs.cardRect.w > 500.0 && vs.cardRect.w < 700.0);
    cairo_surface_destroy(s1);
  }

  // 3. Mid-animation keyboard layout switch (ru -> us) & presence-scaled indicators
  {
    lbar::bar::BarAnimSnapshot anim;
    anim.wsIdx1 = anim.wsIdx2 = 1.0;
    anim.prevLayoutAbbr = "ru";
    anim.layoutSwitchFrac = 0.45;
    anim.layoutSwitchDir = 1;
    anim.sinkMutedPresence = 0.65;
    anim.sourceMutedPresence = 0.50;
    anim.notifPresence = 0.80;
    anim.notifBadgePresence = 0.80;
    anim.bluetoothPresence = 0.70;
    anim.recordingPresence = 0.60;
    auto xkb = svc.hyprland.xkb();
    xkb.currentLayoutCode = "us";
    xkb.currentLayoutName = "English (US)";
    svc.hyprland.setSnapshotState(svc.hyprland.monitors(),
                                  svc.hyprland.workspaces(),
                                  svc.hyprland.clients(),
                                  svc.hyprland.activeWindow(), xkb);
    renderBarSnap(svc, 1920, 63, anim, "bar_layout_anim.png");
  }

  std::cout << "[PASS] testClockFontAndMidAnimations\n";
}

} // namespace

int main() {
  testCoreHelpers();
  testBarSnapshotsAndRefCompare();
  testPopupSnapshots();
  testSidebarRightSnapshots();
  testSidebarLeftSnapshots();
  testOsdAndMediaSnapshots();
  testClockFontAndMidAnimations();
  lbar::ui::clearPrimitiveCaches();
  lui::clearLatexMathCaches();
  std::cout << "ALL TESTS PASSED\n";
  return 0;
}
