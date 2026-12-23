#include "bar/BarPopups.hpp"
#include "wayland/WlrLayerShellProtocol.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <linux/input-event-codes.h>

namespace lbar::bar {

namespace {

constexpr double kElevMargin = 10.0;
constexpr double kPopupPad = 10.0;

std::string formatBatTime(double seconds) {
  int total = std::max(0, static_cast<int>(seconds));
  int h = total / 3600;
  int m = (total % 3600) / 60;
  if (h > 0)
    return std::to_string(h) + "h, " + std::to_string(m) + "m";
  return std::to_string(m) + "m";
}

void drawWeatherCard(cairo_t *cr, const AppearancePalette &ap, const Rect &r,
                     const std::string &symbol, const std::string &title,
                     const std::string &value) {
  lui::drawRoundedRect(cr, r.x, r.y, r.w, r.h, ap.rounding.small,
                       ap.colors.colSurfaceContainerHigh);
  double cyTop = r.y + 18.0;
  double tw = ui::measureUiText(cr, title, ap.fontFamily.main,
                                ap.fontSize.smaller, 450)
                  .x;
  double rowW = ap.fontSize.normal + 4.0 + tw;
  double sx = r.x + (r.w - rowW) * 0.5;
  ui::drawSymbol(cr, symbol, ap.fontSize.normal, ap.colors.colOnSurfaceVariant,
                 sx + ap.fontSize.normal * 0.5, cyTop, 0.0);
  ui::UiTextOptions topts;
  topts.family = ap.fontFamily.main;
  topts.sizePx = ap.fontSize.smaller;
  topts.elideRight = false;
  ui::drawUiText(cr, title, ap.colors.colOnSurfaceVariant,
                 Rect{sx + ap.fontSize.normal + 4.0, cyTop - 9.0, tw + 2.0,
                      18.0},
                 topts);

  ui::UiTextOptions vopts;
  vopts.family = ap.fontFamily.main;
  vopts.sizePx = ap.fontSize.small;
  vopts.align = ui::Align::Center;
  vopts.elideRight = false;
  ui::drawUiText(cr, value, ap.colors.colOnSurfaceVariant,
                 Rect{r.x + 6.0, r.y + r.h - 26.0, r.w - 12.0, 20.0}, vopts);
}

} // namespace

BarPopups::BarPopups(WaylandApp &wl, BarServices &svc)
    : wl_(wl), svc_(svc), surface_(wl) {
  surface_.onRender = [this](cairo_t *cr, int w, int h) { render(cr, w, h); };
  surface_.onConfigured = [this](int, int) {
    if (dismissable_ && !closing_ && kind_ != PopupKind::None) {
      wl_.addDismissableSurface(surface_.surface(), [this]() { hideAll(); });
    }
    surface_.requestFrame();
  };
  surface_.onClosed = [this]() {
    if (kind_ != PopupKind::None || closing_) {
      finishHide(true);
    }
  };
  surface_.onPointerMotion = [this](double x, double y) { handleMotion(x, y); };
  surface_.onPointerLeave = [this]() { handleLeave(); };
  surface_.onPointerButton = [this](uint32_t btn, bool pressed, double x,
                                    double y, uint32_t) {
    handleButton(btn, pressed, x, y);
  };
}

BarPopups::~BarPopups() {
  *alive_ = false;
  hideImmediate();
}

Vec2 BarPopups::measurePopupSnapshot(cairo_t *cr, BarServices &svc,
                                     PopupKind kind,
                                     const std::string &tooltipText,
                                     const TrayItemInfo *trayItem,
                                     const std::vector<TrayMenuEntry> *menu,
                                     bool showPinBanner) {
  const auto &ap = svc.cfg.appearance();
  switch (kind) {
  case PopupKind::Resources: {
    bool hasSwap = (svc.resources.data().swapTotalKB > 0.0);
    double colW = 148.0;
    double w = colW * (hasSwap ? 3 : 2) + 12.0 * (hasSwap ? 2 : 1) +
               kPopupPad * 2.0;
    double h = 24.0 + 8.0 + 3 * 22.0 + 8.0 + kPopupPad * 2.0;
    return {w, h};
  }
  case PopupKind::Clock: {
    int unfinished = svc.todo.unfinishedCount();
    int shown = std::min(5, unfinished);
    int lines = (unfinished == 0) ? 1 : shown + (unfinished > 5 ? 1 : 0);
    double w = 270.0;
    double h = 24.0 + 4.0 + 22.0 + 4.0 + 22.0 + lines * 20.0 + kPopupPad * 2.0;
    return {w, h};
  }
  case PopupKind::Battery: {
    const auto &b = svc.battery.state();
    bool showTime =
        !(b.chargeState == 4 ||
          (b.isCharging ? b.timeToFull : b.timeToEmpty) <= 0 ||
          b.energyRate <= 0.01);
    bool showPower = !(b.chargeState != 4 && b.energyRate <= 0.0);
    int rows = 1 + (showTime ? 1 : 0) + (showPower ? 1 : 0);
    double w = 240.0;
    double h = 24.0 + 4.0 + rows * 22.0 + (rows - 1) * 4.0 + kPopupPad * 2.0;
    return {w, h};
  }
  case PopupKind::Weather: {
    double cardW = 144.0;
    double cardH = 54.0;
    double gridW = cardW * 2.0 + 5.0;
    double gridH = cardH * 4.0 + 5.0 * 3.0;
    return {gridW + kPopupPad * 2.0,
            42.0 + 5.0 + gridH + 5.0 + 18.0 + kPopupPad * 2.0};
  }
  case PopupKind::Recording: {
    return {270.0, 12.0 + 26.0 + 10.0 + 36.0 + 12.0};
  }
  case PopupKind::TrayOverflow: {
    const auto &cfg = svc.cfg.config();
    auto unpinned = svc.tray.unpinnedItems(
        cfg.trayPinnedItems, cfg.trayInvertPinnedItems, cfg.trayFilterPassive,
        cfg.trayOrder);
    int n = std::max(1, static_cast<int>(unpinned.size()));
    int cols = std::max(1, static_cast<int>(std::ceil(std::sqrt(n))));
    int rows = (n + cols - 1) / cols;
    double cell = 32.0;
    double gap = 6.0;
    double w = cols * cell + (cols - 1) * gap + kPopupPad * 2.0;
    double h = rows * cell + (rows - 1) * gap + kPopupPad * 2.0;
    if (showPinBanner) {
      w = std::max(w, 136.0);
      h += 28.0;
    }
    return {std::max(52.0, w), std::max(52.0, h)};
  }
  case PopupKind::TrayMenu: {
    double h = 8.0; // padding top+bottom
    bool hasPinRow = (trayItem && !trayItem->id.empty());
    bool hasEntries = (menu && !menu->empty());
    if (hasPinRow) {
      h += 36.0 + (hasEntries ? 9.0 : 0.0); // Pin row (+ separator if entries exist)
    }
    if (hasEntries) {
      for (const auto &e : *menu) {
        h += e.isSeparator ? 9.0 : 36.0;
      }
    }
    return {236.0, std::max(44.0, h)};
  }
  case PopupKind::Tooltip: {
    Vec2 sz = ui::measureUiTextWrapped(tooltipText, ap.fontFamily.main,
                                       ap.fontSize.smaller, 260.0, 450);
    return {sz.x + 20.0, sz.y + 10.0};
  }
  default:
    return {0.0, 0.0};
  }
}

void BarPopups::renderPopupSnapshot(
    cairo_t *cr, BarServices &svc, PopupKind kind, const Rect &r,
    const std::string &tooltipText, const TrayItemInfo *trayItem,
    const std::vector<TrayMenuEntry> *menu, bool isSubMenu, int hoveredIdx,
    bool menuLoading, const std::vector<std::string> *orderOverride,
    const std::string &dragItemId, bool dragOutsideToPin, double dragX,
    double dragY, const std::string &dragService) {
  const auto &ap = svc.cfg.appearance();
  if (kind == PopupKind::Tooltip) {
    lui::drawRoundedRect(cr, r.x, r.y, r.w, r.h, ap.rounding.verysmall,
                         ap.colors.colTooltip);
    ui::UiTextOptions topts;
    topts.family = ap.fontFamily.main;
    topts.sizePx = ap.fontSize.smaller;
    topts.align = ui::Align::Center;
    topts.wrap = true;
    topts.maxLines = 4;
    ui::drawUiText(cr, tooltipText, ap.colors.colOnTooltip,
                   Rect{r.x + 10.0, r.y + 5.0, r.w - 20.0, r.h - 10.0}, topts);
    return;
  }

  if (kind == PopupKind::TrayMenu) {
    ui::drawPopupCard(cr, ap, r, ap.rounding.windowRounding, ap.colors.colLayer0);
    double y = r.y + 4.0;
    double innerX = r.x + 4.0;
    double innerW = r.w - 8.0;
    int idx = 0;

    auto drawEntryRow = [&](const std::string &icon, const std::string &label,
                            bool hasSub, bool checked, bool isRadio,
                            bool enabled, bool isSep) {
      if (isSep) {
        ui::drawDivider(cr, innerX + 6.0, y + 4.0, innerW - 12.0, false,
                        ap.m3.m3outlineVariant);
        y += 9.0;
        return;
      }
      Rect row{innerX, y, innerW, 36.0};
      if (idx == hoveredIdx && enabled) {
        lui::drawRoundedRect(cr, row.x, row.y, row.w, row.h,
                             ap.rounding.windowRounding - 4.0,
                             ap.colors.colLayer1Hover);
      }
      double tx = row.x + 12.0;
      double cy = row.y + 18.0;
      double alpha = enabled ? 1.0 : 0.4;
      if (isRadio || checked) {
        ui::drawSymbol(cr, isRadio ? (checked ? "radio_button_checked"
                                              : "radio_button_unchecked")
                                   : "check",
                       18.0, ap.colors.colOnSurface.withAlpha(alpha), tx + 9.0,
                       cy, 0.0);
        tx += 26.0;
      } else if (!icon.empty()) {
        ui::drawSymbol(cr, icon, 18.0, ap.colors.colOnSurface.withAlpha(alpha),
                       tx + 9.0, cy, 0.0);
        tx += 26.0;
      }
      ui::UiTextOptions topts;
      topts.family = ap.fontFamily.main;
      topts.sizePx = ap.fontSize.smallie;
      topts.alpha = alpha;
      ui::drawUiText(cr, label, ap.colors.colOnSurface,
                     Rect{tx, row.y, row.x + row.w - tx - (hasSub ? 28.0 : 12.0),
                          row.h},
                     topts);
      if (hasSub) {
        ui::drawSymbol(cr, "chevron_right", 20.0,
                       ap.colors.colOnSurface.withAlpha(alpha),
                       row.x + row.w - 18.0, cy, 0.0);
      }
      y += 36.0;
      ++idx;
    };

    if (isSubMenu) {
      drawEntryRow("chevron_left", "Back", false, false, false, true, false);
    } else if (trayItem && !trayItem->id.empty()) {
      const auto &pins = svc.cfg.config().trayPinnedItems;
      bool inList =
          std::find(pins.begin(), pins.end(), trayItem->id) != pins.end();
      bool isPinned = svc.cfg.config().trayInvertPinnedItems ? !inList : inList;
      drawEntryRow("push_pin", isPinned ? "Hide to overflow" : "Pin to bar",
                   false, false, false, true, false);
      if ((menu && !menu->empty()) || menuLoading) {
        ui::drawDivider(cr, innerX + 6.0, y + 4.0, innerW - 12.0, false,
                        ap.m3.m3outlineVariant);
        y += 9.0;
      }
    }

    if (menu && !menu->empty()) {
      for (const auto &e : *menu) {
        bool checked = (e.toggleState == 1);
        bool isRadio = (e.toggleType == "radio");
        bool hasSub = e.hasSubmenu || !e.children.empty();
        drawEntryRow(e.iconName, e.label, hasSub, checked, isRadio, e.enabled,
                     e.isSeparator);
      }
    } else if (menuLoading) {
      ui::UiTextOptions lopts;
      lopts.family = ap.fontFamily.main;
      lopts.sizePx = ap.fontSize.smaller;
      lopts.align = ui::Align::Center;
      ui::drawUiText(cr, "Loading…", ap.colors.colSubtext,
                     Rect{innerX, y, innerW, 28.0}, lopts);
    }
    return;
  }

  double rad = (kind == PopupKind::Recording) ? ap.rounding.normal
                                              : ap.rounding.small;
  ui::drawPopupCard(cr, ap, r, rad, ap.m3.m3surfaceContainer);

  double ix = r.x + kPopupPad;
  double iy = r.y + kPopupPad;
  double iw = r.w - kPopupPad * 2.0;

  if (kind == PopupKind::Resources) {
    const auto &res = svc.resources.data();
    double colW = 148.0;
    auto drawCol = [&](const char *icon, const char *title,
                       const std::vector<std::tuple<const char *, const char *,
                                                    std::string>> &rows) {
      ui::drawPopupHeaderRow(cr, ap, ix, iy, 22.0, icon, title);
      double ry = iy + 30.0;
      for (const auto &[ri, rl, rv] : rows) {
        ui::drawPopupValueRow(cr, ap, ix, ry, colW, 20.0, ri, rl, rv);
        ry += 24.0;
      }
      ix += colW + 12.0;
    };
    drawCol("memory", "RAM",
            {{"clock_loader_60", "Used:", formatKBToGB(res.memoryUsedKB)},
             {"check_circle", "Free:", formatKBToGB(res.memoryFreeKB)},
             {"empty_dashboard", "Total:", formatKBToGB(res.memoryTotalKB)}});
    if (res.swapTotalKB > 0.0) {
      drawCol("swap_horiz", "Swap",
              {{"clock_loader_60", "Used:", formatKBToGB(res.swapUsedKB)},
               {"check_circle", "Free:", formatKBToGB(res.swapFreeKB)},
               {"empty_dashboard", "Total:", formatKBToGB(res.swapTotalKB)}});
    }
    char cpuBuf[32];
    std::snprintf(cpuBuf, sizeof(cpuBuf), "%d%%",
                  static_cast<int>(std::round(res.cpuUsage * 100.0)));
    drawCol("planner_review", "CPU", {{"bolt", "Load:", cpuBuf}});
    return;
  }

  if (kind == PopupKind::Clock) {
    std::tm nowTm = svc.state.currentLocalTime();
    std::string dateHdr =
        formatTimeFromQtPattern(nowTm, "dddd, MMMM dd, yyyy");
    ui::drawPopupHeaderRow(cr, ap, ix, iy, 22.0, "calendar_month", dateHdr);
    ui::drawPopupValueRow(cr, ap, ix, iy + 26.0, iw, 20.0, "timelapse",
                          "System uptime:",
                          svc.resources.data().uptimeFormatted);
    ui::drawPopupValueRow(cr, ap, ix, iy + 50.0, iw, 20.0, "checklist",
                          "To Do:", "");
    double ty = iy + 72.0;
    int shown = 0, totalUnfin = 0;
    ui::UiTextOptions topts;
    topts.family = ap.fontFamily.main;
    topts.sizePx = ap.fontSize.small;
    for (const auto &it : svc.todo.items()) {
      if (it.done)
        continue;
      ++totalUnfin;
      if (shown < 5) {
        std::string line =
            "  " + std::to_string(totalUnfin) + ". " + it.content;
        ui::drawUiText(cr, line, ap.colors.colOnSurfaceVariant,
                       Rect{ix, ty, iw, 20.0}, topts);
        ty += 20.0;
        ++shown;
      }
    }
    if (totalUnfin == 0) {
      ui::drawUiText(cr, "No pending tasks", ap.colors.colOnSurfaceVariant,
                     Rect{ix, ty, iw, 20.0}, topts);
    } else if (totalUnfin > 5) {
      ui::drawUiText(cr,
                     "  ... and " + std::to_string(totalUnfin - 5) + " more",
                     ap.colors.colOnSurfaceVariant, Rect{ix, ty, iw, 20.0},
                     topts);
    }
    return;
  }

  if (kind == PopupKind::Battery) {
    const auto &b = svc.battery.state();
    ui::drawPopupHeaderRow(cr, ap, ix, iy, 22.0, "battery_android_full",
                           "Battery");
    double ry = iy + 28.0;
    double timeVal = b.isCharging ? b.timeToFull : b.timeToEmpty;
    if (!(b.chargeState == 4 || timeVal <= 0 || b.energyRate <= 0.01)) {
      ui::drawPopupValueRow(cr, ap, ix, ry, iw, 20.0, "schedule",
                            b.isCharging ? "Time to full:" : "Time to empty:",
                            formatBatTime(timeVal));
      ry += 24.0;
    }
    if (!(b.chargeState != 4 && b.energyRate <= 0.0)) {
      char wbuf[32];
      std::snprintf(wbuf, sizeof(wbuf), "%.2fW", b.energyRate);
      std::string lbl = (b.chargeState == 4)
                            ? "Fully charged"
                            : (b.chargeState == 1 ? "Charging:" : "Discharging:");
      ui::drawPopupValueRow(cr, ap, ix, ry, iw, 20.0, "bolt", lbl,
                            b.chargeState == 4 ? "" : wbuf);
      ry += 24.0;
    }
    char hbuf[32];
    std::snprintf(hbuf, sizeof(hbuf), "%.1f%%", b.health);
    ui::drawPopupValueRow(cr, ap, ix, ry, iw, 20.0, "heart_check", "Health:",
                          hbuf);
    return;
  }

  if (kind == PopupKind::Weather) {
    const auto &wd = svc.weather.data();
    double tw = ui::measureUiText(cr, wd.city.empty() ? "City" : wd.city,
                                  ap.fontFamily.main, ap.fontSize.normal, 500)
                    .x;
    double hw = ap.fontSize.large + 6.0 + tw;
    double hx = r.x + (r.w - hw) * 0.5;
    ui::drawSymbol(cr, "location_on", ap.fontSize.large,
                   ap.colors.colOnSurfaceVariant, hx + ap.fontSize.large * 0.5,
                   iy + 11.0, 0.0, 500);
    ui::UiTextOptions hopts;
    hopts.family = ap.fontFamily.main;
    hopts.sizePx = ap.fontSize.normal;
    hopts.weight = 500;
    hopts.elideRight = false;
    ui::drawUiText(cr, wd.city.empty() ? "City" : wd.city,
                   ap.colors.colOnSurfaceVariant,
                   Rect{hx + ap.fontSize.large + 6.0, iy, tw + 4.0, 22.0},
                   hopts);

    ui::UiTextOptions sopts;
    sopts.family = ap.fontFamily.main;
    sopts.sizePx = ap.fontSize.smaller;
    sopts.align = ui::Align::Center;
    sopts.elideRight = false;
    ui::drawUiText(cr, wd.temp + " • Feels like " + wd.tempFeelsLike,
                   ap.colors.colOnSurfaceVariant, Rect{ix, iy + 22.0, iw, 18.0},
                   sopts);

    double cardW = 144.0, cardH = 54.0, gap = 5.0;
    double gy = iy + 47.0;
    const std::pair<std::string, std::pair<std::string, std::string>> cells[8] = {
        {"wb_sunny", {"UV Index", wd.uv}},
        {"air", {"Wind", "(" + wd.windDir + ") " + wd.wind}},
        {"rainy_light", {"Precipitation", wd.precip}},
        {"humidity_low", {"Humidity", wd.humidity}},
        {"visibility", {"Visibility", wd.visib}},
        {"readiness_score", {"Pressure", wd.press}},
        {"wb_twilight", {"Sunrise", wd.sunrise}},
        {"bedtime", {"Sunset", wd.sunset}},
    };
    for (int i = 0; i < 8; ++i) {
      int col = i % 2;
      int row = i / 2;
      drawWeatherCard(cr, ap,
                      Rect{ix + col * (cardW + gap), gy + row * (cardH + gap),
                           cardW, cardH},
                      cells[i].first, cells[i].second.first,
                      cells[i].second.second);
    }

    double fy = gy + 4 * cardH + 3 * gap + 6.0;
    sopts.weight = 500;
    ui::drawUiText(cr, "Last refresh: " + wd.lastRefresh,
                   ap.colors.colOnSurfaceVariant, Rect{ix, fy, iw, 18.0},
                   sopts);
    return;
  }

  if (kind == PopupKind::Recording) {
    const auto &rs = svc.recording.state();
    double mx = r.x + 12.0;
    double my = r.y + 12.0;
    double mw = r.w - 24.0;
    double hy = my + 13.0;
    ui::drawSymbol(cr, rs.paused ? "pause_circle" : "screen_record", 20.0,
                   rs.paused ? ap.colors.colOnSurfaceVariant
                             : ap.colors.colError,
                   mx + 10.0, hy, 1.0);
    ui::UiTextOptions hopt;
    hopt.family = ap.fontFamily.main;
    hopt.sizePx = ap.fontSize.normal;
    hopt.weight = 500;
    ui::drawUiText(cr, rs.paused ? "Paused" : "Recording",
                   ap.colors.colOnSurface, Rect{mx + 28.0, my, 120.0, 26.0},
                   hopt);
    double rx = mx + mw;
    double dw = ui::measureUiText(cr, rs.formattedDuration,
                                  ap.fontFamily.numbers, ap.fontSize.small, 450,
                                  0)
                    .x;
    rx -= dw;
    ui::UiTextOptions dopt;
    dopt.family = ap.fontFamily.numbers;
    dopt.sizePx = ap.fontSize.small;
    dopt.width = 0;
    ui::drawUiText(cr, rs.formattedDuration, ap.colors.colOnSurfaceVariant,
                   Rect{rx, my, dw + 2.0, 26.0}, dopt);
    rx -= 8.0;
    if (rs.mic) {
      ui::drawSymbol(cr, "mic", 16.0, ap.colors.colOnSurfaceVariant, rx - 8.0,
                     hy, 0.0);
      rx -= 22.0;
    }
    if (rs.deviceAudio) {
      ui::drawSymbol(cr, "volume_up", 16.0, ap.colors.colOnSurfaceVariant,
                     rx - 8.0, hy, 0.0);
      rx -= 22.0;
    }
    if (!rs.mic && !rs.deviceAudio) {
      ui::drawSymbol(cr, "volume_off", 16.0, ap.colors.colOnSurfaceVariant,
                     rx - 8.0, hy, 0.0);
    }

    double bw = (mw - 8.0) * 0.5;
    double by = my + 36.0;
    Rect pauseR{mx, by, bw, 36.0};
    Rect stopR{mx + bw + 8.0, by, bw, 36.0};
    lui::drawRoundedRect(cr, pauseR.x, pauseR.y, pauseR.w, pauseR.h,
                         ap.rounding.small, ap.colors.colSecondaryContainer);
    ui::drawSymbol(cr, rs.paused ? "play_arrow" : "pause", 18.0,
                   ap.colors.colOnSecondaryContainer,
                   pauseR.x + pauseR.w * 0.5 - 26.0, pauseR.y + 18.0, 1.0);
    ui::UiTextOptions bopt;
    bopt.family = ap.fontFamily.main;
    bopt.sizePx = ap.fontSize.small;
    bopt.align = ui::Align::Left;
    ui::drawUiText(cr, rs.paused ? "Resume" : "Pause",
                   ap.colors.colOnSecondaryContainer,
                   Rect{pauseR.x + pauseR.w * 0.5 - 12.0, pauseR.y, 70.0, 36.0},
                   bopt);

    lui::drawRoundedRect(cr, stopR.x, stopR.y, stopR.w, stopR.h,
                         ap.rounding.small, ap.colors.colErrorContainer);
    ui::drawSymbol(cr, "stop", 18.0, ap.colors.colOnErrorContainer,
                   stopR.x + stopR.w * 0.5 - 20.0, stopR.y + 18.0, 1.0);
    ui::drawUiText(cr, "Stop", ap.colors.colOnErrorContainer,
                   Rect{stopR.x + stopR.w * 0.5 - 6.0, stopR.y, 50.0, 36.0},
                   bopt);
    return;
  }

  if (kind == PopupKind::TrayOverflow) {
    const auto &cfg = svc.cfg.config();
    const auto &order = orderOverride ? *orderOverride : cfg.trayOrder;
    auto unpinned = svc.tray.unpinnedItems(
        cfg.trayPinnedItems, cfg.trayInvertPinnedItems, cfg.trayFilterPassive,
        order);
    int n = static_cast<int>(unpinned.size());
    int cols =
        std::max(1, static_cast<int>(std::ceil(std::sqrt(std::max(1, n)))));
    double cell = 32.0;
    double gap = 6.0;
    double gridTop = iy;

    if (!dragItemId.empty()) {
      Rect banner{ix, iy, iw, 22.0};
      Color bBg = dragOutsideToPin ? ap.colors.colPrimaryContainer
                                   : ap.colors.colLayer1;
      Color bFg = dragOutsideToPin ? ap.colors.colOnPrimaryContainer
                                   : ap.colors.colSubtext;
      lui::drawRoundedRect(cr, banner.x, banner.y, banner.w, banner.h, 11.0,
                           bBg,
                           dragOutsideToPin ? ap.colors.colPrimary
                                            : Color{0, 0, 0, 0},
                           dragOutsideToPin ? 1.0 : 0.0);
      ui::drawSymbol(cr, "push_pin", 12.0, bFg, banner.x + 12.0,
                     banner.y + 11.0, dragOutsideToPin ? 1.0 : 0.0);
      ui::UiTextOptions bopts;
      bopts.family = ap.fontFamily.main;
      bopts.sizePx = ap.fontSize.smallest;
      bopts.weight = 500;
      ui::drawUiText(cr, dragOutsideToPin ? "Release to pin" : "Drag out to pin",
                     bFg,
                     Rect{banner.x + 22.0, banner.y,
                          std::max(10.0, banner.w - 28.0), banner.h},
                     bopts);
      gridTop += 28.0;
    }

    auto drawIcon = [&](const TrayItemInfo *it, double cx, double cy,
                        double sz) {
      if (it->useSymbolFallback && !it->fallbackSymbol.empty()) {
        ui::drawSymbol(cr, it->fallbackSymbol, sz * 0.9, ap.colors.colOnLayer0,
                       cx, cy, 1.0);
        return;
      }
      cairo_surface_t *surf = nullptr;
      if (!it->iconName.empty()) {
        surf = svc.icons.getTrayIconSurface(it->iconName, 20,
                                            cfg.trayMonochromeIcons,
                                            ap.colors.colOnLayer0,
                                            it->iconThemePath);
      }
      if (!surf && it->pixmap) {
        std::string cacheKey = it->service + ":" + std::to_string(it->pixmapGen);
        surf = svc.icons.getTrayFromRawSurface(
            it->pixmap, cacheKey, 20, cfg.trayMonochromeIcons,
            ap.colors.colOnLayer0);
      }
      if (surf) {
        cairo_save(cr);
        cairo_translate(cr, cx - sz * 0.5, cy - sz * 0.5);
        double sc = sz / static_cast<double>(cairo_image_surface_get_width(surf));
        cairo_scale(cr, sc, sc);
        cairo_set_source_surface(cr, surf, 0, 0);
        cairo_paint(cr);
        cairo_restore(cr);
      } else {
        ui::drawSymbol(cr, "apps", 16.0, ap.colors.colOnLayer0, cx, cy, 0.0);
      }
    };

    const TrayItemInfo *draggedItem = nullptr;
    for (int i = 0; i < n; ++i) {
      int c = i % cols;
      int row = i / cols;
      Rect cellR{ix + c * (cell + gap), gridTop + row * (cell + gap), cell,
                 cell};
      bool isDragged =
          !dragItemId.empty() &&
          (!dragService.empty() ? (unpinned[i]->service == dragService)
                                : (unpinned[i]->id == dragItemId));
      if (isDragged) {
        draggedItem = unpinned[i];
        cairo_save(cr);
        double dash[2] = {3.5, 3.0};
        cairo_set_dash(cr, dash, 2, 0.0);
        lui::roundedRectPath(cr, cellR.x + 2.0, cellR.y + 2.0, cellR.w - 4.0,
                             cellR.h - 4.0, 9.0);
        lui::setColor(cr, ap.colors.colPrimary.withAlpha(0.14));
        cairo_fill_preserve(cr);
        lui::setColor(cr, ap.colors.colPrimary.withAlpha(0.65));
        cairo_set_line_width(cr, 1.0);
        cairo_stroke(cr);
        cairo_restore(cr);
        continue;
      }
      if (i == hoveredIdx && dragItemId.empty()) {
        lui::drawRoundedRect(cr, cellR.x, cellR.y, cellR.w, cellR.h, 10.0,
                             ap.colors.colLayer1Hover);
      }
      drawIcon(unpinned[i], cellR.x + cell * 0.5, cellR.y + cell * 0.5, 20.0);
    }

    if (draggedItem) {
      double fsz = 34.0;
      lui::drawSoftShadow(cr, dragX - fsz * 0.5, dragY - fsz * 0.5, fsz, fsz,
                          11.0, ap.colors.colShadow, 8.0, 2.0);
      lui::drawRoundedRect(cr, dragX - fsz * 0.5, dragY - fsz * 0.5, fsz, fsz,
                           11.0, ap.colors.colSecondaryContainer,
                           ap.colors.colPrimary, 1.2);
      drawIcon(draggedItem, dragX, dragY, 22.0);
    }
  }
}

void BarPopups::presentSurface(const BarPopupAnchor &anchor, bool dismissable) {
  if (!anchor.parentLayer)
    return;
  anchor_ = anchor;
  dismissable_ = dismissable;

  cairo_surface_t *tmp = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1, 1);
  cairo_t *tcr = cairo_create(tmp);
  const std::vector<TrayMenuEntry> *curMenu =
      menuStack_.empty() ? nullptr : &menuStack_.back().entries;
  Vec2 cardSz = measurePopupSnapshot(
      tcr, svc_, kind_, tooltipText_,
      kind_ == PopupKind::TrayMenu ? &activeTrayItem_ : nullptr, curMenu,
      overflowDragging_);
  cairo_destroy(tcr);
  cairo_surface_destroy(tmp);

