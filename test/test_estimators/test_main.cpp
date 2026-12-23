// Unit tests for the small learners/estimators: battery countdown
// (src/core/battery_estimate), auto brightness (src/core/brightness) and
// RTC rate calibration (src/core/rtc_rate).

#include <string.h>
#include <unity.h>

#include "core/battery_estimate.h"
#include "core/brightness.h"
#include "core/charge_rate.h"
#include "core/rtc_rate.h"

using namespace pocket;

void setUp() {}
void tearDown() {}

namespace {

const BatteryEstimateConfig kBat;  // 3 h / 5 mAh, 12 h long, 7 d max, alpha 0.3
const BrightnessConfig kLight;     // 10..100 %, 3 s, 8 % hysteresis
const RtcRateConfig kRtc;          // 600 s, alpha 0.5

constexpr int64_t kT0 = 1765000000;  // some epoch in Dec 2025
constexpr int64_t kHour = 3600;

/// State that has learned `rateMahPerHour` with one window, anchored at t.
BatteryEstimate learned(uint32_t milliMahPerHour, int64_t t = kT0, uint16_t mah = 1000) {
  BatteryEstimate s;
  s.anchorEpoch = static_cast<uint32_t>(t);
  s.anchorMah = mah;
  s.windows = 1;
  s.rateMilliMahPerHour = milliMahPerHour;
  return s;
}

}  // namespace

// --- Battery estimate --------------------------------------------------------

void test_bat_first_observation_only_anchors() {
  BatteryEstimate s;
  TEST_ASSERT_FALSE(observe(s, kBat, kT0, 1000, false));
  TEST_ASSERT_EQUAL_UINT32(kT0, s.anchorEpoch);
  TEST_ASSERT_EQUAL_UINT16(1000, s.anchorMah);
  TEST_ASSERT_EQUAL_UINT32(0, s.rateMilliMahPerHour);
  TEST_ASSERT_EQUAL_INT32(-1, minutesToEmpty(s, 1000));
}

void test_bat_short_windows_accumulate() {
  BatteryEstimate s;
  observe(s, kBat, kT0, 1000, false);
  // 1 h, 2 h: too short, anchor unchanged.
  TEST_ASSERT_FALSE(observe(s, kBat, kT0 + 1 * kHour, 998, false));
  TEST_ASSERT_FALSE(observe(s, kBat, kT0 + 2 * kHour, 996, false));
  TEST_ASSERT_EQUAL_UINT32(kT0, s.anchorEpoch);
  TEST_ASSERT_EQUAL_UINT16(1000, s.anchorMah);
  // 3 h but only 4 mAh: still waiting for the delta.
  TEST_ASSERT_FALSE(observe(s, kBat, kT0 + 3 * kHour, 996, false));
  TEST_ASSERT_EQUAL_UINT32(kT0, s.anchorEpoch);
  // 4 h, 8 mAh: learned 2 mAh/h, re-anchored.
  TEST_ASSERT_TRUE(observe(s, kBat, kT0 + 4 * kHour, 992, false));
  TEST_ASSERT_EQUAL_UINT32(2000, s.rateMilliMahPerHour);
  TEST_ASSERT_EQUAL_UINT16(1, s.windows);
  TEST_ASSERT_EQUAL_UINT32(kT0 + 4 * kHour, s.anchorEpoch);
  TEST_ASSERT_EQUAL_UINT16(992, s.anchorMah);
}

void test_bat_external_drops_anchor() {
  BatteryEstimate s = learned(2000);
  TEST_ASSERT_FALSE(observe(s, kBat, kT0 + 5 * kHour, 900, true));
  TEST_ASSERT_EQUAL_UINT32(0, s.anchorEpoch);
  TEST_ASSERT_EQUAL_UINT16(0, s.anchorMah);
  TEST_ASSERT_EQUAL_UINT32(2000, s.rateMilliMahPerHour);  // knowledge kept
  // Back on battery: a fresh window starts, nothing learned from the charge.
  TEST_ASSERT_FALSE(observe(s, kBat, kT0 + 6 * kHour, 1200, false));
  TEST_ASSERT_EQUAL_UINT32(kT0 + 6 * kHour, s.anchorEpoch);
  TEST_ASSERT_EQUAL_UINT16(1200, s.anchorMah);
  TEST_ASSERT_EQUAL_UINT16(1, s.windows);
}

