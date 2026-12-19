# ESP32 "Cheap Yellow Display" (ESP32-2432S028)

The board Bambuddy Pocket runs on: the ESP32-2432S028 ("CYD"), an ESP32
with a 2.8" 320x240 ILI9341 and a resistive touch panel, driven by the
touch GUI (LVGL 9). The board has no battery, so it runs as a mains device
(always on, refresh every 30 s, display off in the quiet hours).

**Status:** builds in CI (`pio run -e cyd`), **not yet tested on the
device** — see "Must be checked on the device" below.

## Hardware

Verified on the reference unit: ESP32-D0WD-V3, 4 MB flash, **no PSRAM**,
ILI9341 controller, XPT2046 touch controller. (Later revisions with USB-C
and an ST7789 panel exist; they need other TFT_eSPI flags.)

Pins as in the community reference
[witnessmenow/ESP32-Cheap-Yellow-Display](https://github.com/witnessmenow/ESP32-Cheap-Yellow-Display)
(`PINS.md`, `DisplayConfig/User_Setup.h`); in the firmware:
`src/platform/esp32/cyd/cyd_board.h` and the `cyd` env in `platformio.ini`.

| Function | GPIO | Notes |
|---|---|---|
| TFT MOSI / MISO / SCLK | 13 / 12 / 14 | HSPI (IO-MUX pins), 40 MHz |
| TFT CS / DC | 15 / 2 | RST is not wired to a GPIO |
| Backlight | 21 | LEDC PWM (channel 0) below 100 % |
| Touch CLK / MISO / MOSI / CS | 25 / 39 / 32 / 33 | XPT2046 on VSPI, 2 MHz |
| Touch IRQ | 36 | active low, input-only RTC GPIO: wakes from deep sleep (ext0) |
| LDR (light sensor) | 34 | ADC, 0 dB attenuation; reading falls with more light |
| RGB LED R / G / B | 4 / 16 / 17 | active low; switched off at boot and held off in deep sleep |
| Speaker amplifier | 26 | beeps as square waves (LEDC channel 2, own timer) |
| BOOT button | 0 | unused |
| SD card | 5 / 18 / 19 / 23 | unused |

## Build and flash

```sh
cp include/secrets.example.h include/secrets.h   # Wi-Fi (2.4 GHz only!), Bambuddy URL, API key
pio run -e cyd                                    # build
pio run -e cyd -t upload                          # flash over the board's micro-USB (CH340)
pio device monitor -e cyd                         # serial log, 115200 baud
```

- `cyd_demo`: scripted printers, no Wi-Fi or server needed
  (`pio run -e cyd_demo -t upload`).
- `cyd_debug`: like `cyd`, plus a log of the raw and mapped touch
  coordinates (`[touch] raw 1234,2345 z=812 -> 140,130`, at most every
  100 ms while touched) and the Arduino core's info log.
- PlatformIO finds the port by itself when only one serial adapter is
  plugged in; otherwise add `--upload-port /dev/ttyUSBx`. The board enters
  its bootloader automatically (DTR/RTS); if the upload does not start,
  hold BOOT while it connects.
- The first upload writes the bootloader, the partition table
  (`partitions_esp32_4MB.csv`) and the app; flashing an image from another
  project before may have left a different partition table, which the
  upload replaces. Settings are lost when the partition table changes.
- The ESP32 only does 2.4 GHz Wi-Fi.

## Touch GUI

Everything on screen is tapped directly; the screens are described in the
[README](../README.md#features) and shown in
[screens/](screens/README.md) (`320x240/` is the CYD).

| Gesture | Effect |
|---|---|
| tap | buttons, rail items, cards (a printer card opens its page), list rows, switches, dropdowns |
| swipe left / right | next / previous page (Übersicht → Drucker → Warteschlange → Heute → Einstellungen) |
| swipe up / down | scroll the page, with momentum |
| swipe right on a settings sub page | back (same as the "<" button) |
| any touch while an alert beeps | silences the beep; only "OK" acknowledges |
| tap on the camera image | closes it |

- While the display is dark (display timeout, quiet hours), the first
  touch only switches it on; the whole gesture is swallowed until the
  finger lifts, so it never taps anything underneath.
- A finger that is already on the panel at boot or wake is ignored until it
  lifts.
- Resistive panels drop out for a sample or two while a finger slides; a
  release only counts after `kTouchReleaseMs` (60 ms) without contact
  (`TouchFilter`, `src/platform/touch.h`), so a swipe is not cut into taps.
- With "Display drehen" (180°) the touch coordinates turn with the
  picture.
- Pages are rebuilt when new data arrives, but not while a finger is down
  (a refresh never pulls a list away from under the finger); the scroll
  position is kept.

## Touch calibration

Einstellungen → Anzeige → "Touch kalibrieren": tap the centre of four
crosshairs (top-left, top-right, bottom-right, bottom-left). The raw
XPT2046 readings at the screen edges are computed from the taps (a swapped
axis is detected) and stored in the settings; the row then shows
"kalibriert". Taps that do not span a plausible rectangle are refused
("Ungenau – bitte noch einmal."). "Abbrechen" keeps the old calibration.

Until the panel is calibrated, the defaults from `include/config.h` apply
(`kTouchRawXLeft/Right`, `kTouchRawYTop/Bottom`, `kTouchSwapXY`; the values
commonly used for the CYD with TFT_eSPI rotation 1, 200..3700 /
240..3800). Werkseinstellungen restores them. If touch is too far off to
reach the calibration row, flash `cyd_debug`, touch the four corners and
put the raw values from the log into `config.h`.

## How the platform layer maps

Generic ESP32 code is in `src/platform/esp32/`, board specifics in
`src/platform/esp32/cyd/`, so further ESP32 boards (the ESP32-S3
CrowPanels with an 800x480 RGB panel and GT911 touch) only add a board
directory. `src/platform/board.h` names the classes of the selected board
for `src/main.cpp`; `src/platform/board_display.h` holds the few display
hooks (backlight, reset line, pin parking, rotation) that
`src/ui/tft_panel.cpp` (`ui::Panel` over TFT_eSPI) needs.

| Interface | ESP32 implementation |
|---|---|
| `IPower` | `Esp32Power`: wake cause from `esp_reset_reason()` / `esp_sleep_get_wakeup_cause()`; `sleep()` = deep sleep with timer + ext0 (touch IRQ), backlight / speaker / LED / TFT CS, D/C, SCK, MOSI / touch CS, CLK, DIN held by `gpio_hold`; task watchdog 45 s on the loop task (the core's DNS lookup can block for ~31 s); OTA images confirmed after 30 s, before the first deep sleep or when the next update starts staging |
| `IClock` | IDF system time (`settimeofday`), kept through deep sleep and software resets by the RTC timer; valid once set since power-on |
| `IStateStore` | 6.9 KB of RTC slow memory (`RTC_NOINIT_ATTR`): survives deep sleep and resets, not power loss |
| `INorFlash` | raw partitions via `esp_partition_*`: `pocket_cfg` (settings incl. touch calibration, learned values), `pocket_log` (power log), the inactive app slot (OTA staging) |
| `IWifi`, `ITimeSync`, `ITcpConnection` | Arduino `WiFi`, `WiFiUDP` (SNTP with a hardware-random nonce), `WiFiClient` with the whole-request deadline |
| `ITouch` | `CydTouch`: XPT2046 read every loop pass (pressure, best two of three readings per axis), `TouchFilter` release filter, calibration from the settings, 180° flip |
| `IBuzzer` | `LedcBuzzer` (pin 26) with the shared beep patterns |
| `IBattery` | `NoBattery` (`present = false` → mains) |
| `IAmbientLight` | `AnalogLight` on GPIO34, inverted and scaled to 0..1023 |
| `IOtaInstaller` | `Esp32OtaInstaller` (below) |

The display uses bodmer's TFT_eSPI 2.5.43, configured only by build flags
(`USER_SETUP_LOADED`, `ILI9341_2_DRIVER`, pins, `USE_HSPI_PORT`), without
edits in the library. LVGL renders in partial mode into one band buffer of
320x30 pixels (19 KB, on the heap) and `TftPanel` pushes each band to the
panel; there is no frame buffer (ESP32 without PSRAM). The camera snapshot
is decoded with TJpgDec straight onto the panel as it streams in.

Cost: firmware ~1.18 MB of the 1.75 MB app slot (64.2 %), static RAM
72 KB of 320 KB.

### Flash layout

`partitions_esp32_4MB.csv` (checked by `tools/test_partitions.py`):

| Partition | Offset | Size | Use |
|---|---|---|---|
| nvs | 0x9000 | 20 KB | IDF (Wi-Fi calibration data; credentials are not stored) |
| otadata | 0xE000 | 8 KB | which app slot boots |
| app0 / app1 | 0x10000 / 0x1D0000 | 1.75 MB each | firmware, two OTA slots |
| pocket_cfg | 0x390000 | 64 KB | settings + learned values (`platform/flash_log.h`) |
| pocket_log | 0x3A0000 | 384 KB | power log (`platform/power_log.h`) |

The firmware is about 1.18 MB, so each slot still has ~0.6 MB of room. The
settings and the power log use a NOR-style log (erase 4 KB sectors, program
0xFF bits), which `esp_partition_*` provides directly; NVS would add a
second wear-levelling layer for no gain.

### Firmware update

The OTA flow of [ota.md](ota.md) (manifest, optional ECDSA signature,
SHA-256) ends differently on the ESP32: the image is downloaded straight
into the inactive app slot, read back and hashed, its header checked (ESP32
image magic and chip id), and `esp_ota_set_boot_partition()` validates it
(segments, checksum, appended SHA-256) before it switches the slot; then
the ESP32 restarts. A power loss at any point leaves the old firmware
booting.

The ESP32 Arduino core is built with the IDF's app rollback: a new image
must confirm itself, or the bootloader falls back to the previous one. The
firmware confirms after running for 30 s (or when it first goes to deep
sleep). An image that crashes or hangs (watchdog) before that is rolled back
automatically; so is one that is power-cycled within its first 30 s, which
then simply has to be installed again. Publish with

```sh
pio run -e cyd
python3 tools/make_ota.py --board cyd --out /srv/pocket-cyd --key ota_key.pem
```

Use a separate manifest URL (`POCKET_OTA_URL`) per board: the manifest does
not name the board. An image for another chip is refused by the device's
header checks.

## Must be checked on the device

1. Picture: colours (red/blue swapped → add `-D TFT_RGB_ORDER=TFT_RGB`,
   inverted → `-D TFT_INVERSION_ON`), orientation (rail on the left with
   the USB port on the right) and "Display drehen".
2. Touch accuracy: rail items and small controls (switches, the "<" button)
   hit on the first try at all four edges; "Touch kalibrieren" with the
   four crosshairs, the result survives a power cycle; `cyd_debug` raw
   values if it is far off.
3. Swipes: page changes left/right without triggering a tap, vertical
   scrolling with momentum, swipe right closes a settings sub page, no
   click-through when the first touch wakes the dark display.
4. Dropdowns (Startseite, Display aus, Abfrage, …) and the time roller of
   the quiet hours can be operated with a finger on the resistive panel.
5. Frame rate / smoothness of page swipes and scrolling (40 MHz SPI, one
   19 KB band); note visible tearing or stutter.
6. Backlight levels 10..100 % (slider, PWM) and "Automatisch" with the LDR.
7. Beeps (Done / Problem patterns) through the speaker; any touch silences,
   "OK" acknowledges.
8. Wi-Fi join, refresh every 30 s, camera snapshot (time, picture), "Heute".
9. Free heap on the Info page ("Freier Speicher") after a few hours with
   page changes and camera snapshots: it must not keep falling.
10. Settings survive a power cycle; `powerlog` on the serial port dumps
    records.
11. OTA: update and the version shown afterwards.
12. Optional (battery rules): set "Netzbetrieb" off in the settings, let it
    go to sleep, wake by touch and by timer.
