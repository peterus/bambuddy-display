# Flashing the Cheap Yellow Display

Board details (pins, touch, flash layout): [cyd.md](cyd.md).

## 1. Install PlatformIO

Install [PlatformIO Core](https://platformio.org/install/cli) 6.1.x, e.g.
`pip install platformio==6.1.19`. The first build downloads the pinned
ESP32 toolchain, the Arduino core and the libraries (LVGL, TFT_eSPI; a few
hundred MB, once).

On Linux, install the [PlatformIO udev rules](https://docs.platformio.org/en/latest/core/installation/udev-rules.html)
so the serial port is accessible without root. The CYD's USB serial bridge
is a CH340; recent Linux and macOS kernels have the driver built in.

## 2. Secrets

```sh
cp include/secrets.example.h include/secrets.h
```

Edit `include/secrets.h`:

| Define | Value |
|---|---|
| `POCKET_WIFI_SSID` / `POCKET_WIFI_PASSWORD` | your Wi-Fi (**2.4 GHz only**) |
| `POCKET_WIFI_STATIC_*` | optional static IP, gateway, subnet, DNS (default: DHCP) |
| `POCKET_BAMBUDDY_URL` | Bambuddy base URL, **plain HTTP only** (`https://` is rejected and shows as server error), e.g. `http://192.168.1.10:8000` (no trailing slash; a path prefix such as `/bambuddy` is fine) |
| `POCKET_BAMBUDDY_API_KEY` | an API key from Bambuddy → Settings → API keys; read-only is enough |
| `POCKET_OTA_URL`, `POCKET_OTA_PUBKEY` | optional firmware updates over Wi-Fi ([ota.md](ota.md)) |

`include/secrets.h` is gitignored. Without it the firmware still builds
(with the example placeholders, a compiler warning says so) and the
connection screen shows the Wi-Fi failure.

User-facing options (poll interval, quiet hours, alerts, brightness, …)
are set on the device under Einstellungen; their defaults and the
compile-time tunables (time zone, timeouts, default touch calibration,
serial log) are in `include/config.h`.

## 3. Build and flash

Connect the CYD by its micro-USB port.

```sh
pio run -e cyd -t upload        # real firmware
pio run -e cyd_demo -t upload   # demo firmware: no Wi-Fi, no server (see below)
```

PlatformIO finds the port when only one serial adapter is plugged in;
otherwise add `--upload-port /dev/ttyUSBx`. esptool resets the board into
its bootloader by itself (DTR/RTS); if the upload does not start, hold
BOOT while it connects.

The first upload also writes the bootloader and the partition table
(`partitions_esp32_4MB.csv`). Settings (incl. the touch calibration)
survive later uploads; they are lost only when the partition table
changes.

Later updates can also come over Wi-Fi from a LAN web server:
Einstellungen → "Firmware-Update" ([ota.md](ota.md),
[cyd.md](cyd.md#firmware-update)). USB flashing stays the recovery path.

## 4. First start

If touch is off on the first start, calibrate it: Einstellungen → Anzeige
→ "Touch kalibrieren", tap the four crosshairs
([cyd.md](cyd.md#touch-calibration)).

## 5. Serial monitor

```sh
pio device monitor -e cyd       # 115200 baud
```

With `config::kSerialLogView = true` (the default) every screen update is
logged as one line (`[conn] …`, `[data] …`, `[alerts] …`, `[dev] …`,
`[camera] …`, `[ota] …`, `[view] display on/off`). The first line after
a reset is `Bambuddy Pocket <version> wake=<cause> url=ok key=ok ip=…`;
`INVALID` there means the URL or key in `secrets.h` was rejected. The log
goes out over the UART (USB bridge) whether a terminal listens or not;
crash backtraces are decoded by the monitor's `esp32_exception_decoder`
filter.

`powerlog` + Enter dumps the power log as CSV ([power.md](power.md#reading-it-out)).

## Debug firmware

`pio run -e cyd_debug -t upload` builds the normal firmware plus a log of
the raw and mapped touch coordinates
(`[touch] raw 1234,2345 z=812 -> 140,130`) and the Arduino core's info
log. Use it to check the touch panel.

## Demo firmware

`pio run -e cyd_demo -t upload` builds the same app with a scripted demo
story instead of Wi-Fi and Bambuddy (`src/app/demo.h`): three printers
("Demo P1S", "Demo A1", "Demo X1C"), a queue, three prints under Heute and
every alert type within six polls. Every poll advances the story one step:
the refresh button in the status bar, and the automatic refresh every
30 s. A handful of refreshes show a pre-finish, finish, pause, HMS and
failure alert — with beeps — within a few minutes. Useful to check the
screen, touch and speaker before configuring anything. The demo has no
camera: the camera button shows "Keine Kamera verfügbar".
