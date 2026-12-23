#include "osd/OnScreenDisplay.hpp"

#include "ui/BarPrimitives.hpp"
#include "wayland/WlrLayerShellProtocol.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace lbar::osd {

namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr int32_t kOsdWidth = 180;
constexpr int32_t kElevationMargin = 10;
constexpr int32_t kPillHeight = 56;
constexpr int32_t kSurfaceW = kOsdWidth + kElevationMargin * 2;
constexpr int32_t kSurfaceH = kPillHeight + kElevationMargin * 2;
} // namespace

void renderOsd(cairo_t *cr, const BarServices &svc, int winW, int winH,
               const OsdViewState &vs) {
  double open = std::clamp(vs.openFrac, 0.0, 1.0);
  if (open <= 0.005)
    return;

  const auto &cfg = svc.cfg.config();
  const auto &ap = svc.cfg.appearance();

  cairo_save(cr);
  double slideY = (1.0 - vs.openSpatial) * (cfg.bottom ? 8.0 : -8.0);
  cairo_translate(cr, 0.0, slideY);
  if (open < 0.999)
    cairo_push_group(cr);

  double pillW = std::min(static_cast<double>(kOsdWidth),
                          std::max(120.0, static_cast<double>(winW) -
                                              kElevationMargin * 2.0));
  double pillH = std::min(static_cast<double>(kPillHeight),
                          std::max(40.0, static_cast<double>(winH) -
                                             kElevationMargin * 2.0));
  double px = (static_cast<double>(winW) - pillW) * 0.5;
  double py = (static_cast<double>(winH) - pillH) * 0.5;
  double rad = pillH * 0.5;

  lui::drawSoftShadow(cr, px, py, pillW, pillH, rad, ap.colors.colShadow, 10.0,
                      2.0);
  lui::drawRoundedRect(cr, px, py, pillW, pillH, rad, ap.colors.colLayer0,
                       ap.colors.colLayer0Border, 1.0);

  // Left icon box (30x30 with leftPad=10)
  double iconBoxX = px + 10.0;
  double iconBoxY = py + (pillH - 30.0) * 0.5;
  double icx = iconBoxX + 15.0;
  double icy = iconBoxY + 15.0;

  double dispVal = std::clamp(vs.displayValue, -0.08, 1.08);
  std::string iconName;
  std::string label;
  double iconSize = 26.0;
  double rotRad = 0.0;
  if (vs.kind == OsdKind::Brightness) {
    iconName = vs.tempActive ? "routine" : "light_mode";
    label = "Brightness";
    iconSize = 20.0 + 10.0 * dispVal;
    rotRad = kPi * dispVal;
  } else if (vs.kind == OsdKind::Gamma) {
    iconName = "wb_twilight";
    label = "Gamma";
    iconSize = 28.0;
  } else {
    iconName = vs.muted ? "volume_off" : "volume_up";
    label = "Volume";
    iconSize = 28.0;
  }
  ui::drawSymbol(cr, iconName, iconSize, ap.colors.colOnLayer0, icx, icy, 0.0,
                 -1, rotRad);

  // Right column (spacing=10 from icon, rightPad=20)
  double colX = iconBoxX + 30.0 + 10.0;
  double colW = std::max(40.0, (px + pillW - 20.0) - colX);
  double barH = 4.0;
  double textH = 18.0;
  double gapY = 5.0;
  double colTop = py + (pillH - (textH + gapY + barH)) * 0.5;

  // Name left, integer value right (aligned with bar curve inset barH/2)
  std::string valStr =
      std::to_string(static_cast<int>(std::round(std::clamp(vs.value, 0.0, 1.5) * 100.0)));
  ui::UiTextOptions nopts;
  nopts.family = ap.fontFamily.main;
  nopts.sizePx = ap.fontSize.small;
  nopts.weight = 450;
  nopts.align = ui::Align::Left;
  nopts.elideRight = true;
  ui::drawUiText(cr, label, ap.colors.colOnLayer0,
                 Rect{colX + 2.0, colTop, std::max(10.0, colW - 34.0), textH},
                 nopts);
  nopts.align = ui::Align::Right;
  nopts.elideRight = false;
  ui::drawUiText(cr, valStr, ap.colors.colOnLayer0,
                 Rect{colX + colW - 34.0, colTop, 32.0, textH}, nopts);

  // StyledProgressBar (4px tall, 4px gap, 4x4 stop dot)
  double barY = colTop + textH + gapY;
  double denom = std::max(0.01, 1.0 - vs.from);
  double norm = std::clamp((vs.displayValue - vs.from) / denom, 0.0, 1.0);
  double barGap = 4.0;
  double fillW = norm * colW;
  if (fillW > 0.5) {
    lui::drawRoundedRect(cr, colX, barY, fillW, barH, barH * 0.5,
                         ap.colors.colPrimary);
  }
  double trackW = (1.0 - norm) * colW - barGap;
  if (trackW > 0.5) {
    lui::drawRoundedRect(cr, colX + colW - trackW, barY, trackW, barH,
                         barH * 0.5, ap.m3.m3secondaryContainer);
  }
  lui::drawRoundedRect(cr, colX + colW - barGap, barY, barGap, barH,
                       barH * 0.5, ap.colors.colPrimary);

  if (open < 0.999) {
    cairo_pop_group_to_source(cr);
    cairo_paint_with_alpha(cr, open);
  }
  cairo_restore(cr);
}

