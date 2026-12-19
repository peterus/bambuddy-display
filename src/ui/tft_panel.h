#pragma once
// Device output: the ILI9341 via bodmer's TFT_eSPI (CYD). Board differences
// (backlight, reset line, pin parking, rotation) are behind
// platform/board_display.h. Only built for the Arduino target.

#ifdef ARDUINO

#include "ui/panel.h"

class TFT_eSPI;

namespace pocket {
namespace ui {

class TftPanel : public Panel {
 public:
  /// `width` x `height`: the landscape picture.
  TftPanel(TFT_eSPI& tft, int width, int height) : tft_(tft), width_(width), height_(height) {}

  /// Initialises the panel in landscape (rotated by 180 degrees if
  /// flipped), backlight off. Called by wake() on first use; a background
  /// wake never pays for it. Since every sleep ends in an MCU reset, each
  /// display wake runs this full init (~0.3 s); the SLPOUT path of wake() is
  /// only taken when the display goes off and on within one boot (mains).
  void begin();
  /// Backlight off and a hardware-reset pulse, which leaves the panel in
  /// Sleep In (boards without a reset line: init + SLPIN). For boots where
  /// the panel may have been left awake (a watchdog reset while the display
  /// was on); otherwise it is still asleep from the previous sleep().
  void forcePanelSleep();
  /// Drives every panel input to a defined level (board::displayParkPins()).
  /// Called by sleep() and at boot, so the lines do not float during a
  /// background wake either.
  void parkPins();

  // Panel
  int width() const override { return width_; }
  int height() const override { return height_; }
  void wake() override;
  void sleep() override;
  void setBacklight(bool on) override;
  void setBrightness(uint8_t percent) override;
  /// Applied at once if the panel is initialised, else by begin().
  void setFlipped(bool flipped) override;
  void push(int x, int y, int w, int h, Color* pixels) override;

 private:
  /// Sends one ILI9341 command inside an SPI transaction (CS low).
  void command(uint8_t cmd);

  TFT_eSPI& tft_;
  int width_;
  int height_;
  bool initialised_ = false;
  bool parked_ = false;           ///< parkPins() (boot or sleep()) drove the pins as GPIOs
  bool flipped_ = false;          ///< picture rotated by 180 degrees
  bool rotationPending_ = false;  ///< flip changed while the pins were parked
};

}  // namespace ui
}  // namespace pocket

#endif  // ARDUINO
