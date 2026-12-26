#include "media/MediaControls.hpp"

#include "wayland/WlrLayerShellProtocol.hpp"

#include <gdk-pixbuf/gdk-pixbuf.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <limits>
#include <linux/input-event-codes.h>
#include <unistd.h>
#include <xkbcommon/xkbcommon-keysyms.h>

namespace fs = std::filesystem;

namespace lbar::media {

namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr int32_t kWidgetW = 440;
constexpr int32_t kWidgetH = 160;
constexpr int32_t kElevationMargin = 10;
constexpr int32_t kMaxShownPlayers = 3;

int animIdFor(int slot, int kind) { return 100 + slot * 10 + kind; }

std::string urlToLocalCachePath(const std::string &url) {
  std::string dir = cacheDir() + "/quickshell/media/coverart";
  size_t h = std::hash<std::string>{}(url);
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%016zx", h);
  return dir + "/" + buf;
}

int hexVal(char c) {
  if (c >= '0' && c <= '9')
    return c - '0';
  if (c >= 'a' && c <= 'f')
    return 10 + (c - 'a');
  if (c >= 'A' && c <= 'F')
    return 10 + (c - 'A');
  return -1;
}

std::string filePathFromUrl(const std::string &url) {
  std::string raw;
  if (url.rfind("file://localhost/", 0) == 0)
    raw = url.substr(16);
  else if (url.rfind("file://", 0) == 0)
    raw = url.substr(7);
  else
    return {};
  std::string decoded;
  decoded.reserve(raw.size());
  for (size_t i = 0; i < raw.size(); ++i) {
    if (raw[i] == '%' && i + 2 < raw.size()) {
      int hi = hexVal(raw[i + 1]);
      int lo = hexVal(raw[i + 2]);
      if (hi >= 0 && lo >= 0) {
        decoded.push_back(static_cast<char>((hi << 4) | lo));
        i += 2;
        continue;
      }
    }
    decoded.push_back(raw[i]);
  }
  return decoded;
}

void destroyArtEntry(CoverArtCacheEntry &e) {
  if (e.art) {
    cairo_surface_destroy(e.art);
    e.art = nullptr;
  }
  if (e.blurred) {
    cairo_surface_destroy(e.blurred);
    e.blurred = nullptr;
  }
}

void setArtCacheEntry(MediaControlsViewState &vs, const std::string &key,
                      CoverArtCacheEntry entry) {
  auto it = vs.artCache.find(key);
  if (it != vs.artCache.end()) {
    destroyArtEntry(it->second);
    it->second = entry;
  } else {
    vs.artCache.emplace(key, entry);
  }
}

void evictStaleCaches(MediaControlsViewState &vs,
                      const std::vector<MprisState> &players) {
  std::unordered_set<std::string> activeNames;
  std::unordered_set<std::string> activeUrls;
  for (const auto &p : players) {
    activeNames.insert(p.dbusName);
    if (!p.artUrl.empty())
      activeUrls.insert(p.artUrl);
  }
  for (auto it = vs.playerAnims.begin(); it != vs.playerAnims.end();) {
    if (activeNames.count(it->first) == 0 &&
        (!vs.draggingSeek || it->first != vs.dragPlayer)) {
      it = vs.playerAnims.erase(it);
    } else {
      ++it;
    }
  }
  if (vs.artCache.size() > 16) {
    for (auto it = vs.artCache.begin();
         it != vs.artCache.end() && vs.artCache.size() > 16;) {
      if (activeUrls.count(it->first) == 0) {
        destroyArtEntry(it->second);
        it = vs.artCache.erase(it);
      } else {
        ++it;
      }
    }
  }
}

struct DecodedArt {
  int w = 0;
  int h = 0;
  std::vector<uint32_t> artArgb;
  int bw = 0;
  int bh = 0;
  std::vector<uint32_t> blurArgb;
  Color dominant{0.26, 0.27, 0.35, 1.0};
  bool loaded = false;
};

DecodedArt decodeArtPixelsFromFile(const std::string &path) {
  DecodedArt out;
  GError *err = nullptr;
  GdkPixbuf *pb =
      gdk_pixbuf_new_from_file_at_scale(path.c_str(), 228, 228, TRUE, &err);
  if (!pb) {
    if (err)
      g_error_free(err);
    return out;
  }

  // Decode main image to premultiplied ARGB32 on worker thread (no Cairo calls).
  int w = gdk_pixbuf_get_width(pb);
  int h = gdk_pixbuf_get_height(pb);
  int rs = gdk_pixbuf_get_rowstride(pb);
  int nc = gdk_pixbuf_get_n_channels(pb);
  bool hasAlpha = gdk_pixbuf_get_has_alpha(pb);
  const guchar *src = gdk_pixbuf_get_pixels(pb);
  if (w > 0 && h > 0 && src && nc >= 3) {
    out.w = w;
    out.h = h;
    out.artArgb.resize(static_cast<size_t>(w) * static_cast<size_t>(h));
    for (int y = 0; y < h; ++y) {
      const guchar *sr = src + y * rs;
      uint32_t *dr = out.artArgb.data() + static_cast<size_t>(y) * w;
      for (int x = 0; x < w; ++x) {
        guchar r = sr[x * nc + 0];
        guchar g = sr[x * nc + 1];
        guchar b = sr[x * nc + 2];
        guchar a = (hasAlpha && nc >= 4) ? sr[x * nc + 3] : 255;
        uint32_t pr = (r * a + 127) / 255;
        uint32_t pg = (g * a + 127) / 255;
        uint32_t pb_ = (b * a + 127) / 255;
        dr[x] = (static_cast<uint32_t>(a) << 24) | (pr << 16) | (pg << 8) | pb_;
      }
    }
    out.loaded = true;
  }

  // Downscale + 3-pass separable box blur for background cover art.
  constexpr int bw = 96;
  constexpr int bh = 36;
  GdkPixbuf *scaled =
      gdk_pixbuf_scale_simple(pb, bw, bh, GDK_INTERP_BILINEAR);
  if (scaled) {
    int srs = gdk_pixbuf_get_rowstride(scaled);
    int snc = gdk_pixbuf_get_n_channels(scaled);
    const guchar *px = gdk_pixbuf_get_pixels(scaled);
    std::vector<uint8_t> tmp(bw * bh * 3);
    std::vector<uint8_t> cur(bw * bh * 3);
    for (int y = 0; y < bh; ++y) {
      for (int x = 0; x < bw; ++x) {
        cur[(y * bw + x) * 3 + 0] = px[y * srs + x * snc + 0];
        cur[(y * bw + x) * 3 + 1] = px[y * srs + x * snc + 1];
        cur[(y * bw + x) * 3 + 2] = px[y * srs + x * snc + 2];
      }
    }
    g_object_unref(scaled);

    constexpr int kR = 3;
    for (int pass = 0; pass < 3; ++pass) {
      for (int y = 0; y < bh; ++y) {
        for (int x = 0; x < bw; ++x) {
          int r = 0, g = 0, b = 0, cnt = 0;
          for (int dx = -kR; dx <= kR; ++dx) {
            int nx = std::clamp(x + dx, 0, bw - 1);
            size_t idx = static_cast<size_t>(y * bw + nx) * 3;
            r += cur[idx + 0];
            g += cur[idx + 1];
            b += cur[idx + 2];
            ++cnt;
          }
          size_t oidx = static_cast<size_t>(y * bw + x) * 3;
          tmp[oidx + 0] = static_cast<uint8_t>(r / cnt);
          tmp[oidx + 1] = static_cast<uint8_t>(g / cnt);
          tmp[oidx + 2] = static_cast<uint8_t>(b / cnt);
        }
      }
      for (int y = 0; y < bh; ++y) {
        for (int x = 0; x < bw; ++x) {
          int r = 0, g = 0, b = 0, cnt = 0;
          for (int dy = -kR; dy <= kR; ++dy) {
            int ny = std::clamp(y + dy, 0, bh - 1);
            size_t idx = static_cast<size_t>(ny * bw + x) * 3;
            r += tmp[idx + 0];
            g += tmp[idx + 1];
            b += tmp[idx + 2];
            ++cnt;
          }
          size_t oidx = static_cast<size_t>(y * bw + x) * 3;
          cur[oidx + 0] = static_cast<uint8_t>(r / cnt);
          cur[oidx + 1] = static_cast<uint8_t>(g / cnt);
          cur[oidx + 2] = static_cast<uint8_t>(b / cnt);
        }
      }
    }
    out.bw = bw;
    out.bh = bh;
    out.blurArgb.resize(static_cast<size_t>(bw) * static_cast<size_t>(bh));
    for (int y = 0; y < bh; ++y) {
      for (int x = 0; x < bw; ++x) {
        size_t idx = static_cast<size_t>(y * bw + x) * 3;
        out.blurArgb[static_cast<size_t>(y) * bw + x] =
            0xFF000000u | (static_cast<uint32_t>(cur[idx + 0]) << 16) |
            (static_cast<uint32_t>(cur[idx + 1]) << 8) |
            static_cast<uint32_t>(cur[idx + 2]);
      }
    }
  }

  GdkPixbuf *one = gdk_pixbuf_scale_simple(pb, 1, 1, GDK_INTERP_BILINEAR);
  if (one) {
    const guchar *px = gdk_pixbuf_get_pixels(one);
    out.dominant = Color{px[0] / 255.0, px[1] / 255.0, px[2] / 255.0, 1.0};
    g_object_unref(one);
  }
  g_object_unref(pb);
  return out;
}

cairo_surface_t *createCairoFromArgb(int w, int h,
                                     const std::vector<uint32_t> &px) {
  if (w <= 0 || h <= 0 ||
      px.size() < static_cast<size_t>(w) * static_cast<size_t>(h)) {
    return nullptr;
  }
  auto *surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
  if (!surf || cairo_surface_status(surf) != CAIRO_STATUS_SUCCESS) {
    if (surf)
      cairo_surface_destroy(surf);
    return nullptr;
  }
  int ds = cairo_image_surface_get_stride(surf);
  guchar *dst = cairo_image_surface_get_data(surf);
  for (int y = 0; y < h; ++y) {
    std::memcpy(dst + y * ds, px.data() + static_cast<size_t>(y) * w,
                static_cast<size_t>(w) * sizeof(uint32_t));
  }
  cairo_surface_mark_dirty(surf);
  return surf;
}

CoverArtCacheEntry finalizeArtOnMainThread(const DecodedArt &dec) {
  CoverArtCacheEntry out;
  out.dominant = dec.dominant;
  if (!dec.loaded)
    return out;
  out.art = createCairoFromArgb(dec.w, dec.h, dec.artArgb);
  out.blurred = createCairoFromArgb(dec.bw, dec.bh, dec.blurArgb);
  out.loaded = (out.art != nullptr);
  return out;
}

std::atomic<uint64_t> gTmpDownloadSeq{1};

struct HslColor {
  double h = 0.0; // 0..1
  double s = 0.0; // 0..1
  double l = 0.0; // 0..1
  double a = 1.0;
};

HslColor rgbToHsl(const Color &c) {
  double r = std::clamp(c.r, 0.0, 1.0);
  double g = std::clamp(c.g, 0.0, 1.0);
  double b = std::clamp(c.b, 0.0, 1.0);
  double mx = std::max({r, g, b});
  double mn = std::min({r, g, b});
  double l = 0.5 * (mx + mn);
  double d = mx - mn;
  double h = 0.0, s = 0.0;
  if (d > 1e-6) {
    s = (l > 0.5) ? (d / (2.0 - mx - mn)) : (d / (mx + mn));
    if (mx == r)
      h = (g - b) / d + (g < b ? 6.0 : 0.0);
    else if (mx == g)
      h = (b - r) / d + 2.0;
    else
      h = (r - g) / d + 4.0;
    h /= 6.0;
  }
  return {h, s, l, c.a};
}

double hueToRgb(double p, double q, double t) {
  if (t < 0.0)
    t += 1.0;
  if (t > 1.0)
    t -= 1.0;
  if (t < 1.0 / 6.0)
    return p + (q - p) * 6.0 * t;
  if (t < 0.5)
    return q;
  if (t < 2.0 / 3.0)
    return p + (q - p) * (2.0 / 3.0 - t) * 6.0;
  return p;
}

Color hslToRgb(double h, double s, double l, double a) {
  s = std::clamp(s, 0.0, 1.0);
  l = std::clamp(l, 0.0, 1.0);
  if (s <= 1e-6)
    return {l, l, l, a};
  double q = (l < 0.5) ? (l * (1.0 + s)) : (l + s - l * s);
  double p = 2.0 * l - q;
  return {hueToRgb(p, q, h + 1.0 / 3.0), hueToRgb(p, q, h),
          hueToRgb(p, q, h - 1.0 / 3.0), a};
}

// ColorUtils.adaptToAccent: H & S from accent c2, L & A from base c1
Color adaptToAccent(const Color &c1, const Color &c2) {
  HslColor h1 = rgbToHsl(c1);
  HslColor h2 = rgbToHsl(c2);
  return hslToRgb(h2.h, h2.s, h1.l, h1.a);
}

struct BlendedPalette {
  Color colLayer0{};
  Color colLayer1{};
  Color colOnLayer0{};
  Color colSubtext{};
  Color colPrimary{};
  Color colPrimaryHover{};
  Color colPrimaryActive{};
  Color colOnPrimary{};
  Color colSecondaryContainer{};
  Color colSecondaryContainerHover{};
  Color colSecondaryContainerActive{};
  Color colOnSecondaryContainer{};
};

BlendedPalette makeAdaptedScheme(const AppearancePalette &ap,
                                 const Color &artColor) {
  bool colorIsDark = (rgbToHsl(artColor).l < 0.5);
  BlendedPalette b;
  b.colLayer0 = Color::mix(ap.colors.colLayer0, artColor,
                           (colorIsDark && ap.m3.darkmode) ? 0.6 : 0.5)
                    .withAlpha(1.0);
  b.colLayer1 = Color::mix(ap.colors.colLayer1, artColor, 0.5);
  b.colOnLayer0 = Color::mix(ap.colors.colOnLayer0, artColor, 0.5);
  b.colSubtext = Color::mix(ap.colors.colOnLayer1, artColor, 0.5);
  b.colPrimary =
      Color::mix(adaptToAccent(ap.colors.colPrimary, artColor), artColor, 0.5);
  b.colPrimaryHover = Color::mix(
      adaptToAccent(ap.colors.colPrimaryHover, artColor), artColor, 0.3);
  b.colPrimaryActive = Color::mix(
      adaptToAccent(ap.colors.colPrimaryActive, artColor), artColor, 0.3);
  b.colOnPrimary =
      Color::mix(adaptToAccent(ap.m3.m3onPrimary, artColor), artColor, 0.5);
  b.colSecondaryContainer =
      Color::mix(ap.m3.m3secondaryContainer, artColor, 0.15);
  b.colSecondaryContainerHover =
      Color::mix(ap.colors.colSecondaryContainerHover, artColor, 0.3);
  b.colSecondaryContainerActive =
      Color::mix(ap.colors.colSecondaryContainerActive, artColor, 0.5);
  b.colOnSecondaryContainer =
      Color::mix(ap.m3.m3onSecondaryContainer, artColor, 0.5);
  return b;
}

void drawSpectrumVisualizer(cairo_t *cr, const Rect &card,
                            const std::vector<double> &bands,
                            const Color &color) {
  size_t n = bands.size();
  if (n < 2)
    return;
  double maxRaw = 0.0;
  for (double v : bands) {
    if (std::isfinite(v) && v > maxRaw)
      maxRaw = v;
  }
  if (maxRaw <= 0.002)
    return;

  // 5-tap moving average smoothing matching WaveVisualizer.qml (smoothing = 2)
  constexpr int kSmooth = 2;
  constexpr size_t kMaxBands = 64;
  n = std::min(n, kMaxBands);
  std::array<double, kMaxBands> smooth{};
  double maxSmooth = 0.0;
  for (size_t i = 0; i < n; ++i) {
    double sum = 0.0;
    int count = 0;
    for (int j = -kSmooth; j <= kSmooth; ++j) {
      int idx = std::clamp(static_cast<int>(i) + j, 0,
                           static_cast<int>(n) - 1);
      double v = bands[static_cast<size_t>(idx)];
      sum += std::isfinite(v) ? std::clamp(v, 0.0, 1.0) : 0.0;
      ++count;
    }
    smooth[i] = sum / static_cast<double>(count);
    if (smooth[i] > maxSmooth)
      maxSmooth = smooth[i];
  }
  if (maxSmooth <= 0.002)
    return;

  double baseY = card.y + card.h;
  double maxH = card.h * 0.65;
  auto ptX = [&](size_t i) {
    return card.x +
           (static_cast<double>(i) / static_cast<double>(n - 1)) * card.w;
  };
  auto ptY = [&](size_t i) { return baseY - smooth[i] * maxH; };

  auto traceCurve = [&]() {
    cairo_move_to(cr, ptX(0), ptY(0));
    for (size_t i = 1; i + 1 < n; ++i) {
      double cx = ptX(i);
      double cy = ptY(i);
      double mx = 0.5 * (cx + ptX(i + 1));
      double my = 0.5 * (cy + ptY(i + 1));
      // Quadratic Bezier promoted to cubic Bezier
      double px0 = (i == 1) ? ptX(0) : 0.5 * (ptX(i - 1) + cx);
      double py0 = (i == 1) ? ptY(0) : 0.5 * (ptY(i - 1) + cy);
      double c1x = px0 + (2.0 / 3.0) * (cx - px0);
      double c1y = py0 + (2.0 / 3.0) * (cy - py0);
      double c2x = mx + (2.0 / 3.0) * (cx - mx);
      double c2y = my + (2.0 / 3.0) * (cy - my);
      cairo_curve_to(cr, c1x, c1y, c2x, c2y, mx, my);
    }
    cairo_line_to(cr, ptX(n - 1), ptY(n - 1));
  };

  cairo_save(cr);
  cairo_new_path(cr);
  cairo_move_to(cr, card.x, baseY);
  cairo_line_to(cr, ptX(0), ptY(0));
  for (size_t i = 1; i + 1 < n; ++i) {
    double cx = ptX(i);
    double cy = ptY(i);
    double mx = 0.5 * (cx + ptX(i + 1));
    double my = 0.5 * (cy + ptY(i + 1));
    double px0 = (i == 1) ? ptX(0) : 0.5 * (ptX(i - 1) + cx);
    double py0 = (i == 1) ? ptY(0) : 0.5 * (ptY(i - 1) + cy);
    double c1x = px0 + (2.0 / 3.0) * (cx - px0);
    double c1y = py0 + (2.0 / 3.0) * (cy - py0);
    double c2x = mx + (2.0 / 3.0) * (cx - mx);
    double c2y = my + (2.0 / 3.0) * (cy - my);
    cairo_curve_to(cr, c1x, c1y, c2x, c2y, mx, my);
  }
  cairo_line_to(cr, ptX(n - 1), ptY(n - 1));
  cairo_line_to(cr, card.x + card.w, baseY);
  cairo_close_path(cr);
  lui::setColor(cr, color.withAlpha(0.18));
  cairo_fill(cr);

  cairo_new_path(cr);
  traceCurve();
  lui::setColor(cr, color.withAlpha(0.32));
  cairo_set_line_width(cr, 1.2);
  cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
  cairo_stroke(cr);
  cairo_restore(cr);
}

// Exact port of StyledSlider.Configuration.Wavy + WavyLine.qml (always wavy when canSeek)
void drawWavySeekSlider(cairo_t *cr, const Rect &r, double value, double phase,
                        bool wavy, const Color &highlight, const Color &track,
                        const Color &stopDot, const Color &stopDotHighlighted,
                        bool pressed) {
  double v = std::clamp(value, 0.0, 1.0);
  double cy = r.y + r.h * 0.5;
  double lineH = 4.0;
  double handleMargins = 4.0;
  double handleW = pressed ? 1.5 : 3.0;
  double handleH = 24.0;
  double trackDotSize = 3.0;
  double effectiveW = std::max(1.0, r.w - handleMargins * 2.0);
  double handleX = r.x + handleMargins + v * effectiveW;

  // Left active segment (wavy when canSeek or playing, matching StyledSlider/WavyLine)
  double fillStart = r.x;
  double fillEnd = handleX - handleMargins - handleW * 0.5;
  if (fillEnd > fillStart + 1.0) {
    if (wavy) {
      double ampPx = lineH * 0.5; // 2.0px
      double fullLen = std::max(1.0, r.w);
      double x0 = fillStart + lineH * 0.5;
      double x1 = fillEnd - lineH * 0.5;
      if (x1 > x0) {
        cairo_save(cr);
        lui::setColor(cr, highlight);
        cairo_set_line_width(cr, lineH);
        cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
        cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
        cairo_new_path(cr);
        int steps = std::max(12, static_cast<int>(std::ceil(x1 - x0)));
        for (int i = 0; i <= steps; ++i) {
          double px = x0 + (x1 - x0) * (static_cast<double>(i) / steps);
          double localX = px - fillStart;
          double py = cy + ampPx * std::sin(6.0 * 2.0 * kPi * localX / fullLen +
                                            phase);
          if (i == 0)
            cairo_move_to(cr, px, py);
          else
            cairo_line_to(cr, px, py);
        }
        cairo_stroke(cr);
        cairo_restore(cr);
      }
    } else {
      lui::drawRoundedRect(cr, fillStart, cy - lineH * 0.5,
                           fillEnd - fillStart, lineH, lineH * 0.5, highlight);
    }
  }

  // Right inactive track
  double trackStart = handleX + handleMargins + handleW * 0.5;
  double trackEnd = r.x + r.w;
  if (trackEnd > trackStart + 0.5) {
    lui::drawRoundedRect(cr, trackStart, cy - lineH * 0.5,
                         trackEnd - trackStart, lineH, lineH * 0.5, track);
  }

  // Stop indicator dot at normalized value 1.0
  double dotCx = r.x + handleMargins + effectiveW;
  lui::drawRoundedRect(cr, dotCx - trackDotSize * 0.5, cy - trackDotSize * 0.5,
                       trackDotSize, trackDotSize, trackDotSize * 0.5,
                       (v < 0.99) ? stopDot : stopDotHighlighted);

  // Tall 24px vertical pill handle
  lui::drawRoundedRect(cr, handleX - handleW * 0.5, cy - handleH * 0.5, handleW,
                       handleH, handleW * 0.5, highlight);
}

int computeSurfaceHeight(const BarServices &svc) {
  int count = std::min(static_cast<int>(svc.mpris.players().size()),
                       kMaxShownPlayers);
  if (count <= 0)
    return 116;
  return kWidgetH + (count - 1) * (kWidgetH - kElevationMargin);
}

} // namespace

