#pragma once

#include "core/Types.hpp"

#include <cairo/cairo.h>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>

struct zwlr_layer_shell_v1;
struct zwlr_layer_surface_v1;
struct xdg_wm_base;
struct xdg_surface;
struct xdg_toplevel;
struct xdg_popup;
struct xdg_positioner;
struct hyprland_focus_grab_manager_v1;
struct hyprland_focus_grab_v1;
struct wp_cursor_shape_manager_v1;
struct wp_cursor_shape_device_v1;
struct zxdg_output_manager_v1;
struct zxdg_output_v1;
struct wp_viewporter;
struct wp_viewport;
struct wp_fractional_scale_manager_v1;
struct wp_fractional_scale_v1;

namespace lbar {

enum class CursorKind { Default, Pointer, IBeam, Grabbing };

constexpr uint32_t kModShift = 1u << 0;
constexpr uint32_t kModCtrl = 1u << 1;
constexpr uint32_t kModAlt = 1u << 2;
constexpr uint32_t kModSuper = 1u << 3;

struct OutputInfo {
  uint32_t globalName = 0;
  wl_output *output = nullptr;
  zxdg_output_v1 *xdgOutput = nullptr;
  std::string name;
  int32_t x = 0;
  int32_t y = 0;
  int32_t width = 1920;
  int32_t height = 1080;
  int32_t scale = 1;
  bool done = false;
};

struct ShmSlot {
  wl_buffer *buffer = nullptr;
  void *data = nullptr;
  size_t size = 0;
  int width = 0;
  int height = 0;
  int stride = 0;
  bool busy = false;
  int dirtyX = 0;
  int dirtyY = 0;
  int dirtyW = 0;
  int dirtyH = 0;
  bool hasDirtyRect = false;
};

class WaylandApp;
struct WaylandTrampolines;

struct SurfaceCallbacks {
  std::function<void(cairo_t *, int, int)> onRender;
  std::function<void(int, int)> onConfigured;
  std::function<void()> onClosed;
  std::function<void(double, double)> onPointerEnter;
  std::function<void()> onPointerLeave;
  std::function<void(double, double)> onPointerMotion;
  std::function<void(uint32_t, bool, double, double, uint32_t)> onPointerButton;
  std::function<void(double, double)> onPointerAxis;
  std::function<void(bool)> onKeyboardFocus;
  std::function<void(uint32_t, uint32_t, const std::string &)> onKey;
};

class WaylandSurfaceBase : public SurfaceCallbacks {
public:
  explicit WaylandSurfaceBase(WaylandApp &app) : app_(app) {}
  virtual ~WaylandSurfaceBase() = default;

  wl_surface *surface() const { return surface_; }
  int width() const { return width_; }
  int height() const { return height_; }
  bool isConfigured() const { return configured_; }
  bool isFramePending() const { return framePending_; }
  bool isDirty() const { return dirty_; }
  double scaleFactor() const { return static_cast<double>(scale120_) / 120.0; }
  void requestFrame();
  void setPaintBounds(int x, int y, int w, int h);
  void clearPaintBounds();

protected:
  friend class WaylandApp;
  friend struct WaylandTrampolines;
  void initSurfaceScaling();
  void cleanupCommon();
  void drawFrame();
  ShmSlot *acquireSlot(int w, int h);
  void destroySlots();

  WaylandApp &app_;
  wl_surface *surface_ = nullptr;
  wl_callback *frameCb_ = nullptr;
  wp_viewport *viewport_ = nullptr;
  wp_fractional_scale_v1 *fracScale_ = nullptr;

  int width_ = 0;
  int height_ = 0;
  int reqWidth_ = 0;
  int reqHeight_ = 0;
  uint32_t scale120_ = 120;
  bool configured_ = false;
  bool dirty_ = false;
  bool framePending_ = false;
  bool hasPaintBounds_ = false;
  int paintX_ = 0;
  int paintY_ = 0;
  int paintW_ = 0;
  int paintH_ = 0;
  ShmSlot slots_[3]{};
};

class LayerSurface : public WaylandSurfaceBase {
public:
  explicit LayerSurface(WaylandApp &app);
  ~LayerSurface() override;

  bool create(wl_output *output, uint32_t layer, uint32_t anchor, int32_t width,
              int32_t height, const std::string &ns,
              uint32_t keyboardInteractivity = 0, int32_t exclusiveZone = 0,
              int32_t marginTop = 0, int32_t marginRight = 0,
              int32_t marginBottom = 0, int32_t marginLeft = 0);
  void destroy();
  bool isCreated() const { return layerSurface_ != nullptr; }
  wl_output *output() const { return output_; }
  zwlr_layer_surface_v1 *layerSurface() const { return layerSurface_; }