  int winW = static_cast<int>(std::ceil(cardSz.x + kElevMargin * 2.0));
  int winH = static_cast<int>(std::ceil(cardSz.y + kElevMargin * 2.0));
  cardRect_ = {kElevMargin, kElevMargin, cardSz.x, cardSz.y};

  int gap = static_cast<int>(
      std::round(svc_.cfg.appearance().sizes.panelGapFromBar));
  int offsetY = anchor.barAtBottom ? (static_cast<int>(kElevMargin) - gap)
                                   : (gap - static_cast<int>(kElevMargin));
  int ax = static_cast<int>(std::round(anchor.anchorRect.x));
  int ay = static_cast<int>(std::round(anchor.anchorRect.y));
  int aw = std::max(1, static_cast<int>(std::round(anchor.anchorRect.w)));
  int ah = std::max(1, static_cast<int>(std::round(anchor.anchorRect.h)));

  bool wasClosing = closing_;
  closing_ = false;
  bool needCreate = (!surface_.isCreated() ||
                     surface_.parentLayer() != anchor.parentLayer);
  bool isNewOrChanged = (needCreate || wasClosing || prevKind_ != kind_);
  prevKind_ = kind_;
  if (isNewOrChanged) {
    uint64_t now = steadyNowMs();
    openSpatial_.animateFromTo(0.0, 1.0, motion::spatialFast(), now);
    openAlpha_.animateFromTo(0.0, 1.0, motion::effectsFast(), now);
  }