MediaControlsViewState::~MediaControlsViewState() { clearArtCache(); }

void MediaControlsViewState::clearArtCache() {
  for (auto &[k, e] : artCache) {
    if (e.art)
      cairo_surface_destroy(e.art);
    if (e.blurred)
      cairo_surface_destroy(e.blurred);
  }
  artCache.clear();
}

void renderMediaControls(cairo_t *cr, const BarServices &svc, int winW,
                         int winH, MediaControlsViewState &vs, uint64_t nowMs) {
  (void)winH;
  double open = std::clamp(vs.openFrac, 0.0, 1.0);
  if (open <= 0.005)
    return;

  const auto &cfg = svc.cfg.config();
  const auto &ap = svc.cfg.appearance();
  vs.hits.clear();

  cairo_save(cr);
  double slideY = (1.0 - vs.openSpatial) * (cfg.bottom ? 8.0 : -8.0);
  cairo_translate(cr, 0.0, slideY);
  if (open < 0.999)
    cairo_push_group(cr);

  const auto &players = svc.mpris.players();
  double rad = 19.0;

  if (players.empty()) {
    double pad = 20.0;
    double cardW = std::min(static_cast<double>(kWidgetW - kElevationMargin * 2),
                            static_cast<double>(winW) - kElevationMargin * 2.0);
    double cardH = 88.0;
    Rect card{kElevationMargin, kElevationMargin, cardW, cardH};
    lui::drawSoftShadow(cr, card.x, card.y, card.w, card.h, rad,
                        ap.colors.colShadow, 10.0, 2.0);
    lui::drawRoundedRect(cr, card.x, card.y, card.w, card.h, rad,
                         ap.colors.colLayer0, ap.colors.colLayer0Border, 1.0);
    ui::UiTextOptions topts;
    topts.family = ap.fontFamily.main;
    topts.sizePx = ap.fontSize.large;
    topts.weight = 500;
    ui::drawUiText(cr, "No active player", ap.colors.colOnLayer0,
                   Rect{card.x + pad, card.y + pad, card.w - pad * 2.0, 22.0},
                   topts);
    ui::UiTextOptions sopts;
    sopts.family = ap.fontFamily.main;
    sopts.sizePx = ap.fontSize.small;
    sopts.weight = 400;
    sopts.wrap = true;
    sopts.maxLines = 2;
    ui::drawUiText(cr,
                   "Make sure your player has MPRIS support\nor check duplicate "
                   "filtering",
                   ap.colors.colSubtext,
                   Rect{card.x + pad, card.y + pad + 26.0, card.w - pad * 2.0,
                        38.0},
                   sopts);
  } else {
    int count = std::min(static_cast<int>(players.size()), kMaxShownPlayers);
    double curY = kElevationMargin;
    for (int i = 0; i < count; ++i) {
      const auto &p = players[i];
      double cardW = std::max(200.0, static_cast<double>(winW) -
                                         kElevationMargin * 2.0);
      double cardH = static_cast<double>(kWidgetH - kElevationMargin * 2);
      Rect card{kElevationMargin, curY, cardW, cardH};

      double playMorphRaw = p.isPlaying ? 1.0 : 0.0;
      auto ait = vs.playerAnims.find(p.dbusName);
      if (ait != vs.playerAnims.end() && ait->second.initialized) {
        playMorphRaw = ait->second.playMorph.value();
      }
      double playMorph = std::clamp(playMorphRaw, 0.0, 1.0);

      // Exact AdaptedMaterialScheme palette from PlayerControl.qml (80% art + 20% primaryContainer)
      CoverArtCacheEntry *artEntry = nullptr;
      auto artIt = vs.artCache.find(p.artUrl);
      if (!p.artUrl.empty() && artIt != vs.artCache.end() && artIt->second.loaded)
        artEntry = &artIt->second;

      Color artDominant =
          artEntry ? Color::mix(artEntry->dominant,
                                ap.colors.colPrimaryContainer, 0.8)
                   : ap.m3.m3secondaryContainer;
      BlendedPalette blended = makeAdaptedScheme(ap, artDominant);

      lui::drawSoftShadow(cr, card.x, card.y, card.w, card.h, rad,
                          ap.colors.colShadow, 10.0, 2.0);
      cairo_save(cr);
      lui::roundedRectPath(cr, card.x, card.y, card.w, card.h, rad);
      lui::setColor(cr, blended.colLayer0);
      cairo_fill_preserve(cr);
      cairo_clip(cr);

      // Blurred cover art backdrop (1.0 opacity, overlaid with blended.colLayer0 at 0.7)
      if (artEntry && artEntry->blurred) {
        double bw = cairo_image_surface_get_width(artEntry->blurred);
        double bh = cairo_image_surface_get_height(artEntry->blurred);
        double sc = std::max(card.w / std::max(1.0, bw),
                             card.h / std::max(1.0, bh));
        cairo_save(cr);
        cairo_translate(cr, card.x + (card.w - bw * sc) * 0.5,
                        card.y + (card.h - bh * sc) * 0.5);
        cairo_scale(cr, sc, sc);
        cairo_set_source_surface(cr, artEntry->blurred, 0, 0);
        cairo_paint(cr);
        cairo_restore(cr);
        lui::drawRoundedRect(cr, card.x, card.y, card.w, card.h, rad,
                             blended.colLayer0.withAlpha(0.7));
      }

      // Real audio spectrum visualizer along bottom edge (flat when silent)
      if (ait != vs.playerAnims.end() && ait->second.initialized) {
        drawSpectrumVisualizer(cr, card, ait->second.displayBands,
                               blended.colPrimary);
      } else if (p.isPlaying) {
        drawSpectrumVisualizer(cr, card, svc.spectrum.bands(),
                               blended.colPrimary);
      }

      // Cover art square (114x114)
      double m = 13.0;
      double artSz = card.h - m * 2.0; // 114px
      Rect artR{card.x + m, card.y + m, artSz, artSz};
      cairo_save(cr);
      lui::roundedRectPath(cr, artR.x, artR.y, artR.w, artR.h,
                           ap.rounding.verysmall);
      lui::setColor(cr, blended.colLayer1.withAlpha(0.5));
      cairo_fill_preserve(cr);
      cairo_clip(cr);
      if (artEntry && artEntry->art) {
        double aw = cairo_image_surface_get_width(artEntry->art);
        double ah = cairo_image_surface_get_height(artEntry->art);
        double sc = std::max(artR.w / std::max(1.0, aw),
                             artR.h / std::max(1.0, ah));
        cairo_translate(cr, artR.x + (artR.w - aw * sc) * 0.5,
                        artR.y + (artR.h - ah * sc) * 0.5);
        cairo_scale(cr, sc, sc);
        cairo_set_source_surface(cr, artEntry->art, 0, 0);
        cairo_paint(cr);
      } else {
        ui::drawSymbol(cr, "music_note", 38.0, blended.colSubtext,
                       artR.x + artR.w * 0.5, artR.y + artR.h * 0.5, 1.0);
      }
      cairo_restore(cr);

      // Right info & controls column
      double rx = artR.x + artR.w + 15.0;
      double rw = std::max(80.0, card.x + card.w - m - rx);

      std::string title = cleanMusicTitle(p.trackTitle);
      if (title.empty())
        title = "Untitled";
      double titleRaw =
          (ait != vs.playerAnims.end() && ait->second.initialized)
              ? ait->second.titleAnim.value()
              : 1.0;
      double titleFrac = std::clamp(titleRaw, 0.0, 1.0);
      std::string prevTitle =
          (ait != vs.playerAnims.end()) ? ait->second.prevTitle : "";
      cairo_save(cr);
      cairo_rectangle(cr, rx - 2.0, card.y + m - 2.0, rw + 4.0, 26.0);
      cairo_clip(cr);
      if (titleFrac < 0.999 && !prevTitle.empty()) {
        ui::UiTextOptions ptOpts;
        ptOpts.family = ap.fontFamily.main;
        ptOpts.sizePx = ap.fontSize.large;
        ptOpts.weight = 450;
        ptOpts.alpha = 1.0 - titleFrac;
        ui::drawUiText(cr, prevTitle, blended.colOnLayer0,
                       Rect{rx - 6.0 * titleRaw, card.y + m, rw, 22.0},
                       ptOpts);
      }
      ui::UiTextOptions topts;
      topts.family = ap.fontFamily.main;
      topts.sizePx = ap.fontSize.large;
      topts.weight = 450;
      topts.alpha = (titleFrac < 0.999 && !prevTitle.empty()) ? titleFrac : 1.0;
      double tdx =
          (titleFrac < 0.999 && !prevTitle.empty()) ? 6.0 * (1.0 - titleRaw) : 0.0;
      ui::drawUiText(cr, title, blended.colOnLayer0,
                     Rect{rx + tdx, card.y + m, rw, 22.0}, topts);
      cairo_restore(cr);

      std::string artist = p.trackArtist.empty() ? p.identity : p.trackArtist;
      double artistRaw =
          (ait != vs.playerAnims.end() && ait->second.initialized)
              ? ait->second.artistAnim.value()
              : 1.0;
      double artistFrac = std::clamp(artistRaw, 0.0, 1.0);
      std::string prevArtist =
          (ait != vs.playerAnims.end()) ? ait->second.prevArtist : "";
      cairo_save(cr);
      cairo_rectangle(cr, rx - 2.0, card.y + m + 21.0, rw + 4.0, 21.0);
      cairo_clip(cr);
      if (artistFrac < 0.999 && !prevArtist.empty()) {
        ui::UiTextOptions paOpts;
        paOpts.family = ap.fontFamily.main;
        paOpts.sizePx = ap.fontSize.smaller;
        paOpts.weight = 400;
        paOpts.alpha = 1.0 - artistFrac;
        ui::drawUiText(cr, prevArtist, blended.colSubtext,
                       Rect{rx - 6.0 * artistRaw, card.y + m + 23.0, rw, 17.0},
                       paOpts);
      }
      ui::UiTextOptions aopts;
      aopts.family = ap.fontFamily.main;
      aopts.sizePx = ap.fontSize.smaller;
      aopts.weight = 400;
      aopts.alpha =
          (artistFrac < 0.999 && !prevArtist.empty()) ? artistFrac : 1.0;
      double adx = (artistFrac < 0.999 && !prevArtist.empty())
                       ? 6.0 * (1.0 - artistRaw)
                       : 0.0;
      ui::drawUiText(cr, artist, blended.colSubtext,
                     Rect{rx + adx, card.y + m + 23.0, rw, 17.0}, aopts);
      cairo_restore(cr);

      // Interpolated playback position
      double posSec = p.positionSec;
      if (vs.draggingSeek && vs.dragPlayer == p.dbusName && p.lengthSec > 0.0) {
        posSec = vs.dragSeekFrac * p.lengthSec;
      } else if (p.isPlaying && ait != vs.playerAnims.end() &&
                 ait->second.lastPosSyncMs > 0 && nowMs > ait->second.lastPosSyncMs) {
        double dt = static_cast<double>(nowMs - ait->second.lastPosSyncMs) / 1000.0;
        posSec = std::min(p.lengthSec > 0.0 ? p.lengthSec : 1e9,
                          ait->second.lastPosSec + dt);
      }
      double progress =
          (p.lengthSec > 0.01) ? std::clamp(posSec / p.lengthSec, 0.0, 1.0) : 0.0;

      double sliderRowH = 26.0;
      double sliderRowY = card.y + card.h - m - sliderRowH;

      // Time label
      std::string timeStr =
          formatDurationMmSs(static_cast<int>(std::floor(posSec))) + " / " +
          formatDurationMmSs(static_cast<int>(std::floor(std::max(0.0, p.lengthSec))));
      ui::UiTextOptions tmOpts;
      tmOpts.family = ap.fontFamily.main;
      tmOpts.sizePx = ap.fontSize.small;
      tmOpts.weight = 400;
      ui::drawUiText(cr, timeStr, blended.colSubtext,
                     Rect{rx, sliderRowY - 24.0, rw - 52.0, 19.0}, tmOpts);

      // Play/Pause morphing button (44x44: circle r=22 paused <-> squircle r=17 playing)
      int playAid = animIdFor(i, 1);
      double playH = vs.hoverAnims.hover(playAid);
      double playPraw = vs.hoverAnims.press(playAid);
      double playP = std::clamp(playPraw, 0.0, 1.0);
      double ppSz = std::max(28.0, 44.0 - playPraw * 2.5);
      Rect playHit{rx + rw - 44.0, sliderRowY - 5.0 - 44.0, 44.0, 44.0};
      Rect playDraw{playHit.x + (44.0 - ppSz) * 0.5,
                    playHit.y + (44.0 - ppSz) * 0.5, ppSz, ppSz};
      double playR = std::clamp(
          (ap.rounding.normal * playMorphRaw) +
              (ppSz * 0.5) * (1.0 - playMorphRaw),
          6.0, ppSz * 0.5);
      Color pausedBg = Color::mix(
          blended.colSecondaryContainerActive,
          Color::mix(blended.colSecondaryContainerHover,
                     blended.colSecondaryContainer, playH),
          playP);
      Color playingBg = Color::mix(
          blended.colPrimaryActive,
          Color::mix(blended.colPrimaryHover, blended.colPrimary, playH),
          playP);
      Color ppBg = Color::mix(playingBg, pausedBg, playMorph);
      Color ppFg = Color::mix(blended.colOnPrimary,
                              blended.colOnSecondaryContainer, playMorph);
      lui::drawRoundedRect(cr, playDraw.x, playDraw.y, playDraw.w, playDraw.h,
                           playR, ppBg);
      ui::drawSymbol(cr, p.isPlaying ? "pause" : "play_arrow",
                     ap.fontSize.huge, ppFg, playHit.x + 22.0,
                     playHit.y + 22.0, 1.0);
      vs.hits.push_back({MediaHitKind::PlayPause, playHit, p.dbusName,
                         p.lengthSec, playAid});

      // Bottom row: skip_previous | wavy seek slider | skip_next
      int prevAid = animIdFor(i, 2);
      int nextAid = animIdFor(i, 3);
      Rect prevR{rx, sliderRowY + 1.0, 24.0, 24.0};
      Rect nextR{rx + rw - 24.0, sliderRowY + 1.0, 24.0, 24.0};
      ui::drawRippleButton(cr, prevR, 12.0, Color{0, 0, 0, 0},
                           blended.colSecondaryContainerHover,
                           blended.colSecondaryContainerActive,
                           vs.hoverAnims.hover(prevAid),
                           vs.hoverAnims.press(prevAid));
      ui::drawRippleButton(cr, nextR, 12.0, Color{0, 0, 0, 0},
                           blended.colSecondaryContainerHover,
                           blended.colSecondaryContainerActive,
                           vs.hoverAnims.hover(nextAid),
                           vs.hoverAnims.press(nextAid));
      ui::drawSymbol(cr, "skip_previous", ap.fontSize.huge,
                     blended.colOnSecondaryContainer, prevR.x + 12.0,
                     prevR.y + 12.0, 1.0);
      ui::drawSymbol(cr, "skip_next", ap.fontSize.huge,
                     blended.colOnSecondaryContainer, nextR.x + 12.0,
                     nextR.y + 12.0, 1.0);
      vs.hits.push_back({MediaHitKind::Prev, prevR, p.dbusName, p.lengthSec,
                         prevAid});
      vs.hits.push_back({MediaHitKind::Next, nextR, p.dbusName, p.lengthSec,
                         nextAid});

      Rect seekR{prevR.x + prevR.w + 8.0, sliderRowY,
                 std::max(30.0, nextR.x - (prevR.x + prevR.w) - 16.0),
                 sliderRowH};
      bool useWavy = p.canSeek || p.isPlaying;
      drawWavySeekSlider(cr, seekR, progress, vs.wavePhase, useWavy,
                         blended.colPrimary, blended.colSecondaryContainer,
                         ap.m3.m3onSecondaryContainer, ap.m3.m3onPrimary,
                         vs.draggingSeek && vs.dragPlayer == p.dbusName);
      if (p.canSeek && p.lengthSec > 0.1) {
        vs.hits.push_back({MediaHitKind::SeekSlider, seekR, p.dbusName,
                           p.lengthSec, animIdFor(i, 4)});
      }

      cairo_restore(cr);

      curY += kWidgetH - kElevationMargin;
    }
  }

  if (open < 0.999) {
    cairo_pop_group_to_source(cr);
    cairo_paint_with_alpha(cr, open);
  }
  cairo_restore(cr);
}

