#include "core/motion.h"

namespace pocket {

MotionWake motionWakeFor(bool enabled, MotionSensitivity sensitivity, uint8_t streak,
                         uint8_t maxStreak) {
  MotionWake m;
  m.enabled = enabled && streak < maxStreak;
  m.sensitivity = sensitivity;
  return m;
}

}  // namespace pocket
