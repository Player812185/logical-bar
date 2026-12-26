#include "session/SessionScreen.hpp"

#include "ui/BarPrimitives.hpp"
#include "wayland/WlrLayerShellProtocol.hpp"

#include <algorithm>
#include <csignal>
#include <limits>
#include <linux/input-event-codes.h>
#include <string>
#include <unistd.h>
#include <xkbcommon/xkbcommon-keysyms.h>

namespace lbar::session {

namespace {

constexpr SessionActionSpec kActions[kActionCount] = {
    {"lock", "lock", "Lock"},
    {"suspend", "dark_mode", "Sleep"},
    {"logout", "logout", "Logout"},
    {"taskManager", "browse_activity", "Task Manager"},
    {"hibernate", "downloading", "Hibernate"},
    {"shutdown", "power_settings_new", "Shutdown"},
    {"reboot", "restart_alt", "Reboot"},
    {"firmware", "settings_applications", "Reboot to firmware settings"},
};

constexpr const char *kDownloadWarning =
    "There might be a download in progress. Check your Downloads folder.";
constexpr const char *kPkgMgrWarning = "Your package manager is running";

constexpr double kBtnSizeDefault = 120.0;
constexpr double kGridGap = 15.0;
constexpr double kColSpacing = 15.0;
constexpr double kWarnSpacing = 10.0;
constexpr double kPillPadH = 15.0;
constexpr double kPillPadV = 10.0;

void drawDescriptionPill(cairo_t *cr, const AppearancePalette &ap,
                         const std::string &text, double centerX, double y,
                         double forcedWidth, const Color &bg, const Color &fg,
                         Rect *outRect = nullptr) {
  Vec2 tm = ui::measureUiText(cr, text, ap.fontFamily.main, ap.fontSize.small,
                              450);
  double pillH = tm.y + kPillPadV * 2.0;
  double targetW = tm.x + kPillPadH * 2.0;
  double pillW = (forcedWidth > 1.0) ? forcedWidth : targetW;
  Rect r{centerX - pillW * 0.5, y, pillW, pillH};
  if (outRect)
    *outRect = r;

  lui::drawRoundedRect(cr, r.x, r.y, r.w, r.h, ap.rounding.normal, bg);

  cairo_save(cr);
  lui::roundedRectPath(cr, r.x, r.y, r.w, r.h, ap.rounding.normal);
  cairo_clip(cr);
  ui::UiTextOptions opts;
  opts.family = ap.fontFamily.main;
  opts.sizePx = ap.fontSize.small;
  opts.weight = 450;
  opts.align = ui::Align::Center;
  opts.elideRight = false;
  ui::drawUiText(cr, text, fg, r, opts);
  cairo_restore(cr);
}

} // namespace

const SessionActionSpec *sessionActions() { return kActions; }

SessionLayout renderSessionScreen(cairo_t *cr, const BarServices &svc,
                                  int winW, int winH,
                                  const SessionViewState &vs) {
  SessionLayout layout{};
  const auto &ap = svc.cfg.appearance();
  const double dw = static_cast<double>(winW);
  const double dh = static_cast<double>(winH);

  // Exact SessionScreen.qml translucent background
  Color bg =
      Color::transparentize(ap.m3.m3background, ap.m3.darkmode ? 0.05 : 0.12);
  cairo_save(cr);
  cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
  cairo_set_source_rgba(cr, bg.r, bg.g, bg.b, bg.a);
  cairo_paint(cr);
  cairo_restore(cr);
  cairo_set_operator(cr, CAIRO_OPERATOR_OVER);

  // Measure header block
  const std::string titleText = "Session";
  const std::string instLine1 = "Arrow keys to navigate, Enter to select";
  const std::string instLine2 = "Esc or click anywhere to cancel";
  Vec2 titleM = ui::measureUiText(cr, titleText, ap.fontFamily.title,
                                  ap.fontSize.title, 550);
  Vec2 inst1M = ui::measureUiText(cr, instLine1, ap.fontFamily.main,
                                  ap.fontSize.normal, 450);
  Vec2 inst2M = ui::measureUiText(cr, instLine2, ap.fontFamily.main,
                                  ap.fontSize.normal, 450);
  double titleH = std::ceil(titleM.y);
  double instLineH = std::ceil(std::max(inst1M.y, inst2M.y));
  double headerH = titleH + instLineH * 2.0;

  // Compute 4x2 grid dimensions
  double btnSize = kBtnSizeDefault;
  double gap = kGridGap;
  double maxGridW = std::max(120.0, dw - 48.0);
  if (4.0 * btnSize + 3.0 * gap > maxGridW) {
    btnSize = std::max(64.0, (maxGridW - 3.0 * gap) / 4.0);
  }
  double gridW = 4.0 * btnSize + 3.0 * gap;
  double gridH = 2.0 * btnSize + gap;

  // Measure subtitle DescriptionLabel height
  int safeFocused = std::clamp(vs.focusedIdx, 0, kActionCount - 1);
  const std::string subLabel = kActions[safeFocused].label;
  Vec2 subM = ui::measureUiText(cr, subLabel, ap.fontFamily.main,
                                ap.fontSize.small, 450);
  double subPillH = subM.y + kPillPadV * 2.0;

  // Vertically center the entire contentColumn
  double totalContentH =
      headerH + kColSpacing + gridH + kColSpacing + subPillH;
  double colY = (dh - totalContentH) * 0.5;
  double centerX = dw * 0.5;

  // Draw header text
  ui::UiTextOptions titleOpts;
  titleOpts.family = ap.fontFamily.title;
  titleOpts.sizePx = ap.fontSize.title;
  titleOpts.weight = 550;
  titleOpts.align = ui::Align::Center;
  ui::drawUiText(cr, titleText, ap.colors.colOnLayer0,
                 {0.0, colY, dw, titleH}, titleOpts);

  ui::UiTextOptions instOpts;
  instOpts.family = ap.fontFamily.main;
  instOpts.sizePx = ap.fontSize.normal;
  instOpts.weight = 450;
  instOpts.align = ui::Align::Center;
  ui::drawUiText(cr, instLine1, ap.colors.colOnLayer0,
                 {0.0, colY + titleH, dw, instLineH}, instOpts);
  ui::drawUiText(cr, instLine2, ap.colors.colOnLayer0,
                 {0.0, colY + titleH + instLineH, dw, instLineH}, instOpts);

  // Draw 4x2 grid of icon-only SessionActionButtons
  double gridX = centerX - gridW * 0.5;
  double gridY = colY + headerH + kColSpacing;
  for (int i = 0; i < kActionCount; ++i) {
    int row = i / 4;
    int col = i % 4;
    Rect rect{gridX + col * (btnSize + gap), gridY + row * (btnSize + gap),
              btnSize, btnSize};
    layout.buttonRects[i] = rect;

    double r = std::clamp(vs.radii[i], 0.0, btnSize * 0.5);
    double hov = std::clamp(vs.hovers[i], 0.0, 1.0);
    double hi = (i == vs.focusedIdx) ? 1.0 : hov;
    // Color::mix(a, b, pct) weights a by pct
    Color btnBg = Color::mix(ap.colors.colPrimary,
                             ap.colors.colSecondaryContainer, hi);
    if (i == vs.keyboardDownIdx)
      btnBg = ap.colors.colSecondaryContainerActive;
    else if (i == vs.pressedIdx)
      btnBg = ap.colors.colPrimaryActive;

    double fgHi = (i == vs.focusedIdx || i == vs.pressedIdx ||
                   i == vs.keyboardDownIdx)
                      ? 1.0
                      : hov;
    Color iconCol = Color::mix(ap.m3.m3onPrimary, ap.colors.colOnLayer0, fgHi);

    lui::drawRoundedRect(cr, rect.x, rect.y, rect.w, rect.h, r, btnBg);
    ui::drawSymbol(cr, kActions[i].icon, 45.0, iconCol,
                   rect.x + rect.w * 0.5, rect.y + rect.h * 0.5);
  }

  // Draw subtitle DescriptionLabel pill
  double subY = gridY + gridH + kColSpacing;
  drawDescriptionPill(cr, ap, subLabel, centerX, subY, vs.subtitlePillW,
                      ap.colors.colTooltip, ap.colors.colOnTooltip,
                      &layout.subtitleRect);

  // Draw warning pills below contentColumn
  double warnY = colY + totalContentH + kWarnSpacing;
  if (vs.downloadRunning) {
    Rect wr{};
    drawDescriptionPill(cr, ap, kDownloadWarning, centerX, warnY, 0.0,
                        ap.m3.m3errorContainer, ap.m3.m3onErrorContainer, &wr);
    warnY += wr.h + kWarnSpacing;
  }
  if (vs.packageManagerRunning) {
    drawDescriptionPill(cr, ap, kPkgMgrWarning, centerX, warnY, 0.0,
                        ap.m3.m3errorContainer, ap.m3.m3onErrorContainer);
  }

  // Hover tooltip (matching StyledToolTip in SessionActionButton.qml)
  if (vs.hoveredIdx >= 0 && vs.hoveredIdx < kActionCount) {
    const Rect &hr = layout.buttonRects[vs.hoveredIdx];
    ui::drawStyledTooltip(cr, ap, kActions[vs.hoveredIdx].label,
                          hr.x + hr.w * 0.5, hr.y + hr.h + 6.0, true, 320.0);
  }

  return layout;
}

SessionScreen::SessionScreen(WaylandApp &wl, BarServices &svc)
    : wl_(wl), svc_(svc), surface_(wl) {
  surface_.onRender = [this](cairo_t *cr, int w, int h) { render(cr, w, h); };

  surface_.onPointerMotion = [this](double x, double y) {
    int idx = hitAction(x, y);
    if (idx != hoveredIdx_) {
      uint64_t now = steadyNowMs();
      hoveredIdx_ = idx;
      hoverAnims_.setHovered(idx >= 0 ? idx + 1 : 0, now);
      wl_.setCursor(idx >= 0 ? CursorKind::Pointer : CursorKind::Default);
      surface_.requestFrame();
    }
  };

  surface_.onPointerLeave = [this]() {
    uint64_t now = steadyNowMs();
    if (hoveredIdx_ != -1) {
      hoveredIdx_ = -1;
      hoverAnims_.onPointerLeave(now);
      wl_.setCursor(CursorKind::Default);
      surface_.requestFrame();
    }
  };

  surface_.onPointerButton = [this](uint32_t btn, bool pressed, double x,
                                    double y, uint32_t) {
    if (btn != BTN_LEFT)
      return;
    uint64_t now = steadyNowMs();
    const double baseR = svc_.cfg.appearance().rounding.verylarge;
    if (pressed) {
      int idx = hitAction(x, y);
      if (idx >= 0) {
        pressedIdx_ = idx;
        radiusAnims_[idx].animateTo(60.0, motion::spatialFast(), now);
        surface_.requestFrame();
      } else {
        close();
      }
    } else if (pressedIdx_ >= 0) {
      int idx = pressedIdx_;
      pressedIdx_ = -1;
      int releaseIdx = hitAction(x, y);
      if (releaseIdx == idx) {
        close();
        triggerAction(idx);
      } else {
        double targetR = (focusedIdx_ == idx) ? 60.0 : baseR;
        radiusAnims_[idx].animateTo(targetR, motion::spatialFast(), now);
        surface_.requestFrame();
      }
    }
  };

  surface_.onKey = [this](uint32_t keysym, uint32_t, const std::string &) {
    if (keysym == XKB_KEY_Escape) {
      close();
    } else if (keysym == XKB_KEY_Left) {
      if ((focusedIdx_ % 4) > 0)
        setFocused(focusedIdx_ - 1);
    } else if (keysym == XKB_KEY_Right) {
      if ((focusedIdx_ % 4) < 3)
        setFocused(focusedIdx_ + 1);
    } else if (keysym == XKB_KEY_Up) {
      if ((focusedIdx_ / 4) > 0)
        setFocused(focusedIdx_ - 4);
    } else if (keysym == XKB_KEY_Down) {
      if ((focusedIdx_ / 4) < 1)
        setFocused(focusedIdx_ + 4);
    } else if (keysym == XKB_KEY_Tab) {
      setFocused((focusedIdx_ + 1) % kActionCount);
    } else if (keysym == XKB_KEY_ISO_Left_Tab) {
      setFocused((focusedIdx_ + kActionCount - 1) % kActionCount);
    } else if (keysym == XKB_KEY_Return || keysym == XKB_KEY_KP_Enter) {
      int idx = focusedIdx_;
      close();
      triggerAction(idx);
    }
  };
}

SessionScreen::~SessionScreen() { surface_.destroy(); }

OutputInfo *SessionScreen::resolveFocusedOutput() const {
  std::string monName = svc_.hyprland.activeWorkspaceMonitor();
  if (!monName.empty()) {
    for (const auto &out : wl_.outputs()) {
      if (out->name == monName)
        return out.get();
    }
  }
  return output_;
}

double SessionScreen::measureSubtitleTargetW(int idx) const {
  const auto &ap = svc_.cfg.appearance();
  int safeIdx = std::clamp(idx, 0, kActionCount - 1);
  Vec2 m = ui::measureUiText(nullptr, kActions[safeIdx].label,
                             ap.fontFamily.main, ap.fontSize.small, 450);
  return m.x + kPillPadH * 2.0;
}

void SessionScreen::setFocused(int nextIdx) {
  int clamped = std::clamp(nextIdx, 0, kActionCount - 1);
  if (clamped == focusedIdx_)
    return;
  uint64_t now = steadyNowMs();
  const double baseR = svc_.cfg.appearance().rounding.verylarge;
  focusedIdx_ = clamped;
  for (int i = 0; i < kActionCount; ++i) {
    radiusAnims_[i].animateTo((i == focusedIdx_) ? 60.0 : baseR,
                              motion::spatialFast(), now);
  }
  pillWAnim_.animateTo(measureSubtitleTargetW(focusedIdx_),
                       motion::spatialDefault(), now);
  requestRedraw();
}

void SessionScreen::open() {
  if (open_)
    return;
  open_ = true;
  uint64_t gen = ++openGen_;
  focusedIdx_ = 0;
  hoveredIdx_ = -1;
  pressedIdx_ = -1;
  keyboardDownIdx_ = -1;
  downloadRunning_ = false;
  packageManagerRunning_ = false;

  const double baseR = svc_.cfg.appearance().rounding.verylarge;
  for (int i = 0; i < kActionCount; ++i) {
    radiusAnims_[i].setImmediate((i == 0) ? 60.0 : baseR);
  }
  hoverAnims_.clear();
  pillWAnim_.setImmediate(measureSubtitleTargetW(0));

  OutputInfo *targetOut = resolveFocusedOutput();
  uint32_t anchors = ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP |
                     ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
                     ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
                     ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT;
  surface_.create(targetOut ? targetOut->output : nullptr,
                  ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, anchors, 0, 0,
                  "quickshell:session",
                  ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE, -1, 0,
                  0, 0, 0);
  surface_.requestFrame();

  svc_.runner.runAsync(
      {"bash", "-c",
       "pidof curl wget aria2c yt-dlp || ls ~/Downloads 2>/dev/null | grep -E "
       "'\\.crdownload$|\\.part$'"},
      [this, gen](int exitCode, std::string) {
        if (gen == openGen_ && open_ && exitCode == 0) {
          downloadRunning_ = true;
          requestRedraw();
        }
      });
  svc_.runner.runAsync(
      {"bash", "-c",
       "pidof yay paru dnf zypper apt apx xbps snap apk yum epsi pikman || ls "
       "/var/lib/pacman/db.lck"},
      [this, gen](int exitCode, std::string) {
        if (gen == openGen_ && open_ && exitCode == 0) {
          packageManagerRunning_ = true;
          requestRedraw();
        }
      });
}

void SessionScreen::close() {
  if (!open_)
    return;
  open_ = false;
  ++openGen_;
  hoveredIdx_ = -1;
  pressedIdx_ = -1;
  keyboardDownIdx_ = -1;
  hoverAnims_.clear();
  wl_.setCursor(CursorKind::Default);
  surface_.destroy();
}

void SessionScreen::toggle() {
  if (open_)
    close();
  else
    open();
}

void SessionScreen::tick(uint64_t nowMs) {
  if (!open_)
    return;
  bool dirty = false;
  for (int i = 0; i < kActionCount; ++i)
    dirty |= radiusAnims_[i].update(nowMs);
  dirty |= hoverAnims_.tick(nowMs, true);
  dirty |= pillWAnim_.update(nowMs);
  if (dirty)
    surface_.requestFrame();
}

uint64_t SessionScreen::nextWakeupMs(uint64_t) const {
  if (!open_)
    return std::numeric_limits<uint64_t>::max();
  for (int i = 0; i < kActionCount; ++i) {
    if (radiusAnims_[i].running())
      return surface_.isFramePending() ? 50 : 0;
  }
  if (hoverAnims_.running() || pillWAnim_.running())
    return surface_.isFramePending() ? 50 : 0;
  return std::numeric_limits<uint64_t>::max();
}

void SessionScreen::requestRedraw() {
  if (open_ && surface_.isCreated())
    surface_.requestFrame();
}

void SessionScreen::closeAllWindows() {
  pid_t self = getpid();
  for (const auto &c : svc_.hyprland.clients()) {
    if (c.pid > 1 && c.pid != static_cast<int>(self))
      kill(c.pid, SIGTERM);
  }
}

void SessionScreen::triggerAction(int idx) {
  if (idx < 0 || idx >= kActionCount)
    return;
  const std::string id(kActions[idx].id);
  if (id == "lock") {
    svc_.runner.spawnDetached({"loginctl", "lock-session"});
  } else if (id == "suspend") {
    svc_.runner.spawnDetached(
        {"bash", "-c", "systemctl suspend || loginctl suspend"});
  } else if (id == "logout") {
    closeAllWindows();
    svc_.runner.spawnDetached(
        {"bash", "-c", "pkill -i Hyprland || hyprctl dispatch exit"});
  } else if (id == "taskManager") {
    std::string cmd = svc_.cfg.config().appTaskManager;
    if (cmd.empty())
      cmd = "plasma-systemmonitor --page-name Processes";
    svc_.runner.spawnDetached({"bash", "-c", cmd});
  } else if (id == "hibernate") {
    svc_.runner.spawnDetached(
        {"bash", "-c", "systemctl hibernate || loginctl hibernate"});
  } else if (id == "shutdown") {
    closeAllWindows();
    svc_.runner.spawnDetached(
        {"bash", "-c", "systemctl poweroff || loginctl poweroff"});
  } else if (id == "reboot") {
    closeAllWindows();
    svc_.runner.spawnDetached(
        {"bash", "-c", "reboot || loginctl reboot"});
  } else if (id == "firmware") {
    closeAllWindows();
    svc_.runner.spawnDetached(
        {"bash", "-c",
         "systemctl reboot --firmware-setup || loginctl reboot "
         "--firmware-setup"});
  }
}

int SessionScreen::hitAction(double x, double y) const {
  for (int i = 0; i < kActionCount; ++i) {
    const auto &r = lastLayout_.buttonRects[i];
    if (r.w > 0.0 && r.h > 0.0 && x >= r.x && x <= r.x + r.w && y >= r.y &&
        y <= r.y + r.h) {
      return i;
    }
  }
  return -1;
}

void SessionScreen::render(cairo_t *cr, int w, int h) {
  SessionViewState vs;
  vs.focusedIdx = focusedIdx_;
  vs.hoveredIdx = hoveredIdx_;
  vs.pressedIdx = pressedIdx_;
  vs.keyboardDownIdx = keyboardDownIdx_;
  for (int i = 0; i < kActionCount; ++i) {
    vs.radii[i] = radiusAnims_[i].value();
    vs.hovers[i] = hoverAnims_.hover(i + 1);
  }
  vs.subtitlePillW = pillWAnim_.value();
  vs.downloadRunning = downloadRunning_;
  vs.packageManagerRunning = packageManagerRunning_;
  lastLayout_ = renderSessionScreen(cr, svc_, w, h, vs);
}

} // namespace lbar::session