void test_bat_capacity_increase_reanchors() {
  BatteryEstimate s = learned(2000);
  TEST_ASSERT_FALSE(observe(s, kBat, kT0 + 5 * kHour, 1010, false));
  TEST_ASSERT_EQUAL_UINT32(kT0 + 5 * kHour, s.anchorEpoch);
  TEST_ASSERT_EQUAL_UINT16(1010, s.anchorMah);
  TEST_ASSERT_EQUAL_UINT32(2000, s.rateMilliMahPerHour);
  TEST_ASSERT_EQUAL_UINT16(1, s.windows);
}

void test_bat_epoch_backwards_reanchors() {
  BatteryEstimate s = learned(2000);
  TEST_ASSERT_FALSE(observe(s, kBat, kT0 - 10 * kHour, 900, false));
  TEST_ASSERT_EQUAL_UINT32(kT0 - 10 * kHour, s.anchorEpoch);
  TEST_ASSERT_EQUAL_UINT16(900, s.anchorMah);
  TEST_ASSERT_EQUAL_UINT32(2000, s.rateMilliMahPerHour);
}

void test_bat_ewma_converges() {
  BatteryEstimate s;
  observe(s, kBat, kT0, 3000, false);
  // First window: 10 mAh in 5 h = 2 mAh/h, taken directly.
  TEST_ASSERT_TRUE(observe(s, kBat, kT0 + 5 * kHour, 2990, false));
  TEST_ASSERT_EQUAL_UINT32(2000, s.rateMilliMahPerHour);
  // Second window at 4 mAh/h: 2 + 0.3 * 2 = 2.6.
  TEST_ASSERT_TRUE(observe(s, kBat, kT0 + 10 * kHour, 2970, false));
  TEST_ASSERT_EQUAL_UINT32(2600, s.rateMilliMahPerHour);
  // Many windows at 4 mAh/h converge to 4.
  int64_t t = kT0 + 10 * kHour;
  uint16_t mah = 2970;
  for (int i = 0; i < 30; ++i) {
    t += 5 * kHour;
    mah -= 20;
    TEST_ASSERT_TRUE(observe(s, kBat, t, mah, false));
  }
  TEST_ASSERT_UINT32_WITHIN(5, 4000, s.rateMilliMahPerHour);
  TEST_ASSERT_EQUAL_UINT16(32, s.windows);
}

void test_bat_long_window_tiny_delta_learned() {
  BatteryEstimate s;
  observe(s, kBat, kT0, 1000, false);
  // 11 h with 2 mAh: not yet (short of the long window, below min delta).
  TEST_ASSERT_FALSE(observe(s, kBat, kT0 + 11 * kHour, 998, false));
  // 16 h with 2 mAh: accepted, 0.125 mAh/h.
  TEST_ASSERT_TRUE(observe(s, kBat, kT0 + 16 * kHour, 998, false));
  TEST_ASSERT_EQUAL_UINT32(125, s.rateMilliMahPerHour);
}

void test_bat_long_window_zero_delta_floored() {
  BatteryEstimate s;
  observe(s, kBat, kT0, 1000, false);
  TEST_ASSERT_TRUE(observe(s, kBat, kT0 + 13 * kHour, 1000, false));
  TEST_ASSERT_EQUAL_UINT32(50, s.rateMilliMahPerHour);  // floor 0.05 mAh/h
  TEST_ASSERT_EQUAL_INT32(kMaxMinutesToEmpty, minutesToEmpty(s, 1000));
}

void test_bat_gap_beyond_max_window_ignored() {
  BatteryEstimate s;
  observe(s, kBat, kT0, 1000, false);
  TEST_ASSERT_FALSE(observe(s, kBat, kT0 + 8 * 24 * kHour, 500, false));
  TEST_ASSERT_EQUAL_UINT32(0, s.rateMilliMahPerHour);
  TEST_ASSERT_EQUAL_UINT32(kT0 + 8 * 24 * kHour, s.anchorEpoch);
  TEST_ASSERT_EQUAL_UINT16(500, s.anchorMah);
}

