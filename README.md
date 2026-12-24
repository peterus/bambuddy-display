# Bambuddy Pocket

A wall or desk touch display for [Bambuddy](https://github.com/maziggy/bambuddy),
the self-hosted Bambu Lab printer manager: printer status, print queue,
today's prints, camera snapshots, and alerts when a print fails, pauses or
is about to finish. It runs [Zephyr](https://zephyrproject.org) on the
Elecrow **CrowPanel Advance 7"** and **5"** (ESP32-S3, 800x480 IPS, capacitive
touch) and talks to Bambuddy's REST API over Wi-Fi, read-only.

<!-- Photos of the device: to be added. -->

![overview](docs/screens/800x480-compact/03_overview.png)
![printer](docs/screens/800x480-compact/07_printer_running.png)
![queue](docs/screens/800x480-compact/12_queue.png)
![alert](docs/screens/800x480-compact/16_alert_failed.png)

Not affiliated with Bambu Lab, Bambuddy or Elecrow. The user interface is
in German.

## Features

Touch GUI on [LVGL](https://lvgl.io):

- **Übersicht**: a card per printer with state, progress ring, remaining
  time, ETA and job name; a banner with the number of new alerts.
- **Drucker**: large progress ring, remaining time, ETA and layer; nozzle,
  bed and chamber temperatures; HMS errors with descriptions; AMS units
  (incl. AMS HT) with colour, material and remaining amount; a camera
  snapshot from Bambuddy, decoded on the device.
- **Warteschlange**: pending jobs in order, with printer, duration and
  waiting reason / schedule.
- **Heute**: prints finished, failed or cancelled today.
- **Alerts** (print failed, paused, HMS error, printer offline, finished,
  finishing in ~5 min, server unreachable): a notice with its own beep
  pattern; a touch silences it, "OK" acknowledges it. Quiet hours turn off
  display and beeps.
- **Freshness**: the status bar shows when the data was fetched; stale
  data is marked as such, never shown as current.
- **Setup on the device**: a first-run wizard (WLAN, Bambuddy server, API
  key, connection test) with a German on-screen keyboard — or **"Am Handy
  eingeben"**: the device shows an address, QR code and PIN, and the long
  API key is pasted in the phone's browser instead
  ([docs/zephyr.md](docs/zephyr.md#setup-via-phone-am-handy-eingeben)).
- **Einstellungen**: brightness, display size (Kompakt / Normal / Groß),
  start page, display timeout, poll interval, alert types, quiet hours;
  stored in flash.
- **Read-only**: the device only sends GET requests to Bambuddy and never
  controls a printer.

Planned: alarm sound on the speaker, the battery-powered 5" (fuel gauge,
deep sleep with touch wake), firmware updates over Wi-Fi (MCUboot), static
IP.

All screens: [docs/screens/](docs/screens/README.md).

## Supported hardware

| Board | Status |
|---|---|
| Elecrow CrowPanel Advance 7.0" (DIS02170A), HW V1.3–V1.5 | runs (tested on V1.5) |
| Elecrow CrowPanel Advance 5.0" (DIS02050A), HW V1.2/V1.3 | builds in CI, not yet tested on a device |
| Battery add-on: MAX17043 fuel gauge (SparkFun LiPo Fuel Gauge) on I2C-OUT, target `…/procpu/battery` | builds in CI, not yet tested on a device; a MAX17048 with `-DEXTRA_DTC_OVERLAY_FILE=max17048.overlay` |

Both use an ESP32-S3-WROOM-1-N16R8 (16 MB flash, 8 MB PSRAM), an 800x480
RGB panel and a GT911 touch controller. Older hardware versions control
backlight and buzzer differently and are not supported. Battery
wiring: the gauge board's `+`/`−` to the CrowPanel's battery connector,
the LiPo into the gauge board's JST, `SDA`/`SCL`/`VCC`/`GND` to I2C-OUT
(`VCC` = 3.3 V, it only feeds the I2C pull-ups); details in
[docs/zephyr.md](docs/zephyr.md#battery-variant-project-specific-not-for-upstream). Hardware details:
[docs/crowpanel.md](docs/crowpanel.md).

## Build and flash

You need a Zephyr development environment for the ESP32-S3 (the
[Zephyr getting started guide](https://docs.zephyrproject.org/latest/develop/getting_started/index.html),
with the Zephyr SDK's `xtensa-espressif_esp32s3_zephyr-elf` toolchain).
This repository is a west manifest that pins Zephyr v4.5.1 and the few
modules the build needs:

```sh
mkdir ~/zephyrproject && cd ~/zephyrproject
python3 -m venv .venv && . .venv/bin/activate && pip install west
git clone https://github.com/peterus/bambuddy-display
west init -l bambuddy-display --mf zephyr/west.yml
west update
west packages pip --install
west blobs fetch hal_espressif          # Wi-Fi / PHY binary blobs
```

Build and flash over the board's USB-C port:

```sh
west build -p -b crowpanel_advance_7/esp32s3/procpu bambuddy-display/zephyr/app -d build-7
west flash -d build-7
# 5": -b crowpanel_advance_5/esp32s3/procpu
```

Configure Wi-Fi and Bambuddy on the device: open the serial console
(115200 baud, e.g. `west espressif monitor` or any terminal) and set the
values; they are stored in flash and applied at once, no rebuild:

```text
pocket> pocket wifi scan
pocket> pocket config set wifi.ssid my-wifi
pocket> pocket config set wifi.password          (typed without echo)
pocket> pocket config set bambuddy.url http://192.168.1.10:8000
pocket> pocket config set bambuddy.api_key       (typed without echo)
pocket> pocket config list
```

Create the API key in Bambuddy (Settings → API keys); read permissions are
enough. Developers can instead put the values into `include/secrets.h`
(gitignored, see `include/secrets.example.h`): it seeds an empty config on
the first boot. Details, the time zone and the security notes:
[docs/zephyr.md](docs/zephyr.md#device-configuration).

The serial console (115200 baud) logs the connection steps and one line
per screen update; neither the API key nor the Wi-Fi password is logged.
To try the GUI without a device, build for `native_sim/native/64` (demo
data in an SDL window). Details, options and the test setup:
[docs/zephyr.md](docs/zephyr.md).

## Tests

The hardware-independent code (data model, JSON parsing, alert rules, app
state machine, HTTP client, GUI) has host unit tests; the GUI tests render
every screen to `docs/screens/`:

```sh
cmake -S test -B build/test && cmake --build build/test -j
ctest --test-dir build/test --output-on-failure
```

The Zephyr platform layer and drivers are tested with twister on
`native_sim` ([docs/zephyr.md](docs/zephyr.md)). CI runs both, plus the
ESP32-S3 builds of every board.

## Layout

```
src/core/       data model, JSON parsing, alert rules, scheduler, settings
src/net/        Bambuddy client (HTTP/1.0 over a TCP interface)
src/app/        app state machine, demo data, serial log view
src/ui/         LVGL GUI, German texts, theme, fonts, JPEG camera view
src/platform/   hardware interfaces and portable helpers
zephyr/app/     the Zephyr application (platform layer, Kconfig, boards)
zephyr/         Zephyr module: CrowPanel Advance boards, STC8 board-controller
                drivers, ESP32-S3 RGB display driver, bindings, samples, tests
include/        config.h (defaults and tunables), secrets.example.h (optional seed)
test/           host unit tests and Bambuddy API fixtures
tools/          font generator, power-log analyzer
docs/           hardware notes, Zephyr port, design records, screenshots
hardware/       3D-printable enclosures (enclosure-5in: battery handheld)
```

## License

The application is licensed under the **GNU Affero General Public License
v3.0** ([LICENSE](LICENSE)). The Zephyr module in `zephyr/` (boards,
drivers, bindings, samples and tests, not `zephyr/app`) and the board
variants in `zephyr/app/boards/pocket/` are licensed under the
**Apache License 2.0** ([LICENSES/Apache-2.0.txt](LICENSES/Apache-2.0.txt))
so it can be contributed to Zephyr; each file carries an SPDX header.
Third-party material (LVGL, ArduinoJson, Noto Sans and Font Awesome
glyphs, TJpgDec, stb_image_write) is listed in [NOTICE](NOTICE).