  int ix = static_cast<int>(cardRect_.x);
  int iy = static_cast<int>(cardRect_.y);
  int iw = static_cast<int>(cardRect_.w);
  int ih = static_cast<int>(cardRect_.h);

  if (needCreate) {
    surface_.create(anchor.parentLayer, winW, winH, ax, ay, aw, ah,
                    anchor.barAtBottom, offsetY, dismissable, ix, iy, iw, ih);
  } else if (!surface_.reposition(winW, winH, ax, ay, aw, ah,
                                  anchor.barAtBottom, offsetY, dismissable, ix,
                                  iy, iw, ih)) {
    surface_.create(anchor.parentLayer, winW, winH, ax, ay, aw, ah,
                    anchor.barAtBottom, offsetY, dismissable, ix, iy, iw, ih);
  }
  if (dismissable) {
    if (surface_.isConfigured())
      wl_.addDismissableSurface(surface_.surface(), [this]() { hideAll(); });
  } else if (surface_.surface()) {
    wl_.removeDismissableSurface(surface_.surface());
  }
  surface_.requestFrame();
}

void BarPopups::showHoverPopup(PopupKind kind, const BarPopupAnchor &anchor,
                               const std::string &tooltipText) {
  if (isInteractiveMenuOpen())
    return;
  kind_ = kind;
  tooltipText_ = tooltipText;
  hoveredIdx_ = -1;
  presentSurface(anchor, false);
}

