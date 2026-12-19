// Unit tests for the touch layer (platform/touch.h): raw -> view mapping,
// calibration from four crosshair taps, and the resistive release filter;
// the GT911 INT trigger for the touch wake (platform/gt911_config.h).

#include <unity.h>

#include "platform/gt911_config.h"
#include "platform/touch.h"

using namespace pocket;

void setUp() {}
void tearDown() {}

// --- Calibration ------------------------------------------------------------------

void test_map_corners_and_clamp() {
  TouchCalibration c;
  c.rawXLeft = 200;
  c.rawXRight = 3700;
  c.rawYTop = 240;
  c.rawYBottom = 3800;
  c.swapXY = false;
  TouchPoint p = mapTouch(200, 240, c, false);
  TEST_ASSERT_EQUAL_INT16(0, p.x);
  TEST_ASSERT_EQUAL_INT16(0, p.y);
  p = mapTouch(3700, 3800, c, false);
  TEST_ASSERT_EQUAL_INT16(319, p.x);
  TEST_ASSERT_EQUAL_INT16(239, p.y);
  p = mapTouch(1950, 2020, c, false);  // middle
  TEST_ASSERT_INT16_WITHIN(1, 160, p.x);
  TEST_ASSERT_INT16_WITHIN(1, 120, p.y);
  p = mapTouch(0, 4095, c, false);  // outside the calibrated range
  TEST_ASSERT_EQUAL_INT16(0, p.x);
  TEST_ASSERT_EQUAL_INT16(239, p.y);
}

void test_map_inverted_axis_swap_and_flip() {
  TouchCalibration c;
  c.rawXLeft = 3700;  // inverted
  c.rawXRight = 200;
  c.rawYTop = 240;
  c.rawYBottom = 3800;
  c.swapXY = false;
  TouchPoint p = mapTouch(3700, 240, c, false);
  TEST_ASSERT_EQUAL_INT16(0, p.x);
  TEST_ASSERT_EQUAL_INT16(0, p.y);
  // Flipped: the same spot of the panel is the opposite corner of the view.
  p = mapTouch(3700, 240, c, true);
  TEST_ASSERT_EQUAL_INT16(319, p.x);
  TEST_ASSERT_EQUAL_INT16(239, p.y);
  // Swapped: the controller's Y gives the screen x.
  c.rawXLeft = 200;
  c.rawXRight = 3700;
  c.swapXY = true;
  p = mapTouch(240, 3700, c, false);  // rawX = 240 -> y top, rawY = 3700 -> x right
  TEST_ASSERT_EQUAL_INT16(319, p.x);
  TEST_ASSERT_EQUAL_INT16(0, p.y);
}

void test_map_degenerate_calibration() {
  TouchCalibration c;
  c.rawXLeft = 1000;
  c.rawXRight = 1000;  // zero span must not divide by zero
  c.rawYTop = 1000;
  c.rawYBottom = 1000;
  const TouchPoint p = mapTouch(1500, 500, c, false);
  TEST_ASSERT_TRUE(p.x >= 0 && p.x < 320);
  TEST_ASSERT_TRUE(p.y >= 0 && p.y < 240);
}

// --- Tap zones ---------------------------------------------------------------------

// --- Calibration from four taps -------------------------------------------------

namespace {

/// Raw readings a panel with calibration `c` reports at view point `p`
/// (the inverse of mapTouch(), unflipped).
void rawAt(const TouchCalibration& c, TouchPoint p, int16_t& rx, int16_t& ry) {
  const int32_t fx = c.rawXLeft + (c.rawXRight - c.rawXLeft) * p.x / (c.width - 1);
  const int32_t fy = c.rawYTop + (c.rawYBottom - c.rawYTop) * p.y / (c.height - 1);
  rx = static_cast<int16_t>(c.swapXY ? fy : fx);
  ry = static_cast<int16_t>(c.swapXY ? fx : fy);
}

void tapsFor(const TouchCalibration& truth, int16_t inset, int16_t rx[4], int16_t ry[4]) {
  for (uint8_t i = 0; i < 4; ++i) {
    rawAt(truth, calibrationTarget(i, truth.width, truth.height, inset), rx[i], ry[i]);
  }
}

}  // namespace

void test_calibration_targets() {
  TEST_ASSERT_EQUAL_INT16(20, calibrationTarget(0, 320, 240, 20).x);
  TEST_ASSERT_EQUAL_INT16(20, calibrationTarget(0, 320, 240, 20).y);
  TEST_ASSERT_EQUAL_INT16(299, calibrationTarget(1, 320, 240, 20).x);
  TEST_ASSERT_EQUAL_INT16(20, calibrationTarget(1, 320, 240, 20).y);
  TEST_ASSERT_EQUAL_INT16(299, calibrationTarget(2, 320, 240, 20).x);
  TEST_ASSERT_EQUAL_INT16(219, calibrationTarget(2, 320, 240, 20).y);
  TEST_ASSERT_EQUAL_INT16(20, calibrationTarget(3, 320, 240, 20).x);
  TEST_ASSERT_EQUAL_INT16(219, calibrationTarget(3, 320, 240, 20).y);
}

