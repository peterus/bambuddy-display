# Elecrow CrowPanel Advance 7.0" / 5.0" (ESP32-S3): hardware facts

The 800x480 boards Bambuddy Pocket runs on. This page collects the hardware
facts, each from Elecrow's sources for exactly these hardware versions (see
"Sources"), as the reference for the Zephyr board definitions and drivers
in `zephyr/` ([zephyr.md](zephyr.md)).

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
| PSRAM | octal (OPI), 80 MHz. Elecrow's PlatformIO example asks for 120 MHz (`sdkconfig.defaults`, `-DCONFIG_SPIRAM_SPEED_120M`) | same |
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
  with the code (e.g. the 5" guide's 21 MHz PCLK, which was measured unstable on a V1.3: flicker), the code wins.
- Wiki: [CrowPanel Advance 7.0](https://www.elecrow.com/wiki/ESP32_Display-7.0_inch(Advance_Series)wiki.html)
  and [CrowPanel Advance 5.0](https://elecrow.com/wiki/CrowPanel_Advance_5.0-HMI_ESP32_AI_Display.html):
  STC8 command table of the current versions (0..244 backlight with 0 the
  brightest, 245 off, 246 / 247 buzzer on / off, 248 / 249 speaker on / off),
  DIP switch table, version history (7" V1.4 = button change only, V1.5 =
  silkscreen only).

## Pins

Zephyr: `zephyr/boards/elecrow/crowpanel_advance/` (devicetree). Same on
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

Panel driver ICs: 7" SC7277, 5" ST7262. Neither needs an init sequence:
the panels run in RGB (DE) mode from power-up, and no SPI configuration
lines go to the ESP32.

## Board-control MCU (STC8H1K28)

An STC8H1K28 sits on the shared bus at **I2C 0x30**. It controls the
backlight boost converter (MT9201), the buzzer, the NS4168 amplifier path,
the GT911 reset and the charge LEDs. Every command is **one byte written
without a register address**. Zephyr drivers: `zephyr/drivers/mfd/`,
`gpio/`, `led/` (`*_crowpanel_advance_stc8.c`).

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
- Switching on from 245 (off): send 0 (full on) first, then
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
  again. The examples loop forever; a driver should give up after a few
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
- Zephyr: the upstream `goodix,gt911` input driver.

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
  (MAX17043, e.g. SparkFun's LiPo Fuel Gauge, or a MAX17048, both at 0x36)
  can sit between the cell and the battery connector, read over the I2C-OUT
  port (wiring: "Battery variant" in [zephyr.md](zephyr.md)).
- **Flash / PSRAM:** ESP32-S3-WROOM-1-N16R8: 16 MB QIO flash, 8 MB octal
  PSRAM.

## DIP switch

S1 S0 select what GPIO 4/5/6 and 19/20 connect to, through the two CH486F
analog switches. Change it only without power (wiki, schematic):

| S1 S0 | Function |
|---|---|
| 0 0 | microphone & speaker (factory default) |
| 0 1 | wireless module header |
| 1 0 | TF card (older versions) |
| 1 1 | microphone & TF card |

The firmware uses the speaker for the alarm sound (Einstellungen → Alarme →
Ton: Lautsprecher, docs/zephyr.md "Speaker"), which needs 0 0; the
microphone and the TF card are not used.

## Firmware

The Zephyr board definitions, the STC8 and RGB display drivers, the build
and the display pipeline (direct mode, two frame buffers in PSRAM) are
described in [zephyr.md](zephyr.md).
