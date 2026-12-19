#ifdef ARDUINO

#include "ui/tft_panel.h"

#include <Arduino.h>
#include <SPI.h>
#include <TFT_eSPI.h>

#include "platform/board_display.h"

namespace pocket {
namespace ui {

// ILI9341 commands (datasheet 8.2.12 / 8.2.13).
constexpr uint8_t kSleepIn = 0x10;
constexpr uint8_t kSleepOut = 0x11;

void TftPanel::begin() {
  // init() hardware-resets the panel (if the board has a reset line), runs
  // the ILI9341 sequence including SLPOUT and switches the backlight on:
  // switch it off again until the first frame is drawn.
  tft_.begin();
  setBacklight(false);
  tft_.setRotation(board::displayRotation(flipped_));
  rotationPending_ = false;
  initialised_ = true;
}

void TftPanel::command(uint8_t cmd) {
  // writecommand() only toggles D/C and clocks the byte; CS (and the SPI
  // transaction) come from startWrite()/endWrite().
  tft_.startWrite();
  tft_.writecommand(cmd);
  tft_.endWrite();
}

void TftPanel::wake() {
  if (parked_) {
    board::displayUnparkPins();
    parked_ = false;
  }
  if (!initialised_) {
    begin();
    return;
  }
  command(kSleepOut);
  delay(5);  // the panel accepts the next command 5 ms after SLPOUT
  if (rotationPending_) {
    tft_.setRotation(board::displayRotation(flipped_));
    rotationPending_ = false;
  }
}

void TftPanel::forcePanelSleep() {
  setBacklight(false);
  if (board::displayResetPulse()) {
    initialised_ = false;  // the reset undid any init
    return;
  }
  // No reset line: init (which resets the controller by command) and SLPIN.
  // Unparked unconditionally: the board learns here that its SPI pins
  // belong to the panel driver from now on.
  board::displayUnparkPins();
  parked_ = false;
  begin();
  command(kSleepIn);
  delay(5);
}

void TftPanel::sleep() {
  setBacklight(false);
  if (initialised_) {
    command(kSleepIn);
    delay(5);  // SLPIN needs 5 ms before the next command
  }
  parkPins();
}

void TftPanel::parkPins() {
  board::displayParkPins();
  parked_ = true;
}

void TftPanel::setBacklight(bool on) { board::displayBacklight(on); }

void TftPanel::setBrightness(uint8_t percent) { board::displayBacklightLevel(percent); }

void TftPanel::setFlipped(bool flipped) {
  flipped_ = flipped;
  board::displayFlipped(flipped);
  // Only the address mode changes; the GUI redraws everything. With the SPI
  // pins parked the command would go nowhere: wake() sends it.
  if (initialised_ && !parked_) {
    tft_.setRotation(board::displayRotation(flipped_));
  } else {
    rotationPending_ = initialised_;
  }
}

void TftPanel::push(int x, int y, int w, int h, Color* pixels) {
  // LVGL and the JPEG decoder deliver native (little-endian) RGB565; the
  // ILI9341 expects the high byte first. Swapping in place is allowed (the
  // PixelSink contract): the buffer is redrawn before its next push.
  const int n = w * h;
  for (int i = 0; i < n; ++i) pixels[i] = static_cast<Color>((pixels[i] << 8) | (pixels[i] >> 8));
  tft_.startWrite();
  tft_.setWindow(x, y, x + w - 1, y + h - 1);
  tft_.pushColors(pixels, static_cast<uint32_t>(n), false);
  tft_.endWrite();
}

}  // namespace ui
}  // namespace pocket

#endif  // ARDUINO