  void setSize(int32_t width, int32_t height);
  void setAnchor(uint32_t anchor);
  void setLayer(uint32_t layer);
  void setMargins(int32_t top, int32_t right, int32_t bottom, int32_t left);
  void setExclusiveZone(int32_t zone);
  void setKeyboardInteractivity(uint32_t mode);
  bool setInputRect(int32_t x, int32_t y, int32_t w, int32_t h);
  void commitState();

private:
  friend struct WaylandTrampolines;
  void handleConfigure(uint32_t serial, uint32_t w, uint32_t h);

  wl_output *output_ = nullptr;
  zwlr_layer_surface_v1 *layerSurface_ = nullptr;
  bool hasInputRect_ = false;
  int32_t lastInputX_ = 0;
  int32_t lastInputY_ = 0;
  int32_t lastInputW_ = 0;
  int32_t lastInputH_ = 0;
};

class XdgWindow : public WaylandSurfaceBase {
public:
  explicit XdgWindow(WaylandApp &app);
  ~XdgWindow() override;

  bool create(int32_t width, int32_t height, const std::string &title,
              const std::string &appId, int32_t minW = 360, int32_t minH = 400);
  void destroy();
  bool isCreated() const { return toplevel_ != nullptr; }
  void startMove(uint32_t serial);

private:
  friend struct WaylandTrampolines;
  void handleToplevelConfigure(int32_t w, int32_t h);
  void handleSurfaceConfigure(uint32_t serial);

  xdg_surface *xdgSurface_ = nullptr;
  xdg_toplevel *toplevel_ = nullptr;
  int32_t pendingW_ = 0;
  int32_t pendingH_ = 0;
};

class PopupSurface : public WaylandSurfaceBase {
public:
  explicit PopupSurface(WaylandApp &app);
  ~PopupSurface() override;

  bool create(zwlr_layer_surface_v1 *parentLayer, int32_t width, int32_t height,
              int32_t anchorX, int32_t anchorY, int32_t anchorW,
              int32_t anchorH, bool barAtBottom, int32_t offsetY,
              bool interactive, int32_t inputX, int32_t inputY,
              int32_t inputW, int32_t inputH);
  bool reposition(int32_t width, int32_t height, int32_t anchorX,
                  int32_t anchorY, int32_t anchorW, int32_t anchorH,
                  bool barAtBottom, int32_t offsetY, bool interactive,
                  int32_t inputX, int32_t inputY, int32_t inputW,
                  int32_t inputH);
  bool setInputRect(int32_t x, int32_t y, int32_t w, int32_t h);
  void commitState();
  void destroy();
  bool isCreated() const { return xdgPopup_ != nullptr; }
  zwlr_layer_surface_v1 *parentLayer() const { return parentLayer_; }

private:
  friend struct WaylandTrampolines;
  xdg_positioner *buildPositioner(int32_t width, int32_t height,
                                  int32_t anchorX, int32_t anchorY,
                                  int32_t anchorW, int32_t anchorH,
                                  bool barAtBottom, int32_t offsetY) const;
  void handlePopupConfigure(int32_t x, int32_t y, int32_t w, int32_t h);
  void handlePopupDone();
  void handleSurfaceConfigure(uint32_t serial);

  zwlr_layer_surface_v1 *parentLayer_ = nullptr;
  xdg_surface *xdgSurface_ = nullptr;
  xdg_popup *xdgPopup_ = nullptr;
  int32_t pendingW_ = 0;
  int32_t pendingH_ = 0;
  uint32_t repositionToken_ = 0;
  bool hasInputRect_ = false;
  int32_t lastInputX_ = 0;
  int32_t lastInputY_ = 0;
  int32_t lastInputW_ = 0;
  int32_t lastInputH_ = 0;
};

class WaylandApp {
public:
  WaylandApp();
  ~WaylandApp();

  bool init();
  void shutdown();

  int displayFd() const;
  void prepareDispatch();
  void flush();
  void dispatchEvents();
  void roundtrip();

  void tick(uint64_t nowMs);
  uint64_t nextWakeupMs(uint64_t nowMs) const;
  void flushDirtySurfaces();
  bool hasReadyDirtySurface() const;
  uint32_t currentMods() const { return currentMods_; }

  wl_display *display() const { return display_; }
  wl_compositor *compositor() const { return compositor_; }
  wl_shm *shm() const { return shm_; }
  wl_seat *seat() const { return seat_; }
  zwlr_layer_shell_v1 *layerShell() const { return layerShell_; }
  xdg_wm_base *xdgWmBase() const { return xdgWmBase_; }
  wp_viewporter *viewporter() const { return viewporter_; }
  wp_fractional_scale_manager_v1 *fractionalScaleMgr() const {
    return fractionalScaleMgr_;
  }

