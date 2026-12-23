#include "sidebar_left/SidebarLeft.hpp"

#include "wayland/WlrLayerShellProtocol.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <linux/input-event-codes.h>
#include <xkbcommon/xkbcommon-keysyms.h>

namespace lbar::sl {

namespace {
constexpr int32_t kWidthNormal = 460;
constexpr int32_t kWidthExtended = 750;
constexpr int32_t kElevationMargin = 10;
constexpr double kCardInsetEdge = 8.0;
constexpr double kCardInsetRight = 10.0;
} // namespace

SidebarLeft::SidebarLeft(WaylandApp &wl, BarServices &svc)
    : wl_(wl), svc_(svc), layerSurface_(wl), xdgWindow_(wl) {
  widthAnim_.setImmediate(kWidthNormal);
  bindCallbacks(layerSurface_);
  bindCallbacks(xdgWindow_);
  layerSurface_.onConfigured = [this](int, int) {
    if (open_ && !vs_.detached && !vs_.pinned) {
      wl_.addDismissableSurface(layerSurface_.surface(), [this]() { close(); });
    }
    updateInputRect();
    layerSurface_.requestFrame();
  };
  xdgWindow_.onClosed = [this]() { close(); };
  svc_.ai.onAssistantReply = [this]() {
    if (!open_) {
      svc_.state.leftAiPing = true;
      if (onStateChanged)
        onStateChanged();
    }
  };
}

SidebarLeft::~SidebarLeft() {
  // Callback captures `this`; don't leave it dangling in the shared service.
  svc_.ai.onAssistantReply = nullptr;
  destroyActiveSurfaces();
}

void SidebarLeft::bindCallbacks(WaylandSurfaceBase &surf) {
  surf.onRender = [this](cairo_t *cr, int w, int h) { render(cr, w, h); };
  surf.onPointerMotion = [this](double x, double y) { handleMotion(x, y); };
  surf.onPointerLeave = [this]() { handleLeave(); };
  surf.onPointerButton = [this](uint32_t btn, bool pressed, double x, double y,
                                uint32_t) {
    handleButton(btn, pressed, x, y);
  };
  surf.onPointerAxis = [this](double dx, double dy) { handleAxis(dx, dy); };
  surf.onKey = [this](uint32_t sym, uint32_t mods, const std::string &utf8) {
    handleKey(sym, mods, utf8);
  };
}

void SidebarLeft::computeBarMargins(int32_t &outTop, int32_t &outBottom,
                                    int32_t &outExclusiveZone) const {
  const auto &cfg = svc_.cfg.config();
  const auto &ap = svc_.cfg.appearance();
  int32_t targetW = vs_.extended ? kWidthExtended : kWidthNormal;
  int32_t rawMargin = ap.sizes.panelMarginFromBar(
      svc_.state.barOpen, cfg.cornerStyle, kCardInsetEdge);
  if (vs_.pinned) {
    outExclusiveZone = targetW;
    int32_t barExZone = ap.sizes.barActiveExclusiveZone(
        svc_.state.barOpen, cfg.cornerStyle, cfg.autoHideEnable,
        cfg.autoHidePushWindows, true);
    int32_t m = std::max<int32_t>(0, rawMargin - barExZone);
    outTop = cfg.bottom ? 0 : m;
    outBottom = cfg.bottom ? m : 0;
  } else {
    outExclusiveZone = -1;
    outTop = cfg.bottom ? 0 : rawMargin;
    outBottom = cfg.bottom ? rawMargin : 0;
  }
}

void SidebarLeft::createAttached() {
  if (!output_ && !wl_.outputs().empty())
    output_ = wl_.outputs().front().get();
  if (!output_)
    return;
  int32_t targetW = vs_.extended ? kWidthExtended : kWidthNormal;
  widthAnim_.setImmediate(targetW);
  vs_.cardWidthPx = targetW;
  vs_.slideOffsetX = 0.0;
  int32_t top = 0, bottom = 0, exZone = -1;
  computeBarMargins(top, bottom, exZone);
  // Keep surface wide enough for smooth Ctrl+O expand animation and clip hits via input region.
  // Match Hyprland layer rule namespace "quickshell:sidebarLeft" for native slide left.
  uint32_t anchor = ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP |
                    ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
                    ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM;
  layerSurface_.create(output_->output, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY,
                       anchor, kWidthExtended + kElevationMargin, 0,
                       "quickshell:sidebarLeft",
                       ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_ON_DEMAND,
                       exZone, top, 0, bottom, 0);
}

void SidebarLeft::createDetached() {
  int32_t w = vs_.extended ? kWidthExtended : kWidthNormal;
  xdgWindow_.create(w, 860, "logical-bar AI & Translator",
                    "logical-bar-sidebar-left", 380, 460);
  vs_.slideOffsetX = 0.0;
  vs_.cardWidthPx = w;
}

void SidebarLeft::destroyActiveSurfaces() {
  if (layerSurface_.surface())
    wl_.removeDismissableSurface(layerSurface_.surface());
  layerSurface_.destroy();
  xdgWindow_.destroy();
}

void SidebarLeft::updateLayerGeometry() {
  if (!layerSurface_.isCreated())
    return;
  int32_t top = 0, bottom = 0, exZone = -1;
  computeBarMargins(top, bottom, exZone);
  layerSurface_.setExclusiveZone(exZone);
  layerSurface_.setMargins(top, 0, bottom, 0);
  updateInputRect();
  layerSurface_.commitState();
  requestRedraw();
}

void SidebarLeft::applyConfig() {
  if (!open_)
    return;
  if (!vs_.detached && layerSurface_.isCreated())
    updateLayerGeometry();
  else
    requestRedraw();
}

void SidebarLeft::updateInputRect() {
  if (vs_.detached || !layerSurface_.isCreated())
    return;
  int32_t h = layerSurface_.height();
  if (h <= 0)
    return;
  double rightEdge = (vs_.cardRect.w > 1.0)
                         ? (vs_.cardRect.x + vs_.cardRect.w + kCardInsetRight)
                         : widthAnim_.value();
  int32_t w = static_cast<int32_t>(std::ceil(std::clamp(
      rightEdge, 100.0, static_cast<double>(kWidthExtended + kElevationMargin))));
  if (layerSurface_.setInputRect(0, 0, w, h))
    layerSurface_.commitState();
}

void SidebarLeft::switchTab(int nextTab) {
  if (vs_.tabs.empty())
    return;
  nextTab =
      std::clamp(nextTab, 0, static_cast<int>(vs_.tabs.size()) - 1);
  if (nextTab == vs_.activeTabIndex)
    return;
  vs_.activeTabIndex = nextTab;
  setLangDialogOpen(false);
  uint64_t now = steadyNowMs();
  if (nextTab < static_cast<int>(vs_.lastTabRects.size())) {
    double relLeft = vs_.lastTabRects[nextTab].x - vs_.lastToolbarBarRect.x;
    double relRight = relLeft + vs_.lastTabRects[nextTab].w;
    tabLeft1_.animateTo(relLeft, motion::pixelSpatialFast(), now);
    tabLeft2_.animateTo(relLeft, motion::pixelSpatialDefault(), now);
    tabRight1_.animateTo(relRight, motion::pixelSpatialFast(), now);
    tabRight2_.animateTo(relRight, motion::pixelSpatialDefault(), now);
    vs_.hasTabIndicator = true;
    lastTabIdx_ = nextTab;
  }
  requestRedraw();
}

void SidebarLeft::setLangDialogOpen(bool show, bool isTarget) {
  uint64_t now = steadyNowMs();
  if (show) {
    vs_.langDialogIsTarget = isTarget;
    vs_.showLangDialog = true;
    langScrollAnim_.setImmediate(0.0);
    vs_.langScrollY = 0.0;
    vs_.langDialogAnimating = true;
    langDialogAnim_.animateTo(1.0, motion::spatialDefault(), now);
  } else {
    vs_.showLangDialog = false;
    vs_.langDialogAnimating = true;
    langDialogAnim_.animateTo(0.0, motion::spatialDefault(), now);
  }
}

void SidebarLeft::open() {
  if (open_)
    return;
  open_ = true;
  svc_.state.sidebarLeftOpen = true;
  svc_.state.leftAiPing = false;
  vs_.slideOffsetX = 0.0;
  vs_.hoverAnims.clear();
  vs_.langDialogAnimating = true;
  vs_.statusScrollAnimating = true;
  langDialogAnim_.setImmediate(vs_.showLangDialog ? 1.0 : 0.0);
  vs_.langDialogFrac = langDialogAnim_.value();
  statusTargetScrolled_ = (vs_.aiScrollY > 2.0);
  statusScrollAnim_.setImmediate(statusTargetScrolled_ ? 1.0 : 0.0);
  vs_.statusScrollFrac = statusScrollAnim_.value();
  aiScrollAnim_.setImmediate(vs_.aiScrollY);
  langScrollAnim_.setImmediate(vs_.langScrollY);
  tabIndInit_ = false;

  if (vs_.detached) {
    if (!xdgWindow_.isCreated())
      createDetached();
  } else {
    if (!layerSurface_.isCreated()) {
      createAttached();
    } else if (!vs_.pinned) {
      wl_.addDismissableSurface(layerSurface_.surface(), [this]() { close(); });
    }
  }
  requestRedraw();
  if (onStateChanged)
    onStateChanged();
}

void SidebarLeft::close() {
  if (!open_)
    return;
  open_ = false;
  svc_.state.sidebarLeftOpen = false;
  vs_.showLangDialog = false;
  vs_.hoverAnims.clear();
  langDialogAnim_.setImmediate(0.0);
  vs_.langDialogFrac = 0.0;
  if (vs_.detached) {
    xdgWindow_.destroy();
  } else {
    // Destroy immediately so Hyprland plays native slide left exit animation
    if (layerSurface_.surface())
      wl_.removeDismissableSurface(layerSurface_.surface());
    layerSurface_.destroy();
  }
  if (onStateChanged)
    onStateChanged();
}

void SidebarLeft::toggle() {
  if (open_)
    close();
  else
    open();
}

void SidebarLeft::toggleDetach() {
  vs_.detached = !vs_.detached;
  tabIndInit_ = false;
  if (!open_)
    return;
  if (vs_.detached) {
    if (layerSurface_.surface())
      wl_.removeDismissableSurface(layerSurface_.surface());
    layerSurface_.destroy();
    createDetached();
  } else {
    xdgWindow_.destroy();
    createAttached();
  }
  requestRedraw();
}

void SidebarLeft::toggleExtend() {
  vs_.extended = !vs_.extended;
  int32_t targetW = vs_.extended ? kWidthExtended : kWidthNormal;
  widthAnim_.animateTo(targetW, motion::pixelSpatialDefault(), steadyNowMs());
  if (!vs_.detached && layerSurface_.isCreated())
    updateLayerGeometry();
  else
    requestRedraw();
}

void SidebarLeft::togglePin() {
  vs_.pinned = !vs_.pinned;
  if (!vs_.detached && layerSurface_.isCreated()) {
    if (vs_.pinned)
      wl_.removeDismissableSurface(layerSurface_.surface());
    else if (open_)
      wl_.addDismissableSurface(layerSurface_.surface(), [this]() { close(); });
    updateLayerGeometry();
  }
}

void SidebarLeft::tick(uint64_t nowMs) {
  if (!open_)
    return;
  bool dirty = false;

  if (!vs_.detached && layerSurface_.isCreated()) {
    if (widthAnim_.update(nowMs))
      dirty = true;
    vs_.cardWidthPx = widthAnim_.value();
  }

  // Trailing tab indicator bounds (relative to toolbar inner rect so width anim stays locked)
  if (!vs_.lastTabRects.empty() &&
      vs_.activeTabIndex < static_cast<int>(vs_.lastTabRects.size())) {
    double targetLeft =
        vs_.lastTabRects[vs_.activeTabIndex].x - vs_.lastToolbarBarRect.x;
    double targetRight = targetLeft + vs_.lastTabRects[vs_.activeTabIndex].w;
    if (!tabIndInit_ || lastTabIdx_ != vs_.activeTabIndex) {
      if (!tabIndInit_) {
        tabLeft1_.setImmediate(targetLeft);
        tabLeft2_.setImmediate(targetLeft);
        tabRight1_.setImmediate(targetRight);
        tabRight2_.setImmediate(targetRight);
        tabIndInit_ = true;
        dirty = true;
      } else {
        tabLeft1_.animateTo(targetLeft, motion::pixelSpatialFast(), nowMs);
        tabLeft2_.animateTo(targetLeft, motion::pixelSpatialDefault(), nowMs);
        tabRight1_.animateTo(targetRight, motion::pixelSpatialFast(), nowMs);
        tabRight2_.animateTo(targetRight, motion::pixelSpatialDefault(), nowMs);
        dirty = true;
      }
      lastTabIdx_ = vs_.activeTabIndex;
    }
    if (tabLeft1_.update(nowMs))
      dirty = true;
    if (tabLeft2_.update(nowMs))
      dirty = true;
    if (tabRight1_.update(nowMs))
      dirty = true;
    if (tabRight2_.update(nowMs))
      dirty = true;
    double x = std::min(tabLeft1_.value(), tabLeft2_.value());
    double w = std::max(tabRight1_.value(), tabRight2_.value()) - x;
    vs_.hasTabIndicator = true;
    vs_.tabIndicatorRelX = x;
    vs_.tabIndicatorW = std::max(1.0, w);
  }

  if (langDialogAnim_.update(nowMs))
    dirty = true;
  vs_.langDialogAnimating = true;
  vs_.langDialogFrac = std::clamp(langDialogAnim_.value(), 0.0, 1.06);

  if (aiScrollAnim_.update(nowMs)) {
    vs_.aiScrollY = std::clamp(aiScrollAnim_.value(), 0.0, vs_.aiMaxScroll);
    dirty = true;
  }
  if (langScrollAnim_.update(nowMs)) {
    vs_.langScrollY =
        std::clamp(langScrollAnim_.value(), 0.0, vs_.langMaxScroll);
    dirty = true;
  }
  if (targetLangAnim_.update(nowMs))
    dirty = true;
  if (sourceLangAnim_.update(nowMs))
    dirty = true;
  vs_.targetLangSwitchFrac = std::clamp(targetLangAnim_.value(), 0.0, 1.0);
  vs_.sourceLangSwitchFrac = std::clamp(sourceLangAnim_.value(), 0.0, 1.0);

  bool scrolled = (vs_.aiScrollY > 2.0);
  if (scrolled != statusTargetScrolled_) {
    statusTargetScrolled_ = scrolled;
    statusScrollAnim_.animateTo(scrolled ? 1.0 : 0.0,
                                motion::effectsDefault(), nowMs);
    dirty = true;
  }
  if (statusScrollAnim_.update(nowMs))
    dirty = true;
  vs_.statusScrollAnimating = true;
  vs_.statusScrollFrac = std::clamp(statusScrollAnim_.value(), 0.0, 1.0);

  if (vs_.hoverAnims.tick(nowMs, open_))
    dirty = true;

  if (dirty) {
    requestRedraw();
    updateInputRect();
  }
}

uint64_t SidebarLeft::nextWakeupMs(uint64_t) const {
  if (!open_)
    return std::numeric_limits<uint64_t>::max();
  if ((!vs_.detached && widthAnim_.running()) || tabLeft1_.running() ||
      tabLeft2_.running() || tabRight1_.running() || tabRight2_.running() ||
      langDialogAnim_.running() || statusScrollAnim_.running() ||
      aiScrollAnim_.running() || langScrollAnim_.running() ||
      targetLangAnim_.running() || sourceLangAnim_.running() ||
      vs_.hoverAnims.running()) {
    bool pending =
        vs_.detached ? xdgWindow_.isFramePending() : layerSurface_.isFramePending();
    return pending ? 50 : 0;
  }
  return std::numeric_limits<uint64_t>::max();
}

void SidebarLeft::requestRedraw() {
  if (vs_.detached && xdgWindow_.isCreated())
    xdgWindow_.requestFrame();
  else if (!vs_.detached && layerSurface_.isCreated())
    layerSurface_.requestFrame();
}

void SidebarLeft::render(cairo_t *cr, int w, int h) {
  renderSidebarLeft(cr, svc_, w, h, vs_, steadyNowMs());
  if (!tabIndInit_ && !vs_.lastTabRects.empty() &&
      vs_.activeTabIndex < static_cast<int>(vs_.lastTabRects.size())) {
    double left =
        vs_.lastTabRects[vs_.activeTabIndex].x - vs_.lastToolbarBarRect.x;
    double right = left + vs_.lastTabRects[vs_.activeTabIndex].w;
    tabLeft1_.setImmediate(left);
    tabLeft2_.setImmediate(left);
    tabRight1_.setImmediate(right);
    tabRight2_.setImmediate(right);
    vs_.hasTabIndicator = true;
    vs_.tabIndicatorRelX = left;
    vs_.tabIndicatorW = right - left;
    tabIndInit_ = true;
    lastTabIdx_ = vs_.activeTabIndex;
  }
  updateInputRect();
}

void SidebarLeft::acceptAiSuggestion() {
  auto sugs = svc_.ai.suggestionsFor(vs_.aiInput.text());
  if (sugs.empty())
    return;
  int idx =
      std::clamp(vs_.selectedSuggestion, 0, static_cast<int>(sugs.size()) - 1);
  vs_.aiInput.setText(sugs[idx].name + " ", true);
  requestRedraw();
}

void SidebarLeft::submitAiInput() {
  std::string txt = vs_.aiInput.text();
  if (trimCopy(txt).empty())
    return;
  vs_.aiInput.clear();
  svc_.ai.handleInput(txt, &svc_.cfg);
  vs_.aiScrollY = 1e9; // clamp to bottom on render
  aiScrollAnim_.setImmediate(vs_.aiScrollY);
  requestRedraw();
}

void SidebarLeft::handleMotion(double x, double y) {
  pointerX_ = x;
  pointerY_ = y;
  auto hit = hitTestSidebarLeft(vs_, x, y);
  uint64_t now = steadyNowMs();
  vs_.hoverAnims.setHovered(hit.animId, now);
  bool changed = (hit.animId != lastHoverAnimId_);
  lastHoverAnimId_ = hit.animId;
  if (hit.kind == SlHitKind::AiSuggestion && hit.index >= 0 &&
      hit.index != vs_.selectedSuggestion) {
    vs_.selectedSuggestion = hit.index;
    changed = true;
  }
  if (hit.kind == SlHitKind::AiInput || hit.kind == SlHitKind::TransInput)
    wl_.setCursor(CursorKind::IBeam);
  else if (hit.kind != SlHitKind::None && hit.kind != SlHitKind::Card &&
           hit.kind != SlHitKind::LangDialogScrim)
    wl_.setCursor(CursorKind::Pointer);
  else
    wl_.setCursor(CursorKind::Default);
  // Hover animations are driven by tick(); only redraw when state changed.
  if (changed)
    requestRedraw();
}

void SidebarLeft::handleLeave() {
  lastHoverAnimId_ = 0;
  vs_.hoverAnims.onPointerLeave(steadyNowMs());
  wl_.setCursor(CursorKind::Default);
  requestRedraw();
}

void SidebarLeft::handleButton(uint32_t btn, bool pressed, double x, double y) {
  if (btn != BTN_LEFT)
    return;
  uint64_t now = steadyNowMs();
  if (!pressed) {
    vs_.hoverAnims.setPressed(0, false, now);
    requestRedraw();
    return;
  }
  auto hit = hitTestSidebarLeft(vs_, x, y);
  vs_.hoverAnims.setPressed(hit.animId, true, now);
  switch (hit.kind) {
  case SlHitKind::TopTab:
    switchTab(hit.index);
    break;
  case SlHitKind::AiInput:
    vs_.focusAiInput = true;
    break;
  case SlHitKind::TransInput:
    vs_.focusAiInput = false;
    break;
  case SlHitKind::AiSend:
    submitAiInput();
    break;
  case SlHitKind::AiCmdSlash:
    vs_.aiInput.setText("/", true);
    vs_.focusAiInput = true;
    requestRedraw();
    break;
  case SlHitKind::AiCmdClear:
    vs_.aiInput.clear();
    svc_.ai.clearMessages();
    vs_.mdCache.clear();
    vs_.aiScrollY = 0.0;
    aiScrollAnim_.setImmediate(0.0);
    requestRedraw();
    break;
  case SlHitKind::AiSuggestion:
    vs_.aiInput.setText(hit.strData + " ", true);
    vs_.focusAiInput = true;
    requestRedraw();
    break;
  case SlHitKind::AiAttachRemove:
    svc_.ai.attachFile("");
    requestRedraw();
    break;
  case SlHitKind::AiMsgRegen:
    svc_.ai.regenerate(hit.index);
    requestRedraw();
    break;
  case SlHitKind::AiMsgCopy:
    for (const auto &m : svc_.ai.messages()) {
      if (m.id == hit.index) {
        WaylandApp::setClipboardText(m.content);
        break;
      }
    }
    break;
  case SlHitKind::AiMsgToggleMd:
    svc_.ai.toggleMessageMarkdown(hit.index);
    requestRedraw();
    break;
  case SlHitKind::AiMsgDelete:
    svc_.ai.removeMessage(hit.index);
    vs_.mdCache.erase(hit.index);
    requestRedraw();
    break;
  case SlHitKind::AiMsgThinkToggle:
    svc_.ai.toggleMessageThink(hit.index);
    requestRedraw();
    break;
  case SlHitKind::TransTargetBtn:
    setLangDialogOpen(true, true);
    requestRedraw();
    break;
  case SlHitKind::TransSourceBtn:
    setLangDialogOpen(true, false);
    requestRedraw();
    break;
  case SlHitKind::TransCopy:
    if (!svc_.translator.translatedText().empty())
      WaylandApp::setClipboardText(svc_.translator.translatedText());
    break;
  case SlHitKind::TransSearch:
    if (!svc_.translator.translatedText().empty()) {
      std::string url = svc_.cfg.config().searchEngineBaseUrl +
                        svc_.translator.translatedText();
      svc_.runner.spawnDetached({"xdg-open", url});
    }
    break;
  case SlHitKind::TransPaste: {
    std::string clip = WaylandApp::getClipboardText();
    vs_.transInput.setText(clip, true);
    svc_.translator.setInputText(clip, now);
    requestRedraw();
    break;
  }
  case SlHitKind::TransClear:
    vs_.transInput.clear();
    svc_.translator.setInputText("", now);
    requestRedraw();
    break;
  case SlHitKind::LangDialogScrim:
  case SlHitKind::LangDialogCancel:
    setLangDialogOpen(false);
    requestRedraw();
    break;
  case SlHitKind::LangDialogItem:
    if (vs_.langDialogIsTarget) {
      if (svc_.translator.targetLanguage() != hit.strData) {
        vs_.prevTargetLang = svc_.translator.targetLanguage();
        targetLangAnim_.setImmediate(0.0);
        targetLangAnim_.animateTo(1.0, motion::spatialFast(), now);
      }
      svc_.translator.setTargetLanguage(hit.strData, &svc_.cfg);
    } else {
      if (svc_.translator.sourceLanguage() != hit.strData) {
        vs_.prevSourceLang = svc_.translator.sourceLanguage();
        sourceLangAnim_.setImmediate(0.0);
        sourceLangAnim_.animateTo(1.0, motion::spatialFast(), now);
      }
      svc_.translator.setSourceLanguage(hit.strData, &svc_.cfg);
    }
    setLangDialogOpen(false);
    requestRedraw();
    break;
  default:
    break;
  }
}

void SidebarLeft::handleAxis(double, double dy) {
  double step = dy * 2.6;
  uint64_t now = steadyNowMs();
  if (vs_.showLangDialog && vs_.langListRect.contains(pointerX_, pointerY_)) {
    double target =
        std::clamp(langScrollAnim_.target() + step, 0.0, vs_.langMaxScroll);
    langScrollAnim_.animateTo(target, motion::pixelSmooth(), now);
    requestRedraw();
    return;
  }
  if (vs_.aiListRect.contains(pointerX_, pointerY_)) {
    double target =
        std::clamp(aiScrollAnim_.target() + step, 0.0, vs_.aiMaxScroll);
    aiScrollAnim_.animateTo(target, motion::pixelSmooth(), now);
    requestRedraw();
  }
}

void SidebarLeft::handleKey(uint32_t keysym, uint32_t mods,
                            const std::string &utf8) {
  if (keysym == XKB_KEY_Escape) {
    if (vs_.showLangDialog) {
      setLangDialogOpen(false);
      requestRedraw();
    } else if (!svc_.ai.pendingFilePath().empty()) {
      svc_.ai.attachFile("");
      requestRedraw();
    } else {
      close();
    }
    return;
  }

  if (mods & kModCtrl) {
    if ((mods & kModShift) && (keysym == XKB_KEY_O || keysym == XKB_KEY_o)) {
      svc_.ai.clearMessages();
      vs_.mdCache.clear();
      vs_.aiScrollY = 0.0;
      aiScrollAnim_.setImmediate(0.0);
      requestRedraw();
      return;
    }
    if (keysym == XKB_KEY_o || keysym == XKB_KEY_O) {
      toggleExtend();
      return;
    }
    if (keysym == XKB_KEY_d || keysym == XKB_KEY_D) {
      toggleDetach();
      return;
    }
    if (keysym == XKB_KEY_p || keysym == XKB_KEY_P) {
      togglePin();
      return;
    }
    if (keysym == XKB_KEY_Page_Down || keysym == XKB_KEY_Page_Up) {
      if (!vs_.tabs.empty()) {
        int d = (keysym == XKB_KEY_Page_Down) ? 1 : -1;
        switchTab(vs_.activeTabIndex + d);
      }
      return;
    }
  }

  if (vs_.tabs.empty() || vs_.activeTabIndex < 0 ||
      vs_.activeTabIndex >= static_cast<int>(vs_.tabs.size()))
    return;
  SlTabKind cur = vs_.tabs[vs_.activeTabIndex];
  if (cur == SlTabKind::Intelligence) {
    auto sugs = svc_.ai.suggestionsFor(vs_.aiInput.text());
    if (!sugs.empty() && keysym == XKB_KEY_Tab) {
      acceptAiSuggestion();
      return;
    }
    if (!sugs.empty() && (keysym == XKB_KEY_Up || keysym == XKB_KEY_Down)) {
      int d = (keysym == XKB_KEY_Down) ? 1 : -1;
      vs_.selectedSuggestion =
          std::clamp(vs_.selectedSuggestion + d, 0,
                     static_cast<int>(sugs.size()) - 1);
      requestRedraw();
      return;
    }
    if ((keysym == XKB_KEY_Return || keysym == XKB_KEY_KP_Enter) &&
        !(mods & kModShift)) {
      submitAiInput();
      return;
    }
    if (keysym == XKB_KEY_Page_Up || keysym == XKB_KEY_Page_Down) {
      double d = (keysym == XKB_KEY_Page_Down ? 1.0 : -1.0) *
                 (vs_.aiListRect.h * 0.5);
      double target =
          std::clamp(aiScrollAnim_.target() + d, 0.0, vs_.aiMaxScroll);
      aiScrollAnim_.animateTo(target, motion::pixelSmooth(), steadyNowMs());
      requestRedraw();
      return;
    }
    if (vs_.aiInput.handleKey(keysym, mods, utf8, true, steadyNowMs()))
      requestRedraw();
  } else if (cur == SlTabKind::Translator) {
    if (vs_.transInput.handleKey(keysym, mods, utf8, true, steadyNowMs())) {
      svc_.translator.setInputText(vs_.transInput.text(), steadyNowMs());
      requestRedraw();
    }
  }
}

} // namespace lbar::sl