void test_calibration_recovers_edges() {
  TouchCalibration truth;
  truth.rawXLeft = 180;
  truth.rawXRight = 3780;
  truth.rawYTop = 260;
  truth.rawYBottom = 3860;
  int16_t rx[4], ry[4];
  tapsFor(truth, 24, rx, ry);
  TouchCalibration c;
  TEST_ASSERT_TRUE(calibrationFromTaps(rx, ry, 320, 240, 24, c));
  TEST_ASSERT_FALSE(c.swapXY);
  TEST_ASSERT_INT16_WITHIN(25, 180, c.rawXLeft);
  TEST_ASSERT_INT16_WITHIN(25, 3780, c.rawXRight);
  TEST_ASSERT_INT16_WITHIN(25, 260, c.rawYTop);
  TEST_ASSERT_INT16_WITHIN(25, 3860, c.rawYBottom);
  // The result maps the taps back onto the targets.
  for (uint8_t i = 0; i < 4; ++i) {
    const TouchPoint t = calibrationTarget(i, 320, 240, 24);
    const TouchPoint p = mapTouch(rx[i], ry[i], c, false);
    TEST_ASSERT_INT16_WITHIN(2, t.x, p.x);
    TEST_ASSERT_INT16_WITHIN(2, t.y, p.y);
  }
}

void test_calibration_detects_swapped_and_inverted_axes() {
  TouchCalibration truth;
  truth.rawXLeft = 3900;  // inverted
  truth.rawXRight = 200;
  truth.rawYTop = 300;
  truth.rawYBottom = 3700;
  truth.swapXY = true;
  truth.width = 800;
  truth.height = 480;
  int16_t rx[4], ry[4];
  tapsFor(truth, 40, rx, ry);
  TouchCalibration c;
  TEST_ASSERT_TRUE(calibrationFromTaps(rx, ry, 800, 480, 40, c));
  TEST_ASSERT_TRUE(c.swapXY);
  TEST_ASSERT_INT16_WITHIN(25, 3900, c.rawXLeft);
  TEST_ASSERT_INT16_WITHIN(25, 200, c.rawXRight);
  TEST_ASSERT_EQUAL_INT16(800, c.width);
  const TouchPoint p = mapTouch(rx[2], ry[2], c, false);
  TEST_ASSERT_INT16_WITHIN(2, 759, p.x);
  TEST_ASSERT_INT16_WITHIN(2, 439, p.y);
}

void test_calibration_rejects_bad_taps() {
  TouchCalibration out;
  out.rawXLeft = 1234;
  // The same spot four times.
  const int16_t same[4] = {2000, 2000, 2000, 2000};
  TEST_ASSERT_FALSE(calibrationFromTaps(same, same, 320, 240, 24, out));
  // Corners in the wrong order (a diagonal of taps).
  TouchCalibration truth;
  int16_t rx[4], ry[4];
  tapsFor(truth, 24, rx, ry);
  const int16_t rx2[4] = {rx[0], rx[2], rx[1], rx[3]};
  const int16_t ry2[4] = {ry[0], ry[2], ry[1], ry[3]};
  TEST_ASSERT_FALSE(calibrationFromTaps(rx2, ry2, 320, 240, 24, out));
  // One tap far off its target.
  int16_t rx3[4] = {rx[0], rx[1], rx[2], static_cast<int16_t>(rx[3] + 1500)};
  TEST_ASSERT_FALSE(calibrationFromTaps(rx3, ry, 320, 240, 24, out));
  // An inset that leaves no span.
  TEST_ASSERT_FALSE(calibrationFromTaps(rx, ry, 320, 240, 155, out));
  TEST_ASSERT_EQUAL_INT16(1234, out.rawXLeft);  // untouched on failure
}

// --- Release filter ---------------------------------------------------------------

namespace {

TouchSample at(int16_t x, int16_t y) {
  TouchSample s;
  s.pressed = true;
  s.point = TouchPoint{x, y};
  s.rawX = static_cast<int16_t>(x * 10);
  s.rawY = static_cast<int16_t>(y * 10);
  return s;
}

}  // namespace

void test_filter_bridges_short_dropouts() {
  TouchFilter f(60);
  f.begin(false, 0);
  TEST_ASSERT_TRUE(f.update(at(10, 10), 0).pressed);
  // A dropout of 40 ms keeps the touch, at the last point.
  TouchSample s = f.update(TouchSample{}, 20);
  TEST_ASSERT_TRUE(s.pressed);
  TEST_ASSERT_EQUAL_INT16(10, s.point.x);
  TEST_ASSERT_TRUE(f.update(at(30, 10), 40).pressed);
  // Released only after 60 ms without contact; the release carries the
  // last point.
  TEST_ASSERT_TRUE(f.update(TouchSample{}, 90).pressed);
  s = f.update(TouchSample{}, 100);
  TEST_ASSERT_FALSE(s.pressed);
  TEST_ASSERT_EQUAL_INT16(30, s.point.x);
  TEST_ASSERT_FALSE(f.update(TouchSample{}, 200).pressed);
}

