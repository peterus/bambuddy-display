#pragma once
// ESP32-2432S028 "Cheap Yellow Display" (CYD): pins and the board-specific
// parts (touch panel, display hooks). Everything generic ESP32 is in
// platform/esp32/esp32_board.h. docs/cyd.md has the details.
//
// Pins as in the community reference witnessmenow/ESP32-Cheap-Yellow-Display
// (PINS.md and DisplayConfig/User_Setup.h). The TFT_eSPI pins are build
// flags of the `cyd` env in platformio.ini; they are repeated here for the
// static_asserts in cyd_board.cpp.

#include <SPI.h>
#include <stdint.h>

#include "platform/esp32/esp32_board.h"
#include "platform/touch.h"

namespace pocket {
namespace cyd {

// --- Pins ------------------------------------------------------------------------

// ILI9341 on HSPI; no reset line (the panel resets with the board's EN).
constexpr uint8_t kTftMosi = 13;
constexpr uint8_t kTftMiso = 12;
constexpr uint8_t kTftSclk = 14;
constexpr uint8_t kTftCs = 15;
constexpr uint8_t kTftDc = 2;
constexpr uint8_t kTftBacklight = 21;

// XPT2046 resistive touch controller on VSPI (its own bus).
constexpr uint8_t kTouchClk = 25;
constexpr uint8_t kTouchMiso = 39;
constexpr uint8_t kTouchMosi = 32;
constexpr uint8_t kTouchCs = 33;
/// PENIRQ, active low; input-only RTC GPIO, so it can wake from deep sleep.
constexpr uint8_t kTouchIrq = 36;

/// LDR to the ADC: the reading falls with more light.
constexpr uint8_t kLdr = 34;
/// RGB LED, active low (HIGH = off).
constexpr uint8_t kLedRed = 4;
constexpr uint8_t kLedGreen = 16;
constexpr uint8_t kLedBlue = 17;
/// Speaker amplifier input.
constexpr uint8_t kSpeaker = 26;

// LEDC channels: 0/1 share timer 0, 2/3 timer 1. The beeper changes its
// timer's frequency, so it gets a timer of its own.
constexpr uint8_t kBacklightChannel = 0;
constexpr uint8_t kSpeakerChannel = 2;

/// Board setup that does not belong to a single interface (the RGB LED
/// off). Call right after the power begin().
void begin();

// --- Interfaces ---------------------------------------------------------------------

class CydPower : public esp32::Esp32Power {
 public:
  CydPower();
};

class CydBuzzer : public esp32::LedcBuzzer {
 public:
  CydBuzzer() : LedcBuzzer(kSpeaker, kSpeakerChannel) {}
};

class CydLight : public esp32::AnalogLight {
 public:
  CydLight() : AnalogLight(kLdr, true) {}
};

/// The XPT2046 resistive panel as ITouch (platform/touch.h): one reading
/// per read(), mapped with the calibration from the settings and the flip,
/// through the release filter for resistive dropouts.
class CydTouch : public ITouch {
 public:
  CydTouch() : spi_(VSPI) {}
  void begin();
  TouchSample read() override;
  bool calibratable() const override { return true; }
  void setCalibration(const TouchCalibration& c) override { calibration_ = c; }
  void setFlipped(bool flipped) override { flipped_ = flipped; }

 private:
  /// One reading; false if not touched (IRQ high or pressure too low).
  bool sample(int16_t& rawX, int16_t& rawY, int16_t& pressure);

  SPIClass spi_;
  TouchFilter filter_;
  TouchCalibration calibration_;
  bool flipped_ = false;
  bool begun_ = false;
};

}  // namespace cyd
}  // namespace pocket