MediaHitZone hitTestMediaControls(const MediaControlsViewState &vs, double x,
                                  double y) {
  for (int i = static_cast<int>(vs.hits.size()) - 1; i >= 0; --i) {
    if (vs.hits[i].rect.contains(x, y))
      return vs.hits[i];
  }
  return {};
}

MediaControls::MediaControls(WaylandApp &wl, BarServices &svc)
    : wl_(wl), svc_(svc), surface_(wl) {
  surface_.onRender = [this](cairo_t *cr, int w, int h) { render(cr, w, h); };
  surface_.onConfigured = [this](int, int) {
    if (open_) {
      wl_.addDismissableSurface(surface_.surface(), [this]() { close(); });
    }
    surface_.requestFrame();
  };
  surface_.onPointerMotion = [this](double x, double y) { handleMotion(x, y); };
  surface_.onPointerLeave = [this]() { handleLeave(); };
  surface_.onPointerButton = [this](uint32_t btn, bool pressed, double x,
                                    double y, uint32_t) {
    handleButton(btn, pressed, x, y);
  };
  surface_.onKey = [this](uint32_t sym, uint32_t mods,
                          const std::string &utf8) {
    handleKey(sym, mods, utf8);
  };
}

MediaControls::~MediaControls() {
  *alive_ = false;
  svc_.spectrum.stop();
  if (surface_.surface())
    wl_.removeDismissableSurface(surface_.surface());
  surface_.destroy();
}

