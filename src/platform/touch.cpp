#include "platform/touch.h"

namespace pocket {

namespace {

/// Raw value -> 0..n-1 along one axis (linear between the two edge readings).
int16_t axis(int32_t raw, int32_t atZero, int32_t atEnd, int16_t n) {
  if (n <= 1 || atZero == atEnd) return 0;
  int32_t v = (raw - atZero) * (n - 1) / (atEnd - atZero);
  if (v < 0) v = 0;
  if (v > n - 1) v = n - 1;
  return static_cast<int16_t>(v);
}

int32_t absDiff(int32_t a, int32_t b) { return a < b ? b - a : a - b; }

int16_t clampRaw(int32_t v) {
  if (v < -32768) return -32768;
  if (v > 32767) return 32767;
  return static_cast<int16_t>(v);
}

/// Edge readings of one axis from the mean readings `lo` / `hi` at the
/// pixels `inset` and `n - 1 - inset` (linear extrapolation to 0 / n - 1).
void edges(int32_t lo, int32_t hi, int16_t n, int16_t inset, int16_t& atZero, int16_t& atEnd) {
  const int32_t span = n - 1 - 2 * inset;
  atZero = clampRaw(lo - (hi - lo) * inset / span);
  atEnd = clampRaw(hi + (hi - lo) * inset / span);
}

}  // namespace

TouchPoint mapTouch(int16_t rawX, int16_t rawY, const TouchCalibration& c, bool flipped) {
  // With swapXY the calibration's X edges apply to the controller's Y.
  const int16_t forX = c.swapXY ? rawY : rawX;
  const int16_t forY = c.swapXY ? rawX : rawY;
  TouchPoint p;
  p.x = axis(forX, c.rawXLeft, c.rawXRight, c.width);
  p.y = axis(forY, c.rawYTop, c.rawYBottom, c.height);
  if (flipped) {
    p.x = static_cast<int16_t>(c.width - 1 - p.x);
    p.y = static_cast<int16_t>(c.height - 1 - p.y);
  }
  return p;
}

TouchPoint calibrationTarget(uint8_t index, int16_t width, int16_t height, int16_t inset) {
  const int16_t left = inset;
  const int16_t right = static_cast<int16_t>(width - 1 - inset);
  const int16_t top = inset;
  const int16_t bottom = static_cast<int16_t>(height - 1 - inset);
  switch (index & 3u) {
    case 0:
      return TouchPoint{left, top};
    case 1:
      return TouchPoint{right, top};
    case 2:
      return TouchPoint{right, bottom};
    default:
      return TouchPoint{left, bottom};
  }
}

bool calibrationFromTaps(const int16_t rawX[4], const int16_t rawY[4], int16_t width,
                         int16_t height, int16_t inset, TouchCalibration& out) {
  if (width - 1 - 2 * inset < 16 || height - 1 - 2 * inset < 16 || inset < 0) return false;
  // Moving right (targets 0,3 -> 1,2) must change one controller axis much
  // more than the other; if it is the controller's Y, the axes are swapped.
  const int32_t xMovesX = absDiff(rawX[1] + rawX[2], rawX[0] + rawX[3]);
  const int32_t xMovesY = absDiff(rawY[1] + rawY[2], rawY[0] + rawY[3]);
  const bool swap = xMovesY > xMovesX;
  const int16_t* fx = swap ? rawY : rawX;  // reading along the screen's x
  const int16_t* fy = swap ? rawX : rawY;  // reading along the screen's y
  const int32_t left = (fx[0] + fx[3]) / 2;
  const int32_t right = (fx[1] + fx[2]) / 2;
  const int32_t top = (fy[0] + fy[1]) / 2;
  const int32_t bottom = (fy[2] + fy[3]) / 2;
  const int32_t spanX = absDiff(left, right);
  const int32_t spanY = absDiff(top, bottom);
  // A real panel spans thousands of counts; a few hundred means the same
  // spot (or the edge of the panel) was tapped.
  constexpr int32_t kMinSpan = 300;
  if (spanX < kMinSpan || spanY < kMinSpan) return false;
  // The dominant axis must dominate, and taps on the same side must agree.
  const int32_t crossX = swap ? xMovesX : xMovesY;
  if (crossX * 2 > (swap ? xMovesY : xMovesX)) return false;
  if (absDiff(fx[0], fx[3]) * 4 > spanX || absDiff(fx[1], fx[2]) * 4 > spanX) return false;
  if (absDiff(fy[0], fy[1]) * 4 > spanY || absDiff(fy[2], fy[3]) * 4 > spanY) return false;
  TouchCalibration c;
  c.swapXY = swap;
  c.width = width;
  c.height = height;
  edges(left, right, width, inset, c.rawXLeft, c.rawXRight);
  edges(top, bottom, height, inset, c.rawYTop, c.rawYBottom);
  out = c;
  return true;
}

void TouchFilter::begin(bool touched, uint32_t nowMs) {
  ignore_ = touched;
  down_ = false;
  lastContactMs_ = nowMs;
  last_ = TouchSample{};
}

TouchSample TouchFilter::update(const TouchSample& s, uint32_t nowMs) {
  if (s.pressed) {
    lastContactMs_ = nowMs;
    if (ignore_) return TouchSample{};
    down_ = true;
    last_ = s;
    return s;
  }
  const bool released = nowMs - lastContactMs_ >= releaseMs_;
  if (ignore_) {
    if (released) ignore_ = false;
    return TouchSample{};
  }
  if (down_ && !released) return last_;  // a dropout while sliding
  down_ = false;
  TouchSample up = last_;
  up.pressed = false;
  return up;
}

}  // namespace pocket
