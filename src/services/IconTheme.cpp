#include "services/IconTheme.hpp"

#include <gdk-pixbuf/gdk-pixbuf.h>
#include <librsvg/rsvg.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>

namespace fs = std::filesystem;

namespace lbar {

IconTheme::IconTheme() = default;
IconTheme::~IconTheme() { clearCaches(); }

void IconTheme::clearCaches() {
  for (auto &[k, s] : surfaceCache_) {
    if (s)
      cairo_surface_destroy(s);
  }
  surfaceCache_.clear();
  pathCache_.clear();
}

void IconTheme::init() {
  assetDirs_.clear();
#ifdef LOGICAL_BAR_SOURCE_ASSETS_DIR
  assetDirs_.push_back(LOGICAL_BAR_SOURCE_ASSETS_DIR);
#endif
#ifdef LOGICAL_BAR_INSTALLED_ASSETS_DIR
  assetDirs_.push_back(LOGICAL_BAR_INSTALLED_ASSETS_DIR);
#endif
  assetDirs_.push_back(configDir() + "/quickshell/ii/assets/icons");

  themeSearchDirs_.clear();
  std::vector<std::string> baseDirs = {
      homeDir() + "/.local/share/icons",
      homeDir() + "/.icons",
      "/usr/local/share/icons",
      "/usr/share/icons",
      "/usr/share/pixmaps",
      "/var/lib/flatpak/exports/share/icons",
      homeDir() + "/.local/share/flatpak/exports/share/icons",
  };

  // Detect active GTK icon theme if set
  std::vector<std::string> themes;
  {
    std::ifstream f(configDir() + "/gtk-3.0/settings.ini");
    std::string line;
    while (std::getline(f, line)) {
      auto t = trimCopy(line);
      if (t.rfind("gtk-icon-theme-name", 0) == 0) {
        size_t eq = t.find('=');
        if (eq != std::string::npos) {
          std::string th = trimCopy(t.substr(eq + 1));
          if (!th.empty())
            themes.push_back(th);
        }
      }
    }
  }
  for (const char *fb : {"WhiteSur-dark", "WhiteSur", "Papirus-Dark", "Papirus",
                         "Tela-dark", "Tela", "Adwaita", "breeze-dark",
                         "breeze", "hicolor"}) {
    if (std::find(themes.begin(), themes.end(), fb) == themes.end()) {
      themes.push_back(fb);
    }
  }

  std::set<std::string> seenDirs;
  const std::vector<std::string> subdirs = {
      "scalable/apps",  "scalable/status", "scalable/actions",
      "scalable/places","scalable/devices","scalable/categories",
      "symbolic/apps",  "symbolic/status", "256x256/apps",
      "128x128/apps",   "64x64/apps",      "48x48/apps",
      "32x32/apps",     "24x24/apps",      "22x22/status",
      "24x24/status",   "32x32/status",    "48x48/status",
      "apps/scalable",  "status/symbolic", "apps/48",
      "apps/64",        "apps/128",        "status/24",
      "status/32",
  };
  for (const auto &theme : themes) {
    for (const auto &base : baseDirs) {
      fs::path tp = fs::path(base) / theme;
      std::error_code ec;
      if (!fs::is_directory(tp, ec))
        continue;
      for (const auto &sub : subdirs) {
        fs::path dp = tp / sub;
        if (fs::is_directory(dp, ec) && seenDirs.insert(dp.string()).second) {
          themeSearchDirs_.push_back(dp.string());
        }
      }
    }
  }
  // Pixmaps & flat base dirs
  for (const auto &base : {"/usr/share/pixmaps", "/usr/local/share/pixmaps"}) {
    std::error_code ec;
    if (fs::is_directory(base, ec))
      themeSearchDirs_.push_back(base);
  }
}

std::string IconTheme::resolveSymbolicAsset(const std::string &name) {
  std::string n = name;
  if (n.size() < 4 || n.substr(n.size() - 4) != ".svg") {
    n += ".svg";
  }
  std::error_code ec;
  for (const auto &dir : assetDirs_) {
    fs::path p = fs::path(dir) / n;
    if (fs::is_regular_file(p, ec))
      return p.string();
  }
  return "";
}

std::string IconTheme::findInThemes(const std::string &iconName) const {
  std::error_code ec;
  if (iconName.empty())
    return "";
  if (iconName[0] == '/' && fs::is_regular_file(iconName, ec))
    return iconName;
  const char *exts[] = {".svg", ".png", ".xpm", ""};
  for (const auto &dir : themeSearchDirs_) {
    for (const char *ext : exts) {
      fs::path cand = fs::path(dir) / (iconName + ext);
      if (fs::is_regular_file(cand, ec))
        return cand.string();
    }
  }
  return "";
}

std::string IconTheme::resolveIconPath(const std::string &nameOrPath) {
  if (nameOrPath.empty())
    return "";
  auto it = pathCache_.find(nameOrPath);
  if (it != pathCache_.end())
    return it->second;
  std::string res = findInThemes(nameOrPath);
  pathCache_[nameOrPath] = res;
  return res;
}

bool IconTheme::iconExists(const std::string &nameOrPath) {
  return !resolveIconPath(nameOrPath).empty();
}

cairo_surface_t *IconTheme::loadRawSurface(const std::string &filePath,
                                           int targetSize) {
  if (filePath.empty() || targetSize <= 0)
    return nullptr;
  std::string ext = toLowerCopy(fs::path(filePath).extension().string());

  if (ext == ".svg") {
    GError *err = nullptr;
    RsvgHandle *handle = rsvg_handle_new_from_file(filePath.c_str(), &err);
    if (err) {
      g_error_free(err);
      if (handle)
        g_object_unref(handle);
      return nullptr;
    }
    if (!handle)
      return nullptr;
    cairo_surface_t *surf =
        cairo_image_surface_create(CAIRO_FORMAT_ARGB32, targetSize, targetSize);
    if (!surf || cairo_surface_status(surf) != CAIRO_STATUS_SUCCESS) {
      if (surf)
        cairo_surface_destroy(surf);
      g_object_unref(handle);
      return nullptr;
    }
    cairo_t *cr = cairo_create(surf);
    RsvgRectangle vp{0.0, 0.0, static_cast<double>(targetSize),
                     static_cast<double>(targetSize)};
    GError *renderErr = nullptr;
    bool ok = rsvg_handle_render_document(handle, cr, &vp, &renderErr) != FALSE;
    if (renderErr)
      g_error_free(renderErr);
    cairo_destroy(cr);
    g_object_unref(handle);
    if (!ok) {
      cairo_surface_destroy(surf);
      return nullptr;
    }
    return surf;
  }

  GError *err = nullptr;
  GdkPixbuf *pb = gdk_pixbuf_new_from_file_at_scale(
      filePath.c_str(), targetSize, targetSize, TRUE, &err);
  if (err) {
    g_error_free(err);
    if (pb)
      g_object_unref(pb);
    return nullptr;
  }
  if (!pb)
    return nullptr;

  int pw = gdk_pixbuf_get_width(pb);
  int ph = gdk_pixbuf_get_height(pb);
  int nc = gdk_pixbuf_get_n_channels(pb);
  int rs = gdk_pixbuf_get_rowstride(pb);
  const guchar *src = gdk_pixbuf_get_pixels(pb);
  if (pw <= 0 || ph <= 0 || nc < 3 || !src) {
    g_object_unref(pb);
    return nullptr;
  }

  cairo_surface_t *surf =
      cairo_image_surface_create(CAIRO_FORMAT_ARGB32, targetSize, targetSize);
  if (!surf || cairo_surface_status(surf) != CAIRO_STATUS_SUCCESS) {
    if (surf)
      cairo_surface_destroy(surf);
    g_object_unref(pb);
    return nullptr;
  }
  unsigned char *dstBase = cairo_image_surface_get_data(surf);
  int dstStride = cairo_image_surface_get_stride(surf);
  int ox = (targetSize - pw) / 2;
  int oy = (targetSize - ph) / 2;

  for (int y = 0; y < ph; ++y) {
    int dy = y + oy;
    if (dy < 0 || dy >= targetSize)
      continue;
    const guchar *sr = src + y * rs;
    uint32_t *dr = reinterpret_cast<uint32_t *>(dstBase + dy * dstStride);
    for (int x = 0; x < pw; ++x) {
      int dx = x + ox;
      if (dx < 0 || dx >= targetSize)
        continue;
      uint8_t r = sr[x * nc + 0];
      uint8_t g = sr[x * nc + 1];
      uint8_t b = sr[x * nc + 2];
      uint8_t a = (nc >= 4) ? sr[x * nc + 3] : 255;
      uint32_t pr = (static_cast<uint32_t>(r) * a + 127) / 255;
      uint32_t pg = (static_cast<uint32_t>(g) * a + 127) / 255;
      uint32_t pbv = (static_cast<uint32_t>(b) * a + 127) / 255;
      dr[dx] = (static_cast<uint32_t>(a) << 24) | (pr << 16) | (pg << 8) | pbv;
    }
  }
  cairo_surface_mark_dirty(surf);
  g_object_unref(pb);
  return surf;
}

cairo_surface_t *IconTheme::getIconSurface(const std::string &nameOrPath,
                                           int pixelSize) {
  std::string key = "raw:" + nameOrPath + ":" + std::to_string(pixelSize);
  auto it = surfaceCache_.find(key);
  if (it != surfaceCache_.end())
    return it->second;
  std::string path = resolveIconPath(nameOrPath);
  cairo_surface_t *surf = path.empty() ? nullptr : loadRawSurface(path, pixelSize);
  surfaceCache_[key] = surf;
  return surf;
}

cairo_surface_t *IconTheme::getTintedSymbolicAsset(const std::string &name,
                                                   int pixelSize,
                                                   const Color &color) {
  char colorBuf[16];
  std::snprintf(colorBuf, sizeof(colorBuf), "%02x%02x%02x%02x",
                std::clamp(static_cast<int>(std::round(color.r * 255.0)), 0, 255),
                std::clamp(static_cast<int>(std::round(color.g * 255.0)), 0, 255),
                std::clamp(static_cast<int>(std::round(color.b * 255.0)), 0, 255),
                std::clamp(static_cast<int>(std::round(color.a * 255.0)), 0, 255));
  std::string key = "sym|" + name + "|" + std::to_string(pixelSize) + "|" +
                    colorBuf;
  auto it = surfaceCache_.find(key);
  if (it != surfaceCache_.end())
    return it->second;

  std::string path = resolveSymbolicAsset(name);
  if (path.empty())
    path = resolveIconPath(name);
  if (path.empty()) {
    surfaceCache_[key] = nullptr;
    return nullptr;
  }

  cairo_surface_t *raw = loadRawSurface(path, pixelSize);
  if (!raw) {
    surfaceCache_[key] = nullptr;
    return nullptr;
  }
  cairo_surface_t *tinted =
      cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pixelSize, pixelSize);
  cairo_t *cr = cairo_create(tinted);
  lui::setColor(cr, color);
  cairo_mask_surface(cr, raw, 0, 0);
  cairo_destroy(cr);
  cairo_surface_destroy(raw);
  surfaceCache_[key] = tinted;
  return tinted;
}

