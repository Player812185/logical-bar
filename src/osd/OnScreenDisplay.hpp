#pragma once

#include "bar/BarState.hpp"
#include "core/Types.hpp"
#include "wayland/WaylandApp.hpp"

#include <cairo/cairo.h>
#include <cstdint>
#include <string>

namespace lbar::osd {

enum class OsdKind { Volume, Brightness, Gamma };

struct OsdViewState {
  OsdKind kind = OsdKind::Volume;
  double value = 0.0;
  double displayValue = 0.0;
  double from = 0.0;
  bool muted = false;
  bool tempActive = false;
  double openFrac = 1.0;
  std::string protectionMessage;
  double openSpatial = 1.0;
};

void renderOsd(cairo_t *cr, const BarServices &svc, int winW, int winH,
               const OsdViewState &vs);

class OnScreenDisplay {
public:
  OnScreenDisplay(WaylandApp &wl, BarServices &svc);
  ~OnScreenDisplay();

  void setOutput(OutputInfo *out) {
    if (output_ == out)
      return;
    output_ = out;
    if (surface_.isCreated())
      hideImmediate();
  }
  void show(OsdKind kind, const std::string &protectionMsg = "");
  void hide();
  void hideImmediate();
  void applyConfig();
  bool isVisible() const { return surface_.isCreated(); }

  void tick(uint64_t nowMs);
  uint64_t nextWakeupMs(uint64_t nowMs) const;
  void requestRedraw();

private:
  void syncTargetFromServices(bool snapValue);
  void render(cairo_t *cr, int w, int h);

  WaylandApp &wl_;
  BarServices &svc_;
  OutputInfo *output_ = nullptr;
  LayerSurface surface_;

  OsdViewState vs_{};
  SpringValue openAnim_{1.0};
  SpringValue displayValueAnim_{0.0};
  bool showing_ = false;
  bool lastBottom_ = false;
  int lastCornerStyle_ = -1;
  bool lastBarOpen_ = true;
  uint64_t hideAtMs_ = 0;
};

} // namespace lbar::osd
