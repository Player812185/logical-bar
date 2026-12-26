#pragma once

#include "bar/BarState.hpp"
#include "core/Types.hpp"
#include "ui/BarPrimitives.hpp"
#include "wayland/WaylandApp.hpp"

#include <cairo/cairo.h>
#include <cstdint>

namespace lbar::session {

inline constexpr int kActionCount = 8;

struct SessionActionSpec {
  const char *id;
  const char *icon;
  const char *label;
};

struct SessionViewState {
  int focusedIdx = 0;       // 0..7, starts at 0 ("Lock")
  int hoveredIdx = -1;      // -1 or 0..7
  int pressedIdx = -1;      // mouse down button index
  int keyboardDownIdx = -1; // keyboard Enter pressed index
  double radii[kActionCount]{60, 30, 30, 30, 30, 30, 30, 30};
  double hovers[kActionCount]{};
  double subtitlePillW = 0.0; // <= 0 means auto-fit target text width
  bool downloadRunning = false;
  bool packageManagerRunning = false;
};

struct SessionLayout {
  Rect buttonRects[kActionCount]{};
  Rect subtitleRect{};
};

const SessionActionSpec *sessionActions();

SessionLayout renderSessionScreen(cairo_t *cr, const BarServices &svc,
                                  int winW, int winH,
                                  const SessionViewState &vs);

class SessionScreen {
public:
  SessionScreen(WaylandApp &wl, BarServices &svc);
  ~SessionScreen();

  void setOutput(OutputInfo *out) {
    if (output_ == out)
      return;
    output_ = out;
    if (open_ && surface_.isCreated())
      close();
  }
  void open();
  void close();
  void toggle();
  bool isOpen() const { return open_; }

  void tick(uint64_t nowMs);
  uint64_t nextWakeupMs(uint64_t nowMs) const;
  void requestRedraw();

private:
  void render(cairo_t *cr, int w, int h);
  void setFocused(int nextIdx);
  void closeAllWindows();
  void triggerAction(int idx);
  int hitAction(double x, double y) const;
  OutputInfo *resolveFocusedOutput() const;
  double measureSubtitleTargetW(int idx) const;

  WaylandApp &wl_;
  BarServices &svc_;
  OutputInfo *output_ = nullptr;
  LayerSurface surface_;

  bool open_ = false;
  uint64_t openGen_ = 0;
  int focusedIdx_ = 0;
  int hoveredIdx_ = -1;
  int pressedIdx_ = -1;
  int keyboardDownIdx_ = -1;
  bool downloadRunning_ = false;
  bool packageManagerRunning_ = false;

  SpringValue radiusAnims_[kActionCount]{
      SpringValue{60.0}, SpringValue{30.0}, SpringValue{30.0},
      SpringValue{30.0}, SpringValue{30.0}, SpringValue{30.0},
      SpringValue{30.0}, SpringValue{30.0}};
  ui::HoverAnimSet hoverAnims_;
  SpringValue pillWAnim_{0.0};
  SessionLayout lastLayout_{};
};

} // namespace lbar::session