void MediaControls::ensureArtLoaded(const MprisState &p) {
  if (p.artUrl.empty())
    return;
  if (vs_.artCache.find(p.artUrl) != vs_.artCache.end())
    return;
  if (downloadingUrls_.count(p.artUrl) > 0)
    return;

  uint64_t now = steadyNowMs();
  auto fit = failedUrls_.find(p.artUrl);
  if (fit != failedUrls_.end()) {
    if (now < fit->second)
      return;
    failedUrls_.erase(fit);
  }

  std::string local = filePathFromUrl(p.artUrl);
  if (local.empty() && !p.artUrl.empty() && p.artUrl[0] == '/')
    local = p.artUrl;
  if (!local.empty()) {
    downloadingUrls_.insert(p.artUrl);
    std::string url = p.artUrl;
    auto alive = alive_;
    auto decoded = std::make_shared<DecodedArt>();
    svc_.runner.runJob(
        [local, decoded]() { *decoded = decodeArtPixelsFromFile(local); },
        [this, alive, url, decoded]() {
          if (!*alive)
            return;
          downloadingUrls_.erase(url);
          if (decoded->loaded) {
            failedFileRetries_.erase(url);
            failedUrls_.erase(url);
            setArtCacheEntry(vs_, url, finalizeArtOnMainThread(*decoded));
            evictStaleCaches(vs_, svc_.mpris.players());
          } else {
            int retries = ++failedFileRetries_[url];
            if (retries < 3) {
              failedUrls_[url] = steadyNowMs() + 250;
            } else {
              failedFileRetries_.erase(url);
              if (failedUrls_.size() >= 32)
                failedUrls_.erase(failedUrls_.begin());
              failedUrls_[url] = steadyNowMs() + 10000;
            }
          }
          requestRedraw();
        });
    return;
  }

  if (p.artUrl.rfind("http://", 0) == 0 ||
      p.artUrl.rfind("https://", 0) == 0) {
    std::string dest = urlToLocalCachePath(p.artUrl);
    std::error_code ec;
    if (fs::exists(dest, ec) && fs::file_size(dest, ec) > 0) {
      downloadingUrls_.insert(p.artUrl);
      std::string url = p.artUrl;
      auto alive = alive_;
      auto decoded = std::make_shared<DecodedArt>();
      svc_.runner.runJob(
          [dest, decoded]() { *decoded = decodeArtPixelsFromFile(dest); },
          [this, alive, url, decoded]() {
            if (!*alive)
              return;
            downloadingUrls_.erase(url);
            setArtCacheEntry(vs_, url, finalizeArtOnMainThread(*decoded));
            evictStaleCaches(vs_, svc_.mpris.players());
            requestRedraw();
          });
      return;
    }
    fs::create_directories(fs::path(dest).parent_path(), ec);
    downloadingUrls_.insert(p.artUrl);
    std::string url = p.artUrl;
    uint64_t seq = gTmpDownloadSeq.fetch_add(1, std::memory_order_relaxed);
    std::string tmpDest = dest + "." + std::to_string(getpid()) + "." +
                          std::to_string(seq) + ".tmp";
    auto alive = alive_;
    auto decoded = std::make_shared<DecodedArt>();
    auto ok = std::make_shared<bool>(false);
    svc_.runner.runJob(
        [url, dest, tmpDest, decoded, ok]() {
          int code = -1;
          ProcessRunner::runSync({"curl", "-4", "-sSL", "--max-time", "8", "-o",
                                  tmpDest, "--", url},
                                 &code);
          std::error_code ec2;
          if (code == 0 && fs::exists(tmpDest, ec2) &&
              fs::file_size(tmpDest, ec2) > 0) {
            fs::rename(tmpDest, dest, ec2);
            if (!ec2) {
              *decoded = decodeArtPixelsFromFile(dest);
              *ok = decoded->loaded;
              return;
            }
          }
          fs::remove(tmpDest, ec2);
        },
        [this, alive, url, decoded, ok]() {
          if (!*alive)
            return;
          downloadingUrls_.erase(url);
          if (*ok) {
            failedUrls_.erase(url);
            setArtCacheEntry(vs_, url, finalizeArtOnMainThread(*decoded));
            evictStaleCaches(vs_, svc_.mpris.players());
          } else {
            if (failedUrls_.size() >= 32)
              failedUrls_.erase(failedUrls_.begin());
            failedUrls_[url] = steadyNowMs() + 30000;
          }
          requestRedraw();
        });
  }
}

