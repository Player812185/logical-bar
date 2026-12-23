# API_TODO — Проблемы `logical-ui` и недостающие компоненты

Документ составлен по итогам разработки `logical-bar` (порт верхней панели `modules/ii/bar` и боковых панелей `modules/ii/sidebarLeft`, `modules/ii/sidebarRight` из `/home/fb24m/.config/quickshell/ii`) на базе установленного пакета `logical-ui-devel` (`liblogical-ui.so.1`, v1.0.0) и спецификации [API.md](file:///home/fb24m/Project/all_the_logical/logical-bar/API.md).

---

## 1. Критическая проблема пакета: `Components.hpp` не экспортирован в `liblogical-ui.so`

В `/usr/include/logical-ui/` установлен заголовок **`Components.hpp`**, содержащий набор M3-компонентов второго поколения (`drawCheckbox`, `drawRadio`, `drawSlider`, `drawLinearProgress`, `drawCircularProgress`, `drawFab`, `drawStyledIconButton`, `drawSegmentedButton`, `drawChip`, `drawBadge`, `drawDivider`, `drawAvatar`, `drawTooltip`, `drawRichTooltip`, `drawM3Card`, `drawScrim`, `drawDialog`, `drawBottomSheet`, `drawListItem`, `drawTopAppBar`, `drawTabs`, `drawNavigationBar`, `drawSearchBar`, `lightScheme`, `darkScheme`, `makeTheme`, `stateLayerOpacity`).

Однако:
- `LogicalUI.hpp` **не подключает** `Components.hpp`.
- `API.md` **не описывает** `Components.hpp`.
- Проверка таблицы символов (`nm -DC --defined-only /usr/lib64/liblogical-ui.so`) показала, что **ни один символ из `Components.hpp` не экспортирован** в собранной `liblogical-ui.so`. Попытка подключения и вызова приводит к ошибкам линковки `undefined reference`.

**Что нужно сделать в `logical-ui`:**
1. Включить реализацию `Components.cpp` в сборку `liblogical-ui.so` с экспортом `LUI_API`, подключить `Components.hpp` в `LogicalUI.hpp` и задокументировать его в `API.md` (либо убрать заголовок из `logical-ui-devel`).

---

## 2. Компоненты, реализованные вручную поверх `lui::*`

Из-за отсутствия экспорта `Components.hpp` и недостающих виджетов в `Widgets.hpp` следующие компоненты пришлось реализовать заново в [BarPrimitives.hpp](file:///home/fb24m/Project/all_the_logical/logical-bar/src/ui/BarPrimitives.hpp), [BarPrimitives.cpp](file:///home/fb24m/Project/all_the_logical/logical-bar/src/ui/BarPrimitives.cpp), [TextFieldController.hpp](file:///home/fb24m/Project/all_the_logical/logical-bar/src/ui/TextFieldController.hpp), [SidebarRightRender.cpp](file:///home/fb24m/Project/all_the_logical/logical-bar/src/sidebar_right/SidebarRightRender.cpp) и [SidebarLeftRender.cpp](file:///home/fb24m/Project/all_the_logical/logical-bar/src/sidebar_left/SidebarLeftRender.cpp):

1. **Расширенная палитра Material 3 и светлая тема (`AppearancePalette`)**
   - В `src/core/Types.{hpp,cpp}` вручную реализована полная светлая схема M3 (`applyBaselineScheme(false)`) и недостающие токены `Appearance.qml`: `colLayer2`, `colLayer3`, `colLayer4`, `colOnLayer1Inactive`, `colPrimaryContainer*`, `colSecondaryContainer*`, `colTertiary*`, `colErrorContainer*`, `colScrim`, `colSurfaceContainerHigh`, а также размеры скруглений (`17/23/30/23/18`) и шрифтов (`10/12/13/15/16/17/19/22/23`).
2. **Вогнутые экранные скругления (`ui::drawRoundCorner`)**
   - Аналог `RoundCorner.qml` для стыковки панели с углами экрана в стиле Hug (`cornerStyle == 0`, верхняя и нижняя позиции).
3. **Заполненный круговой прогресс с вырезом иконки (`ui::drawClippedFilledCircularProgress`)**
   - Аналог `ClippedFilledCircularProgress.qml` (сектор заполнения + круглая обводка + вырез `MaterialSymbol` через `CAIRO_OPERATOR_DEST_OUT`) для RAM, Swap, CPU и Media.
4. **Пилюльный прогресс-бар с вырезом текста и молнии (`ui::drawClippedProgressBar`)**
   - Аналог `ClippedProgressBar.qml` (OneUI 7 индикатор батареи 30×18 с `DEST_OUT`-маской для иконки `bolt` и процентов).
5. **Кольцевой индикатор прогресса (`ui::drawCircularProgress`)**
   - Аналог `CircularProgress.qml` с закруглёнными концами дуги для таймера Pomodoro.
6. **Слайдер Material 3 Expressive (`ui::drawM3Slider`)**
   - Аналог `StyledSlider.qml` (`Configuration.M`): толстый трек 30px, вертикальный хэндл 3×39 с зазорами, разделитель (например, `0.3` для разделения яркости и гаммы `hyprsunset`), stop-индикаторы и встроенные основная/вторичная иконки (`light_mode` / `wb_twilight`, `volume_up`, `mic`).
7. **Анимированные панели вкладок (`ui::drawToolbarTabBar`, `ui::drawSecondaryTabBar`) и `AnimatedTabIndexPair`**
   - Аналоги `ToolbarTabBar.qml` (внутри внешней пилюли `Toolbar` 56px/pad 8/r 28 в `SidebarLeft`), `SecondaryTabBar.qml` (вкладки с нижним индикатором для `TodoWidget` и `PomodoroWidget`) и двухскоростной модели `AnimatedTabIndexPair` (ведущий/ведомый край индикатора 50ms/200ms и 100ms/280ms).
8. **Вертикальная навигационная панель (`NavigationRailTabArray` в `SidebarRightRender.cpp`)**
   - Компактный рельс в `BottomWidgetGroup` (`baseSize = 56`, `baseHighlightHeight = 32`, скользящая пилюля `colSecondaryContainer`, кнопки сворачивания/разворачивания `keyboard_arrow_down`, `open_in_full` / `close_fullscreen`) и 3 вкладки (`Calendar`, `To Do`, `Timer`, `14px`).
9. **Плитки Android Quick Settings, `ButtonGroup` с `clickBounce` и `Switch`**
   - Двухрежимная сетка 5×N (`AndroidQuickPanel`) с 1×-иконками и 2×-разделёнными плитками (клик по иконке переключает состояние, клик по телу открывает диалог), плавная анимация `editMode` (разделитель и `unusedToggleRows`), сгруппированные кнопки с разным радиусом внешних/внутренних углов (`ui::drawRoundedRectCorners`) и spring-анимацией ширины/нажатия (`clickBounce`), а также M3-переключатель (`drawSwitchRow` в `NightLightDialog`).
10. **Календарь, Floating Action Button, модальные диалоги (`WindowDialog`) и фигуры `MaterialShape`**
    - Месячная сетка 6×7 (`drawCalendarTab`, ячейки `38×38`, шаг `5px`), FAB 48×48 с тенью, слой scrim с масштабом `0.94 -> 1.0` и центрированные модальные карточки (`WifiDialog`, `BluetoothDialog`, `VolumeDialog`, `NightLightDialog`, `KdeConnectDialog`, модалка добавления задачи `Todo`, выбор языка `Translator`).
    - Экспрессивные полигональные/скруглённые фигуры Material 3 (`ui::drawMaterialShape`: `Ghostish`, `PixelCircle` 28 вершин из `material-shapes.js`, `Cookie7Sided`, `Clover4Leaf`) для заглушек `PagePlaceholder` (уведомления `Nothing`, `VolumeDialog` `No applications`, пустой чат `Large language models`).
11. **Контейнер попапов (`ui::drawPopupCard`, `drawPopupHeaderRow`, `drawPopupValueRow`), тултип (`ui::drawStyledTooltip`) и меню трея**
    - Попапы Resources, Clock, Battery, Weather, Recording и контекстное меню StatusNotifierItem/DBusMenu (`BarPopups.cpp`) с разделителями, галочками, подменю и произвольными иконками.
12. **Контроллер текстового поля (`ui::TextFieldController`)**
    - Обёртка над `lui::InputTextLayout` с полной логикой редактирования (курсор, выделение, Shift/Ctrl-навигация, Backspace/Delete по словам, UTF-8 снап, прокрутка к каретке) для ввода задач `Todo`, чата `AiChat` и `Translator`.
13. **Сворачиваемый блок рассуждений `<think>...</think>`**
    - Обёртка над `lui::MarkdownDoc` в `SidebarLeftRender.cpp`, выделяющая `<think>` в сворачиваемую карточку `Thought` и передающая остальной текст в кэшированный рендерер Markdown/LaTeX.
14. **Прямоугольник с индивидуальными радиусами углов (`ui::drawRoundedRectCorners`) и разделитель (`ui::drawDivider`)**
    - В `Draw.hpp` есть только `roundedRectPath` с единым радиусом `r` для всех 4 углов, что недостаточно для `ButtonGroup` и вкладок M3.
15. **Android M3 `ContainerTransform` (плитка → диалог) и drag-and-drop перестановка плиток (`AndroidQuickPanel`)**
    - В [SidebarRightRender.cpp](file:///home/fb24m/Project/all_the_logical/logical-bar/src/sidebar_right/SidebarRightRender.cpp) и [SidebarRight.cpp](file:///home/fb24m/Project/all_the_logical/logical-bar/src/sidebar_right/SidebarRight.cpp) реализована морфинг-трансформация исходной плитки в модальный диалог (интерполяция прямоугольника, скруглений, цвета, затухания призрака иконки/подписи и появления содержимого) и перетаскивание плиток в `editMode` с пунктирным слотом, приподнятой плавающей плиткой (`1.05×` + тень) и spring-сглаживанием позиций соседей (`TileLayoutAnim`).
16. **Сворачиваемые группы уведомлений с кнопками действий (`NotificationGroup`)**
    - Реализована группировка по `appName`, разворачивание/сворачивание с вращением стрелки (`0 -> 180°`), подкарточки для нескольких уведомлений, строка кнопок `NotificationActionButton` (`Close`, действия приложения, `Copy` с подтверждением `inventory`), свайп для удаления, каскад `Clear All`, а также анимации кнопок `DND` (`wobble` + `bounce`) и `Clear` (`sweep` + `bounce`).
17. **Волнистый прогресс-бар (`WavyProgressBar`), `WaveVisualizer` и `OsdValueIndicator`**
    - В [MediaControls.cpp](file:///home/fb24m/Project/all_the_logical/logical-bar/src/media/MediaControls.cpp) реализованы карточка медиаплеера (`440×160`) с асинхронной загрузкой и размытием обложки, точным портированием `ColorUtils::adaptToAccent` (HSL hue/saturation) и `AdaptedMaterialScheme`, анимированным фоновым визуализатором `WaveVisualizer`, морфингом кнопки Play/Pause (`circle <-> squircle`) и перетаскиваемым волнистым слайдером перемотки (`StyledSlider.Configuration.Wavy` — волнистым и на паузе, со stop-точкой и ручкой 24px).
    - В [OnScreenDisplay.cpp](file:///home/fb24m/Project/all_the_logical/logical-bar/src/osd/OnScreenDisplay.cpp) реализован плавающий OSD (`quickshell:onScreenDisplay`) для громкости, яркости (`brightnessctl` / sysfs / `ddcutil`) и гаммы (`hyprsunset`) с вращением/масштабированием иконки `light_mode` и M3 прогресс-баром со стоп-точкой.
18. **HSL-преобразование, `Color::adaptToAccent` и `AdaptedMaterialScheme`**
    - В `lui::Color` есть только `mix`, `transparentize` и `solveOverlayColor`, но нет HSL-конверсии и переноса тона/насыщенности (`adaptToAccent`). Пришлось реализовать их локально в [MediaControls.cpp](file:///home/fb24m/Project/all_the_logical/logical-bar/src/media/MediaControls.cpp) для полного совпадения палитры медиаплеера с `quickshell/ii`.
19. **VSync-коалесцированный цикл рендера и drag-and-drop перестановка иконок**
    - В `logical-ui` нет готового примитива Wayland triple-buffered `flushDirtySurfaces` (привязки `tick()` к `wl_surface_frame` без джиттера фиксированных 16ms таймеров) и контейнера для drag-and-drop перестановки элементов с плавным раздвижением соседей (использованного в `AndroidQuickPanel`, верхней панели трея и `TrayOverflow`).

---

## 3. Замечания и проблемы в существующем API `logical-ui`

1. **`lui::drawText` задаёт `CAIRO_HINT_METRICS_OFF`, `opsz=18` и тесный клип — плюс расхождение `Google Sans Flex` между Pango 1.58 и Qt**
   - На мониторах без HiDPI (`scale = 1.0`) текст получается слегка размытым на дробных координатах, а отрицательный left side-bearing глифов `Google Sans Flex` может подрезаться. В `BarPrimitives.cpp` сделан `ui::drawUiText` / `ui::measureUiText` с `CAIRO_HINT_METRICS_ON`, привязкой к device pixels и горизонтальным запасом клипа `±1.5px`.
   - При сверке с живым Qt (`qs -c ii`) выявлено, что Pango 1.58 автоматически выставляет вариативную ось `opsz` по размеру кегля (`11.25..12.75`), расширяя строку часов `"01:28 • Sun, 20/12"` примерно на +9% (`131px` против `122px` в Qt), а sRGB альфа-блендинг Cairo визуально утолщает светлые глифы на тёмном фоне примерно на `+35` единиц `wght`. В `makeTextFontDesc()` для `Google Sans Flex` принудительно заданы `PANGO_WEIGHT_NORMAL` и `opsz=18,wght=clamp(weight-35,300,900),wdth=...` — ширина совпала с Qt (`120px` против `122px`).
2. **`lui::drawMaterialSymbol` не поддерживает дробные оси `FILL`, `opsz` и калиброванный `wght`**
   - В Material Symbols Rounded иконки требуют плавной анимации/переключения `FILL` (0..1), динамического `opsz` и калибровки веса `wght = 360 + 180 * fill` (`pango_font_description_set_variations` при `PANGO_WEIGHT_NORMAL`, `CAIRO_HINT_STYLE_NONE`/`CAIRO_HINT_METRICS_OFF`), а также оптического центрирования по `ink`-боксу. Реализовано в `ui::drawSymbol`.
3. **В `logical-ui` отсутствуют `MaterialShape`, `AnimatedTabIndexPair`, `GroupButton` (`clickBounce`) и `NavigationRailTabArray`**
   - Для визуального паритета с `quickshell/ii` эти примитивы и двухскоростные анимации переключения вкладок/рельса пришлось реализовать на стороне `logical-bar` (`BarPrimitives.{hpp,cpp}`, `SidebarRight.{hpp,cpp}`, `SidebarLeft.{hpp,cpp}`).
4. **`lui::ControlAnimSet` использует `int` ID и жёсткий `EffectsFast` (`stiffness = 3800`)**
   - Слишком резкий отклик для hover-эффектов панели и отсутствие метода удаления диапазона ID для динамических списков. Реализован `ui::HoverAnimSet` с `EffectsDefault` и `eraseRange`.
5. **Расхождение дефолтов `lui::Theme` с `Appearance.qml`**
   - В библиотеке `autoContentTransparency = 0.88` (в `Appearance.qml` — `0.90`), `colLayer0Border = mix(m3outlineVariant, colLayer0, 0.55)` (в `Appearance.qml` — `0.40`). Значения синхронизируются из `AppearancePalette` при старте и перезагрузке темы.
6. **`lui::MarkdownDoc` не содержит встроенных `<think>`-блоков и hit-rect для кнопок копирования кода**
   - Рендеринг заголовков, таблиц GFM, блоков кода и формул LaTeX (`$e^{i\pi}+1=0$`) работает отлично из коробки, однако сворачиваемые блоки рассуждений и кнопки управления сообщением/блоком кода приходится накладывать снаружи.
7. **`lui::drawMenu` жёстко подставляет `"auto_awesome"` и обводку с бликом**
   - Не подходит для произвольных меню системного трея (`DBusMenu`) и выпадающих списков без рамок.
