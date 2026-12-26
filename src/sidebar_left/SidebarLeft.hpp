#pragma once

#include "bar/BarState.hpp"
#include "sidebar_left/SidebarLeftRender.hpp"
#include "wayland/WaylandApp.hpp"

#include <cstdint>
#include <functional>

namespace lbar::sl {

class SidebarLeft {
public:
  SidebarLeft(WaylandApp &wl, BarServices &svc);
  ~SidebarLeft();

  void setOutput(OutputInfo *out) {
    if (output_ == out)
      return;
    output_ = out;
    if (open_ && !vs_.detached && layerSurface_.isCreated())
      close();
  }
  void open();
  void close();
  void toggle();
  void toggleDetach();
  void toggleExtend();
  void togglePin();
  void applyConfig();
  bool isOpen() const { return open_; }

  void tick(double nowMs);
  uint64_t nextWakeupMs(uint64_t nowMs) const;
  void requestRedraw();

  SidebarLeftViewState &viewState() { return vs_; }
  std::function<void()> onStateChanged;

private:
  void bindCallbacks(WaylandSurfaceBase &surf);
  void createAttached();
  void createDetached();
  void destroyActiveSurfaces();
  void computeBarMargins(int32_t &outTop, int32_t &outBottom,
                         int32_t &outExclusiveZone) const;
  void updateLayerGeometry();
  void updateInputRect(bool allowCommit = true);
  void switchTab(int nextTab);
  void setLangDialogOpen(bool show, bool isTarget = false);
  void render(cairo_t *cr, int w, int h);
  void handleMotion(double x, double y);
  void handleLeave();
  void handleButton(uint32_t btn, bool pressed, double x, double y);
  void handleAxis(double dx, double dy);
  void handleKey(uint32_t keysym, uint32_t mods, const std::string &utf8);

  WaylandApp &wl_;
  BarServices &svc_;
  OutputInfo *output_ = nullptr;
  LayerSurface layerSurface_;
  XdgWindow xdgWindow_;
  SidebarLeftViewState vs_{};

  SpringValue widthAnim_{460.0};
  SpringValue tabLeft1_{0.0};
  SpringValue tabLeft2_{0.0};
  SpringValue tabRight1_{0.0};
  SpringValue tabRight2_{0.0};
  SpringValue langDialogAnim_{0.0};
  SpringValue langScrollAnim_{0.0};
  SpringValue targetLangAnim_{1.0};
  SpringValue sourceLangAnim_{1.0};
  bool tabIndInit_ = false;
  int lastTabIdx_ = -1;

  bool open_ = false;
  double lastTickMs_ = 0.0;
  double pointerX_ = 0.0;
  double pointerY_ = 0.0;
  int lastHoverAnimId_ = 0;
};

} // namespace lbar::sl