OnScreenDisplay::OnScreenDisplay(WaylandApp &wl, BarServices &svc)
    : wl_(wl), svc_(svc), surface_(wl) {
  surface_.onRender = [this](cairo_t *cr, int w, int h) { render(cr, w, h); };
  surface_.onPointerEnter = [this](double, double) { hide(); };
  surface_.onConfigured = [this](int, int) { surface_.requestFrame(); };
}

OnScreenDisplay::~OnScreenDisplay() { surface_.destroy(); }

void OnScreenDisplay::syncTargetFromServices(bool snapValue) {
  double val = 0.0;
  double from = 0.0;
  bool muted = false;
  bool tempActive = svc_.brightness.state().tempActive;
  if (vs_.kind == OsdKind::Brightness) {
    val = std::clamp(svc_.brightness.state().brightness, 0.0, 1.0);
  } else if (vs_.kind == OsdKind::Gamma) {
    from = 0.20;
    val = std::clamp(svc_.brightness.state().gamma / 100.0, from, 1.0);
  } else {
    val = std::clamp(svc_.audio.state().sinkVolume, 0.0, 1.0);
    muted = svc_.audio.state().sinkMuted;
  }
  vs_.value = val;
  vs_.from = from;
  vs_.muted = muted;
  vs_.tempActive = tempActive;
  if (snapValue) {
    displayValueAnim_.setImmediate(val);
    vs_.displayValue = val;
  } else {
    displayValueAnim_.animateTo(val, motion::spatialDefault(), steadyNowMs());
  }
}

void OnScreenDisplay::applyConfig() {
  if (!surface_.isCreated())
    return;
  const auto &cfg = svc_.cfg.config();
  bool bottom = cfg.bottom;
  if (lastBottom_ == bottom && lastCornerStyle_ == cfg.cornerStyle &&
      lastBarOpen_ == svc_.state.barOpen) {
    return;
  }
  lastBottom_ = bottom;
  lastCornerStyle_ = cfg.cornerStyle;
  lastBarOpen_ = svc_.state.barOpen;
  uint32_t anchor = bottom ? ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM
                           : ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP;
  int32_t edgeMargin = svc_.cfg.appearance().sizes.panelMarginFromBar(
      svc_.state.barOpen, cfg.cornerStyle, kElevationMargin);
  surface_.setAnchor(anchor);
  surface_.setExclusiveZone(-1);
  surface_.setMargins(bottom ? 0 : edgeMargin, 0, bottom ? edgeMargin : 0, 0);
  surface_.commitState();
  requestRedraw();
}