void BarPopups::showRecordingPopup(const BarPopupAnchor &anchor) {
  if (!closing_ && kind_ == PopupKind::Recording) {
    hideAll();
    return;
  }
  kind_ = PopupKind::Recording;
  hoveredIdx_ = -1;
  presentSurface(anchor, true);
}

void BarPopups::showTrayOverflow(const BarPopupAnchor &anchor) {
  if (!closing_ && kind_ == PopupKind::TrayOverflow) {
    hideAll();
    return;
  }
  kind_ = PopupKind::TrayOverflow;
  hoveredIdx_ = -1;
  presentSurface(anchor, true);
}

void BarPopups::showTrayMenu(const TrayItemInfo &item,
                             const BarPopupAnchor &anchor) {
  cancelOverflowDrag();
  activeTrayItem_ = item;
  activeTrayItem_.pixmap = nullptr;
  menuStack_.clear();
  menuStack_.push_back({item.title, {}});
  menuLoading_ = item.hasMenu;
  uint64_t reqGen = ++menuRequestGen_;
  kind_ = PopupKind::TrayMenu;
  hoveredIdx_ = -1;
  presentSurface(anchor, true);

  if (item.hasMenu) {
    auto alive = alive_;
    svc_.tray.fetchMenuAsync(item, [this, alive, reqGen](
                                       std::vector<TrayMenuEntry> entries) {
      if (!*alive || reqGen != menuRequestGen_ || closing_ ||
          kind_ != PopupKind::TrayMenu)
        return;
      menuLoading_ = false;
      if (!menuStack_.empty()) {
        menuStack_[0].entries = std::move(entries);
      }
      presentSurface(anchor_, true);
    });
  }
}