void test_bat_unknown_inputs_ignored() {
  BatteryEstimate s;
  TEST_ASSERT_FALSE(observe(s, kBat, 0, 1000, false));
  TEST_ASSERT_EQUAL_UINT32(0, s.anchorEpoch);
  TEST_ASSERT_FALSE(observe(s, kBat, kT0, 0, false));
  TEST_ASSERT_EQUAL_UINT32(0, s.anchorEpoch);
  TEST_ASSERT_FALSE(observe(s, kBat, -5, 1000, false));
  TEST_ASSERT_EQUAL_UINT32(0, s.anchorEpoch);

  observe(s, kBat, kT0, 1000, false);
  TEST_ASSERT_FALSE(observe(s, kBat, 0, 900, false));
  TEST_ASSERT_FALSE(observe(s, kBat, kT0 + 5 * kHour, 0, false));
  TEST_ASSERT_EQUAL_UINT32(kT0, s.anchorEpoch);
  TEST_ASSERT_EQUAL_UINT16(1000, s.anchorMah);
  TEST_ASSERT_EQUAL_UINT32(0, s.rateMilliMahPerHour);
}

void test_bat_countdown_math() {
  BatteryEstimate s = learned(2000);  // 2 mAh/h
  TEST_ASSERT_EQUAL_INT32(150 * 60, minutesToEmpty(s, 300));
  TEST_ASSERT_EQUAL_INT32(30, minutesToEmpty(s, 1));
  TEST_ASSERT_EQUAL_INT32(-1, minutesToEmpty(s, 0));
  s = learned(100000);  // 100 mAh/h
  TEST_ASSERT_EQUAL_INT32(0, minutesToEmpty(s, 1));  // 0.6 min, floored
  TEST_ASSERT_EQUAL_INT32(60, minutesToEmpty(s, 100));
  // Capped at 60 days.
  s = learned(1000);
  TEST_ASSERT_EQUAL_INT32(kMaxMinutesToEmpty, minutesToEmpty(s, 65535));
}

void test_bat_windows_saturate() {
  BatteryEstimate s = learned(2000);
  s.windows = UINT16_MAX;
  TEST_ASSERT_TRUE(observe(s, kBat, kT0 + 5 * kHour, 990, false));
  TEST_ASSERT_EQUAL_UINT16(UINT16_MAX, s.windows);
}

void test_bat_huge_drain_does_not_overflow() {
  BatteryEstimate s;
  observe(s, kBat, kT0, 65535, false);
  TEST_ASSERT_TRUE(observe(s, kBat, kT0 + 3 * kHour, 1, false));
  TEST_ASSERT_EQUAL_UINT32(21844667, s.rateMilliMahPerHour);
  TEST_ASSERT_EQUAL_INT32(0, minutesToEmpty(s, 1));
  s.rateMilliMahPerHour = UINT32_MAX;
  TEST_ASSERT_EQUAL_INT32(0, minutesToEmpty(s, 65535));
}

void test_bat_garbage_state_is_safe() {
  // Anchor far in the future: treated as a clock jump, re-anchored.
  BatteryEstimate s;
  s.anchorEpoch = UINT32_MAX;
  s.anchorMah = 5000;
  s.windows = 7;
  s.rateMilliMahPerHour = 0;
  TEST_ASSERT_FALSE(observe(s, kBat, kT0, 1000, false));
  TEST_ASSERT_EQUAL_UINT32(kT0, s.anchorEpoch);
  TEST_ASSERT_EQUAL_UINT16(1000, s.anchorMah);
  // windows > 0 but no rate: still unknown, no division by zero.
  TEST_ASSERT_EQUAL_INT32(-1, minutesToEmpty(s, 1000));

  // Anchor epoch without mAh: treated as no anchor.
  BatteryEstimate g;
  g.anchorEpoch = static_cast<uint32_t>(kT0);
  TEST_ASSERT_FALSE(observe(g, kBat, kT0 + 5 * kHour, 900, false));
  TEST_ASSERT_EQUAL_UINT32(kT0 + 5 * kHour, g.anchorEpoch);

  // Rate below the floor (1 milli-mAh/h): finite, capped, non-negative.
  BatteryEstimate low = learned(1);
  TEST_ASSERT_EQUAL_INT32(kMaxMinutesToEmpty, minutesToEmpty(low, 65535));

  // All-0xFF record never yields a negative countdown.
  // (memcpy from raw bytes, as the persistence layer restores it).
  uint8_t bytes[sizeof(BatteryEstimate)];
  memset(bytes, 0xFF, sizeof bytes);
  BatteryEstimate ff;
  memcpy(static_cast<void*>(&ff), bytes, sizeof ff);
  TEST_ASSERT_TRUE(minutesToEmpty(ff, 65535) >= 0);
  observe(ff, kBat, kT0, 1000, false);
  TEST_ASSERT_TRUE(minutesToEmpty(ff, 1000) >= 0);
}

