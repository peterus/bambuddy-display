.. SPDX-License-Identifier: Apache-2.0

.. zephyr:code-sample:: crowpanel_advance_board_controller
   :name: CrowPanel Advance board controller
   :relevant-api: led_interface buzzer_interface input_interface

   Fade the display backlight, beep and print touch events on an Elecrow
   CrowPanel Advance board.

Overview
********

The Elecrow CrowPanel Advance boards switch the display backlight, the
buzzer, the speaker amplifier and the touch controller reset through an
STC8H1K28 board controller on I2C. Zephyr exposes it as a multi-function
device with an LED controller (the backlight) and a GPIO controller (the
other outputs), so applications use the standard APIs:

- the backlight through :c:func:`led_set_brightness_dt`,
- the buzzer through the buzzer API of a ``gpio-buzzer`` node,
- the speaker amplifier as a GPIO line,
- the GT911 touch controller, whose reset line is a line of the board
  controller, through the input subsystem.

The sample fades the backlight down to its dimmest level and back up, mutes
the speaker amplifier, beeps once and then logs every touch event.

The panel itself is not driven by this sample, so the fade shows on a blank
screen.

Requirements
************

One of these boards:

- :zephyr:board:`crowpanel_advance_5`
- :zephyr:board:`crowpanel_advance_7`

Building and Running
********************

.. zephyr-app-commands::
   :zephyr-app: samples/boards/elecrow/crowpanel_advance/board_controller
   :board: crowpanel_advance_7/esp32s3/procpu
   :goals: build flash
   :compact:

For bring-up, ``-DCONFIG_SAMPLE_I2C_SCAN=y`` logs the addresses that answer
on the I2C bus, once before the board controller driver starts and once from
``main()``:

.. zephyr-app-commands::
   :zephyr-app: samples/boards/elecrow/crowpanel_advance/board_controller
   :board: crowpanel_advance_7/esp32s3/procpu
   :goals: build flash
   :gen-args: -DCONFIG_SAMPLE_I2C_SCAN=y
   :compact:

Sample Output
=============

.. code-block:: console

   [00:00:04.105,000] <inf> main: Backlight fade done
   [00:00:04.105,000] <inf> main: Touch the screen
   [00:00:06.620,000] <inf> main: Touch down at 412, 233
   [00:00:06.730,000] <inf> main: Touch up at 412, 233