cairo_surface_t *IconTheme::makeDesaturatedOverlay(cairo_surface_t *src,
                                                   int size, double desat,
                                                   const Color &overlay,
                                                   double overlayAlpha,
                                                   bool multiplyBlend) {
  cairo_surface_t *out =
      cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size, size);
  cairo_t *cr = cairo_create(out);
  cairo_set_source_surface(cr, src, 0, 0);
  cairo_paint(cr);
  cairo_destroy(cr);
  cairo_surface_flush(out);

  unsigned char *data = cairo_image_surface_get_data(out);
  int stride = cairo_image_surface_get_stride(out);
  for (int y = 0; y < size; ++y) {
    uint32_t *row = reinterpret_cast<uint32_t *>(data + y * stride);
    for (int x = 0; x < size; ++x) {
      uint32_t px = row[x];
      uint32_t a = (px >> 24) & 0xFF;
      if (a == 0)
        continue;
      double invA = 255.0 / static_cast<double>(a);
      double r = ((px >> 16) & 0xFF) * invA / 255.0;
      double g = ((px >> 8) & 0xFF) * invA / 255.0;
      double b = (px & 0xFF) * invA / 255.0;

      // Desaturate
      double lum = 0.2126 * r + 0.7152 * g + 0.0722 * b;
      r = r * (1.0 - desat) + lum * desat;
      g = g * (1.0 - desat) + lum * desat;
      b = b * (1.0 - desat) + lum * desat;

      // Blend overlay (colorization). Workspaces use luminance-preserving
      // multiply so dark icon strokes remain dark instead of washing out.
      if (multiplyBlend) {
        double tr = r * overlay.r;
        double tg = g * overlay.g;
        double tb = b * overlay.b;
        r = r * (1.0 - overlayAlpha) + tr * overlayAlpha;
        g = g * (1.0 - overlayAlpha) + tg * overlayAlpha;
        b = b * (1.0 - overlayAlpha) + tb * overlayAlpha;
      } else {
        r = r * (1.0 - overlayAlpha) + overlay.r * overlayAlpha;
        g = g * (1.0 - overlayAlpha) + overlay.g * overlayAlpha;
        b = b * (1.0 - overlayAlpha) + overlay.b * overlayAlpha;
      }

      double fa = static_cast<double>(a) / 255.0;
      uint32_t pr = static_cast<uint32_t>(std::clamp(r * fa * 255.0, 0.0, 255.0));
      uint32_t pg = static_cast<uint32_t>(std::clamp(g * fa * 255.0, 0.0, 255.0));
      uint32_t pb = static_cast<uint32_t>(std::clamp(b * fa * 255.0, 0.0, 255.0));
      row[x] = (a << 24) | (pr << 16) | (pg << 8) | pb;
    }
  }
  cairo_surface_mark_dirty(out);
  return out;
}

