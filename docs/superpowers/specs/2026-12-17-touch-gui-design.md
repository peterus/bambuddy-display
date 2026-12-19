# Touch GUI (LVGL) — design

Status: implemented in the PR "Touch-first GUI with LVGL 9". Replaces the
key-driven UI of the Wio Terminal design (2026-12-15-wio-terminal-design.md,
§UI); the Wio Terminal is dropped.

## Why

On the CYD the old UI was driven by gestures mapped onto the Wio's eight
keys (tap zones for UP/DOWN/PRESS, a cursor in the settings menu). It works,
but it is not a touch UI: nothing on screen can be tapped directly, the
settings "selection" cannot be used by touch at all. The goal is a modern
touch-first GUI that runs on the CYD (320x240, resistive, no PSRAM) now and
on the Elecrow CrowPanel Advance 5"/7" (800x480, capacitive, PSRAM) next.

## Decisions

### LVGL 9 (pinned 9.2.2)

- Real touch widgets (switch, slider, dropdown, roller, tab view, list with
  momentum scrolling, modal message boxes, spinner, arc), gestures and
  scroll snapping out of the box — writing these on top of the old canvas
  renderer would be months of work.
- Runs without a framebuffer: partial rendering into two 320x24 RGB565
  buffers (2 x 15 KB) on the CYD; on the CrowPanel the same code takes
  bigger buffers in PSRAM.
- Renders on the host into memory: the screenshot test draws every screen
  with fixture data at 320x240 and 800x480 (`docs/screens/`).
- Cost (CYD, measured in the PR): see README "Flash / RAM". LVGL objects
  are allocated with the C library's malloc (`LV_STDLIB_CLIB`), so the
  widgets share the heap with Wi-Fi instead of a fixed pool.
- Alternatives considered: TFT_eSPI-only widgets (no scrolling/momentum,
  everything hand made), LovyanGFX+LVGL (one more driver library; TFT_eSPI
  already drives the ILI9341), Slint/TouchGFX (no ESP32 classic support /
  licence). LVGL 9.2 is the last 9.x with a stable API on PlatformIO's
  registry at the time.

### Fonts

Noto Sans (OFL, already in LICENSES/) Regular + SemiBold, Latin-1 + `–…·•€→`
(umlauts, °, ß), 4 bpp, generated with `lv_font_conv` by
`tools/gen_lv_fonts.sh` (committed C files, no node in CI). FontAwesome 5
Free Solid (OFL font licence) icons are merged into the body and title
fonts (only the glyphs we use). Two sets:

| role | compact (320x240) | wide (800x480) |
|---|---|---|
| small | 12 px | 18 px |
| body (+icons) | 15 px | 22 px |
| title (+icons) | 19 px | 28 px |
| hero digits | 34 px | 56 px |

The device build only links the set of its resolution (`--gc-sections`
drops the other); the native build has both.

### Responsive layout from the board

`ui::Metrics metricsFor(width, height)` derives everything from the panel
size: font set, paddings, corner radius, nav rail width, minimum touch
target (40 px compact, 64 px wide), number of overview cards per row (1
compact, 2 wide), detail layout (one column compact, two columns wide).
There is one code path for both boards; no `#if BOARD` in the screens.

### Navigation

A navigation rail on the left (56 px compact, 96 px wide with labels) —
both boards are landscape, where vertical space is the scarce dimension; a
bottom bar would eat 18 % of the CYD's 240 rows. Rail items: Übersicht,
Drucker, Warteschlange, Heute, Einstellungen. The pages live in an LVGL tab
view whose content scrolls horizontally with snapping: swiping left/right
changes the page; vertical swipes scroll the page (momentum).

Status bar at the top of every page: page title, freshness ("vor 2 min",
amber "veraltet 14:02" when stale, "Uhrzeit unbekannt"), an alert bell with
count (opens Meldungen), Wi-Fi icon, clock, and a refresh button
(ViewAction::RefreshNow). Never stale data as current: the stale rules of
`ui_adapter.h` (toUiData) stay as they were.

### Screens

- **Verbindung** (full screen): step list Wi-Fi → Server → API-Key → Daten
  with spinner / check / cross, the reason on failure, buttons "Erneut
  versuchen" (RetryConnection) and "Weiter" (last data, marked stale).
