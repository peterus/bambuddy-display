#pragma once
// Wake by motion (picking the device up), hardware-independent part.
//
// Written for the former Wio Terminal, whose LIS3DH ran in low-power mode
// while the MCU slept and raised INT1 on a high-pass filtered acceleration
// above a threshold (docs/power.md, "Wake by motion"). No supported board
// has an accelerometer at the moment.
//
// A device carried in a bag or pocket would wake on every step. Each motion
// wake without a key press in between counts towards a streak; at
// config::kMotionWakeMaxStreak the detector stays off (keys and the timer
// still wake) until the next key press.

#include <stdint.h>

namespace pocket {

/// Detector sensitivity. 0 is not a value: settings records written before
/// the field existed hold 0 there, and sanitize() turns it into the default.
enum class MotionSensitivity : uint8_t { Low = 1, Medium, High, End };

/// Detector setting for the next sleep (IPower::setMotionWake).
struct MotionWake {
  bool enabled = false;
  MotionSensitivity sensitivity = MotionSensitivity::Medium;
};

/// What to arm for the coming sleep: the user's setting, switched off once
/// `streak` unattended motion wakes in a row reached `maxStreak`.
MotionWake motionWakeFor(bool enabled, MotionSensitivity sensitivity, uint8_t streak,
                         uint8_t maxStreak);

}  // namespace pocket