void MediaControls::updateSurfaceGeometry() {
  if (!surface_.isCreated() || !output_)
    return;
  int32_t h = computeSurfaceHeight(svc_);
  if (h != lastHeight_) {
    lastHeight_ = h;
    surface_.setSize(kWidgetW, h);
    surface_.commitState();
  }
}

void MediaControls::open(double anchorCenterX) {
  if (open_)
    return;
  if (!output_ && !wl_.outputs().empty())
    output_ = wl_.outputs().front().get();
  if (!output_)
    return;

  open_ = true;
  anchorCenterX_ = anchorCenterX;
  svc_.state.mediaControlsOpen = true;
  svc_.mpris.setFastPoll(true);
  svc_.mpris.refresh();
  svc_.spectrum.start();

  const auto &cfg = svc_.cfg.config();
  int32_t edgeMargin = svc_.cfg.appearance().sizes.panelMarginFromBar(
      svc_.state.barOpen, cfg.cornerStyle, kElevationMargin);
  int32_t top = cfg.bottom ? 0 : edgeMargin;
  int32_t bottom = cfg.bottom ? edgeMargin : 0;
  int32_t marginLeft =
      (anchorCenterX_ >= 0.0)
          ? static_cast<int32_t>(std::round(anchorCenterX_ - kWidgetW * 0.5))
          : (output_->width / 2 - 90 - kWidgetW);
  marginLeft = std::clamp(marginLeft, 10,
                          std::max(10, output_->width - kWidgetW - 10));
  int32_t h = computeSurfaceHeight(svc_);
  lastHeight_ = h;

  uint32_t anchor = (cfg.bottom ? ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM
                                : ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP) |
                    ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT;
  surface_.create(output_->output, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, anchor,
                  kWidgetW, h, "quickshell:mediaControls",
                  ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_ON_DEMAND, -1,
                  top, 0, bottom, marginLeft);

  // Keep alpha at 1.0 so Hyprland ignore_alpha=0.79 blur never flashes; slide 8px out from bar with M3E spring.
  openAnim_.animateFromTo(0.0, 1.0, motion::spatialFast(), steadyNowMs());
  vs_.openFrac = 1.0;
  vs_.openSpatial = 0.0;
  for (const auto &p : svc_.mpris.players())
    ensureArtLoaded(p);
  requestRedraw();
  if (onStateChanged)
    onStateChanged();
}