cairo_surface_t *IconTheme::getWorkspaceIconSurface(
    const std::string &nameOrPath, int pixelSize, const Color &tintColor,
    double colorization) {
  char colorBuf[16];
  std::snprintf(
      colorBuf, sizeof(colorBuf), "%02x%02x%02x",
      std::clamp(static_cast<int>(std::round(tintColor.r * 255.0)), 0, 255),
      std::clamp(static_cast<int>(std::round(tintColor.g * 255.0)), 0, 255),
      std::clamp(static_cast<int>(std::round(tintColor.b * 255.0)), 0, 255));
  std::string key = "ws|" + nameOrPath + "|" + std::to_string(pixelSize) + "|" +
                    colorBuf + "|" +
                    std::to_string(static_cast<int>(colorization * 100));
  auto it = surfaceCache_.find(key);
  if (it != surfaceCache_.end())
    return it->second;

  cairo_surface_t *raw = getIconSurface(nameOrPath, pixelSize);
  if (!raw) {
    surfaceCache_[key] = nullptr;
    return nullptr;
  }
  cairo_surface_t *tinted =
      makeDesaturatedOverlay(raw, pixelSize, 1.0, tintColor, colorization, true);

  // Circular clip matching iconMask in Workspaces.qml
  cairo_surface_t *out =
      cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pixelSize, pixelSize);
  cairo_t *cr = cairo_create(out);
  cairo_arc(cr, pixelSize * 0.5, pixelSize * 0.5, pixelSize * 0.5, 0.0,
            2.0 * 3.14159265359);
  cairo_clip(cr);
  cairo_set_source_surface(cr, tinted, 0, 0);
  cairo_paint(cr);
  cairo_destroy(cr);
  cairo_surface_destroy(tinted);

  surfaceCache_[key] = out;
  return out;
}

