# Bambuddy Pocket

Small touch status display for [Bambuddy](https://github.com/maziggy/bambuddy)
(Bambu Lab printer manager): printer status, queue, today's prints,
pre-finish and problem alerts. Runs on the ESP32 **"Cheap Yellow Display"**
(ESP32-2432S028, 320x240, resistive touch, USB powered):
[docs/cyd.md](docs/cyd.md). The Elecrow **CrowPanel Advance 5"/7"**
(ESP32-S3, 800x480, GT911 capacitive touch) is the next board; the GUI
already renders at 800x480.

Status: builds in CI, **not yet tested on hardware** — see
[docs/testing-on-device.md](docs/testing-on-device.md).

![overview](docs/screens/320x240/03_overview.png) ![printer](docs/screens/320x240/07_printer_running.png)
![alert](docs/screens/320x240/16_alert_failed.png) ![settings](docs/screens/320x240/19_settings_display.png)

## Features

Touch-first GUI on [LVGL](https://lvgl.io) 9.2, German UI.

- **Navigation rail** on the left: Übersicht, Drucker, Warteschlange,
  Heute, Einstellungen. Swipe left/right to change the page; lists scroll
  vertically with momentum.
- **Status bar** on every page: title, freshness ("aktualisiert hh:mm",
  amber "veraltet · Stand hh:mm" when stale, "Uhrzeit unbekannt"), alert
  bell with count, refresh button.
- **Übersicht**: one card per printer with state badge, progress ring,
  remaining time and ETA ("fertig 16:35"), job name; a banner with the
  number of new alerts. Tap a card → its printer page.
- **Drucker**: printer chips (when there is more than one), large progress
  ring, remaining time, ETA, layer; nozzle / bed / chamber temperatures,
  door; HMS errors with descriptions; AMS units (incl. AMS HT) as colour
  swatches with material and remaining amount, external spool; camera
  button for a snapshot from Bambuddy (decoded straight onto the panel).
- **Warteschlange**: pending jobs in order, "Als nächstes" highlighted,
  printer, duration, waiting reason / schedule.
- **Heute**: prints that finished, failed or were cancelled today, with
  result, duration and end time.
- **Alerts** (print failed, paused, HMS error, printer offline, finished,
  *finishes in ~5 min*, server unreachable): a modal with icon, printer,
  text and a big "OK" button ("Alle bestätigen" when more are waiting). Any
  touch silences the beep, only the button acknowledges; distinct beep patterns, quiet hours (display off, no
  beeps).
- **Connection screen** with the steps WLAN → Server → API-Schlüssel →
  Daten and the reason of a failure ("Erneut" retries, "Weiter" shows the
  last data, marked stale). Stale data is never shown as current.
- **Einstellungen** with sub pages (Anzeige, Alarme, Ruhezeiten,
  Aktualisierung, Meldungen, Firmware-Update, Info, Werkseinstellungen):
  switches, brightness slider, dropdowns, a time roller for the quiet
  hours, "Display drehen" (180°), start page, display timeout, poll
  interval, mains mode and its refresh, each alert type on/off. Stored in
  flash (survives power loss and reflashing).
- **Touch calibration** (Anzeige → "Touch kalibrieren"): tap four
  crosshairs; the result is stored in the settings.
- **Firmware update** over Wi-Fi from a LAN web server
  ([docs/ota.md](docs/ota.md)).
- **Info page**: firmware, IP, Wi-Fi, server, uptime, free heap, poll /
  Wi-Fi / time-sync / watchdog counters, settings flash state.
- **Read-only**: the device never sends commands to Bambuddy.
- **Demo firmware** (`cyd_demo`) with scripted printers to try the GUI
  without Wi-Fi or a server.

The CYD has no battery and runs as a mains device (always on, refresh every
30 s). The battery logic (deep sleep between polls, exact wakes for
pre-finish/finish, fuel-gauge countdown — [docs/power.md](docs/power.md))
stays in the core for the battery-powered CrowPanel 5".

## Quick start

```sh
cp include/secrets.example.h include/secrets.h   # Wi-Fi (2.4 GHz), Bambuddy URL, API key
pio run -e cyd -t upload                          # or -e cyd_demo to try without a server
pio device monitor -e cyd                         # optional serial log (115200)
```

Details (port, bootloader, serial log, demo): [docs/flashing.md](docs/flashing.md)
and [docs/cyd.md](docs/cyd.md).

## Hardware

- ESP32-2432S028 "Cheap Yellow Display" (ESP32, 4 MB flash, no PSRAM,
  ILI9341 + XPT2046 resistive touch), USB powered — [docs/cyd.md](docs/cyd.md)
- planned: Elecrow CrowPanel Advance 5" / 7" (ESP32-S3, PSRAM, 800x480 RGB
  panel, GT911 touch) — hardware facts and a display bring-up firmware
  (`crowpanel7_bringup`): [docs/crowpanel.md](docs/crowpanel.md)

**Flash / RAM on the CYD:** firmware ~1.18 MB of the 1.75 MB OTA slot
(64.2 %), static RAM 72 KB of 320 KB. LVGL draws into one 320x30 band
(19 KB, heap); its objects share the heap with Wi-Fi (`LV_STDLIB_CLIB`).

## Layout

```
src/core/      model, filtered JSON parsing, alert rules, wake scheduler, settings, time helpers
               (pure C++17, host-tested)
src/net/       Bambuddy client interface, fake for tests, HTTP/1.0 client, OTA manifest + updater
src/platform/  board interfaces + host-tested helpers (touch.h: ITouch, calibration, release
               filter; CRC records, beeps, SNTP, power log);
               platform/esp32/ = ESP32 drivers (deep sleep, Wi-Fi, flash partitions, OTA, LEDC),
               platform/esp32/cyd/ = the CYD's pins, XPT2046 touch and display hooks;
               platform/board.h selects the board for main.cpp
src/app/       main state machine (connect → poll → alerts → interactive/alert → sleep), IView
               interface; lvgl_view.* = the IView on the LVGL GUI, LogView (serial log), demo
src/ui/        the LVGL GUI: gui.cpp (screens, rail, status bar), gui_pages.cpp, gui_settings.cpp,
               gui_widgets.*; format.* (German texts), theme.* (colours, metrics per resolution),
               panel.h + tft_panel.* (TFT_eSPI), camera_image.* (JPEG onto the panel),
               fonts/ (Noto Sans + FontAwesome, generated by tools/gen_lv_fonts.sh)
src/third_party/ TJpgDec (camera snapshots)
tools/         gen_lv_fonts.sh, make_ota.py (publish an update), powerlog_analyze.py
docs/screens/  screenshots of every screen at 320x240 and 800x480 (Kompakt / Normal / Groß), generated by the host tests
src/main.cpp   firmware entry point (wires everything together)
include/       config.h (tunables), secrets.example.h (copy to secrets.h), lv_conf.h (LVGL)
test/          PlatformIO Unity suites (env `native`) + Bambuddy 1.4.0 fixtures
```

Everything except `src/platform/esp32/` and `src/ui/tft_panel.*` is
hardware-independent and runs in the host test suite.

## Build, test, flash

Requires [PlatformIO Core](https://platformio.org/install/cli) (6.1.x).

```sh
pio test -e native            # host tests (no hardware); test_gui writes docs/screens/<w>x<h>/*.png
pio run -e cyd -e cyd_demo    # build the firmware and the demo
pio run -e cyd -t upload      # flash over the board's USB serial port
pio run -e cyd_debug          # with touch coordinates and the Arduino core's info log
```

Platform and library versions (LVGL 9.2.2, TFT_eSPI 2.5.43) are pinned in
`platformio.ini`; CI (`.github/workflows/ci.yml`) runs the tests and builds
every env on every pull request.

## Configure

1. `cp include/secrets.example.h include/secrets.h` and fill in Wi-Fi
   credentials, the Bambuddy base URL (e.g. `http://192.168.1.10:8000`) and
   an API key. `secrets.h` is gitignored; without it the firmware builds
   with the example placeholders and the Wi-Fi step fails on the device.
2. Most user-facing options are in Einstellungen on the device;
   `include/config.h` holds their defaults (marked `[setting]`), the
   default touch calibration and the remaining compile-time tunables (time
   zone, timeouts, `kSerialLogView` for the serial log of every screen
   update).

The device only reads from Bambuddy (`/api/v1/printers/`,
`/api/v1/printers/{id}/status`, `/api/v1/queue/?status=pending`,
`/api/v1/archives/prints?date_from=…` for Heute,
`/api/v1/printers/{id}/camera/snapshot`); it never sends commands.

## Screens

![overview 800x480](docs/screens/800x480/03_overview.png)
![printer 800x480](docs/screens/800x480/07_printer_running.png)
![queue 800x480](docs/screens/800x480/12_queue.png)

All screens at both resolutions: [docs/screens/](docs/screens/README.md).
They are rendered by the real GUI from the fixtures with
`pio test -e native -f test_gui`.

## License

AGPL-3.0 — see [LICENSE](LICENSE). Third-party material (LVGL (MIT), Noto
Sans glyphs and FontAwesome 5 Free icons (SIL OFL 1.1), TJpgDec,
stb_image_write) is listed in [NOTICE](NOTICE).
