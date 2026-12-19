// CYD: XPT2046 resistive touch controller -> touch samples.
//
// The read sequence follows Paul Stoffregen's XPT2046_Touchscreen library
// (MIT), which the CYD community examples use: 16-clock overlapped
// conversions (each 16-bit transfer returns the previous conversion while
// sending the next command in its low byte), pressure from Z1/Z2, three
// readings per axis averaged over the closest two, and a final command with
// PD = 00 so the controller powers down with PENIRQ enabled (needed for the
// IRQ line, and for it to wake the ESP32 from deep sleep).

#include <Arduino.h>

#include "config.h"
#include "platform/esp32/cyd/cyd_board.h"

namespace pocket {
namespace cyd {

namespace {

// Control bytes: start bit, channel (A2..A0), 12 bit, differential, PD bits.
constexpr uint8_t kCmdZ1 = 0xB1;
constexpr uint8_t kCmdZ2 = 0xC1;
constexpr uint8_t kCmdX = 0x91;  ///< the library's "x" (screen x with rotation 1)
constexpr uint8_t kCmdY = 0xD1;
constexpr uint8_t kCmdYPowerDown = 0xD0;  ///< PD = 00: IRQ enabled between conversions

/// XPT2046 DCLK max. 2.5 MHz; 2 MHz as in the library.
constexpr uint32_t kSpiHz = 2000000;

int16_t conversion(SPIClass& spi, uint8_t nextCommand) {
  return static_cast<int16_t>((spi.transfer16(nextCommand) >> 3) & 0x0FFF);
}

/// Mean of the two closest of three readings (drops an outlier).
int16_t bestTwoAverage(int16_t a, int16_t b, int16_t c) {
  const int ab = abs(a - b);
  const int ac = abs(a - c);
  const int bc = abs(b - c);
  if (ab <= ac && ab <= bc) return static_cast<int16_t>((a + b) / 2);
  if (ac <= ab && ac <= bc) return static_cast<int16_t>((a + c) / 2);
  return static_cast<int16_t>((b + c) / 2);
}

}  // namespace

void CydTouch::begin() {
  pinMode(kTouchIrq, INPUT);  // GPIO36 has no internal pull-up; the board pulls PENIRQ up
  pinMode(kTouchCs, OUTPUT);
  digitalWrite(kTouchCs, HIGH);
  spi_.begin(kTouchClk, kTouchMiso, kTouchMosi, kTouchCs);
  begun_ = true;
  // A finger still on the panel from the wake (or the boot) is not a tap:
  // the rest of that touch is ignored.
  int16_t x = 0, y = 0, z = 0;
  filter_.begin(sample(x, y, z), ::millis());
}

bool CydTouch::sample(int16_t& rawX, int16_t& rawY, int16_t& pressure) {
  // Cheap check first: PENIRQ is high while nothing touches the panel.
  if (digitalRead(kTouchIrq) == HIGH) return false;
  spi_.beginTransaction(SPISettings(kSpiHz, MSBFIRST, SPI_MODE0));
  digitalWrite(kTouchCs, LOW);
  spi_.transfer(kCmdZ1);
  const int16_t z1 = conversion(spi_, kCmdZ2);
  const int16_t z2 = conversion(spi_, kCmdX);
  pressure = static_cast<int16_t>(z1 + 4095 - z2);
  const bool touched = pressure >= config::kTouchMinPressure;
  int16_t d[6] = {};
  if (touched) {
    conversion(spi_, kCmdX);  // the first X after the pressure reading is noisy
    d[0] = conversion(spi_, kCmdY);  // X
    d[1] = conversion(spi_, kCmdX);  // Y
    d[2] = conversion(spi_, kCmdY);  // X
    d[3] = conversion(spi_, kCmdX);  // Y
  }
  d[4] = conversion(spi_, kCmdYPowerDown);  // X (or the pending pressure command)
  d[5] = conversion(spi_, 0);               // Y; the controller powers down
  digitalWrite(kTouchCs, HIGH);
  spi_.endTransaction();
  if (!touched) return false;
  rawX = bestTwoAverage(d[0], d[2], d[4]);
  rawY = bestTwoAverage(d[1], d[3], d[5]);
  return true;
}

TouchSample CydTouch::read() {
  if (!begun_) return TouchSample{};
  const uint32_t now = ::millis();
  TouchSample s;
  int16_t pressure = 0;
  s.pressed = sample(s.rawX, s.rawY, pressure);
  if (s.pressed) s.point = mapTouch(s.rawX, s.rawY, calibration_, flipped_);
#ifdef POCKET_TOUCH_DEBUG
  static uint32_t lastLogMs = 0;
  if (s.pressed && now - lastLogMs >= 100) {
    lastLogMs = now;
    Serial.printf("[touch] raw %d,%d z=%d -> %d,%d%s\n", s.rawX, s.rawY, pressure, s.point.x,
                  s.point.y, flipped_ ? " (flipped)" : "");
  }
#endif
  return filter_.update(s, now);
}

}  // namespace cyd
}  // namespace pocket