void test_bat_epoch_beyond_2106_ignored() {
  BatteryEstimate s;
  TEST_ASSERT_FALSE(observe(s, kBat, static_cast<int64_t>(UINT32_MAX) + 1, 1000, false));
  TEST_ASSERT_EQUAL_UINT32(0, s.anchorEpoch);
}

// --- Brightness --------------------------------------------------------------

void test_bat_charge_units_fall_back_to_percent() {
  TEST_ASSERT_EQUAL_UINT16(1234, chargeUnits(1234, 50, true));
  // A failed mAh read of a gauge that has mAh stays unknown, not percent.
  TEST_ASSERT_EQUAL_UINT16(0, chargeUnits(0, 76, true));
  TEST_ASSERT_EQUAL_UINT16(7600, chargeUnits(0, 76, false));
  TEST_ASSERT_EQUAL_UINT16(10000, chargeUnits(0, 130, false));
  TEST_ASSERT_EQUAL_UINT16(0, chargeUnits(0, 0, false));
}

void test_bat_countdown_from_percent_units() {
  // A gauge without mAh: 1 % per 2 h learned over a 6 h window.
  BatteryEstimate s;
  const BatteryEstimateConfig cfg = estimateConfigFor(false);
  TEST_ASSERT_FALSE(observe(s, cfg, kT0, chargeUnits(0, 80, false), false));
  TEST_ASSERT_TRUE(observe(s, cfg, kT0 + 6 * 3600, chargeUnits(0, 77, false), false));
  // 77 % at 0.5 %/h: 154 h.
  TEST_ASSERT_EQUAL_INT32(154 * 60, minutesToEmpty(s, chargeUnits(0, 77, false)));
}

void test_bat_percent_units_need_two_steps() {
  const BatteryEstimateConfig cfg = estimateConfigFor(false);
  BatteryEstimate s;
  TEST_ASSERT_FALSE(observe(s, cfg, kT0, chargeUnits(0, 80, false), false));
  // One whole-percent step after 6 h, and no step after 12 h: not yet.
  TEST_ASSERT_FALSE(observe(s, cfg, kT0 + 6 * 3600, chargeUnits(0, 79, false), false));
  TEST_ASSERT_FALSE(observe(s, cfg, kT0 + 24 * 3600, chargeUnits(0, 79, false), false));
  // Two steps: learned over the whole window (2 % in 30 h).
  TEST_ASSERT_TRUE(observe(s, cfg, kT0 + 30 * 3600, chargeUnits(0, 78, false), false));
  TEST_ASSERT_INT32_WITHIN(10, 78 * 15 * 60, minutesToEmpty(s, chargeUnits(0, 78, false)));
  // Past 48 h a single step counts.
  TEST_ASSERT_TRUE(observe(s, cfg, kT0 + 30 * 3600 + 49 * 3600, chargeUnits(0, 77, false), false));
  // The mAh config is unchanged.
  TEST_ASSERT_EQUAL_UINT16(BatteryEstimateConfig{}.minDeltaMah, estimateConfigFor(true).minDeltaMah);
}

void test_charge_rate_from_crate() {
  TEST_ASSERT_EQUAL_INT16(0, max17048RateDeciPctPerHour(0));
  TEST_ASSERT_EQUAL_INT16(2, max17048RateDeciPctPerHour(1));     // 0.208 %/h
  TEST_ASSERT_EQUAL_INT16(-2, max17048RateDeciPctPerHour(-1));
  TEST_ASSERT_EQUAL_INT16(104, max17048RateDeciPctPerHour(50));  // 10.4 %/h
  TEST_ASSERT_EQUAL_INT16(31408, max17048RateDeciPctPerHour(15100));
  TEST_ASSERT_EQUAL_INT16(INT16_MAX, max17048RateDeciPctPerHour(32767));
  TEST_ASSERT_EQUAL_INT16(-INT16_MAX, max17048RateDeciPctPerHour(-32768));
}

void test_charging_from_rate_hysteresis() {
  // Enter at +2.0 %/h, leave below +0.5 %/h.
  TEST_ASSERT_FALSE(chargingFromRate(19, false));
  TEST_ASSERT_TRUE(chargingFromRate(20, false));
  TEST_ASSERT_TRUE(chargingFromRate(5, true));
  TEST_ASSERT_FALSE(chargingFromRate(4, true));
  TEST_ASSERT_FALSE(chargingFromRate(-30, true));
  TEST_ASSERT_FALSE(chargingFromRate(0, false));
}