void MediaControls::applyConfig() {
  if (!open_ || !surface_.isCreated() || !output_)
    return;
  const auto &cfg = svc_.cfg.config();
  int32_t edgeMargin = svc_.cfg.appearance().sizes.panelMarginFromBar(
      svc_.state.barOpen, cfg.cornerStyle, kElevationMargin);
  int32_t top = cfg.bottom ? 0 : edgeMargin;
  int32_t bottom = cfg.bottom ? edgeMargin : 0;
  int32_t marginLeft =
      (anchorCenterX_ >= 0.0)
          ? static_cast<int32_t>(std::round(anchorCenterX_ - kWidgetW * 0.5))
          : (output_->width / 2 - 90 - kWidgetW);
  marginLeft = std::clamp(marginLeft, 10,
                          std::max(10, output_->width - kWidgetW - 10));
  uint32_t anchor = (cfg.bottom ? ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM
                                : ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP) |
                    ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT;
  surface_.setAnchor(anchor);
  surface_.setExclusiveZone(-1);
  surface_.setMargins(top, 0, bottom, marginLeft);
  surface_.commitState();
  requestRedraw();
}

void MediaControls::close() {
  if (!open_)
    return;
  open_ = false;
  svc_.state.mediaControlsOpen = false;
  svc_.mpris.setFastPoll(false);
  svc_.spectrum.stop();
  vs_.draggingSeek = false;
  vs_.hoverAnims.clear();
  openAnim_.animateTo(0.0, motion::effectsDefault(), steadyNowMs());
  if (surface_.surface())
    wl_.removeDismissableSurface(surface_.surface());
  surface_.destroy();
  if (onStateChanged)
    onStateChanged();
}

