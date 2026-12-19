// CYD: board setup, sleep wiring and the TFT driver's board hooks
// (platform/board_display.h).

#include <Arduino.h>

#include "platform/board_display.h"
#include "platform/esp32/cyd/cyd_board.h"

// The TFT_eSPI configuration (build flags of the `cyd` env) must match the
// pins above.
static_assert(TFT_MOSI == pocket::cyd::kTftMosi && TFT_MISO == pocket::cyd::kTftMiso &&
                  TFT_SCLK == pocket::cyd::kTftSclk && TFT_CS == pocket::cyd::kTftCs &&
                  TFT_DC == pocket::cyd::kTftDc,
              "TFT_eSPI pins in platformio.ini differ from cyd_board.h");

namespace pocket {
namespace cyd {

namespace {

esp32::LedcBacklight g_backlight(kTftBacklight, kBacklightChannel);
/// TFT_eSPI has set up its SPI pins (a TftPanel::begin() follows every
/// first unpark); from then on parking leaves SCK / MOSI to the SPI
/// peripheral, which idles them low.
bool g_spiUp = false;

esp32::SleepConfig sleepConfig() {
  esp32::SleepConfig c;
  // A touch pulls PENIRQ low (the XPT2046 was left in PD = 00 mode).
  c.wakePin = static_cast<int8_t>(kTouchIrq);
  c.wakeLevel = 0;
  c.holdLow[0] = static_cast<int8_t>(kTftBacklight);
  c.holdLow[1] = static_cast<int8_t>(kSpeaker);
  // Panel inputs: the HSPI peripheral is off in deep sleep (RTC pads too).
  c.holdLow[2] = static_cast<int8_t>(kTftDc);
  c.holdLow[3] = static_cast<int8_t>(kTftSclk);
  c.holdLow[4] = static_cast<int8_t>(kTftMosi);
  // Touch controller inputs: no clock edges while CS floats could change
  // its power-down mode and disable PENIRQ, the wake source.
  c.holdLow[5] = static_cast<int8_t>(kTouchClk);
  c.holdLow[6] = static_cast<int8_t>(kTouchMosi);
  c.holdHigh[4] = static_cast<int8_t>(kTouchCs);
  c.holdHigh[0] = static_cast<int8_t>(kLedRed);
  c.holdHigh[1] = static_cast<int8_t>(kLedGreen);
  c.holdHigh[2] = static_cast<int8_t>(kLedBlue);
  c.holdHigh[3] = static_cast<int8_t>(kTftCs);
  return c;
}

}  // namespace

CydPower::CydPower() : Esp32Power(sleepConfig()) {}

void begin() {
  // RGB LED off (active low; the pins float after reset).
  for (uint8_t pin : {kLedRed, kLedGreen, kLedBlue}) {
    pinMode(pin, OUTPUT);
    digitalWrite(pin, HIGH);
  }
  pinMode(kSpeaker, OUTPUT);
  digitalWrite(kSpeaker, LOW);
}

}  // namespace cyd

namespace board {

// TFT_eSPI rotations: 1 = landscape with the USB port on the right (as in
// the community examples), 3 = the same rotated by 180 degrees.
constexpr uint8_t kRotationNormal = 1;
constexpr uint8_t kRotationFlipped = 3;

void displayBacklight(bool on) { cyd::g_backlight.set(on); }

void displayBacklightLevel(uint8_t percent) { cyd::g_backlight.setLevel(percent); }

bool displayResetPulse() { return false; }  // RST is not wired to a GPIO

void displayParkPins() {
  // CS high (deselected) and D/C low; TFT_eSPI drives both as GPIOs. Before
  // the first init SCK / MOSI are still unconfigured inputs: drive them low.
  pinMode(cyd::kTftCs, OUTPUT);
  digitalWrite(cyd::kTftCs, HIGH);
  pinMode(cyd::kTftDc, OUTPUT);
  digitalWrite(cyd::kTftDc, LOW);
  if (!cyd::g_spiUp) {
    pinMode(cyd::kTftSclk, OUTPUT);
    digitalWrite(cyd::kTftSclk, LOW);
    pinMode(cyd::kTftMosi, OUTPUT);
    digitalWrite(cyd::kTftMosi, LOW);
  }
}

void displayUnparkPins() {
  // Nothing to hand back: before the first init TftPanel::begin() follows
  // (TFT_eSPI's init routes SCK / MOSI to HSPI), afterwards they were never
  // taken away.
  cyd::g_spiUp = true;
}

uint8_t displayRotation(bool flipped) { return flipped ? kRotationFlipped : kRotationNormal; }

void displayFlipped(bool /*flipped*/) {
  // The touch mapping gets the flip from the app (ITouch::setFlipped()).
}

bool serialAttached() {
  // UART through the USB bridge: writing never blocks for long, whether a
  // terminal listens or not.
  return true;
}

}  // namespace board
}  // namespace pocket
