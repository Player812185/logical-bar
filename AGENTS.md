### `AGENTS.md`
Guidelines and technical context for AI agents working on this repository.

## Project Overview

`logical-bar` is a single-package C++20 desktop shell suite for Linux/Wayland (Hyprland), porting the bar, left/right sidebars, popups, media controls, and OSD from `quickshell/ii` onto the `logical-ai` stack:

- **Windowing / Shell:** Wayland + `wlr-layer-shell-unstable-v1` + `hyprland-focus-grab-v1`
- **Rendering:** Cairo + PangoCairo via `logical-ui` (`liblogical-ui.so.1`, v1.0.0)
- **Targets:** `logical_bar_core` (static lib), `logical-bar` (binary), `logical-bar-tests` (tests + snapshots in `build/snapshots/`)

Keeping the bar and both sidebars in one process allows shared `autoHide` logic (`sidebarLeftOpen || sidebarRightOpen`), a single `hyprland-focus-grab-v1` manager on one `wl_display`, and shared background services.

## Repository Layout

- `src/bar/` — Panel (`BarWindow`, `BarWindowRender`), popups (`BarPopups`), and shared state (`BarState`).
- `src/sidebar_right/` — `SidebarRight`, `SidebarRightRender`: `SystemButtonRow`, `QuickSliders`, `AndroidQuickPanel` (edit mode, drag-and-drop, `ContainerTransform`), `ClassicQuickPanel`, grouped notifications, `BottomWidgetGroup` (Calendar, To Do, Pomodoro/Stopwatch), and modal dialogs (Wi-Fi, Bluetooth, Volume, Night Light, KDE Connect).
- `libs/logical-pkg/` — Standalone C++20 static library (`logical_pkg`, namespace `lpkg`) with zero UI/Wayland/GLib deps for bidirectional RPM/DNF package management (`rpm -q`, `sudo -S` stdin pipe, PTY-streamed `dnf5`/`dnf4` stage & progress parser, `eventfd` wakeup).
- `src/sidebar_left/` — `SidebarLeft`, `SidebarLeftRender`: dockable `LayerSurface` (460 / 750 px, pin) and detachable `XdgWindow`; `Intelligence` (`PackageManagerView` managing `logical-ai` install/remove via `logical-pkg`), `Translator` (`trans`), optional `Anime`.
- `src/media/` — `MediaControls.cpp` (MPRIS popup, blurred cover art, HSL `adaptToAccent`, `WaveVisualizer`, wavy seek bar).
- `src/osd/` — `OnScreenDisplay.cpp` (volume, brightness, gamma capsule).
- `src/services/` — Background integrations (Hyprland, Audio/`wpctl`, Brightness/`hyprsunset`, Network/`nmcli`, Bluetooth, Battery, MPRIS, Weather, SysTray/DBusMenu, Notifications, Todo, Recording, Resources, SystemInfo, Timers, QuickToggles, Translator, IconTheme, DesktopEntries).
- `src/ui/` — Local UI primitives (`BarPrimitives.{hpp,cpp}`), `TextFieldController.hpp`, and reusable `PackageManagerView.{hpp,cpp}`.
- `src/core/`, `src/wayland/` — Config watching (`inotify`), theme palette (`AppearancePalette`), IPC socket, Wayland layer shell.

All popups, OSD, media controls, and sidebars are positioned exactly **8 px** from the panel edge (top or bottom).

## Build, Test, and Verification

```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure -V
```

Always build and run ctest after making changes.
Snapshot tests render into build/snapshots/ (multiple bar styles/states, 6 popups, 7 right-sidebar states, 8 left-sidebar states including Logical AI package manager states). Check visual output when modifying rendering or layout.
Using logical-ui (lui namespace)

Single include: #include <logical-ui/LogicalUI.hpp>. Immediate-mode drawing toolkit (does not manage windows, input, or clocks).

Core Rules & Gotchas
Always call theme.recomputeColors(...) after creating a lui::Theme or modifying theme.m3; otherwise theme.colors.* are all transparent.
Thread safety: Single-threaded only (render thread). Pango/Cairo caches are global and unlocked.
Coordinates & time: Logical pixels (double); monotonic milliseconds (uint64_t nowMs).
Color::mix(a, b, pct) — pct is the weight of the first argument (a).
ControlAnimSet IDs must be non-zero (0 means "none").
Move-only objects: Keep lui::InputTextLayout alive across frames; do not recreate it every frame.
UTF-8: All string offsets are UTF-8 byte offsets; use lui::utf8* helpers, never ±1.
Markup: Always sanitize user text with lui::escapePangoMarkup(...) before passing to Pango markup functions.
Fonts: Defaults are "Google Sans Flex", "JetBrains Mono, monospace", and "Material Symbols Rounded" (icons are ligature strings; missing font renders literal text).
Frame scheduling: Keep redrawing while any update()/tick() returns true, running() is true, or a loading indicator / aura / blinking caret is visible.
Known logical-ui Gaps & Local Replacements

Do not blindly switch back to broken or missing logical-ui APIs without checking API_TODO.md:

Do NOT include or call Components.hpp: It exists in /usr/include/logical-ui/, but is not included by LogicalUI.hpp and no symbols from it are exported in liblogical-ui.so (causes undefined reference).
Text rendering: Prefer ui::drawUiText / ui::measureUiText over lui::drawText (fixes CAIRO_HINT_METRICS_OFF, tight clipping, and Google Sans Flex opsz/wght mismatch vs Qt).
Icons: Prefer ui::drawSymbol over lui::drawMaterialSymbol (supports fractional FILL, dynamic opsz, calibrated wght = 360 + 180 * fill, and optical centering).
Hover animations: Prefer ui::HoverAnimSet (EffectsDefault, eraseRange) over lui::ControlAnimSet (EffectsFast, stiffness = 3800) for panel hover effects.
Custom primitives in src/ui/BarPrimitives.{hpp,cpp}: Use existing local helpers (drawRoundedRectCorners, drawRoundCorner, drawClippedFilledCircularProgress, drawClippedProgressBar, drawCircularProgress, drawM3Slider, drawToolbarTabBar, drawSecondaryTabBar, AnimatedTabIndexPair, drawMaterialShape, drawPopupCard, drawStyledTooltip, drawDivider) rather than duplicating them.
Theme sync: lui::Theme defaults differ slightly from Appearance.qml (autoContentTransparency and colLayer0Border); keep colors synced through AppearancePalette.
Configuration & Tile Manifests
System defaults: /etc/logical-bar/config.json, /etc/logical-bar/tiles.d/*.json
Shared ecosystem config: ~/.config/logical/system.json
Primary user config: ~/.config/logical/bar.json
Settings manifest: /etc/logical-settings.d/30-logical-bar.json
User tile overrides: ~/.config/logical-bar/tiles.d/*.json
Color scheme: ~/.config/logical/colors.json (fallback: ~/.local/state/quickshell/user/generated/colors.json)
Live reload IPC: logical-bar --ipc "reload"
Git Workflow (Required)
Commit every change as soon as it is complete and verified (do not batch unrelated edits together).
Write a clear, concise commit message describing what changed.
Always append the following trailer at the end of every commit message (replace the model/agent name as appropriate):
Co-Authored-by: Antigravity (Model Name, e.g. Gemini Neon) <antigravity@localhost>