void MediaControls::toggle(double anchorCenterX) {
  if (open_)
    close();
  else
    open(anchorCenterX);
}

void MediaControls::tick(uint64_t nowMs) {
  if (!open_ || !surface_.isCreated())
    return;

  updateSurfaceGeometry();

  double dt = (lastFrameMs_ > 0 && nowMs > lastFrameMs_)
                  ? std::min(0.05, static_cast<double>(nowMs - lastFrameMs_) / 1000.0)
                  : 0.016;
  lastFrameMs_ = nowMs;

  bool dirty = false;
  dirty |= openAnim_.update(nowMs);
  vs_.openSpatial = openAnim_.value();
  vs_.openFrac = 1.0;
  dirty |= vs_.hoverAnims.tick(nowMs, open_);

  const auto &liveBands = svc_.spectrum.bands();
  double attackAlpha = 1.0 - std::exp(-dt / 0.028);
  double releaseAlpha = 1.0 - std::exp(-dt / 0.110);
  bool anyPlaying = false;
  bool anyBandEnergy = false;
  for (const auto &p : svc_.mpris.players()) {
    ensureArtLoaded(p);
    std::string curTitle = cleanMusicTitle(p.trackTitle);
    if (curTitle.empty())
      curTitle = "Untitled";
    std::string curArtist = p.trackArtist.empty() ? p.identity : p.trackArtist;
    auto &pa = vs_.playerAnims[p.dbusName];
    if (!pa.initialized) {
      pa.initialized = true;
      pa.playMorph.setImmediate(p.isPlaying ? 1.0 : 0.0);
      pa.displayBands.assign(AudioSpectrumService::kNumBands, 0.0);
      if (p.isPlaying) {
        size_t cnt = std::min(pa.displayBands.size(), liveBands.size());
        for (size_t k = 0; k < cnt; ++k)
          pa.displayBands[k] = std::clamp(liveBands[k], 0.0, 1.0);
      }
      pa.lastTitle = curTitle;
      pa.prevTitle = curTitle;
      pa.titleAnim.setImmediate(1.0);
      pa.lastArtist = curArtist;
      pa.prevArtist = curArtist;
      pa.artistAnim.setImmediate(1.0);
      pa.lastPosSec = p.positionSec;
      pa.lastPosSyncMs = nowMs;
    } else {
      if (pa.displayBands.size() != AudioSpectrumService::kNumBands) {
        pa.displayBands.assign(AudioSpectrumService::kNumBands, 0.0);
      }
      if (!p.isPlaying || pa.lastPosSyncMs == 0) {
        pa.lastPosSec = p.positionSec;
        pa.lastPosSyncMs = nowMs;
      } else if (nowMs >= pa.seekHoldUntilMs) {
        double interp =
            pa.lastPosSec +
            std::max(0.0, static_cast<double>(nowMs - pa.lastPosSyncMs) / 1000.0);
        if (std::abs(p.positionSec - interp) > 0.45) {
          pa.lastPosSec = p.positionSec;
          pa.lastPosSyncMs = nowMs;
        }
      }
      if (curTitle != pa.lastTitle) {
        pa.prevTitle = pa.lastTitle;
        pa.lastTitle = curTitle;
        pa.titleAnim.setImmediate(0.0);
        pa.titleAnim.animateTo(1.0, motion::spatialFast(), nowMs);
        dirty = true;
      }
      if (curArtist != pa.lastArtist) {
        pa.prevArtist = pa.lastArtist;
        pa.lastArtist = curArtist;
        pa.artistAnim.setImmediate(0.0);
        pa.artistAnim.animateTo(1.0, motion::spatialFast(), nowMs);
        dirty = true;
      }
      dirty |= motion::driveSpring(pa.playMorph, p.isPlaying ? 1.0 : 0.0,
                                   motion::spatialFast(), nowMs);
      for (size_t k = 0; k < pa.displayBands.size(); ++k) {
        double tgt = (p.isPlaying && k < liveBands.size())
                         ? std::clamp(liveBands[k], 0.0, 1.0)
                         : 0.0;
        double cur = pa.displayBands[k];
        double alpha = (tgt > cur) ? attackAlpha : releaseAlpha;
        double next = cur + (tgt - cur) * alpha;
        if (tgt <= 0.002 && next < 0.002)
          next = 0.0;
        if (std::abs(next - cur) > 1e-4) {
          pa.displayBands[k] = next;
          dirty = true;
        }
        if (next > 0.002)
          anyBandEnergy = true;
      }
      dirty |= pa.titleAnim.update(nowMs);
      dirty |= pa.artistAnim.update(nowMs);
    }
    if (p.isPlaying)
      anyPlaying = true;
  }

  if (anyPlaying) {
    vs_.wavePhase = static_cast<double>(nowMs) / 400.0;
    dirty = true;
  }
  (void)anyBandEnergy;
  evictStaleCaches(vs_, svc_.mpris.players());

  if (dirty)
    requestRedraw();
}