cairo_surface_t *IconTheme::getTrayIconSurface(const std::string &nameOrPath,
                                               int pixelSize, bool monochrome,
                                               const Color &overlayColor,
                                               const std::string &extraDir) {
  auto resolveWithExtra = [&]() -> std::string {
    if (!extraDir.empty()) {
      std::error_code ec;
      const char *exts[] = {".svg", ".png", ".xpm", ""};
      for (const char *ext : exts) {
        fs::path cand = fs::path(extraDir) / (nameOrPath + ext);
        if (fs::is_regular_file(cand, ec))
          return cand.string();
      }
    }
    return resolveIconPath(nameOrPath);
  };
  if (!monochrome) {
    std::string key = "raw:" + extraDir + ":" + nameOrPath + ":" +
                      std::to_string(pixelSize);
    auto it = surfaceCache_.find(key);
    if (it != surfaceCache_.end())
      return it->second;
    std::string path = resolveWithExtra();
    cairo_surface_t *surf =
        path.empty() ? nullptr : loadRawSurface(path, pixelSize);
    surfaceCache_[key] = surf;
    return surf;
  }
  char colorBuf[16];
  std::snprintf(colorBuf, sizeof(colorBuf), "%02x%02x%02x",
                static_cast<int>(overlayColor.r * 255),
                static_cast<int>(overlayColor.g * 255),
                static_cast<int>(overlayColor.b * 255));
  std::string key = "tray|" + extraDir + "|" + nameOrPath + "|" +
                    std::to_string(pixelSize) + "|" + colorBuf;
  auto it = surfaceCache_.find(key);
  if (it != surfaceCache_.end())
    return it->second;

  std::string path = resolveWithExtra();
  cairo_surface_t *raw =
      path.empty() ? nullptr : loadRawSurface(path, pixelSize);
  if (!raw) {
    surfaceCache_[key] = nullptr;
    return nullptr;
  }
  cairo_surface_t *out =
      makeDesaturatedOverlay(raw, pixelSize, 0.8, overlayColor, 0.10);
  cairo_surface_destroy(raw);
  surfaceCache_[key] = out;
  return out;
}

