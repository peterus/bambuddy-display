#pragma once
// Automatic backlight brightness from the Wio Terminal light sensor.
//
// The sensor reads 0..1023, larger = brighter, and perception is roughly
// logarithmic, so the map is a piecewise-linear table that spends most of
// its resolution at the dark end. Points are raw value -> permille of the
// [minPercent, maxPercent] span (percent shown for the defaults 10..100):
//      raw    span   percent   scene
//        0      0      10      pitch dark
//       20      0      10      dark room
//       60    200      28      dim room, evening lamp
//      150    400      46      living room
//      300    550      60      office
//      500    780      80      bright room, near a window
//      750   1000     100      daylight
//     1023   1000     100      direct light
// The filter smooths the raw value with a time-based EWMA (call rate does
// not matter) and applies hysteresis so a hand passing over the sensor or
// mains flicker does not make the backlight pump.

#include <stdint.h>

namespace pocket {

struct BrightnessConfig {
  uint8_t minPercent = 10;
  uint8_t maxPercent = 100;
  uint32_t timeConstantMs = 3000;  ///< EWMA time constant of the raw value
  uint8_t hysteresisPercent = 8;
};

/// Monotonic map of a raw reading (clamped to 0..1023) to a backlight
/// percent in [minPercent, maxPercent] (maxPercent is capped at 100 and
/// raised to minPercent if below it).
uint8_t lightToBrightness(int16_t raw, const BrightnessConfig& cfg);

/// Smoothed, hysteretic brightness.
class BrightnessFilter {
 public:
  explicit BrightnessFilter(const BrightnessConfig& cfg = BrightnessConfig{}) : cfg_(cfg) {}

  /// Feeds a reading taken at `nowMs` (monotonic, wraps) and returns the
  /// level to apply. The first reading sets the level directly. `raw` < 0
  /// (sensor unavailable) keeps the current level (maxPercent if none yet).
  uint8_t update(int16_t raw, uint32_t nowMs);
  /// Forgets the history (e.g. the display turns on again): the next
  /// reading applies directly.
  void reset() { valid_ = false; }
  /// Current level, maxPercent before the first reading.
  uint8_t output() const;

 private:
  BrightnessConfig cfg_;
  bool valid_ = false;
  float filtered_ = 0.0f;
  uint8_t output_ = 0;
  uint32_t lastMs_ = 0;
};

}  // namespace pocket
