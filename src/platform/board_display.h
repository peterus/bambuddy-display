#pragma once
// Board hooks of the TFT panel driver (src/ui/tft_panel.cpp): the parts of
// driving the ILI9341 that differ between boards (backlight, reset line, pin
// parking, orientation, serial log). Implemented per board:
// src/platform/esp32/cyd/cyd_board.cpp. Device builds only.

#include <stdint.h>

namespace pocket {
namespace board {

/// Backlight on/off at the level of displayBacklightLevel().
void displayBacklight(bool on);
/// Backlight level in percent, clamped to 1..100; applied at once if on.
void displayBacklightLevel(uint8_t percent);
/// Pulses the panel's hardware reset line, which leaves the ILI9341 in Sleep
/// In. False if the board has no reset line (the panel then has to be put
/// to sleep by command).
bool displayResetPulse();
/// Drives the panel inputs to defined levels while the display is off (at
/// boot and in TftDisplay::sleep()).
void displayParkPins();
/// Hands the pins parked by displayParkPins() back to the SPI peripheral.
void displayUnparkPins();
/// TFT_eSPI rotation of the landscape picture, normal or rotated by 180
/// degrees.
uint8_t displayRotation(bool flipped);
/// The picture was flipped (touch boards map their coordinates with it).
void displayFlipped(bool flipped);
/// A serial terminal is listening (log lines may be written without
/// blocking).
bool serialAttached();

}  // namespace board
}  // namespace pocket
