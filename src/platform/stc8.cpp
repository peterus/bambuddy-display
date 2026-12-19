#include "platform/stc8.h"

namespace pocket {
namespace stc8 {

uint8_t backlightLevel(uint8_t percent) {
  if (percent < 1) percent = 1;
  if (percent > 100) percent = 100;
  // 99 percent steps over 244 levels, rounded to the nearest.
  const uint32_t span = kBacklightDimmest - kBacklightBrightest;
  return static_cast<uint8_t>(kBacklightBrightest + ((100u - percent) * span + 49u) / 99u);
}

size_t backlightCommands(bool wasOn, bool on, uint8_t percent, uint8_t (&out)[2]) {
  if (!on) {
    out[0] = kBacklightOff;
    return 1;
  }
  const uint8_t level = backlightLevel(percent);
  if (wasOn || level == kBacklightBrightest) {
    out[0] = level;
    return 1;
  }
  out[0] = kBacklightBrightest;
  out[1] = level;
  return 2;
}

}  // namespace stc8
}  // namespace pocket
