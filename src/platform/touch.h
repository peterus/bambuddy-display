#pragma once
// Touch input, hardware independent.
//
// A touch board implements ITouch: one sample per loop pass, in view
// coordinates (calibrated, turned with the 180-degree flip) plus the raw
// controller reading (for the calibration page). The GUI (LVGL) turns the
// samples into taps, swipes and scrolling; the app only decides whether a
// sample reaches the GUI at all (src/app/app.h: the first touch on a dark
// display only switches it on).
//
// Resistive panels (XPT2046 on the CYD) need calibration: the raw readings
// at the screen edges (TouchCalibration), measured on the calibration page
// by tapping four crosshairs (calibrationFromTaps()) and stored in the
// settings. Capacitive controllers (GT911) report pixels and need none.

#include <stdint.h>

#include "config.h"

namespace pocket {

struct TouchPoint {
  int16_t x = 0;
  int16_t y = 0;
};

/// Raw controller readings (XPT2046: 12 bit) at the screen edges, in the
/// unflipped landscape picture. min > max is allowed (inverted axis).
struct TouchCalibration {
  int16_t rawXLeft = config::kTouchRawXLeft;      ///< raw X at screen x = 0
  int16_t rawXRight = config::kTouchRawXRight;    ///< raw X at screen x = width - 1
  int16_t rawYTop = config::kTouchRawYTop;        ///< raw Y at screen y = 0
  int16_t rawYBottom = config::kTouchRawYBottom;  ///< raw Y at screen y = height - 1
  bool swapXY = config::kTouchSwapXY;             ///< the controller's X runs along the screen's y
  int16_t width = 320;
  int16_t height = 240;
};

/// Raw reading -> view coordinates, clamped to the screen. `flipped`: the
/// picture is rotated by 180 degrees.
TouchPoint mapTouch(int16_t rawX, int16_t rawY, const TouchCalibration& c, bool flipped);

/// One sample of the panel.
struct TouchSample {
  bool pressed = false;
  TouchPoint point;   ///< view coordinates (valid while pressed)
  int16_t rawX = 0;   ///< controller reading (= point on boards without calibration)
  int16_t rawY = 0;
};

class ITouch {
 public:
  virtual ~ITouch() = default;
  /// Current state of the panel. Must be called often (every loop pass).
  virtual TouchSample read() = 0;
  /// The panel needs (and accepts) a calibration (resistive panels).
  virtual bool calibratable() const { return false; }
  virtual void setCalibration(const TouchCalibration& /*c*/) {}
  /// The picture is rotated by 180 degrees: coordinates turn with it.
  virtual void setFlipped(bool /*flipped*/) {}
};

/// Crosshair positions of the calibration page, in the unflipped picture:
/// top-left, top-right, bottom-right, bottom-left, `inset` pixels from the
/// edges.
TouchPoint calibrationTarget(uint8_t index, int16_t width, int16_t height, int16_t inset);

/// Calibration from the raw readings of the four taps on the targets of
/// calibrationTarget(); detects swapped axes. False (and `out` untouched)
/// if the taps do not span a plausible rectangle (e.g. the same spot
/// tapped twice, or the points are not in the expected order).
bool calibrationFromTaps(const int16_t rawX[4], const int16_t rawY[4], int16_t width,
                         int16_t height, int16_t inset, TouchCalibration& out);

/// Release filter for resistive panels, which drop out for a sample or two
/// while the finger slides: a release counts only after `releaseMs` without
/// contact (the last point is held until then). A finger already on the
/// panel at begin() is ignored until it lifts (the touch that woke the
/// device is not a tap).
class TouchFilter {
 public:
  explicit TouchFilter(uint32_t releaseMs = config::kTouchReleaseMs) : releaseMs_(releaseMs) {}
  /// Starts with the current contact state.
  void begin(bool touched, uint32_t nowMs);
  /// One sample at `nowMs` (monotonic, wraps); `s.pressed` = contact.
  TouchSample update(const TouchSample& s, uint32_t nowMs);

 private:
  uint32_t releaseMs_;
  bool ignore_ = false;  ///< contact from before begin(): wait for the lift
  bool down_ = false;
  uint32_t lastContactMs_ = 0;
  TouchSample last_;
};

}  // namespace pocket
