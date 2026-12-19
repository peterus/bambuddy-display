#include "platform/gt911.h"

namespace pocket {
namespace gt911 {

namespace {

/// Raw controller coordinate -> 0..n-1.
int16_t axis(uint16_t raw, uint16_t cfg, int16_t n) {
  if (n <= 1) return 0;
  const int32_t range = cfg != 0 ? cfg : n;
  int32_t v = static_cast<int32_t>(raw) * n / range;
  if (v > n - 1) v = n - 1;
  return static_cast<int16_t>(v);
}

}  // namespace

Report classify(uint8_t status) {
  if ((status & kStatusReady) == 0) return Report::None;
  const uint8_t n = status & kStatusCountMask;
  if (n == 0) return Report::Released;
  return n <= kMaxPoints ? Report::Touched : Report::Invalid;
}

TouchPoint mapPoint(const uint8_t rec[8], uint16_t cfgW, uint16_t cfgH, int16_t width,
                    int16_t height, bool flipped) {
  const uint16_t rawX = static_cast<uint16_t>(rec[1] | (rec[2] << 8));
  const uint16_t rawY = static_cast<uint16_t>(rec[3] | (rec[4] << 8));
  TouchPoint p;
  p.x = axis(rawX, cfgW, width);
  p.y = axis(rawY, cfgH, height);
  if (flipped) {
    if (width > 0) p.x = static_cast<int16_t>(width - 1 - p.x);
    if (height > 0) p.y = static_cast<int16_t>(height - 1 - p.y);
  }
  return p;
}

uint8_t wakeLevel(uint8_t moduleSwitch1) {
  switch (moduleSwitch1 & 0x03) {
    case 0:  // rising edge: INT goes high on a report
    case 3:  // high level
      return 1;
    default:  // falling edge, low level
      return 0;
  }
}

}  // namespace gt911
}  // namespace pocket