void BarPopups::toggleItemPinned(const std::string &itemId) {
  auto pins = svc_.cfg.config().trayPinnedItems;
  auto it = std::find(pins.begin(), pins.end(), itemId);
  if (it != pins.end())
    pins.erase(it);
  else
    pins.push_back(itemId);
  svc_.cfg.setPinnedTrayItems(pins);
  if (onTrayChanged)
    onTrayChanged();
}

void BarPopups::cancelOverflowDrag() {
  overflowDragCandidate_ = false;
  overflowDragging_ = false;
  overflowDragItemId_.clear();
  overflowDragService_.clear();
  overflowDragOutsideToPin_ = false;
  overflowPreviewOrder_.clear();
  wl_.setCursor(CursorKind::Default);
}

void BarPopups::commitOverflowReorder() {
  if (overflowPreviewOrder_.empty())
    return;
  const auto &cfg = svc_.cfg.config();
  std::vector<std::string> fullOrder;
  // Keep pinned items first in their existing order, then updated overflow order
  auto pinned = svc_.tray.pinnedItems(
      cfg.trayPinnedItems, cfg.trayInvertPinnedItems, cfg.trayFilterPassive,
      cfg.trayOrder);
  for (const auto *it : pinned) {
    if (std::find(fullOrder.begin(), fullOrder.end(), it->id) == fullOrder.end())
      fullOrder.push_back(it->id);
  }
  for (const auto &id : overflowPreviewOrder_) {
    if (std::find(fullOrder.begin(), fullOrder.end(), id) == fullOrder.end())
      fullOrder.push_back(id);
  }
  for (const auto &id : cfg.trayOrder) {
    if (std::find(fullOrder.begin(), fullOrder.end(), id) == fullOrder.end())
      fullOrder.push_back(id);
  }
  svc_.cfg.setTrayOrder(fullOrder);
  if (onTrayChanged)
    onTrayChanged();
}