uint64_t MediaControls::nextWakeupMs(uint64_t) const {
  if (!open_ || !surface_.isCreated())
    return std::numeric_limits<uint64_t>::max();
  if (openAnim_.running() || vs_.hoverAnims.running())
    return surface_.isFramePending() ? 50 : 0;
  for (const auto &p : svc_.mpris.players()) {
    if (p.isPlaying)
      return surface_.isFramePending() ? 50 : 0;
  }
  for (const auto &[k, pa] : vs_.playerAnims) {
    if (pa.playMorph.running() || pa.titleAnim.running() ||
        pa.artistAnim.running())
      return surface_.isFramePending() ? 50 : 0;
    for (double v : pa.displayBands) {
      if (v > 0.002)
        return surface_.isFramePending() ? 50 : 0;
    }
  }
  return std::numeric_limits<uint64_t>::max();
}

void MediaControls::requestRedraw() {
  if (surface_.isCreated())
    surface_.requestFrame();
}

void MediaControls::preloadArtForPlayers() {
  for (const auto &p : svc_.mpris.players())
    ensureArtLoaded(p);
}

void MediaControls::render(cairo_t *cr, int w, int h) {
  renderMediaControls(cr, svc_, w, h, vs_, steadyNowMs());
}

void MediaControls::handleMotion(double x, double y) {
  uint64_t now = steadyNowMs();
  if (vs_.draggingSeek) {
    for (const auto &h : vs_.hits) {
      if (h.kind == MediaHitKind::SeekSlider && h.dbusName == vs_.dragPlayer) {
        vs_.dragSeekFrac =
            std::clamp((x - h.rect.x) / std::max(1.0, h.rect.w), 0.0, 1.0);
        requestRedraw();
        return;
      }
    }
    return;
  }
  auto hit = hitTestMediaControls(vs_, x, y);
  int prevHover = vs_.hoverAnims.hoveredId();
  vs_.hoverAnims.setHovered(hit.animId, now);
  bool clickable = (hit.kind == MediaHitKind::PlayPause ||
                    hit.kind == MediaHitKind::Prev ||
                    hit.kind == MediaHitKind::Next ||
                    hit.kind == MediaHitKind::SeekSlider);
  wl_.setCursor(clickable ? CursorKind::Pointer : CursorKind::Default);
  if (vs_.hoverAnims.hoveredId() != prevHover)
    requestRedraw();
}

void MediaControls::handleLeave() {
  vs_.hoverAnims.onPointerLeave(steadyNowMs());
  wl_.setCursor(CursorKind::Default);
  requestRedraw();
}

void MediaControls::handleButton(uint32_t btn, bool pressed, double x,
                                 double y) {
  if (btn != BTN_LEFT)
    return;
  uint64_t now = steadyNowMs();
  if (!pressed) {
    if (vs_.draggingSeek) {
      for (const auto &h : vs_.hits) {
        if (h.kind == MediaHitKind::SeekSlider &&
            h.dbusName == vs_.dragPlayer) {
          double targetSec = vs_.dragSeekFrac * h.durationSec;
          auto &pa = vs_.playerAnims[h.dbusName];
          pa.lastPosSec = targetSec;
          pa.lastPosSyncMs = now;
          pa.seekHoldUntilMs = now + 450;
          svc_.mpris.seekTo(targetSec, h.dbusName);
          break;
        }
      }
      vs_.draggingSeek = false;
      vs_.dragPlayer.clear();
    }
    vs_.hoverAnims.setPressed(0, false, now);
    requestRedraw();
    return;
  }

  auto hit = hitTestMediaControls(vs_, x, y);
  if (hit.animId != 0)
    vs_.hoverAnims.setPressed(hit.animId, true, now);
  switch (hit.kind) {
  case MediaHitKind::PlayPause:
    svc_.mpris.togglePlaying(hit.dbusName);
    break;
  case MediaHitKind::Prev:
    svc_.mpris.previous(hit.dbusName);
    break;
  case MediaHitKind::Next:
    svc_.mpris.next(hit.dbusName);
    break;
  case MediaHitKind::SeekSlider:
    vs_.draggingSeek = true;
    vs_.dragPlayer = hit.dbusName;
    vs_.dragSeekFrac =
        std::clamp((x - hit.rect.x) / std::max(1.0, hit.rect.w), 0.0, 1.0);
    break;
  default:
    break;
  }
  requestRedraw();
}

void MediaControls::handleKey(uint32_t keysym, uint32_t, const std::string &) {
  if (keysym == XKB_KEY_Escape) {
    close();
  }
}

} // namespace lbar::media
