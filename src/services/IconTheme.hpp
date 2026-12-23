#pragma once

#include "core/Types.hpp"

#include <cairo/cairo.h>
#include <string>
#include <unordered_map>
#include <vector>

namespace lbar {

class IconTheme {
public:
  IconTheme();
  ~IconTheme();

  void init();
  void clearCaches();

  bool iconExists(const std::string &nameOrPath);
  std::string resolveIconPath(const std::string &nameOrPath);
  std::string resolveSymbolicAsset(const std::string &name);

  // Returned surfaces are owned by IconTheme cache (do NOT destroy them)
  cairo_surface_t *getIconSurface(const std::string &nameOrPath, int pixelSize);
  cairo_surface_t *getTintedSymbolicAsset(const std::string &name,
                                          int pixelSize, const Color &color);
  // Circularly masked monochrome icon matching Workspaces.qml Colorizer
  cairo_surface_t *getWorkspaceIconSurface(const std::string &nameOrPath,
                                           int pixelSize,
                                           const Color &tintColor,
                                           double colorization = 0.8);
  // Desaturated + overlay icon matching SysTrayItem.qml
  cairo_surface_t *getTrayIconSurface(const std::string &nameOrPath,
                                      int pixelSize, bool monochrome,
                                      const Color &overlayColor,
                                      const std::string &extraDir = "");
  cairo_surface_t *getTrayFromRawSurface(cairo_surface_t *src,
                                         const std::string &cacheKey,
                                         int pixelSize, bool monochrome,
                                         const Color &overlayColor);

private:
  std::string findInThemes(const std::string &iconName) const;
  cairo_surface_t *loadRawSurface(const std::string &filePath, int targetSize);
  cairo_surface_t *makeDesaturatedOverlay(cairo_surface_t *src, int size,
                                          double desat, const Color &overlay,
                                          double overlayAlpha,
                                          bool multiplyBlend = false);

  std::vector<std::string> themeSearchDirs_;
  std::vector<std::string> assetDirs_;
  std::unordered_map<std::string, std::string> pathCache_;
  std::unordered_map<std::string, cairo_surface_t *> surfaceCache_;
};

} // namespace lbar
