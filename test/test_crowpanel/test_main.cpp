// Unit tests for the CrowPanel Advance protocol modules (no I/O): STC8
// board-control MCU commands, GT911 touch records, BM8563 RTC registers and
// MAX17043/MAX17048 fuel gauge conversions.

#include <unity.h>

#include "platform/gt911.h"
#include "platform/stc8.h"

using namespace pocket;

void setUp() {}
void tearDown() {}

// --- STC8 -------------------------------------------------------------------------

void test_stc8_constants() {
  TEST_ASSERT_EQUAL_HEX8(0x30, stc8::kAddress);
  TEST_ASSERT_EQUAL_UINT8(245, stc8::kBacklightOff);
  TEST_ASSERT_EQUAL_UINT8(246, stc8::kBuzzerOn);
  TEST_ASSERT_EQUAL_UINT8(247, stc8::kBuzzerOff);
  TEST_ASSERT_EQUAL_UINT8(248, stc8::kSpeakerOn);
  TEST_ASSERT_EQUAL_UINT8(249, stc8::kSpeakerOff);
  TEST_ASSERT_EQUAL_UINT8(250, stc8::kTouchRecover);
}

void test_stc8_backlight_level_ends_and_clamp() {
  TEST_ASSERT_EQUAL_UINT8(0, stc8::backlightLevel(100));
  TEST_ASSERT_EQUAL_UINT8(244, stc8::backlightLevel(1));
  TEST_ASSERT_EQUAL_UINT8(244, stc8::backlightLevel(0));    // clamped to 1
  TEST_ASSERT_EQUAL_UINT8(0, stc8::backlightLevel(101));    // clamped to 100
  TEST_ASSERT_EQUAL_UINT8(0, stc8::backlightLevel(255));
  // 50 %: (100 - 50) * 244 / 99 = 123.2 -> 123
  TEST_ASSERT_EQUAL_UINT8(123, stc8::backlightLevel(50));
}

void test_stc8_backlight_level_monotonic() {
  uint8_t prev = stc8::backlightLevel(1);
  for (int p = 2; p <= 100; ++p) {
    const uint8_t l = stc8::backlightLevel(static_cast<uint8_t>(p));
    TEST_ASSERT_TRUE(l < prev);  // strictly brighter (244 steps for 99 percents)
    TEST_ASSERT_TRUE(l <= 244);
    prev = l;
  }
}

void test_stc8_backlight_commands() {
  uint8_t out[2] = {0xAA, 0xAA};
  // Off: one command, whatever the state.
  TEST_ASSERT_EQUAL_size_t(1, stc8::backlightCommands(true, false, 50, out));
  TEST_ASSERT_EQUAL_UINT8(stc8::kBacklightOff, out[0]);
  TEST_ASSERT_EQUAL_size_t(1, stc8::backlightCommands(false, false, 50, out));
  TEST_ASSERT_EQUAL_UINT8(stc8::kBacklightOff, out[0]);
  // Already on: just the level.
  TEST_ASSERT_EQUAL_size_t(1, stc8::backlightCommands(true, true, 50, out));
  TEST_ASSERT_EQUAL_UINT8(123, out[0]);
  // From off: full-on first, then the level.
  TEST_ASSERT_EQUAL_size_t(2, stc8::backlightCommands(false, true, 50, out));
  TEST_ASSERT_EQUAL_UINT8(0, out[0]);
  TEST_ASSERT_EQUAL_UINT8(123, out[1]);
  // From off to full brightness: the full-on command alone.
  TEST_ASSERT_EQUAL_size_t(1, stc8::backlightCommands(false, true, 100, out));
  TEST_ASSERT_EQUAL_UINT8(0, out[0]);
}

// --- GT911 ------------------------------------------------------------------------

void test_gt911_constants() {
  TEST_ASSERT_EQUAL_HEX8(0x5D, gt911::kAddress);
  TEST_ASSERT_EQUAL_HEX8(0x14, gt911::kAltAddress);
  TEST_ASSERT_EQUAL_HEX16(0x8140, gt911::kRegProductId);
  TEST_ASSERT_EQUAL_HEX16(0x8047, gt911::kRegConfig);
  TEST_ASSERT_EQUAL_HEX16(0x8048, gt911::kRegXMax);
  TEST_ASSERT_EQUAL_HEX16(0x804A, gt911::kRegYMax);
  TEST_ASSERT_EQUAL_HEX16(0x804D, gt911::kRegModuleSwitch1);
  TEST_ASSERT_EQUAL_HEX16(0x814E, gt911::kRegStatus);
  TEST_ASSERT_EQUAL_HEX16(0x814F, gt911::kRegPoint1);  // track id; X low at 0x8150
  TEST_ASSERT_EQUAL_UINT8(5, gt911::kMaxPoints);
}