void BarPopups::openMenuEntry(const TrayMenuEntry &entry) {
  if (!entry.enabled || entry.isSeparator)
    return;
  if (!entry.children.empty()) {
    menuStack_.push_back({entry.label, entry.children});
    presentSurface(anchor_, true);
    return;
  }
  if (entry.hasSubmenu) {
    std::string lbl = entry.label;
    uint64_t reqGen = ++menuRequestGen_;
    menuLoading_ = true;
    menuStack_.push_back({lbl, {}});
    presentSurface(anchor_, true);
    auto alive = alive_;
    svc_.tray.fetchSubMenuAsync(
        activeTrayItem_, entry.id,
        [this, alive, reqGen](std::vector<TrayMenuEntry> sub) {
          if (!*alive || reqGen != menuRequestGen_ || closing_ ||
              kind_ != PopupKind::TrayMenu)
            return;
          menuLoading_ = false;
          if (!menuStack_.empty())
            menuStack_.back().entries = std::move(sub);
          presentSurface(anchor_, true);
        });
    return;
  }
  svc_.tray.triggerMenuEntry(activeTrayItem_, entry.id);
  hideAll();
}

void BarPopups::finishHide(bool fireCallback) {
  cancelOverflowDrag();
  ++menuRequestGen_;
  menuLoading_ = false;
  dismissable_ = false;
  closing_ = false;
  kind_ = PopupKind::None;
  prevKind_ = PopupKind::None;
  anchor_ = {};
  menuStack_.clear();
  hitRects_.clear();
  hoveredIdx_ = -1;
  openSpatial_.setImmediate(1.0);
  openAlpha_.setImmediate(1.0);
  if (surface_.surface())
    wl_.removeDismissableSurface(surface_.surface());
  surface_.destroy();
  if (fireCallback && onClosed)
    onClosed();
}

void BarPopups::hideImmediate() {
  if (kind_ == PopupKind::None && !closing_ && !surface_.isCreated())
    return;
  finishHide(true);
}

void BarPopups::hideImmediateForParent(zwlr_layer_surface_v1 *parent) {
  if (!parent || surface_.parentLayer() != parent)
    return;
  finishHide(true);
}