- **Übersicht**: alerts banner on top (unacknowledged alerts), one card per
  printer: name, state badge colour, progress arc, remaining time + ETA
  clock, job name. Tap → Drucker page for that printer.
- **Drucker**: printer chips on top (when > 1), hero progress arc, times
  (remaining, ETA, elapsed), layer, stage, temperatures (nozzle/bed/chamber),
  HMS errors, AMS/filament swatches, camera button. Action buttons (pause,
  stop, …) are a later addition: the page has an `actions` row container
  that stays empty and hidden now — no write request exists in the
  firmware.
- **Warteschlange**: cards, "Als nächstes" highlighted; same later action
  slot per card (reorder/start).
- **Heute**: today's prints with result icon, duration and end time.
- **Einstellungen**: grouped list (iOS-like) whose rows open sub-pages built
  on demand (RAM): Anzeige, Benachrichtigungen, Ruhezeiten, Aktualisierung,
  Meldungen, Firmware-Update, Info, Werkseinstellungen. Real controls:
  switches, a brightness slider, dropdowns for option lists, a time roller
  dialog for the quiet hours, touch calibration (4 crosshairs, stored in the
  settings), "Display drehen". Wio-only settings are gone (hidden pages,
  header battery mode) or hidden when the board lacks the hardware (motion
  wake: no accelerometer; auto brightness: needs a light sensor; battery
  rows: need a battery).
- **Meldung** (modal on the top layer): icon, title, printer, text, a big
  "OK" button (ViewAction::Acknowledge), "1 von 3". Beep as before; any
  touch silences the beeper, only the button acknowledges.
- **Kamera** (full screen): "Lade Bild…", then the JPEG is streamed by
  TJpgDec straight onto the panel (no 150 KB image buffer on the CYD); LVGL
  does not redraw it because nothing on that screen is invalidated. Tap
  closes.

### Input path (App ↔ view)

`IButtons`/`Key` are gone. The board provides `ITouch` (platform/touch.h):
one sample per loop pass, mapped (calibration, 180° flip) and raw (for the
calibration page). The App keeps the policy:

- any touch counts as input (idle timeout, quiet-hours display);
- while the display is off, the first touch only switches it on and the
  whole gesture is swallowed until the finger lifts (no click-through);
- otherwise the sample goes to `IView::touch()`; LVGL reads it through its
  input device (a press shorter than one LVGL read period is latched).

`IView::tick()` runs LVGL every loop pass and returns the action the user
asked for (RefreshNow, RetryConnection, Camera, EditSetting, FactoryReset,
OtaCheck, OtaInstall, Acknowledge, SaveCalibration). Settings edits are
absolute now (`SettingEdit{id, value}` → core `setSetting()`, validated like
`sanitize()`), since a slider or dropdown sets a value instead of stepping.

### Later: write actions

`ViewAction` will get Pause/Resume/Stop/StartQueueItem/MoveQueueItem with a
target id; the printer and queue pages have their (hidden) action rows and a
shared `confirmDialog(title, text, okLabel, onOk)` is already used by the
factory reset. Nothing is sent to Bambuddy today.

### Board abstraction for the CrowPanel

`ui::Panel` (ui/panel.h): size, flush of a rectangle, direct pixel sink
(camera), backlight, sleep/wake, rotation. CYD: `TftPanel` over TFT_eSPI.
CrowPanel: an `RgbPanel` over esp_lcd's RGB driver with draw buffers in
PSRAM, `Gt911Touch` as ITouch (no calibration: `ITouch::calibratable()`
false hides the entry). Nothing else changes.

## Testing

- Core, net and app tests stay (`pio test -e native`, ASan + UBSan); the
  app tests drive touch samples and scripted view actions instead of keys.
- `test_gui`: formatting helpers; interaction tests on the real LVGL GUI
  with simulated touches (tap a rail item → page; tap a card → printer page;
  flip a switch → EditSetting with the value; OK on an alert → Acknowledge;
  calibration taps → SaveCalibration with the computed calibration); and the
  screenshot test that writes `docs/screens/{320x240,800x480}/*.png`.
- `pio run -e cyd -e cyd_demo -e cyd_debug` in CI.
