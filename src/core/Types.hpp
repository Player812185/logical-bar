#pragma once

#include <logical-ui/LogicalUI.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <ctime>
#include <string>
#include <vector>

namespace lbar {

using lui::AnimValue;
using lui::Color;
using lui::EasingType;
using lui::MaterialColors;
using lui::Rect;
using lui::SpringSpec;
using lui::Vec2;

// Exact analytical closed-form damped harmonic oscillator with double-precision
// monotonic timestamps (avoids 1ms integer dt jitter at 120-240 Hz).
class SpringValue {
public:
  SpringValue() = default;
  explicit SpringValue(double initial) : value_(initial), target_(initial) {}

  void setImmediate(double v) {
    value_ = target_ = v;
    velocity_ = 0.0;
    running_ = false;
  }

  void animateTo(double target, SpringSpec spec, double nowMs) {
    if (running_ && nowMs > lastMs_) {
      update(nowMs);
    }
    if (std::abs(target - target_) <= spec.posEps * 0.25 &&
        std::abs(spec.stiffness - spec_.stiffness) < 1e-6 &&
        std::abs(spec.dampingRatio - spec_.dampingRatio) < 1e-6) {
      if (running_ || (std::abs(value_ - target) <= spec.posEps &&
                       std::abs(velocity_) <= spec.velEps)) {
        return;
      }
    }
    target_ = target;
    spec_ = spec;
    if (std::abs(value_ - target_) <= spec_.posEps &&
        std::abs(velocity_) <= spec_.velEps) {
      value_ = target_;
      velocity_ = 0.0;
      running_ = false;
      return;
    }
    if (!running_) {
      lastMs_ = nowMs;
      running_ = true;
    }
  }

  void animateFromTo(double from, double to, SpringSpec spec, double nowMs,
                     double initialVel = 0.0) {
    value_ = from;
    target_ = to;
    velocity_ = initialVel;
    spec_ = spec;
    lastMs_ = nowMs;
    if (std::abs(value_ - target_) <= spec_.posEps &&
        std::abs(velocity_) <= spec_.velEps) {
      value_ = target_;
      velocity_ = 0.0;
      running_ = false;
    } else {
      running_ = true;
    }
  }

  void impulse(double deltaVel, double nowMs) {
    if (running_ && nowMs > lastMs_) {
      update(nowMs);
    }
    velocity_ += deltaVel;
    if (!running_) {
      lastMs_ = nowMs;
      running_ = true;
    }
  }

  void stepDeltaSec(double dtSec) {
    if (!running_ || dtSec <= 0.0)
      return;
    double dt = std::min(0.05, dtSec);
    double savedLast = lastMs_;
    update(lastMs_ + dt * 1000.0);
    lastMs_ = savedLast;
  }

  bool update(double nowMs) {
    if (!running_)
      return false;
    if (nowMs <= lastMs_) {
      if (std::abs(value_ - target_) <= spec_.posEps &&
          std::abs(velocity_) <= spec_.velEps) {
        value_ = target_;
        velocity_ = 0.0;
        running_ = false;
      }
      return false;
    }
    double dt = std::min(0.05, (nowMs - lastMs_) / 1000.0);
    lastMs_ = nowMs;

    double omega = std::sqrt(std::max(1e-6, spec_.stiffness));
    double zeta = std::max(0.0, spec_.dampingRatio);
    double x0 = value_ - target_;
    double v0 = velocity_;

    double x1 = 0.0;
    double v1 = 0.0;
    if (zeta < 1.0 - 1e-4) {
      double wd = omega * std::sqrt(1.0 - zeta * zeta);
      double e = std::exp(-zeta * omega * dt);
      double c = std::cos(wd * dt);
      double s = std::sin(wd * dt);
      double b = (v0 + zeta * omega * x0) / wd;
      x1 = e * (x0 * c + b * s);
      v1 = e * ((b * wd - x0 * zeta * omega) * c -
                (x0 * wd + b * zeta * omega) * s);
    } else if (zeta > 1.0 + 1e-4) {
      double g = omega * std::sqrt(zeta * zeta - 1.0);
      double r1 = -omega * zeta + g;
      double r2 = -omega * zeta - g;
      double c1 = (v0 - r2 * x0) / (2.0 * g);
      double c2 = x0 - c1;
      double e1 = std::exp(r1 * dt);
      double e2 = std::exp(r2 * dt);
      x1 = c1 * e1 + c2 * e2;
      v1 = c1 * r1 * e1 + c2 * r2 * e2;
    } else {
      double e = std::exp(-omega * dt);
      double b = v0 + omega * x0;
      x1 = e * (x0 + b * dt);
      v1 = e * (b - omega * (x0 + b * dt));
    }

    double prevVal = value_;
    value_ = target_ + x1;
    velocity_ = v1;

    if (std::abs(x1) <= spec_.posEps && std::abs(v1) <= spec_.velEps) {
      value_ = target_;
      velocity_ = 0.0;
      running_ = false;
    }
    return std::abs(value_ - prevVal) > 1e-7 || running_;
  }