void test_soc_trend_measures_windows() {
  SocTrend t;
  const uint16_t soc = 50 * 256;
  // No clock: nothing happens.
  TEST_ASSERT_FALSE(observeSoc(t, 0, soc));
  TEST_ASSERT_EQUAL_INT64(0, t.anchorEpoch);
  // The first sample anchors, a short window waits.
  TEST_ASSERT_FALSE(observeSoc(t, kT0, soc));
  TEST_ASSERT_FALSE(observeSoc(t, kT0 + 119, soc + 50));
  TEST_ASSERT_FALSE(t.rateKnown);
  // +10 %/h over 600 s: 10 * 256 / 6 = 426.7 steps.
  TEST_ASSERT_TRUE(observeSoc(t, kT0 + 600, soc + 427));
  TEST_ASSERT_TRUE(t.rateKnown);
  TEST_ASSERT_EQUAL_INT16(100, t.rateDeciPctPerHour);
  TEST_ASSERT_TRUE(t.charging);
  // The anchor moved: the next window starts there.
  TEST_ASSERT_EQUAL_INT64(kT0 + 600, t.anchorEpoch);
  TEST_ASSERT_EQUAL_UINT16(soc + 427, t.anchorSoc);
  // Discharging at -2 %/h over an hour.
  TEST_ASSERT_TRUE(observeSoc(t, kT0 + 4200, soc + 427 - 512));
  TEST_ASSERT_EQUAL_INT16(-20, t.rateDeciPctPerHour);
  TEST_ASSERT_FALSE(t.charging);
}

void test_soc_trend_charging_hysteresis() {
  // Enter at +5.0 %/h, leave below +1.0 %/h (256 steps = 1 %).
  SocTrend t;
  int64_t e = kT0;
  uint16_t soc = 40 * 256;
  observeSoc(t, e, soc);
  auto step = [&](int16_t q8PerHour) {
    e += 3600;
    soc = static_cast<uint16_t>(soc + q8PerHour);
    TEST_ASSERT_TRUE(observeSoc(t, e, soc));
  };
  step(4 * 256);  // +4 %/h
  TEST_ASSERT_FALSE(t.charging);
  step(5 * 256);
  TEST_ASSERT_TRUE(t.charging);
  step(256);      // +1 %/h: still charging (topping off)
  TEST_ASSERT_TRUE(t.charging);
  step(128);      // +0.5 %/h
  TEST_ASSERT_FALSE(t.charging);
}

void test_soc_trend_restarts_on_gaps() {
  SocTrend t;
  observeSoc(t, kT0, 30 * 256);
  TEST_ASSERT_TRUE(observeSoc(t, kT0 + 1800, 40 * 256));  // +20 %/h
  TEST_ASSERT_TRUE(t.charging);
  // The clock went backwards: a new window, no rate, charging kept until
  // the next window.
  TEST_ASSERT_FALSE(observeSoc(t, kT0 + 1000, 41 * 256));
  TEST_ASSERT_FALSE(t.rateKnown);
  TEST_ASSERT_TRUE(t.charging);
  TEST_ASSERT_EQUAL_INT64(kT0 + 1000, t.anchorEpoch);
  TEST_ASSERT_TRUE(observeSoc(t, kT0 + 1300, 41 * 256 - 10));
  TEST_ASSERT_FALSE(t.charging);
  // Longer than the longest window (device off, stale state): restart,
  // and a charging decision that old says nothing about now.
  TEST_ASSERT_TRUE(observeSoc(t, kT0 + 1600, 45 * 256));
  TEST_ASSERT_TRUE(t.charging);
  TEST_ASSERT_FALSE(observeSoc(t, kT0 + 1600 + 12 * 3600 + 1, 90 * 256));
  TEST_ASSERT_FALSE(t.rateKnown);
  TEST_ASSERT_FALSE(t.charging);
  // Exactly the longest window still counts (sleeps between wakes).
  const int64_t a = t.anchorEpoch;
  TEST_ASSERT_TRUE(observeSoc(t, a + 12 * 3600, 90 * 256 - 12 * 256));
  TEST_ASSERT_EQUAL_INT16(-10, t.rateDeciPctPerHour);
}

void test_soc_trend_rate_is_clamped() {
  SocTrend t;
  observeSoc(t, kT0, 0);
  TEST_ASSERT_TRUE(observeSoc(t, kT0 + 120, UINT16_MAX));
  TEST_ASSERT_EQUAL_INT16(INT16_MAX, t.rateDeciPctPerHour);
  TEST_ASSERT_TRUE(observeSoc(t, kT0 + 240, 0));
  TEST_ASSERT_EQUAL_INT16(-INT16_MAX, t.rateDeciPctPerHour);
}