cairo_surface_t *IconTheme::getTrayFromRawSurface(cairo_surface_t *src,
                                                  const std::string &cacheKey,
                                                  int pixelSize,
                                                  bool monochrome,
                                                  const Color &overlayColor) {
  if (!src)
    return nullptr;
  if (!monochrome)
    return src;
  std::string key = "trayraw|" + cacheKey + "|" + std::to_string(pixelSize) +
                    "|" +
                    std::to_string(static_cast<int>(overlayColor.r * 255)) +
                    "," +
                    std::to_string(static_cast<int>(overlayColor.g * 255)) +
                    "," +
                    std::to_string(static_cast<int>(overlayColor.b * 255));
  auto it = surfaceCache_.find(key);
  if (it != surfaceCache_.end())
    return it->second;
  // Evict stale pixmap generations for the same tray service to prevent unbounded growth.
  size_t lastColon = cacheKey.rfind(':');
  if (lastColon != std::string::npos) {
    std::string prefix = "trayraw|" + cacheKey.substr(0, lastColon + 1);
    for (auto cit = surfaceCache_.begin(); cit != surfaceCache_.end();) {
      if (cit->first.rfind(prefix, 0) == 0) {
        if (cit->second)
          cairo_surface_destroy(cit->second);
        cit = surfaceCache_.erase(cit);
      } else {
        ++cit;
      }
    }
  }
  cairo_surface_t *scaled =
      cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pixelSize, pixelSize);
  cairo_t *cr = cairo_create(scaled);
  double sw = cairo_image_surface_get_width(src);
  double sh = cairo_image_surface_get_height(src);
  if (sw > 0 && sh > 0) {
    double s = std::min(pixelSize / sw, pixelSize / sh);
    cairo_translate(cr, (pixelSize - sw * s) * 0.5, (pixelSize - sh * s) * 0.5);
    cairo_scale(cr, s, s);
    cairo_set_source_surface(cr, src, 0, 0);
    cairo_paint(cr);
  }
  cairo_destroy(cr);
  cairo_surface_t *out =
      makeDesaturatedOverlay(scaled, pixelSize, 0.8, overlayColor, 0.10);
  cairo_surface_destroy(scaled);
  surfaceCache_[key] = out;
  return out;
}

} // namespace lbar