  double value() const { return value_; }
  double target() const { return target_; }
  double velocity() const { return velocity_; }
  bool running() const { return running_; }

private:
  double value_ = 0.0;
  double target_ = 0.0;
  double velocity_ = 0.0;
  SpringSpec spec_ = SpringSpec::SpatialDefault();
  double lastMs_ = 0.0;
  bool running_ = false;
};

// Material 3 Expressive motion physics tokens (mass = 1.0)
namespace motion {
inline constexpr SpringSpec spatialFast() {
  return SpringSpec::SpatialFast(); // k=800, zeta=0.60
}
inline constexpr SpringSpec spatialDefault() {
  return SpringSpec::SpatialDefault(); // k=380, zeta=0.80
}
inline constexpr SpringSpec spatialSlow() {
  return SpringSpec::SpatialSlow(); // k=200, zeta=0.80
}
inline constexpr SpringSpec effectsFast() {
  return SpringSpec::EffectsFast(); // k=3800, zeta=1.00
}
inline constexpr SpringSpec effectsDefault() {
  return SpringSpec::EffectsDefault(); // k=1600, zeta=1.00
}
inline constexpr SpringSpec effectsSlow() {
  return SpringSpec::EffectsSlow(); // k=800, zeta=1.00
}
inline constexpr SpringSpec pixelSpatialFast() {
  return {800.0, 0.60, 0.02, 0.15};
}
inline constexpr SpringSpec pixelSpatialDefault() {
  return {380.0, 0.80, 0.02, 0.15};
}
inline constexpr SpringSpec pixelSmooth() {
  return {380.0, 1.00, 0.02, 0.15};
}
inline bool driveSpring(SpringValue &s, double target, SpringSpec spec,
                        double nowMs) {
  bool wasRunning = s.running();
  double before = s.value();
  bool changed = s.update(nowMs);
  s.animateTo(target, spec, nowMs);
  return changed || s.running() || (wasRunning != s.running()) ||
         std::abs(s.value() - before) > 1e-7;
}
} // namespace motion

uint64_t steadyNowMs();
double steadyNowMsF();
std::string homeDir();
std::string configDir();
std::string stateDir();
std::string cacheDir();
std::string runtimeDir();

std::string trimCopy(const std::string &s);
std::string toLowerCopy(const std::string &s);
std::string toTitleCase(const std::string &s);
std::string cleanMusicTitle(const std::string &title);
std::string formatKBToGB(double kb);
std::string formatDurationMmSs(int totalSeconds);
std::string formatUptime(double uptimeSeconds);
std::string formatTimeFromQtPattern(const std::tm &tmVal,
                                    const std::string &qtPattern,
                                    const std::string &localeName = "");
std::string shellQuote(const std::string &s);
std::string weatherIconForCode(const std::string &code);
std::string friendlyNotifTimeString(int64_t timestampMs, int64_t nowMs);
std::string abbreviateLayoutCode(const std::string &fullCode);
double parseHexLuminance(const Color &c);

struct AppearanceColors {
  Color colSubtext{};
  // Layer 0
  Color colLayer0Base{};
  Color colLayer0{};
  Color colOnLayer0{};
  Color colLayer0Hover{};
  Color colLayer0Active{};
  Color colLayer0Border{};
  // Layer 1
  Color colLayer1Base{};
  Color colLayer1{};
  Color colOnLayer1{};
  Color colOnLayer1Inactive{};
  Color colLayer1Hover{};
  Color colLayer1Active{};
  // Layer 2
  Color colLayer2Base{};
  Color colLayer2{};
  Color colLayer2Hover{};
  Color colLayer2Active{};
  Color colLayer2Disabled{};
  Color colOnLayer2{};
  Color colOnLayer2Disabled{};
  // Layer 3
  Color colLayer3Base{};
  Color colLayer3{};
  Color colLayer3Hover{};
  Color colLayer3Active{};
  Color colOnLayer3{};
  // Layer 4
  Color colLayer4Base{};
  Color colLayer4{};
  Color colLayer4Hover{};
  Color colLayer4Active{};
  Color colOnLayer4{};
  // Primary
  Color colPrimary{};
  Color colOnPrimary{};
  Color colPrimaryHover{};
  Color colPrimaryActive{};
  Color colPrimaryContainer{};
  Color colPrimaryContainerHover{};
  Color colPrimaryContainerActive{};
  Color colOnPrimaryContainer{};
  // Secondary
  Color colSecondary{};
  Color colSecondaryHover{};
  Color colSecondaryActive{};
  Color colOnSecondary{};
  Color colSecondaryContainer{};
  Color colSecondaryContainerHover{};
  Color colSecondaryContainerActive{};
  Color colOnSecondaryContainer{};
  // Tertiary
  Color colTertiary{};
  Color colTertiaryHover{};
  Color colTertiaryActive{};
  Color colTertiaryContainer{};
  Color colTertiaryContainerHover{};
  Color colTertiaryContainerActive{};
  Color colOnTertiary{};
  Color colOnTertiaryContainer{};
  // Surface
  Color colBackgroundSurfaceContainer{};
  Color colSurfaceContainerLow{};
  Color colSurfaceContainer{};
  Color colSurfaceContainerHigh{};
  Color colSurfaceContainerHighest{};
  Color colSurfaceContainerHighestHover{};
  Color colSurfaceContainerHighestActive{};
  Color colOnSurface{};
  Color colOnSurfaceVariant{};
  // Misc
  Color colTooltip{};
  Color colOnTooltip{};
  Color colScrim{};
  Color colShadow{};
  Color colOutline{};
  Color colOutlineVariant{};
  Color colError{};
  Color colErrorHover{};
  Color colErrorActive{};
  Color colOnError{};
  Color colErrorContainer{};
  Color colErrorContainerHover{};
  Color colErrorContainerActive{};
  Color colOnErrorContainer{};
};

struct AppearanceRounding {
  double unsharpen = 2.0;
  double unsharpenmore = 6.0;
  double verysmall = 8.0;
  double small = 12.0;
  double normal = 17.0;
  double large = 23.0;
  double verylarge = 30.0;
  double full = 9999.0;
  double screenRounding = 23.0;
  double windowRounding = 18.0;
};

struct AppearanceFontSizes {
  double smallest = 10.0;
  double smaller = 12.0;
  double smallie = 13.0;
  double small = 15.0;
  double normal = 16.0;
  double large = 17.0;
  double larger = 19.0;
  double huge = 22.0;
  double hugeass = 23.0;
  double title = 22.0;
};

struct AppearanceFontFamilies {
  std::string main = "Google Sans Flex";
  std::string numbers = "Google Sans Flex";
  std::string title = "Google Sans Flex";
  std::string iconMaterial = "Material Symbols Rounded";
  std::string iconNerd = "JetBrains Mono NF";
  std::string monospace = "JetBrains Mono NF";
  std::string reading = "Readex Pro";
  std::string expressive = "Space Grotesk";
};

struct AppearanceSizes {
  double baseBarHeight = 40.0;
  double barHeight = 40.0;
  double barCenterSideModuleWidth = 360.0;
  double barCenterSideModuleWidthShortened = 280.0;
  double barCenterSideModuleWidthHellaShortened = 190.0;
  double barShortenScreenWidthThreshold = 1200.0;
  double barHellaShortenScreenWidthThreshold = 1000.0;
  double elevationMargin = 10.0;
  double hyprlandGapsOut = 5.0;
  double sidebarWidth = 460.0;
  double sidebarWidthExtended = 750.0;
  double panelGapFromBar = 8.0;