void test_filter_ignores_finger_from_before_begin() {
  TouchFilter f(60);
  f.begin(true, 1000);  // the finger that woke the device
  TEST_ASSERT_FALSE(f.update(at(5, 5), 1010).pressed);
  TEST_ASSERT_FALSE(f.update(TouchSample{}, 1030).pressed);  // a dropout, still the same touch
  TEST_ASSERT_FALSE(f.update(at(5, 5), 1050).pressed);
  TEST_ASSERT_FALSE(f.update(TouchSample{}, 1120).pressed);  // lifted for 70 ms
  TEST_ASSERT_TRUE(f.update(at(7, 7), 1200).pressed);        // a new touch counts
}

void test_filter_millis_wrap() {
  TouchFilter f(60);
  f.begin(false, 0xFFFFFFF0u);
  TEST_ASSERT_TRUE(f.update(at(1, 1), 0xFFFFFFF0u).pressed);
  TEST_ASSERT_TRUE(f.update(TouchSample{}, 0x10u).pressed);   // 32 ms later
  TEST_ASSERT_FALSE(f.update(TouchSample{}, 0x40u).pressed);  // 80 ms later
}

// --- GT911 configuration -----------------------------------------------------------

namespace {

/// A valid configuration block: config version 0x41, Module_Switch1 0x0C
/// (other bits set, INT trigger 0 = rising edge).
void gt911Block(uint8_t* b) {
  for (size_t i = 0; i < kGt911ConfigBlock; ++i) b[i] = static_cast<uint8_t>(i * 7);
  b[0] = 0x41;
  b[kGt911ModuleSwitch1] = 0x0C;
  b[kGt911ConfigBlock - 2] = gt911ConfigChecksum(b);
  b[kGt911ConfigBlock - 1] = 0;
}

}  // namespace

void test_gt911_checksum_is_twos_complement() {
  uint8_t b[kGt911ConfigBlock] = {};
  b[0] = 1;
  b[183] = 2;
  b[184] = 0xFF;  // the checksum byte itself is not summed
  TEST_ASSERT_EQUAL_HEX8(0xFD, gt911ConfigChecksum(b));
}

void test_gt911_sets_high_level_trigger() {
  uint8_t b[kGt911ConfigBlock];
  gt911Block(b);
  TEST_ASSERT_TRUE(gt911ConfigValid(b));
  TEST_ASSERT_TRUE(gt911SetIntTrigger(b, kGt911IntHighLevel));
  TEST_ASSERT_EQUAL_HEX8(0x0F, b[kGt911ModuleSwitch1]);  // other bits kept
  TEST_ASSERT_TRUE(gt911ConfigValid(b));
  TEST_ASSERT_EQUAL_UINT8(1, b[kGt911ConfigBlock - 1]);  // Config_Fresh
  // Already set: nothing to write.
  b[kGt911ConfigBlock - 1] = 0;
  TEST_ASSERT_FALSE(gt911SetIntTrigger(b, kGt911IntHighLevel));
  TEST_ASSERT_EQUAL_UINT8(0, b[kGt911ConfigBlock - 1]);
}

void test_gt911_invalid_block_left_alone() {
  uint8_t b[kGt911ConfigBlock];
  gt911Block(b);
  b[10] ^= 0x55;  // checksum no longer matches (a torn read)
  uint8_t copy[kGt911ConfigBlock];
  for (size_t i = 0; i < kGt911ConfigBlock; ++i) copy[i] = b[i];
  TEST_ASSERT_FALSE(gt911ConfigValid(b));
  TEST_ASSERT_FALSE(gt911SetIntTrigger(b, kGt911IntHighLevel));
  TEST_ASSERT_EQUAL_UINT8_ARRAY(copy, b, kGt911ConfigBlock);
  gt911Block(b);
  b[0] = 0;  // no config version
  b[kGt911ConfigBlock - 2] = gt911ConfigChecksum(b);
  TEST_ASSERT_FALSE(gt911ConfigValid(b));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_map_corners_and_clamp);
  RUN_TEST(test_map_inverted_axis_swap_and_flip);
  RUN_TEST(test_map_degenerate_calibration);
  RUN_TEST(test_calibration_targets);
  RUN_TEST(test_calibration_recovers_edges);
  RUN_TEST(test_calibration_detects_swapped_and_inverted_axes);
  RUN_TEST(test_calibration_rejects_bad_taps);
  RUN_TEST(test_filter_bridges_short_dropouts);
  RUN_TEST(test_filter_ignores_finger_from_before_begin);
  RUN_TEST(test_filter_millis_wrap);
  RUN_TEST(test_gt911_checksum_is_twos_complement);
  RUN_TEST(test_gt911_sets_high_level_trigger);
  RUN_TEST(test_gt911_invalid_block_left_alone);
  return UNITY_END();
}