void test_light_map_monotonic_and_bounded() {
  uint8_t prev = 0;
  for (int16_t raw = -10; raw <= 1100; ++raw) {
    const uint8_t p = lightToBrightness(raw, kLight);
    TEST_ASSERT_TRUE(p >= 10 && p <= 100);
    TEST_ASSERT_TRUE(p >= prev);
    prev = p;
  }
  TEST_ASSERT_EQUAL_UINT8(10, lightToBrightness(0, kLight));
  TEST_ASSERT_EQUAL_UINT8(10, lightToBrightness(20, kLight));
  TEST_ASSERT_EQUAL_UINT8(60, lightToBrightness(300, kLight));
  TEST_ASSERT_EQUAL_UINT8(100, lightToBrightness(750, kLight));
  TEST_ASSERT_EQUAL_UINT8(100, lightToBrightness(1023, kLight));
}

void test_light_map_custom_and_bad_bounds() {
  BrightnessConfig c;
  c.minPercent = 30;
  c.maxPercent = 80;
  TEST_ASSERT_EQUAL_UINT8(30, lightToBrightness(0, c));
  TEST_ASSERT_EQUAL_UINT8(80, lightToBrightness(1023, c));
  c.minPercent = 50;
  c.maxPercent = 20;  // inverted: collapses to the minimum
  TEST_ASSERT_EQUAL_UINT8(50, lightToBrightness(0, c));
  TEST_ASSERT_EQUAL_UINT8(50, lightToBrightness(1023, c));
  c.minPercent = 0;
  c.maxPercent = 250;  // capped at 100
  TEST_ASSERT_EQUAL_UINT8(100, lightToBrightness(1023, c));
}

void test_light_first_sample_immediate() {
  BrightnessFilter f(kLight);
  TEST_ASSERT_EQUAL_UINT8(60, f.update(300, 1000));
  TEST_ASSERT_EQUAL_UINT8(60, f.output());
}

void test_light_small_flicker_keeps_output() {
  BrightnessFilter f(kLight);
  f.update(300, 0);
  uint32_t t = 0;
  for (int i = 0; i < 200; ++i) {
    t += 100;
    // +-40 raw around the office level: target moves < 8 %.
    TEST_ASSERT_EQUAL_UINT8(60, f.update((i % 2) ? 340 : 260, t));
  }
  // Even a full-scale single spike (hand/torch for 100 ms) is absorbed.
  t += 100;
  TEST_ASSERT_EQUAL_UINT8(60, f.update(1023, t));
}

void test_light_large_step_converges() {
  BrightnessFilter f(kLight);
  f.update(0, 0);
  uint32_t t = 0;
  uint8_t out = 0;
  while (t < 5000) {  // < 2 time constants
    t += 100;
    out = f.update(1023, t);
  }
  TEST_ASSERT_EQUAL_UINT8(100, out);
  while (t < 5000 + 15000) {  // 5 time constants back to dark
    t += 100;
    out = f.update(0, t);
  }
  TEST_ASSERT_EQUAL_UINT8(10, out);
}

void test_light_call_rate_independent() {
  BrightnessConfig c = kLight;
  c.hysteresisPercent = 0;  // compare the smoothing alone
  BrightnessFilter fast(c);
  BrightnessFilter slow(c);
  fast.update(0, 0);
  slow.update(0, 0);
  for (uint32_t t = 50; t <= 3000; t += 50) fast.update(500, t);
  slow.update(500, 3000);
  TEST_ASSERT_UINT8_WITHIN(1, slow.output(), fast.output());
}

void test_light_hysteresis_edges() {
  BrightnessConfig c = kLight;
  c.timeConstantMs = 0;  // no smoothing: target follows raw at once
  BrightnessFilter f(c);
  f.update(300, 0);  // 60 %
  // 340 maps to 64 (+4): kept.
  TEST_ASSERT_EQUAL_UINT8(60, f.update(340, 10));
  // Exactly +8: raw where the map gives 68.
  int16_t raw = 300;
  while (lightToBrightness(raw, c) < 68) ++raw;
  TEST_ASSERT_EQUAL_UINT8(68, lightToBrightness(raw, c));
  TEST_ASSERT_EQUAL_UINT8(67, lightToBrightness(raw - 1, c));
  TEST_ASSERT_EQUAL_UINT8(60, f.update(raw - 1, 20));  // +7: kept
  TEST_ASSERT_EQUAL_UINT8(68, f.update(raw, 30));      // +8: applied
  // Min/max apply even when closer than the hysteresis.
  f.update(20, 40);  // 10 %
  TEST_ASSERT_EQUAL_UINT8(10, f.output());
  BrightnessFilter g(c);
  g.update(700, 0);
  const uint8_t near = g.output();
  TEST_ASSERT_TRUE(near > 92 && near < 100);
  TEST_ASSERT_EQUAL_UINT8(100, g.update(1000, 10));
  BrightnessFilter h(c);
  h.update(30, 0);
  TEST_ASSERT_TRUE(h.output() > 10 && h.output() < 18);
  TEST_ASSERT_EQUAL_UINT8(10, h.update(0, 10));
}