void BarPopups::hide(PopupKind onlyKind) {
  if (onlyKind != PopupKind::None && kind_ != onlyKind)
    return;
  if (kind_ == PopupKind::None && !surface_.isCreated())
    return;
  if (closing_)
    return;
  cancelOverflowDrag();
  ++menuRequestGen_;
  menuLoading_ = false;
  dismissable_ = false;
  hoveredIdx_ = -1;
  closing_ = true;
  if (surface_.surface())
    wl_.removeDismissableSurface(surface_.surface());
  surface_.setInputRect(0, 0, 0, 0);
  surface_.commitState();
  uint64_t now = steadyNowMs();
  openSpatial_.animateTo(0.0, motion::spatialDefault(), now);
  openAlpha_.animateTo(0.0, SpringSpec{500.0, 1.0, 0.001, 0.005}, now);
  surface_.requestFrame();
}

void BarPopups::tick(uint64_t nowMs) {
  bool moved = hoverAnims_.tick(nowMs);
  moved |= openSpatial_.update(nowMs);
  moved |= openAlpha_.update(nowMs);
  if (closing_ &&
      ((!openAlpha_.running() && !openSpatial_.running()) ||
       (openAlpha_.value() <= 0.01 && openSpatial_.value() <= 0.02))) {
    finishHide(true);
    return;
  }
  if ((dirty_ || moved) && surface_.isCreated()) {
    dirty_ = false;
    surface_.requestFrame();
  }
}

uint64_t BarPopups::nextWakeupMs(uint64_t) const {
  if (closing_ || hoverAnims_.running() || openSpatial_.running() ||
      openAlpha_.running())
    return surface_.isFramePending() ? 50 : 0;
  return std::numeric_limits<uint64_t>::max();
}

void BarPopups::render(cairo_t *cr, int, int) {
  if (kind_ == PopupKind::None)
    return;
  hitRects_.clear();
  const std::vector<TrayMenuEntry> *curMenu =
      menuStack_.empty() ? nullptr : &menuStack_.back().entries;
  const std::vector<std::string> *orderOverride =
      (kind_ == PopupKind::TrayOverflow && overflowDragging_ &&
       !overflowPreviewOrder_.empty())
          ? &overflowPreviewOrder_
          : nullptr;
  double sp = openSpatial_.value();
  double al = std::clamp(openAlpha_.value(), 0.0, 1.0);
  if (al <= 0.005)
    return;
  double slideY = (1.0 - sp) * (anchor_.barAtBottom ? 8.0 : -8.0);
  double sc = std::max(0.85, 0.94 + 0.06 * sp);
  double pivotX = cardRect_.x + cardRect_.w * 0.5;
  double pivotY = anchor_.barAtBottom ? (cardRect_.y + cardRect_.h) : cardRect_.y;

  cairo_save(cr);
  cairo_translate(cr, pivotX, pivotY + slideY);
  cairo_scale(cr, sc, sc);
  cairo_translate(cr, -pivotX, -pivotY);
  if (al < 0.999)
    cairo_push_group(cr);
  renderPopupSnapshot(cr, svc_, kind_, cardRect_, tooltipText_,
                      kind_ == PopupKind::TrayMenu ? &activeTrayItem_ : nullptr,
                      curMenu, menuStack_.size() > 1, hoveredIdx_, menuLoading_,
                      orderOverride,
                      overflowDragging_ ? overflowDragItemId_ : "",
                      overflowDragOutsideToPin_, overflowDragX_,
                      overflowDragY_,
                      overflowDragging_ ? overflowDragService_ : "");
  if (al < 0.999) {
    cairo_pop_group_to_source(cr);
    cairo_paint_with_alpha(cr, al);
  }
  cairo_restore(cr);

  if (kind_ == PopupKind::Recording) {
    double mx = cardRect_.x + 12.0;
    double mw = cardRect_.w - 24.0;
    double bw = (mw - 8.0) * 0.5;
    double by = cardRect_.y + 48.0;
    recPauseRect_ = {mx, by, bw, 36.0};
    recStopRect_ = {mx + bw + 8.0, by, bw, 36.0};
  } else if (kind_ == PopupKind::TrayMenu) {
    double y = cardRect_.y + 4.0;
    double x = cardRect_.x + 4.0;
    double w = cardRect_.w - 8.0;
    bool hasEntries = (curMenu && !curMenu->empty());
    if (menuStack_.size() > 1) {
      hitRects_.push_back({x, y, w, 36.0});
      y += 36.0;
    } else if (!activeTrayItem_.id.empty()) {
      hitRects_.push_back({x, y, w, 36.0});
      y += 36.0 + ((hasEntries || menuLoading_) ? 9.0 : 0.0);
    }
    if (hasEntries) {
      for (const auto &e : *curMenu) {
        if (e.isSeparator) {
          hitRects_.push_back({});
          y += 9.0;
        } else {
          hitRects_.push_back({x, y, w, 36.0});
          y += 36.0;
        }
      }
    }
  } else if (kind_ == PopupKind::TrayOverflow) {
    const auto &cfg = svc_.cfg.config();
    const auto &order = orderOverride ? *orderOverride : cfg.trayOrder;
    auto unpinned = svc_.tray.unpinnedItems(
        cfg.trayPinnedItems, cfg.trayInvertPinnedItems, cfg.trayFilterPassive,
        order);
    int n = static_cast<int>(unpinned.size());
    int cols =
        std::max(1, static_cast<int>(std::ceil(std::sqrt(std::max(1, n)))));
    double cell = 32.0;
    double gap = 6.0;
    double ix = cardRect_.x + kPopupPad;
    double iy = cardRect_.y + kPopupPad + (overflowDragging_ ? 28.0 : 0.0);
    for (int i = 0; i < n; ++i) {
      hitRects_.push_back(
          {ix + (i % cols) * (cell + gap), iy + (i / cols) * (cell + gap), cell,
           cell});
    }
  }
}

