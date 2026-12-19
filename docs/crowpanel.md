# Elecrow CrowPanel Advance 7.0" / 5.0" (ESP32-S3): hardware facts and bring-up

The 800x480 boards Bambuddy Pocket targets next to the [CYD](cyd.md). This
page collects the hardware facts, each from Elecrow's sources for exactly
these hardware versions (see "Sources"), as the reference for a port
(Zephyr devicetree and drivers included). It also describes the Arduino
**display bring-up firmware** (`crowpanel7_bringup`, `crowpanel5_bringup`),
which checks pins, timings, touch, backlight and buzzer on a real board. The
Bambuddy app itself does not run on these boards in this firmware.

**Status:** the bring-up builds in CI, **not yet run on a device**.

## Supported hardware

| | 7.0" | 5.0" |
|---|---|---|
| SKU | DIS02170A-1 | DIS02050A |
| Hardware versions | V1.3, V1.4, V1.5 (tested target: V1.5) | V1.2, V1.3 (tested target: V1.3) |
| Module | ESP32-S3-WROOM-1-N16R8: 16 MB QIO flash, 8 MB octal PSRAM | same |
| Panel | 800x480 IPS, 16-bit RGB565, SC7277 driver | 800x480 IPS, ST7262 driver |
| Pixel density | 133 dpi (154 x 86 mm active area) | 187 dpi (108 x 65 mm) |
| GUI size (default) | Kompakt: 48 px = 9 mm touch targets (`POCKET_UI_DENSITY=Compact`) | Normal (`POCKET_UI_DENSITY=Normal`) |
| Pixel clock | 18 MHz | 18 MHz |
| PSRAM | octal (OPI), memory type `qio_opi`; 80 MHz in the prebuilt Arduino IDF. Elecrow's PlatformIO example asks for 120 MHz (`sdkconfig.defaults`, `-DCONFIG_SPIRAM_SPEED_120M`), but as an Arduino-only build without `custom_sdkconfig` that most likely has no effect (unverified) | same |
| Touch | GT911 on I2C (0x5D) | same |
| USB | USB-C, CH340K to UART0 (auto-reset / boot) | same |
| Power | USB-C 5 V (or 5 V input); battery connector PH2.0 with TP4059 charger | same |

Older versions (7" V1.0-V1.2, 5" V1.0/V1.1) control the backlight and the
buzzer differently (GPIO or other STC8 commands) and are **not** supported.
The version is printed on the PCB.

## Sources

Everything below comes from Elecrow's repositories and wiki for exactly
these versions (checked out 2026-12-19):

- 7": [Elecrow-RD/CrowPanel-Advance-7-HMI-ESP32-S3-AI-Powered-IPS-Touch-Screen-800x480](https://github.com/Elecrow-RD/CrowPanel-Advance-7-HMI-ESP32-S3-AI-Powered-IPS-Touch-Screen-800x480)
  (commit `52423c6`):
  - `example/V1.3_and_V1.4_and_V1.5/PlatformIO/src/main.cpp`: the esp_lcd RGB
    configuration (pins, 18 MHz, porches, `pclk_active_neg`, `pclk_idle_high`,
    bounce buffers, two frame buffers in PSRAM) and the STC8 / GT911 start-up
    with the recovery sequence,
  - `Eagle_SCH&PCB/version1.5/readme.md` (hardware driver guide) and the
    V1.5 schematic: GPIO table, GT911 INT on GPIO1 and reset by the STC8,
    STC8 commands 0..245 / 248 / 250, PCF8563-compatible RTC, TP4059 charger,
    CH486F multiplexers and the DIP switch,
  - `factory_sourcecode/V1.3_V1.4_V1.5/HMI-bigInch7/HMI-bigInch7.ino`: BM8563
    RTC at 0x51,
  - `example/V1.3_and_V1.4_and_V1.5/Arduino/lesson-10`: STC8 commands 248 /
    249 (speaker amplifier on / muted), 2 and 3 (sent before recording /
    after playback, undocumented), I2S and PDM pins,
  - `example/V1.3_and_V1.4_and_V1.5/PlatformIO/include/LovyanGFX_Driver.h`
    and `Arduino/libraries/LovyanGFX-master/.../Touch_GT911.cpp`: GT911
    at 0x5D (alt 0x14), 400 kHz, polled; point records read from 0x814E.