void test_light_sensor_unavailable() {
  BrightnessFilter f(kLight);
  TEST_ASSERT_EQUAL_UINT8(100, f.update(-1, 0));  // nothing yet: max
  TEST_ASSERT_EQUAL_UINT8(100, f.output());
  TEST_ASSERT_EQUAL_UINT8(10, f.update(0, 100));  // first real sample
  TEST_ASSERT_EQUAL_UINT8(10, f.update(-1, 200));
  TEST_ASSERT_EQUAL_UINT8(10, f.update(-1, 60000));
}

void test_light_reset_applies_next_sample() {
  BrightnessFilter f(kLight);
  f.update(0, 0);
  f.update(0, 100);
  f.reset();
  TEST_ASSERT_EQUAL_UINT8(100, f.output());
  TEST_ASSERT_EQUAL_UINT8(100, f.update(1023, 200));
}

void test_light_millis_wrap() {
  BrightnessFilter f(kLight);
  uint32_t t = UINT32_MAX - 2000;
  f.update(0, t);
  for (int i = 0; i < 60; ++i) {
    t += 100;  // wraps after 21 steps
    f.update(1023, t);
  }
  TEST_ASSERT_EQUAL_UINT8(100, f.output());
  // A wrapped tiny step is a small dt, not a huge one.
  BrightnessFilter g(kLight);
  g.update(0, UINT32_MAX - 5);
  TEST_ASSERT_EQUAL_UINT8(10, g.update(1023, 5));  // 11 ms later: barely moves
}

// --- RTC rate ----------------------------------------------------------------

void test_rtc_unknown_is_identity() {
  RtcRate r;
  TEST_ASSERT_EQUAL_UINT32(900, rtcTicksFor(r, 900));
  TEST_ASSERT_EQUAL_UINT32(1, rtcTicksFor(r, 1));
  TEST_ASSERT_EQUAL_UINT32(0, rtcTicksFor(r, 0));
}

void test_rtc_slow_clock() {
  RtcRate r;
  // RTC counted 2880 ticks while 3600 s passed: 1.25 real s per tick.
  TEST_ASSERT_TRUE(observeSync(r, 2880, 3600, kRtc));
  TEST_ASSERT_EQUAL_UINT32(1250000, r.ppm);
  TEST_ASSERT_EQUAL_UINT16(1, r.samples);
  TEST_ASSERT_EQUAL_UINT32(720, rtcTicksFor(r, 900));
}

void test_rtc_fast_clock() {
  RtcRate r;
  TEST_ASSERT_TRUE(observeSync(r, 4500, 3600, kRtc));  // 0.8 s per tick
  TEST_ASSERT_EQUAL_UINT32(800000, r.ppm);
  TEST_ASSERT_EQUAL_UINT32(1125, rtcTicksFor(r, 900));
  TEST_ASSERT_EQUAL_UINT32(1, rtcTicksFor(r, 1));  // 1.25 -> 1
}

void test_rtc_short_window_ignored() {
  RtcRate r;
  TEST_ASSERT_FALSE(observeSync(r, 480, 599, kRtc));
  TEST_ASSERT_FALSE(observeSync(r, 0, 3600, kRtc));
  TEST_ASSERT_FALSE(observeSync(r, -100, 3600, kRtc));
  TEST_ASSERT_EQUAL_UINT32(0, r.ppm);
  TEST_ASSERT_EQUAL_UINT16(0, r.samples);
}

