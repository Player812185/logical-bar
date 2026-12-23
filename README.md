# logical-bar

Чистая C++20 реализация верхней панели (`modules/ii/bar`) и выезжающих боковых панелей (`modules/ii/sidebarLeft`, `modules/ii/sidebarRight`) из `/home/fb24m/.config/quickshell/ii` на стеке `logical-ai` (Wayland + `wlr-layer-shell-unstable-v1`, Cairo + PangoCairo, `logical-ui`).

## Архитектура (единый пакет)

Верхняя панель и обе боковые панели объединены в один пакет `logical-bar` (статическая библиотека `logical_bar_core` + бинарник `logical-bar` + тесты `logical-bar-tests`) с чётким разделением модулей:

- `src/bar/` — верхняя панель (`BarWindow`, `BarWindowRender`), попапы (`BarPopups`) и общие сервисы (`BarState`).
- `src/sidebar_right/` — правая боковая панель (`SidebarRight`, `SidebarRightRender`): `SystemButtonRow`, `QuickSliders`, `AndroidQuickPanel` (с `editMode`) и `ClassicQuickPanel`, список уведомлений, нижний `BottomWidgetGroup` (Календарь, To Do с FAB и модалкой, Pomodoro + Секундомер) и модальные диалоги (`WifiDialog`, `BluetoothDialog`, `VolumeDialog`, `NightLightDialog`, `KdeConnectDialog`).
- `src/sidebar_left/` — левая боковая панель (`SidebarLeft`, `SidebarLeftRender`): прикрепляемая `LayerSurface` (460 / 750px, pin) и открепляемое `XdgWindow`; вкладки `Intelligence` (AI-чат с `/`-командами, автодополнением, `<think>`-блоком и кэшированным `lui::MarkdownDoc` + LaTeX), `Translator` (на базе `trans`) и опциональная заглушка `Anime`.
- `src/services/` — общие фоновые сервисы (Hyprland, Audio/`wpctl`, Brightness/`hyprsunset`, Network/`nmcli`, Bluetooth, Battery, MPRIS, Weather, SysTray/DBusMenu, Notifications, Todo, Recording, Resources, SystemInfo, Timers, QuickToggles, AiChat, Translator, IconTheme, DesktopEntries).
- `src/ui/` — кастомные примитивы (`BarPrimitives`) и контроллер ввода (`TextFieldController`) поверх `logical-ui`.
- `src/core/` и `src/wayland/` — конфиг с inotify (`~/.config/illogical-impulse/config.json`, `colors.json`), IPC-сокет и Wayland-слой с `hyprland-focus-grab-v1`.

Причина объединения в один пакет: прямое переключение боковых панелей из бара, общая логика `autoHide` с учётом `sidebarLeftOpen || sidebarRightOpen`, общий `hyprland-focus-grab-v1` (постоянная панель + dismissible-поверхности на одном `wl_display`) и общие сервисы.

## Сборка и тесты

```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure -V
```

Скриншотные снапшоты генерируются в `build/snapshots/` (бар в режимах Hug/Float/Borderless/Bottom/Light/Shortened/HellaShortened, 6 попапов, 7 состояний правой панели и 4 состояния левой панели).

## Запуск и IPC

```bash
logical-bar --help
logical-bar --daemon

logical-bar --ipc "bar toggle"
logical-bar --ipc "sidebarLeft toggle"
logical-bar --ipc "sidebarLeft detach"
logical-bar --ipc "sidebarRight toggle"
logical-bar --quit
```

## Горячие клавиши

- **Правая панель:** `Esc` (закрыть диалог / модалку / панель), `Ctrl+PageUp`/`PageDown` (вкладки нижнего виджета), `N` (новая задача в To Do), `Space`/`S` (старт/пауза таймера или секундомера), `R` (сброс), `L` (круг в секундомере).
- **Левая панель:** `Esc` (закрыть выбор языка / открепить файл / закрыть панель), `Ctrl+O` (ширина 460↔750px), `Ctrl+P` (закрепить `exclusiveZone`), `Ctrl+D` (открепить в отдельное окно), `Ctrl+Shift+O` (очистить чат), `Ctrl+PageUp`/`PageDown` (вкладки), `Tab`/`Up`/`Down` (автодополнение `/`-команд), `Enter` / `Shift+Enter` (отправка / перенос строки).

## Проблемы и недостающие компоненты `logical-ui`

Подробный отчёт приведён в [API_TODO.md](file:///home/fb24m/Project/all_the_logical/logical-bar/API_TODO.md).