void BarPopups::handleMotion(double x, double y) {
  if (kind_ == PopupKind::TrayOverflow &&
      (overflowDragCandidate_ || overflowDragging_)) {
    overflowDragX_ = x;
    overflowDragY_ = y;
    double dist = std::hypot(x - overflowDragStartX_, y - overflowDragStartY_);
    if (!overflowDragging_ && dist >= 6.0) {
      overflowDragging_ = true;
      wl_.setCursor(CursorKind::Grabbing);
      const auto &cfg = svc_.cfg.config();
      auto unpinned = svc_.tray.unpinnedItems(
          cfg.trayPinnedItems, cfg.trayInvertPinnedItems, cfg.trayFilterPassive,
          cfg.trayOrder);
      overflowPreviewOrder_.clear();
      for (const auto *it : unpinned)
        overflowPreviewOrder_.push_back(it->id);
      presentSurface(anchor_, true);
    }
    if (overflowDragging_) {
      bool outsideToPin =
          (!anchor_.barAtBottom && y < cardRect_.y - 4.0) ||
          (anchor_.barAtBottom && y > cardRect_.y + cardRect_.h + 4.0);
      overflowDragOutsideToPin_ = outsideToPin;
      if (!outsideToPin && !overflowPreviewOrder_.empty()) {
        int targetIdx = -1;
        double bestDist = 1e9;
        for (size_t i = 0; i < hitRects_.size(); ++i) {
          double cx = hitRects_[i].x + hitRects_[i].w * 0.5;
          double cy = hitRects_[i].y + hitRects_[i].h * 0.5;
          double d = std::hypot(x - cx, y - cy);
          if (d < bestDist) {
            bestDist = d;
            targetIdx = static_cast<int>(i);
          }
        }
        auto curIt = std::find(overflowPreviewOrder_.begin(),
                               overflowPreviewOrder_.end(),
                               overflowDragItemId_);
        if (targetIdx >= 0 &&
            static_cast<size_t>(targetIdx) < overflowPreviewOrder_.size() &&
            curIt != overflowPreviewOrder_.end()) {
          int curIdx = static_cast<int>(curIt - overflowPreviewOrder_.begin());
          if (curIdx != targetIdx) {
            std::string moved = *curIt;
            overflowPreviewOrder_.erase(curIt);
            overflowPreviewOrder_.insert(
                overflowPreviewOrder_.begin() + targetIdx, std::move(moved));
          }
        }
      }
      surface_.requestFrame();
    }
    return;
  }

  int next = -1;
  if (kind_ == PopupKind::TrayMenu || kind_ == PopupKind::TrayOverflow) {
    for (size_t i = 0; i < hitRects_.size(); ++i) {
      if (hitRects_[i].contains(x, y)) {
        next = static_cast<int>(i);
        break;
      }
    }
  }
  if (next != hoveredIdx_) {
    hoveredIdx_ = next;
    hoverAnims_.setHovered(next >= 0 ? (100 + next) : 0, steadyNowMs());
    wl_.setCursor(next >= 0 ? CursorKind::Pointer : CursorKind::Default);
    surface_.requestFrame();
  }
}

void BarPopups::handleLeave() {
  if (overflowDragging_)
    return;
  hoverAnims_.onPointerLeave(steadyNowMs());
  if (hoveredIdx_ != -1) {
    hoveredIdx_ = -1;
    wl_.setCursor(CursorKind::Default);
    surface_.requestFrame();
  }
}

void BarPopups::handleButton(uint32_t button, bool pressed, double x,
                             double y) {
  if (kind_ == PopupKind::TrayOverflow) {
    const auto &cfg = svc_.cfg.config();
    const auto &order = (overflowDragging_ && !overflowPreviewOrder_.empty())
                            ? overflowPreviewOrder_
                            : cfg.trayOrder;
    auto unpinned = svc_.tray.unpinnedItems(
        cfg.trayPinnedItems, cfg.trayInvertPinnedItems, cfg.trayFilterPassive,
        order);

    if (!pressed && button == BTN_LEFT) {
      if (overflowDragging_) {
        std::string itemId = overflowDragItemId_;
        bool pinToBar = overflowDragOutsideToPin_;
        if (!pinToBar) {
          commitOverflowReorder();
        }
        cancelOverflowDrag();
        if (pinToBar && !itemId.empty()) {
          toggleItemPinned(itemId);
          auto remaining = svc_.tray.unpinnedItems(
              svc_.cfg.config().trayPinnedItems,
              svc_.cfg.config().trayInvertPinnedItems,
              svc_.cfg.config().trayFilterPassive,
              svc_.cfg.config().trayOrder);
          if (remaining.empty()) {
            hideAll();
            return;
          }
        }
        presentSurface(anchor_, true);
        return;
      }
      if (overflowDragCandidate_) {
        std::string svcKey = overflowDragService_;
        cancelOverflowDrag();
        for (const auto *it : unpinned) {
          if (it->service == svcKey) {
            if (it->itemIsMenu) {
              showTrayMenu(*it, anchor_);
            } else {
              svc_.tray.activateItem(*it, static_cast<int>(x),
                                     static_cast<int>(y));
              hideAll();
            }
            return;
          }
        }
        return;
      }
      return;
    }
    if (!pressed)
      return;

    for (size_t i = 0; i < hitRects_.size() && i < unpinned.size(); ++i) {
      if (hitRects_[i].contains(x, y)) {
        if (button == BTN_LEFT) {
          overflowDragCandidate_ = true;
          overflowDragging_ = false;
          overflowDragItemId_ = unpinned[i]->id;
          overflowDragService_ = unpinned[i]->service;
          overflowDragStartX_ = x;
          overflowDragStartY_ = y;
          overflowDragX_ = x;
          overflowDragY_ = y;
        } else if (button == BTN_MIDDLE) {
          svc_.tray.secondaryActivateItem(*unpinned[i], static_cast<int>(x),
                                          static_cast<int>(y));
          hideAll();
        } else if (button == BTN_RIGHT) {
          showTrayMenu(*unpinned[i], anchor_);
        }
        return;
      }
    }
    return;
  }

  if (!pressed)
    return;
  if (kind_ == PopupKind::Recording && button == BTN_LEFT) {
    if (recPauseRect_.contains(x, y)) {
      svc_.recording.togglePause();
    } else if (recStopRect_.contains(x, y)) {
      svc_.recording.stopRecording();
      hideAll();
    }
    return;
  }
  if (kind_ == PopupKind::TrayMenu) {
    if (button == BTN_RIGHT && menuStack_.size() > 1) {
      menuStack_.pop_back();
      presentSurface(anchor_, true);
      return;
    }
    if (button != BTN_LEFT || menuStack_.empty())
      return;
    for (size_t i = 0; i < hitRects_.size(); ++i) {
      if (!hitRects_[i].contains(x, y))
        continue;
      if (menuStack_.size() > 1) {
        if (i == 0) {
          menuStack_.pop_back();
          presentSurface(anchor_, true);
          return;
        }
        size_t entryIdx = i - 1;
        auto &cur = menuStack_.back().entries;
        if (entryIdx < cur.size())
          openMenuEntry(cur[entryIdx]);
        return;
      } else {
        size_t offset = activeTrayItem_.id.empty() ? 0 : 1;
        if (offset == 1 && i == 0) {
          toggleItemPinned(activeTrayItem_.id);
          hideAll();
          return;
        }
        size_t entryIdx = i - offset;
        auto &cur = menuStack_.back().entries;
        if (entryIdx < cur.size())
          openMenuEntry(cur[entryIdx]);
        return;
      }
    }
  }
}

} // namespace lbar::bar