void test_rtc_outlier_ignored() {
  RtcRate r;
  observeSync(r, 2880, 3600, kRtc);
  TEST_ASSERT_FALSE(observeSync(r, 1000, 3600, kRtc));   // 3.6
  TEST_ASSERT_FALSE(observeSync(r, 10000, 3600, kRtc));  // 0.36
  TEST_ASSERT_EQUAL_UINT32(1250000, r.ppm);
  TEST_ASSERT_EQUAL_UINT16(1, r.samples);
  // The bounds themselves are accepted.
  RtcRate b;
  TEST_ASSERT_TRUE(observeSync(b, 1800, 3600, kRtc));
  TEST_ASSERT_EQUAL_UINT32(2000000, b.ppm);
  TEST_ASSERT_EQUAL_UINT32(450, rtcTicksFor(b, 900));
}

void test_rtc_ewma() {
  RtcRate r;
  observeSync(r, 2880, 3600, kRtc);  // 1.25
  TEST_ASSERT_TRUE(observeSync(r, 3600, 3600, kRtc));  // 1.0 -> 1.125
  TEST_ASSERT_EQUAL_UINT32(1125000, r.ppm);
  TEST_ASSERT_EQUAL_UINT16(2, r.samples);
  for (int i = 0; i < 30; ++i) observeSync(r, 3600, 3600, kRtc);
  TEST_ASSERT_UINT32_WITHIN(1, 1000000, r.ppm);
}

void test_rtc_garbage_state_clamped() {
  RtcRate r;
  r.ppm = 10;  // corrupt: clamped to ratio 0.5
  TEST_ASSERT_EQUAL_UINT32(1800, rtcTicksFor(r, 900));
  r.ppm = UINT32_MAX;  // clamped to ratio 2.0
  TEST_ASSERT_EQUAL_UINT32(450, rtcTicksFor(r, 900));
  r.ppm = kRtcRateMinPpm;
  TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, rtcTicksFor(r, UINT32_MAX));  // saturates
  r.samples = UINT16_MAX;
  r.ppm = 1000000;
  observeSync(r, 3600, 3600, kRtc);
  TEST_ASSERT_EQUAL_UINT16(UINT16_MAX, r.samples);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_bat_charge_units_fall_back_to_percent);
  RUN_TEST(test_bat_countdown_from_percent_units);
  RUN_TEST(test_bat_percent_units_need_two_steps);
  RUN_TEST(test_charge_rate_from_crate);
  RUN_TEST(test_charging_from_rate_hysteresis);
  RUN_TEST(test_soc_trend_measures_windows);
  RUN_TEST(test_soc_trend_charging_hysteresis);
  RUN_TEST(test_soc_trend_restarts_on_gaps);
  RUN_TEST(test_soc_trend_rate_is_clamped);
  RUN_TEST(test_bat_first_observation_only_anchors);
  RUN_TEST(test_bat_short_windows_accumulate);
  RUN_TEST(test_bat_external_drops_anchor);
  RUN_TEST(test_bat_capacity_increase_reanchors);
  RUN_TEST(test_bat_epoch_backwards_reanchors);
  RUN_TEST(test_bat_ewma_converges);
  RUN_TEST(test_bat_long_window_tiny_delta_learned);
  RUN_TEST(test_bat_long_window_zero_delta_floored);
  RUN_TEST(test_bat_gap_beyond_max_window_ignored);
  RUN_TEST(test_bat_unknown_inputs_ignored);
  RUN_TEST(test_bat_countdown_math);
  RUN_TEST(test_bat_windows_saturate);
  RUN_TEST(test_bat_huge_drain_does_not_overflow);
  RUN_TEST(test_bat_garbage_state_is_safe);
  RUN_TEST(test_bat_epoch_beyond_2106_ignored);
  RUN_TEST(test_light_map_monotonic_and_bounded);
  RUN_TEST(test_light_map_custom_and_bad_bounds);
  RUN_TEST(test_light_first_sample_immediate);
  RUN_TEST(test_light_small_flicker_keeps_output);
  RUN_TEST(test_light_large_step_converges);
  RUN_TEST(test_light_call_rate_independent);
  RUN_TEST(test_light_hysteresis_edges);
  RUN_TEST(test_light_sensor_unavailable);
  RUN_TEST(test_light_reset_applies_next_sample);
  RUN_TEST(test_light_millis_wrap);
  RUN_TEST(test_rtc_unknown_is_identity);
  RUN_TEST(test_rtc_slow_clock);
  RUN_TEST(test_rtc_fast_clock);
  RUN_TEST(test_rtc_short_window_ignored);
  RUN_TEST(test_rtc_outlier_ignored);
  RUN_TEST(test_rtc_ewma);
  RUN_TEST(test_rtc_garbage_state_clamped);
  return UNITY_END();
}