void OnScreenDisplay::show(OsdKind kind, const std::string &protectionMsg) {
  if (!output_ && !wl_.outputs().empty())
    output_ = wl_.outputs().front().get();
  if (!output_)
    return;

  uint64_t now = steadyNowMs();
  bool kindChanged = (!showing_ || vs_.kind != kind);
  vs_.kind = kind;
  vs_.protectionMessage = protectionMsg;
  syncTargetFromServices(kindChanged);

  const auto &cfg = svc_.cfg.config();
  bool bottom = cfg.bottom;
  if (surface_.isCreated() &&
      (lastBottom_ != bottom || lastCornerStyle_ != cfg.cornerStyle ||
       lastBarOpen_ != svc_.state.barOpen)) {
    surface_.destroy();
  }
  lastBottom_ = bottom;
  lastCornerStyle_ = cfg.cornerStyle;
  lastBarOpen_ = svc_.state.barOpen;

  bool wasVisible = surface_.isCreated();
  if (!wasVisible) {
    uint32_t anchor = bottom ? ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM
                             : ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP;
    int32_t edgeMargin = svc_.cfg.appearance().sizes.panelMarginFromBar(
        svc_.state.barOpen, cfg.cornerStyle, kElevationMargin);
    surface_.create(output_->output, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, anchor,
                    kSurfaceW, kSurfaceH, "quickshell:onScreenDisplay",
                    ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE, -1,
                    bottom ? 0 : edgeMargin, 0, bottom ? edgeMargin : 0, 0);
    openAnim_.animateFromTo(0.0, 1.0, motion::spatialFast(), now);
    vs_.openFrac = 1.0;
    vs_.openSpatial = 0.0;
  }

  showing_ = true;
  vs_.openFrac = 1.0;
  hideAtMs_ = now + static_cast<uint64_t>(std::max(300, cfg.osdTimeout));
  requestRedraw();
}

void OnScreenDisplay::hide() {
  if (!showing_)
    return;
  showing_ = false;
  hideAtMs_ = 0;
  openAnim_.setImmediate(0.0);
  vs_.openFrac = 0.0;
  // Destroy immediately so Hyprland plays its native fade without crossing ignore_alpha=0.79 slowly in Cairo
  surface_.destroy();
}

void OnScreenDisplay::hideImmediate() {
  showing_ = false;
  hideAtMs_ = 0;
  openAnim_.setImmediate(0.0);
  vs_.openFrac = 0.0;
  surface_.destroy();
}

void OnScreenDisplay::tick(uint64_t nowMs) {
  if (!surface_.isCreated())
    return;

  if (showing_ && hideAtMs_ > 0 && nowMs >= hideAtMs_) {
    hide();
  }

  bool dirty = false;
  dirty |= openAnim_.update(nowMs);
  dirty |= displayValueAnim_.update(nowMs);
  vs_.openSpatial = openAnim_.value();
  vs_.openFrac = showing_ ? 1.0 : std::clamp(openAnim_.value(), 0.0, 1.0);
  vs_.displayValue = displayValueAnim_.value();

  if (!showing_ && !openAnim_.running() && vs_.openFrac < 0.01) {
    surface_.destroy();
    return;
  }

  if (dirty)
    requestRedraw();
}

uint64_t OnScreenDisplay::nextWakeupMs(uint64_t nowMs) const {
  if (!surface_.isCreated())
    return std::numeric_limits<uint64_t>::max();
  if (openAnim_.running() || displayValueAnim_.running())
    return surface_.isFramePending() ? 50 : 0;
  if (showing_ && hideAtMs_ > 0) {
    return (hideAtMs_ <= nowMs) ? 0 : (hideAtMs_ - nowMs);
  }
  return std::numeric_limits<uint64_t>::max();
}

void OnScreenDisplay::requestRedraw() {
  if (surface_.isCreated())
    surface_.requestFrame();
}

void OnScreenDisplay::render(cairo_t *cr, int w, int h) {
  renderOsd(cr, svc_, w, h, vs_);
}

} // namespace lbar::osd