void test_gt911_classify() {
  using gt911::Report;
  TEST_ASSERT_EQUAL(Report::None, gt911::classify(0x00));
  TEST_ASSERT_EQUAL(Report::None, gt911::classify(0x03));  // not ready: count ignored
  TEST_ASSERT_EQUAL(Report::Released, gt911::classify(0x80));
  TEST_ASSERT_EQUAL(Report::Touched, gt911::classify(0x81));
  TEST_ASSERT_EQUAL(Report::Touched, gt911::classify(0x85));
  TEST_ASSERT_EQUAL(Report::Touched, gt911::classify(0xC2));  // other flag bits ignored
  // A count above five is a bad read, not a release: the press must hold.
  TEST_ASSERT_EQUAL(Report::Invalid, gt911::classify(0x86));
  TEST_ASSERT_EQUAL(Report::Invalid, gt911::classify(0x8F));
  TEST_ASSERT_EQUAL(Report::Invalid, gt911::classify(0xFF));
}

void test_gt911_map_point_native_resolution() {
  // trackId 0, x = 0x0123 = 291, y = 0x00C8 = 200
  const uint8_t rec[8] = {0, 0x23, 0x01, 0xC8, 0x00, 0x10, 0x00, 0};
  TouchPoint p = gt911::mapPoint(rec, 800, 480, 800, 480, false);
  TEST_ASSERT_EQUAL_INT16(291, p.x);
  TEST_ASSERT_EQUAL_INT16(200, p.y);
  // Unknown config resolution: taken as the screen's.
  p = gt911::mapPoint(rec, 0, 0, 800, 480, false);
  TEST_ASSERT_EQUAL_INT16(291, p.x);
  TEST_ASSERT_EQUAL_INT16(200, p.y);
  // Flipped by 180 degrees.
  p = gt911::mapPoint(rec, 800, 480, 800, 480, true);
  TEST_ASSERT_EQUAL_INT16(799 - 291, p.x);
  TEST_ASSERT_EQUAL_INT16(479 - 200, p.y);
}

void test_gt911_map_point_scaled_and_clamped() {
  // Controller configured 1024x600, screen 800x480: x 512 -> 400, y 300 -> 240.
  const uint8_t mid[8] = {1, 0x00, 0x02, 0x2C, 0x01, 0, 0, 0};
  TouchPoint p = gt911::mapPoint(mid, 1024, 600, 800, 480, false);
  TEST_ASSERT_EQUAL_INT16(400, p.x);
  TEST_ASSERT_EQUAL_INT16(240, p.y);
  // Beyond the configured range (glitch): clamped to the last pixel.
  const uint8_t big[8] = {0, 0xFF, 0xFF, 0xFF, 0x7F, 0, 0, 0};
  p = gt911::mapPoint(big, 800, 480, 800, 480, false);
  TEST_ASSERT_EQUAL_INT16(799, p.x);
  TEST_ASSERT_EQUAL_INT16(479, p.y);
  p = gt911::mapPoint(big, 800, 480, 800, 480, true);
  TEST_ASSERT_EQUAL_INT16(0, p.x);
  TEST_ASSERT_EQUAL_INT16(0, p.y);
  // Origin stays the origin.
  const uint8_t zero[8] = {0, 0, 0, 0, 0, 0, 0, 0};
  p = gt911::mapPoint(zero, 1024, 600, 800, 480, false);
  TEST_ASSERT_EQUAL_INT16(0, p.x);
  TEST_ASSERT_EQUAL_INT16(0, p.y);
}

void test_gt911_wake_level() {
  TEST_ASSERT_EQUAL_UINT8(1, gt911::wakeLevel(0x00));  // rising edge
  TEST_ASSERT_EQUAL_UINT8(0, gt911::wakeLevel(0x01));  // falling edge
  TEST_ASSERT_EQUAL_UINT8(0, gt911::wakeLevel(0x02));  // low level
  TEST_ASSERT_EQUAL_UINT8(1, gt911::wakeLevel(0x03));  // high level
  TEST_ASSERT_EQUAL_UINT8(0, gt911::wakeLevel(0x3D));  // upper bits ignored
  TEST_ASSERT_EQUAL_UINT8(1, gt911::wakeLevel(0x3C));
}

// --- BM8563 -----------------------------------------------------------------------








// --- MAX1704x ---------------------------------------------------------------------







int main() {
  UNITY_BEGIN();
  RUN_TEST(test_stc8_constants);
  RUN_TEST(test_stc8_backlight_level_ends_and_clamp);
  RUN_TEST(test_stc8_backlight_level_monotonic);
  RUN_TEST(test_stc8_backlight_commands);
  RUN_TEST(test_gt911_constants);
  RUN_TEST(test_gt911_classify);
  RUN_TEST(test_gt911_map_point_native_resolution);
  RUN_TEST(test_gt911_map_point_scaled_and_clamped);
  RUN_TEST(test_gt911_wake_level);
  return UNITY_END();
}