  const std::vector<std::unique_ptr<OutputInfo>> &outputs() const {
    return outputs_;
  }
  OutputInfo *findOutputByName(const std::string &name) const;

  void setCursor(CursorKind kind);

  // GlobalFocusGrab mirroring Quickshell GlobalFocusGrab
  void addPersistentSurface(wl_surface *surf);
  void removePersistentSurface(wl_surface *surf);
  void addDismissableSurface(wl_surface *surf, std::function<void()> onDismiss);
  void removeDismissableSurface(wl_surface *surf);
  bool hasActiveFocusGrab() const { return focusGrab_ != nullptr; }

  // Clipboard helpers via wl-copy / wl-paste (simple & reliable)
  static void setClipboardText(const std::string &text);
  static std::string getClipboardText();

  static void destroyShmSlot(ShmSlot &slot);
  static bool allocateShmSlot(wl_shm *shm, ShmSlot &slot, int w, int h);

  std::function<void(OutputInfo *)> onOutputAdded;
  std::function<void(const std::string &)> onOutputRemoved;
  std::function<void(uint32_t)> onModifiersChanged;

private:
  friend class WaylandSurfaceBase;
  friend class LayerSurface;
  friend class XdgWindow;
  friend class PopupSurface;
  friend struct WaylandTrampolines;

  struct DismissableEntry {
    wl_surface *surf = nullptr;
    std::function<void()> onDismiss;
  };

  void registerSurface(WaylandSurfaceBase *s);
  void unregisterSurface(WaylandSurfaceBase *s);
  WaylandSurfaceBase *findSurface(wl_surface *s) const;

  void rebuildFocusGrab();
  void cleanupFocusGrab();
  void onFocusGrabCleared();

  void onRegistryGlobal(uint32_t name, const char *iface, uint32_t ver);
  void onRegistryRemove(uint32_t name);
  void onSeatCapabilities(uint32_t caps);
  void onPointerEnter(wl_surface *surf, double x, double y, uint32_t serial);
  void onPointerLeave(wl_surface *surf);
  void onPointerMotion(double x, double y);
  void onPointerButton(uint32_t serial, uint32_t button, uint32_t state);
  void onPointerAxis(uint32_t axis, double value);
  void onKeyboardKeymap(uint32_t fmt, int32_t fd, uint32_t size);
  void onKeyboardEnter(wl_surface *surf);
  void onKeyboardLeave(wl_surface *surf);
  void onKeyboardKey(uint32_t key, uint32_t state);
  void onKeyboardModifiers(uint32_t dep, uint32_t lat, uint32_t lock,
                           uint32_t grp);
  void onKeyboardRepeatInfo(int32_t rate, int32_t delay);
  void dispatchKey(uint32_t key);

  wl_display *display_ = nullptr;
  wl_registry *registry_ = nullptr;
  wl_compositor *compositor_ = nullptr;
  wl_shm *shm_ = nullptr;
  wl_seat *seat_ = nullptr;
  wl_pointer *pointer_ = nullptr;
  wl_keyboard *keyboard_ = nullptr;
  zwlr_layer_shell_v1 *layerShell_ = nullptr;
  xdg_wm_base *xdgWmBase_ = nullptr;
  zxdg_output_manager_v1 *xdgOutputMgr_ = nullptr;
  wp_cursor_shape_manager_v1 *cursorShapeMgr_ = nullptr;
  wp_cursor_shape_device_v1 *cursorShapeDev_ = nullptr;
  hyprland_focus_grab_manager_v1 *focusGrabMgr_ = nullptr;
  hyprland_focus_grab_v1 *focusGrab_ = nullptr;
  wp_viewporter *viewporter_ = nullptr;
  wp_fractional_scale_manager_v1 *fractionalScaleMgr_ = nullptr;

  std::vector<std::unique_ptr<OutputInfo>> outputs_;
  std::vector<WaylandSurfaceBase *> surfaces_;
  std::vector<wl_surface *> persistentGrabSurfaces_;
  std::vector<DismissableEntry> dismissableGrabSurfaces_;
  bool initialized_ = false;

  WaylandSurfaceBase *pointerSurface_ = nullptr;
  WaylandSurfaceBase *keyboardSurface_ = nullptr;
  double pointerX_ = 0.0;
  double pointerY_ = 0.0;
  uint32_t pointerEnterSerial_ = 0;
  CursorKind currentCursor_ = CursorKind::Default;

  xkb_context *xkbCtx_ = nullptr;
  xkb_keymap *xkbKeymap_ = nullptr;
  xkb_state *xkbState_ = nullptr;
  uint32_t currentMods_ = 0;

  int32_t repeatRate_ = 25;
  int32_t repeatDelayMs_ = 400;
  bool repeatActive_ = false;
  uint32_t repeatKey_ = 0;
  uint64_t repeatNextMs_ = 0;
};

} // namespace lbar