- 5": [Elecrow-RD/CrowPanel-Advance-5-HMI-ESP32-S3-AI-Powered-IPS-Touch-Screen-800x480](https://github.com/Elecrow-RD/CrowPanel-Advance-5-HMI-ESP32-S3-AI-Powered-IPS-Touch-Screen-800x480)
  (commit `4c0866f`): `example/V1.2_and_V1.3/PlatformIO` (identical pins and
  timings to the 7", 18 MHz; the 5" Arduino lessons use 16 / 18 MHz),
  `Eagle_SCH&PCB/Version 1.3/readme.md` (driver guide: same STC8
  commands, BM8563/PCF8563 RTC) and the V1.3 schematic.
- Caveat: the two `readme.md` "driver guides" are compiled by an AI tool
  (their author line says so) from the code and schematics. Facts below
  rest on the example code and the schematics; where the guides disagree
  with the code (e.g. the 5" guide's 21 MHz PCLK), the code wins.
- Wiki: [CrowPanel Advance 7.0](https://www.elecrow.com/wiki/ESP32_Display-7.0_inch(Advance_Series)wiki.html)
  and [CrowPanel Advance 5.0](https://elecrow.com/wiki/CrowPanel_Advance_5.0-HMI_ESP32_AI_Display.html):
  STC8 command table of the current versions (0..244 backlight with 0 the
  brightest, 245 off, 246 / 247 buzzer on / off, 248 / 249 speaker on / off),
  DIP switch table, version history (7" V1.4 = button change only, V1.5 =
  silkscreen only).

## Pins

In the bring-up: `src/platform/esp32/crowpanel/crowpanel_pins.h`. Same on
both sizes.

| Function | GPIO | Notes |
|---|---|---|
| RGB B0..B4 (esp_lcd D0..D4) | 21, 47, 48, 45, 38 | panel B3..B7 (low colour bits grounded on the FPC) |
| RGB G0..G5 (D5..D10) | 9, 10, 11, 12, 13, 14 | panel G2..G7 |
| RGB R0..R4 (D11..D15) | 7, 17, 18, 3, 46 | panel R3..R7 |
| PCLK | 39 | |
| HSYNC / VSYNC | 40 / 41 | active low |
| DE | 42 | |
| Panel reset / DISP | — | board RC / EN, no GPIO |
| I2C SDA / SCL | 15 / 16 | shared, 4.7 kΩ pull-ups; 400 kHz (GT911 baseline) |
| GT911 INT | 1 | 5.1 kΩ pull-down (7" V1.5: R42, 5" V1.3: R4); not used as an interrupt by Elecrow (polled); driven low for 120 ms in the recovery sequence; RTC GPIO |
| GT911 RST | — | belongs to the STC8 (command 250) |
| I2S speaker SDIN / BCLK / LRCLK | 4 / 5 / 6 | NS4168 amplifier, through the CH486F switch (DIP) |
| PDM microphone CLK / DATA | 19 / 20 | through the CH486F (DIP) |
| TF card MISO / SCK / MOSI | 4 / 5 / 6 | through the CH486F (DIP); CS fixed in hardware |
| Wireless header (SPI, CS/CE/IRQ) | 4 / 5 / 6, 19 / 20, 2 / 8 | through the CH486F (DIP) |
| UART0 TX / RX | 43 / 44 | CH340K (USB-C) and the UART0 header |
| BOOT | 0 | strapping pin, button active low |

## Panel timing

These values come from Elecrow's esp_lcd example (`main.cpp`) and the
driver guides, and apply to both sizes. They are given in the terms of
esp_lcd's `esp_lcd_rgb_timing_t`:

| Parameter | Value |
|---|---|
| Resolution | 800 x 480, RGB565, 16 data lines |
| PCLK | 18 MHz on both (Elecrow's esp_lcd example for both sizes; their LovyanGFX lessons use 16-18 MHz, one older copy 21 MHz) |
| HSYNC pulse / back porch / front porch | 4 / 8 / 8 PCLK |
| VSYNC pulse / back porch / front porch | 4 / 8 / 8 lines |
| `hsync_idle_low` / `vsync_idle_low` | 0 / 0 (syncs active low; LovyanGFX `hsync_polarity = vsync_polarity = 0`) |
| `de_idle_high` | 0 |
| `pclk_active_neg` | 1 (data on the falling edge) |
| `pclk_idle_high` | 1 |
| Line / frame | 820 PCLK x 500 lines: 43.9 fps at 18 MHz |

The bring-up accepts `-D POCKET_RGB_PCLK_HZ=...` and
`-D POCKET_RGB_PCLK_ACTIVE_NEG=0` for experiments.

Panel driver ICs: 7" SC7277, 5" ST7262. Neither needs an init sequence:
the panels run in RGB (DE) mode from power-up, and no SPI configuration
lines go to the ESP32.

## Board-control MCU (STC8H1K28)

An STC8H1K28 sits on the shared bus at **I2C 0x30**. It controls the
backlight boost converter (MT9201), the buzzer, the NS4168 amplifier path,
the GT911 reset and the charge LEDs. Every command is **one byte written
without a register address**. Bring-up code: `src/platform/stc8.h`,
`src/platform/esp32/crowpanel/crowpanel_i2c.*`.

| Command | Function | Source |
|---|---|---|
| 0..244 | backlight on at that level, **0 = brightest**, 244 = dimmest | wiki, driver guides, examples (`sendI2CCommand(0)`) |
| 245 | backlight off | wiki, driver guides |
| 246 / 247 | buzzer on / off (one fixed tone; passive buzzer on STC8 P2.7) | wiki |
| 248 / 249 | speaker amplifier on / muted | wiki (5"), lesson-10 |
| 250 | reset / reactivate the GT911 (touch recovery) | examples, driver guides |
| 2, 3 | sent by lesson-10 before recording / after playback; meaning undocumented | lesson-10 |

Version quirks:

- Older boards use other values: 5" V1.1 and 7" V1.2 take backlight 0x05
  (off) .. 0x10 (max), buzzer 0x15 / 0x16 and speaker 0x17 / 0x18 (wiki).
  The 7" V1.0 has no STC8 backlight control and drives the buzzer from
  GPIO8. Neither is supported here.
- Elecrow's factory firmware (`HMI-bigInch7.ino`) calls `Wire.write(256)`
  / `Wire.write(257)` for "buzzer on / off", which truncates to 0 / 1
  (backlight levels). Use 246 / 247.
- Switching on from 245 (off): the bring-up sends 0 (full on) first, then
  the level, so the STC8 never sees a dimmed level while off. This quirk
  was relayed by the project owner; it is not in Elecrow's documents and
  still has to be confirmed on the device.
- There is no light sensor, and the backlight, charge state and buttons
  cannot be read back over I2C (the STC8 firmware is not published).

## Touch (GT911)

- I2C **0x5D** (0x14 if INT is high during reset), 400 kHz, 16-bit
  big-endian register addresses. Elecrow polls it (no INT interrupt).
- Reset belongs to the STC8 (`TP_RST` on STC8 P1.7). INT is on GPIO1 with a
  pull-down, so the controller comes up at 0x5D.
- Start-up / recovery (examples and driver guides): bring I2C up and wait
  50 ms. If 0x30 or 0x5D does not answer, send **250** to the STC8, drive
  GPIO1 **low for 120 ms**, release it (input), wait 100 ms and probe
  again. The examples loop forever; the bring-up gives up after three
  tries.
- Registers (GT911 programming guide; match Elecrow's LovyanGFX driver):
  - product id 0x8140 ("911"),
  - config version 0x8047,
  - X / Y output resolution 0x8048 / 0x804A (little-endian; expect 800 /
    480),
  - Module_Switch1 0x804D (bits 1:0 = INT trigger),
  - status 0x814E (bit 7 = ready, bits 3:0 = points; **write 0 after
    reading**, or no new reports follow),
  - point 1 at **0x814F**: track id, X low/high at 0x8150/51, Y at
    0x8152/53, size, reserved (8 bytes per point).
- Bring-up: `src/platform/gt911.h` (decoding, host-tested),
  `src/platform/esp32/crowpanel/gt911_touch.*`.

## Other on-board parts

- **RTC:** BM8563 (PCF8563-compatible) at I2C 0x51, with a 32.768 kHz
  crystal and a CR1220 backup cell (non-rechargeable). The time registers
  start at 0x02 in BCD, with the VL flag in the seconds register (factory
  firmware, driver guides).
- **Audio:** NS4168 I2S amplifier on the speaker connector, enabled / muted
  by STC8 248 / 249. Its output is bridge-tied, so never connect either
  speaker terminal to GND. Microphone: LMD3526B261 PDM.
- **Power:** USB-C (CH340K for UART0, auto reset / boot via DTR/RTS) or
  5 V input. The Li-ion connector has a TP4059 charger whose CHRG / DONE
  lines go only to the STC8, so the ESP32 cannot read them. A fuel gauge
  (MAX17048 at 0x36) can be added on the I2C-OUT port.
- **Flash / PSRAM:** ESP32-S3-WROOM-1-N16R8: 16 MB QIO flash, 8 MB octal
  PSRAM (PlatformIO board `esp32-s3-devkitc1-n16r8`, memory type
  `qio_opi`).

## DIP switch

S1 S0 select what GPIO 4/5/6 and 19/20 connect to, through the two CH486F
analog switches. Change it only without power (wiki, schematic):

| S1 S0 | Function |
|---|---|
| 0 0 | microphone & speaker (factory default) |
| 0 1 | wireless module header |
| 1 0 | TF card (older versions) |
| 1 1 | microphone & TF card |

The bring-up uses none of them.

## Display pipeline

How the bring-up drives the panel (`src/platform/esp32/crowpanel/rgb_panel.*`);
the same scheme is the recommendation for any later driver (Zephyr
included: the problem is the PSRAM bandwidth, not the framework):

- two full frame buffers (800x480x2 = 750 KB each) in PSRAM; the CPU (or a
  GUI library in direct mode) draws into the hidden one, then swaps,
- the esp_lcd RGB driver runs without a frame buffer of its own
  (`no_fb`) and with two **bounce buffers** of 20 lines in internal RAM;
  the panel's bounce callback fills them from the buffer on screen. The LCD
  DMA therefore never reads PSRAM, which is what makes these boards'
  picture drift / shift under Wi-Fi and PSRAM load (Elecrow's forum fix:
  bounce buffers, PCLK ~16-21 MHz, `pclk_idle_high`),
- a newly presented buffer is taken over only at the start of a frame, and
  `present()` returns once it is: no tearing, nothing draws into the
  buffer being scanned out,
- the prebuilt IDF of the Arduino core has
  `CONFIG_LCD_RGB_RESTART_IN_VSYNC`: the LCD DMA restarts on every VSYNC,
  so a late bounce refill costs one frame, never a permanent shift,
- a 180° rotation is a reversed copy into the bounce buffers (free for
  the drawing side),
- while the backlight is off the refill skips its copy; switching on waits
  for one fully refilled frame first.

Known limits:

- **Flash writes:** the LCD interrupt is not IRAM-safe in the prebuilt IDF
  (`CONFIG_LCD_RGB_ISR_IRAM_SAFE` would need a custom sdkconfig), so it
  does not run while the flash cache is off. The DMA then repeats the two
  stale bounce buffers: 20-line stripes for the length of the flash
  operation; the first frame afterwards is whole again (the DMA restarts
  on VSYNC). A driver with an IRAM-safe interrupt avoids it.
- **CPU:** the refill copies 32 KB from PSRAM every ~0.9 ms (~35 MB/s) in
  an interrupt on the core that created the panel. The IDF's own bounce
  path (Elecrow's examples) also preloads the next PSRAM lines into the
  cache; this custom refill does not, so it may be slower (not measured
  yet). The bring-up logs the longest refill against its budget
  (`bounce refill max … us of … us`); if it comes close, preload or move
  the panel to the other core.
- **Swap:** `present()` waits for the next frame start (up to one frame,
  ~23 ms at 18 MHz).

## Arduino core

The RGB driver with bounce buffers needs ESP-IDF ≥ 5.0, i.e. Arduino core
3.x. PlatformIO's own `espressif32` platform ends at core 2.0.17 (IDF 4.4),
so the CrowPanel envs use [pioarduino](https://github.com/pioarduino/platform-espressif32)
**55.03.311** (Arduino 3.3.11 / ESP-IDF 5.5.5): the newest release that
runs on the pinned PlatformIO Core 6.1.19 (55.03.312 and later require
6.2), on the same IDF 5.5 line as Elecrow's examples (55.03.39). Its
prebuilt IDF runs the octal PSRAM at 80 MHz (120 MHz would need a custom
IDF build; Elecrow's example requests it, probably without effect; with
bounce buffers the scan-out does not need it). The
CYD stays on core 2.0.17.

Build the CYD and the CrowPanel envs in **separate** `pio run`
invocations, and after a CYD build run `pio pkg install -e crowpanel7_bringup`
before the CrowPanel build: both platforms use the package names
`tool-esptoolpy` and `framework-arduinoespressif32` with different
versions, and an env whose run has to swap one in fails in pioarduino's
build script (`TypeError … not 'NoneType'`; running it again also works).
CI does the same.

## Build and flash the bring-up

```sh
pio pkg install -e crowpanel7_bringup                        # after a CYD build, see above
pio run -e crowpanel7_bringup -t upload --upload-port /dev/ttyUSB1   # 5": crowpanel5_bringup
pio device monitor -e crowpanel7_bringup --port /dev/ttyUSB1         # serial log, 115200 baud
```

- The CH340K resets the board into its bootloader by itself. If an upload
  does not start, hold BOOT, press RESET, then release BOOT.
- No secrets or Wi-Fi credentials are needed (Wi-Fi only scans).

## Bring-up firmware

`src/bringup/bringup_main.cpp` drives only the panel, touch, STC8 and
buzzer.

Boot sequence (serial `[init 1/6]` .. `[init 6/6]`):

1. PSRAM size (expect 8192 KB).
2. The I2C bus and the STC8 / GT911 check, with the recovery sequence; then
   the I2C scan (0x30, 0x51, 0x5D).
3. Buzzer off, and the GT911's id `911`, resolution and INT mode.
4. Frame buffers and the RGB panel.
5. Backlight on.
6. A **buzzer chirp**, then the **backlight stepping 100 → 50 → 10 →
   100 %**, each step logged with its STC8 command.

What to look for:

- **Frame:** a 1 px white line on all four outermost pixel rows/columns,
  with a red 8x8 square in each corner. If all four corners are visible
  and steady, the timings and porches are right. Log a missing or doubled
  edge, or a picture that is shifted or wanders (also during the Wi-Fi
  scans every 15 s).
- **Colour bars:** white, yellow, cyan, green, magenta, red, blue, black
  from left to right. Red and blue swapped, or a colour missing, means a
  wrong data pin order.
- **Ramps:** red, green, blue, grey (32 steps). The steps must be even,
  with no missing bit (a ramp that jumps or repeats).
- **Touch readout:** the band in the middle shows `X=… Y=…` for the finger
  anywhere on the screen. The corners must read about 0,0 / 799,0 /
  799,479 / 0,479. A white square marks every touch, and the serial log
  shows `[touch] raw x,y -> x,y`.
- **Moving bar:** below the readout a white bar slides left and right,
  double buffered. It must move smoothly, with no tearing or flicker.
- **Backlight / buzzer:** the boot chirp is audible and the three
  brightness steps are visible.
- **Corner taps** (100x100 px):
  - top-left cycles the backlight 100 / 50 / 10 %,
  - top-right beeps,
  - bottom-left clears the touch marks,
  - bottom-right flips the picture by 180° (touch follows).
- **Every 5 s** `[stats]`: the scan-out rate (~44 fps at 18 MHz on both), the longest bounce refill against its budget (it must stay
  well below, flipped as well), heap and PSRAM.

If the picture is unstable or shifted, try `-D POCKET_RGB_PCLK_HZ=16000000`
or `-D POCKET_RGB_PCLK_ACTIVE_NEG=0` in the bring-up env's `build_flags`.