  double barVisualEdge(int cornerStyle) const {
    return (cornerStyle == 1) ? (baseBarHeight + hyprlandGapsOut) : barHeight;
  }

  double barVisualOffset(bool barOpen, int cornerStyle) const {
    return barOpen ? barVisualEdge(cornerStyle) : 0.0;
  }

  int32_t barActiveExclusiveZone(bool barOpen, int cornerStyle,
                                 bool autoHideEnable, bool autoHidePushWindows,
                                 bool mustShow) const {
    if (!barOpen || (autoHideEnable && (!mustShow || !autoHidePushWindows)))
      return 0;
    return static_cast<int32_t>(std::round(barVisualEdge(cornerStyle)));
  }

  int32_t panelMarginFromBar(bool barOpen, int cornerStyle,
                             double cardEdgeInset) const {
    return std::max<int32_t>(
        0, static_cast<int32_t>(std::round(
               barVisualOffset(barOpen, cornerStyle) + panelGapFromBar -
               cardEdgeInset)));
  }
};

struct ExtraM3Colors {
  Color m3scrim = Color::fromHex("#000000");
  Color m3surfaceDim = Color::fromHex("#141313");
  Color m3surfaceVariant = Color::fromHex("#49464a");
  Color m3surfaceTint = Color::fromHex("#cbc4cb");
  Color m3success = Color::fromHex("#B5CCBA");
  Color m3onSuccess = Color::fromHex("#213528");
  Color m3successContainer = Color::fromHex("#374B3E");
  Color m3onSuccessContainer = Color::fromHex("#D1E9D6");
};

// Mirrors /home/fb24m/.config/quickshell/ii/modules/common/Appearance.qml
struct AppearancePalette {
  MaterialColors m3{};
  ExtraM3Colors extra{};
  AppearanceColors colors{};
  AppearanceRounding rounding{};
  AppearanceFontSizes fontSize{};
  AppearanceFontFamilies fontFamily{};
  AppearanceSizes sizes{};
  lui::Theme luiTheme{};
  double backgroundTransparency = 0.0;
  double contentTransparency = 0.9;
  double wallpaperVibrancy = 0.3;

  void applyBaselineScheme(bool dark);
  void recompute(bool extraBackgroundTint, bool transparencyEnable,
                 bool transparencyAutomatic, double manualBgTransparency,
                 double manualContentTransparency, int cornerStyle,
                 bool barVerbose, double vibrancy = 0.3);
};

} // namespace lbar
