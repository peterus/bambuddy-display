.. SPDX-License-Identifier: Apache-2.0

.. zephyr:board:: crowpanel_advance_7

Overview
********

The Elecrow CrowPanel Advance 5.0-HMI and 7.0-HMI are 800x480 IPS touch
displays built around an ESP32-S3-WROOM-1-N16R8 module. Both sizes share the
same board design and pin assignment; they differ in the panel and its pixel
clock.

.. tabs::

   .. group-tab:: CrowPanel Advance 7.0

      .. figure:: img/crowpanel_advance_7.webp
         :align: center
         :alt: Elecrow CrowPanel Advance 7.0-HMI

         CrowPanel Advance 7.0-HMI (Credit: Elecrow)

   .. group-tab:: CrowPanel Advance 5.0

      .. figure:: img/crowpanel_advance_5.webp
         :align: center
         :alt: Elecrow CrowPanel Advance 5.0-HMI

         CrowPanel Advance 5.0-HMI (Credit: Elecrow)

Supported board versions:

.. list-table::
   :header-rows: 1

   * - Board
     - Product
     - Hardware versions
     - Panel
     - Pixel clock
   * - ``crowpanel_advance_7``
     - DIS02170A
     - V1.3, V1.4, V1.5
     - 7.0" 800x480 IPS, SC7277
     - 18 MHz
   * - ``crowpanel_advance_5``
     - DIS02050A
     - V1.2, V1.3
     - 5.0" 800x480 IPS, ST7262
     - 21 MHz

For more details see the `CrowPanel Advance 7.0 wiki`_, the
`CrowPanel Advance 5.0 wiki`_ and the schematics and examples in the
`CrowPanel Advance 7.0 repository`_ and the
`CrowPanel Advance 5.0 repository`_.

Earlier versions (7.0" V1.0 to V1.2, 5.0" V1.0 and V1.1) switch the
backlight and the buzzer differently and are not supported. The version is
printed on the PCB.

Hardware
********

- ESP32-S3-WROOM-1-N16R8: dual-core Xtensa LX7 at 240 MHz, 16 MB flash,
  8 MB octal PSRAM, Wi-Fi and Bluetooth LE
- 800x480 RGB565 parallel IPS panel
- GT911 capacitive touch controller
- STC8H1K28 board controller: backlight, buzzer, speaker amplifier and touch
  reset
- BM8563 real-time clock (PCF8563 compatible) with a CR1220 backup cell
- NS4168 I2S speaker amplifier, PDM microphone and microSD card slot,
  multiplexed by a CH486F switch (DIP switch S1/S0)
- CH340K USB-serial converter on UART0 with automatic reset and boot
- Li-ion charger (TP4059) on the 5.0" board
- Expansion connectors: UART0, I2C (I2C-OUT), GPIO, wireless module

.. include:: ../../../espressif/common/soc-esp32s3-features.rst
   :start-after: espressif-soc-esp32s3-features

Supported Features
==================

.. zephyr:board-supported-hw::

Connections and IOs
===================

.. list-table::
   :header-rows: 1

   * - Function
     - GPIO
     - Notes
   * - RGB B0..B4
     - 21, 47, 48, 45, 38
     - Panel B3..B7
   * - RGB G0..G5
     - 9, 10, 11, 12, 13, 14
     - Panel G2..G7
   * - RGB R0..R4
     - 7, 17, 18, 3, 46
     - Panel R3..R7
   * - PCLK, HSYNC, VSYNC, DE
     - 39, 40, 41, 42
     - HSYNC and VSYNC active low, data on the falling PCLK edge
   * - I2C0 SDA, SCL
     - 15, 16
     - 400 kHz, see below
   * - GT911 INT
     - 1
     - Pulled down; also used by the board controller recovery
   * - I2S0 SD, BCLK, WS
     - 4, 5, 6
     - NS4168 amplifier, through the CH486F (DIP switch 00)
   * - PDM microphone CLK, DATA
     - 19, 20
     - Through the CH486F, not configured
   * - UART0 TX, RX
     - 43, 44
     - CH340K, console at 115200 baud
   * - BOOT button
     - 0
     - ``sw0``
   * - Expansion GPIO
     - 2, 8
     -

The I2C bus carries:

.. list-table::
   :header-rows: 1

   * - Address
     - Device
     - Devicetree node
   * - 0x30
     - STC8H1K28 board controller
     - ``board_ctrl`` (``elecrow,crowpanel-advance-stc8``)
   * - 0x51
     - BM8563 RTC
     - ``rtc`` (``nxp,pcf8563``)
   * - 0x5D
     - GT911 touch controller
     - ``gt911`` (``goodix,gt911``)

Board controller
----------------

The STC8H1K28 takes single-byte commands over I2C. Zephyr models it as a
multi-function device with two children:

- ``backlight``: the display backlight, an LED of an LED controller.
  :c:func:`led_set_brightness_dt` takes 0 (off) to 100 %. It is switched
  fully on at boot (``default-brightness``), and the board enables the LED
  driver whenever :kconfig:option:`CONFIG_DISPLAY` is set.
- ``board_ctrl_gpio``: a GPIO controller with three output lines: 0 the
  buzzer (used by the ``buzzer`` node, a ``gpio-buzzer`` for the buzzer
  API, alias ``buzzer0``), 1 the speaker amplifier enable (used by the
  ``speaker`` node) and 2 the touch controller reset (used by the ``reset-gpios`` of the GT911). The board
  controller cannot hold the GT911 in reset: releasing the line sends the
  reset pulse, then waits ``touch-reset-delay-ms`` (170 ms) for the GT911
  to start. The GT911 driver still drives the interrupt line low at that
  point, so the GT911 comes up at address 0x5D.

Speaker
-------

The ``speaker`` node (alias ``speaker0``) is an ``i2s-buzzer``: the buzzer
API on a speaker behind the NS4168 amplifier on I2S0. Its driver synthesizes
the requested tone as a 16 kHz sine, streams it while a tone plays and for a
short hold after it, and enables the amplifier through line 1 of the board
controller only while the stream runs, after the stream has started on
silence. :c:func:`buzzer_set_volume` scales the amplitude on a dB scale, from
-3 dBFS at 100 % (``max-amplitude``) down 0.3 dB per percent (``volume-range-db``
30), so 10 % is -30 dBFS. The speaker only works with the DIP switch S1/S0 at 00 (the factory
default), which connects GPIO 4/5/6 to the amplifier. Its output is
bridge-tied: never connect either speaker terminal to ground.

The board controller starts later than the ESP32-S3 after power-up: on a
7.0" V1.5 board it answers 45 to 55 ms after boot. Its driver probes it every
10 ms for up to ``startup-timeout-ms`` (300 ms) after boot before it runs the
vendor's recovery sequence.

The touch controller is polled; set
:kconfig:option:`CONFIG_INPUT_GT911_INTERRUPT` to use its interrupt line.

I2C-OUT connector
-----------------

The I2C-OUT connector carries I2C0 (SDA, SCL) and 3.3 V. Devices added there
are not part of the board; describe them with an overlay or a shield.

System Requirements
*******************

.. include:: ../../../espressif/common/system-requirements.rst
   :start-after: espressif-system-requirements

Programming and Debugging
*************************

.. zephyr:board-supported-runners::

.. include:: ../../../espressif/common/building-flashing.rst
   :start-after: espressif-building-flashing

The CH340K resets the board into the ROM bootloader by itself. If flashing
does not start, hold BOOT, press RESET and release BOOT.

Debugging
=========

The board has no JTAG connection: the USB-C port is wired to the CH340K,
the USB-Serial-JTAG pins (GPIO19, GPIO20) go to the CH486F multiplexer and
the JTAG pins (GPIO39 to GPIO42) drive the panel.

References
**********

.. target-notes::

.. _`CrowPanel Advance 7.0 repository`:
   https://github.com/Elecrow-RD/CrowPanel-Advance-7-HMI-ESP32-S3-AI-Powered-IPS-Touch-Screen-800x480

.. _`CrowPanel Advance 5.0 repository`:
   https://github.com/Elecrow-RD/CrowPanel-Advance-5-HMI-ESP32-S3-AI-Powered-IPS-Touch-Screen-800x480

.. _`CrowPanel Advance 7.0 wiki`:
   https://www.elecrow.com/wiki/ESP32_Display-7.0_inch(Advance_Series)wiki.html

.. _`CrowPanel Advance 5.0 wiki`:
   https://elecrow.com/wiki/CrowPanel_Advance_5.0-HMI_ESP32_AI_Display.html
