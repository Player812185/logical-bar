# logical-bar

A pure C++20 desktop shell suite for Linux (Hyprland / Wayland), implementing a customizable panel, sliding left and right sidebars, popups, media controls, and OSD indicators on top of `wlr-layer-shell-unstable-v1`, Cairo/PangoCairo, and `logical-ui`.

## Features

- **Panel (`bar`)** — Top or bottom placement in **Hug**, **Float**, **Plain**, or **Borderless** style, with configurable widget zones (`bar.layout`), auto-hide, transparency, and light/dark Material 3 theming.
  - Widgets: `sidebarLeft`, `activeWindow`, `resources`, `media`, `workspaces`, `clock`, `utilButtons`, `battery`, `weather`, `tray` (drag-and-drop & overflow), `recording`, `sidebarRight`, and `spacer`.
- **Media Controls (`mediaControls`)** — Up to 3 active MPRIS players, cover-art adaptive colors with blurred backdrop, live wave visualizer, and draggable wavy seek bar.
- **On-Screen Display (`osd`)** — Floating capsule anchored 8 px from the panel for volume, brightness, and gamma.
- **Right Sidebar (`sidebarRight`)** — System row, brightness/gamma/volume/mic sliders, Android/Classic Quick Tiles (drag-and-drop edit mode + custom JSON tile manifests in `tiles.d/`), built-in dialogs (Wi-Fi, Bluetooth, Volume, Night Light, KDE Connect), grouped notifications, and a collapsible bottom section (Calendar, To Do, Pomodoro/Stopwatch).
- **Left Sidebar (`sidebarLeft`)** — Dockable or detachable window (`460 ↔ 750 px`) with **Intelligence** (install/remove `logical-ai` via DNF with inline `sudo` password prompt, loading indicator, live stage/progress tracking, and expandable log), **Translator**, and optional **Anime** tab.

## Architecture

Everything is packaged into a single target set (`logical_bar_core` static library, `logical-bar` binary, `logical-bar-tests`) so the bar and sidebars share `autoHide`, `hyprland-focus-grab-v1`, and background services:

| Path | Responsibility |
|---|---|
| `src/bar/` | Panel window, rendering, popups, shared `BarState` |
| `src/sidebar_right/` | Quick panel, sliders, notifications, dialogs, calendar/todo/timer |
| `libs/logical-pkg/` | Standalone C++20 DNF/RPM package manager library (`logical_pkg`, no UI deps) |
| `src/sidebar_left/` | Intelligence package manager, translator, dockable/detachable surface |
| `src/media/`, `src/osd/` | Media controls popup and OSD indicator |
| `src/services/` | Hyprland, Audio, Brightness, Network, Bluetooth, Battery, MPRIS, Weather, SysTray, Notifications, Translator, etc. |
| `src/ui/` | Custom widgets/primitives (`BarPrimitives`), `PackageManagerView`, and `TextFieldController` over `logical-ui` |
| `src/core/`, `src/wayland/` | Config watching (`inotify`), IPC socket, Wayland layer shell & focus grab |

## Build & Test

Requires a C++20 compiler, CMake, Ninja, Cairo, PangoCairo, and `logical-ui`.

```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure -V
```

Screenshot snapshots are written to build/snapshots/.

Usage & IPC
logical-bar --daemon
logical-bar --quit
Command	Action
logical-bar --ipc "bar toggle|open|close"	Control the main panel
logical-bar --ipc "sidebarLeft toggle|open|close|detach"	Control or detach the left sidebar
logical-bar --ipc "sidebarRight toggle|open|close"	Control the right sidebar
logical-bar --ipc "mediaControls toggle|open|close"	Control the media player popup
logical-bar --ipc "osd volume|brightness|gamma|hide"	Show or hide the OSD
logical-bar --ipc "reload"	Reload config, theme, and tile manifests
Keybindings
Right Sidebar: Esc (dismiss/close), Ctrl+PageUp/PageDown (switch bottom tabs), N (new To Do item), Space/S (start/pause timer), R (reset), L (lap).
Left Sidebar: Esc (dismiss/close), Ctrl+O (toggle width), Ctrl+P (pin exclusiveZone), Ctrl+D (detach/attach), Ctrl+PageUp/PageDown (switch tabs).
Configuration
/etc/logical-bar/config.json & /etc/logical-bar/tiles.d/*.json — system defaults
~/.config/illogical-impulse/config.json — primary user config
~/.config/logical-bar/config.json & ~/.config/logical-bar/tiles.d/*.json — user overrides and custom quick tiles
~/.local/state/quickshell/user/generated/colors.json — generated color scheme

See API_TODO.md for known logical-ui limitations and custom workarounds.
