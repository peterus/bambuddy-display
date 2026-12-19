// Unit tests for the external-power detection (src/core/power_source).

#include <unity.h>

#include "core/power_source.h"

using namespace pocket;

void setUp() {}
void tearDown() {}

namespace {

const PowerSourceConfig kCfg;  // enter >= -5 mA, leave < -20 mA, 5 s / 25 s debounce

PowerSample onBattery(int16_t currentMa = -110) {
  PowerSample s;
  s.batteryPresent = true;
  s.currentMa = currentMa;
  return s;
}

PowerSample fullOnCable() { return onBattery(0); }

PowerSample charging() {
  PowerSample s = onBattery(250);
  s.charging = true;
  return s;
}

PowerSample noChassis() { return PowerSample{}; }

/// Charger on the chassis port: strong evidence. (Named after the old PC
/// port rule; a USB host alone no longer counts, see
/// test_raw_usb_host_is_mains.)
PowerSample pcPort() {
  PowerSample s = fullOnCable();
  s.charging = true;
  return s;
}

PowerSample usbHost(int16_t currentMa = -110) {
  PowerSample s = onBattery(currentMa);
  s.usbHost = true;
  return s;
}

}  // namespace

// --- Raw rule ----------------------------------------------------------------

void test_raw_no_chassis_is_mains() {
  TEST_ASSERT_TRUE(looksLikeMains(noChassis(), false, kCfg));
  TEST_ASSERT_TRUE(looksLikeMains(noChassis(), true, kCfg));
}

void test_raw_gauge_without_current_sense() {
  // MAX17048: currentMa is always 0, which would read as "full on the
  // cable"; only charging counts.
  PowerSample s = onBattery(0);
  s.currentKnown = false;
  TEST_ASSERT_FALSE(looksLikeMains(s, false, kCfg));
  TEST_ASSERT_FALSE(looksLikeMains(s, true, kCfg));
  s.charging = true;
  TEST_ASSERT_TRUE(looksLikeMains(s, false, kCfg));
}

void test_filter_gauge_without_current_sense_stays_on_battery() {
  PowerSourceFilter f(kCfg);
  PowerSample s = onBattery(0);
  s.currentKnown = false;
  for (uint32_t t = 0; t <= 60000; t += 1000) TEST_ASSERT_FALSE(f.update(s, t));
  TEST_ASSERT_FALSE(f.mains());
  TEST_ASSERT_FALSE(f.pending());
}

void test_raw_discharging_is_battery() {
  TEST_ASSERT_FALSE(looksLikeMains(onBattery(), false, kCfg));
  TEST_ASSERT_FALSE(looksLikeMains(onBattery(), true, kCfg));
}

void test_raw_charging_is_mains() {
  TEST_ASSERT_TRUE(looksLikeMains(charging(), false, kCfg));
  // The flag alone (current not yet averaged up) counts too.
  PowerSample s = onBattery(-50);
  s.charging = true;
  TEST_ASSERT_TRUE(looksLikeMains(s, false, kCfg));
}

void test_raw_full_battery_on_cable_is_mains() {
  TEST_ASSERT_TRUE(looksLikeMains(fullOnCable(), false, kCfg));
  TEST_ASSERT_TRUE(looksLikeMains(onBattery(-5), false, kCfg));
  TEST_ASSERT_FALSE(looksLikeMains(onBattery(-6), false, kCfg));
}

void test_raw_current_hysteresis() {
  // Between the thresholds the current state is kept.
  TEST_ASSERT_FALSE(looksLikeMains(onBattery(-12), false, kCfg));
  TEST_ASSERT_TRUE(looksLikeMains(onBattery(-12), true, kCfg));
  TEST_ASSERT_TRUE(looksLikeMains(onBattery(-20), true, kCfg));
  TEST_ASSERT_FALSE(looksLikeMains(onBattery(-21), true, kCfg));
}

void test_raw_usb_host_is_mains() {
  // Measured on the device: with the Battery Chassis attached, the former Wio Terminal's own
  // USB-C port (the PC/flashing port) does NOT power the device or charge the
  // battery — it keeps discharging. A USB host alone is therefore no mains
  // evidence; only charging / current / missing chassis are.
  TEST_ASSERT_FALSE(looksLikeMains(usbHost(), false, kCfg));
  TEST_ASSERT_FALSE(looksLikeMains(usbHost(), true, kCfg));
}

// --- Filter ------------------------------------------------------------------

void test_filter_starts_on_battery() {
  PowerSourceFilter f;
  TEST_ASSERT_FALSE(f.mains());
  TEST_ASSERT_FALSE(f.pending());
}

void test_filter_battery_samples_stay_battery() {
  PowerSourceFilter f;
  for (uint32_t t = 0; t < 20000; t += 1000) {
    TEST_ASSERT_FALSE(f.update(onBattery(), t));
    TEST_ASSERT_FALSE(f.mains());
    TEST_ASSERT_FALSE(f.pending());
  }
}

void test_filter_mains_needs_debounce() {
  PowerSourceFilter f;
  TEST_ASSERT_FALSE(f.update(pcPort(), 1000));
  TEST_ASSERT_FALSE(f.mains());
  TEST_ASSERT_TRUE(f.pending());
  TEST_ASSERT_FALSE(f.update(pcPort(), 5999));
  TEST_ASSERT_FALSE(f.mains());
  TEST_ASSERT_TRUE(f.update(pcPort(), 6000));
  TEST_ASSERT_TRUE(f.mains());
  TEST_ASSERT_FALSE(f.pending());
  TEST_ASSERT_FALSE(f.update(pcPort(), 7000));  // no change reported twice
}

void test_filter_one_battery_sample_cancels_pending() {
  PowerSourceFilter f;
  f.update(pcPort(), 0);
  f.update(pcPort(), 4000);
  // A lagging average right after the wake read ~0 mA, then the real draw.
  TEST_ASSERT_FALSE(f.update(onBattery(), 4500));
  TEST_ASSERT_FALSE(f.pending());
  // The debounce restarts from the next mains sample.
  f.update(pcPort(), 5000);
  TEST_ASSERT_FALSE(f.update(pcPort(), 9999));
  TEST_ASSERT_TRUE(f.update(pcPort(), 10000));
  TEST_ASSERT_TRUE(f.mains());
}

void test_filter_unplug_needs_debounce() {
  PowerSourceFilter f;
  f.update(charging(), 0);
  f.update(charging(), 5000);
  TEST_ASSERT_TRUE(f.mains());
  TEST_ASSERT_FALSE(f.update(onBattery(), 10000));
  TEST_ASSERT_TRUE(f.mains());
  TEST_ASSERT_TRUE(f.pending());
  // A short dip back to mains cancels the switch.
  f.update(pcPort(), 12000);
  TEST_ASSERT_FALSE(f.pending());
  f.update(onBattery(), 13000);
  TEST_ASSERT_FALSE(f.update(onBattery(), 17999));
  TEST_ASSERT_TRUE(f.update(onBattery(), 18000));
  TEST_ASSERT_FALSE(f.mains());
}

void test_filter_hysteresis_holds_mains() {
  PowerSourceFilter f;
  f.update(pcPort(), 0);
  f.update(pcPort(), 5000);
  TEST_ASSERT_TRUE(f.mains());
  // Small discharge on the cable (charger topping off) keeps mains.
  for (uint32_t t = 6000; t < 30000; t += 1000) f.update(onBattery(-15), t);
  TEST_ASSERT_TRUE(f.mains());
  TEST_ASSERT_FALSE(f.pending());
}

void test_filter_usb_host_alone_is_mains() {
  // See test_raw_usb_host_is_mains: discharging on the PC port stays battery.
  PowerSourceFilter f;
  f.update(usbHost(), 0);
  f.update(usbHost(), 5000);
  f.update(usbHost(), 60000);
  TEST_ASSERT_FALSE(f.mains());
}

void test_filter_no_chassis_at_cold_boot_is_mains_at_once() {
  // A board without a fuel gauge: nothing to debounce against.
  PowerSourceFilter f;
  f.armColdBoot();
  TEST_ASSERT_TRUE(f.update(noChassis(), 0));
  TEST_ASSERT_TRUE(f.mains());
  TEST_ASSERT_FALSE(f.pending());
  TEST_ASSERT_FALSE(f.update(noChassis(), 1000));
  TEST_ASSERT_TRUE(f.mains());
}

void test_filter_gauge_lost_later_needs_debounce() {
  // The gauge stops answering after it was seen: debounced as before.
  PowerSourceFilter f;
  f.update(onBattery(), 0);
  TEST_ASSERT_FALSE(f.update(noChassis(), 1000));
  TEST_ASSERT_FALSE(f.mains());
  TEST_ASSERT_TRUE(f.pending());
  TEST_ASSERT_TRUE(f.update(noChassis(), 6000));
  TEST_ASSERT_TRUE(f.mains());
}

void test_filter_no_chassis_without_cold_boot_needs_debounce() {
  // A background wake whose first gauge read fails: no instant mains, one
  // good sample cancels it (the device may go back to sleep).
  PowerSourceFilter f;
  TEST_ASSERT_FALSE(f.update(noChassis(), 0));
  TEST_ASSERT_FALSE(f.mains());
  TEST_ASSERT_TRUE(f.pending());
  TEST_ASSERT_FALSE(f.update(onBattery(), 1000));
  TEST_ASSERT_FALSE(f.pending());
  TEST_ASSERT_FALSE(f.mains());
  PowerSourceFilter g;
  g.update(noChassis(), 0);
  TEST_ASSERT_TRUE(g.update(noChassis(), 5000));
}

void test_filter_cold_boot_arm_only_affects_first_sample() {
  PowerSourceFilter f;
  f.armColdBoot();
  f.update(onBattery(), 0);
  TEST_ASSERT_FALSE(f.update(noChassis(), 1000));
  TEST_ASSERT_FALSE(f.mains());
}

void test_filter_battery_after_gaugeless_boot_returns_to_battery() {
  PowerSourceFilter f;
  f.armColdBoot();
  f.update(noChassis(), 0);
  TEST_ASSERT_FALSE(f.update(onBattery(), 1000));
  TEST_ASSERT_TRUE(f.mains());
  TEST_ASSERT_TRUE(f.update(onBattery(), 6000));
  TEST_ASSERT_FALSE(f.mains());
}

void test_filter_survives_millis_wrap() {
  PowerSourceFilter f;
  f.update(pcPort(), 0xFFFFF000u);
  TEST_ASSERT_FALSE(f.update(pcPort(), 0x00000100u));  // 4.4 s later
  TEST_ASSERT_TRUE(f.update(pcPort(), 0x00000800u));   // 6.1 s later
}

void test_filter_sample_gap_restarts_debounce() {
  PowerSourceFilter f;
  f.update(pcPort(), 0);
  // A long blocking step between two samples is no evidence of a steady
  // state: the debounce restarts at the later sample.
  TEST_ASSERT_FALSE(f.update(pcPort(), 8000));
  TEST_ASSERT_FALSE(f.mains());
  TEST_ASSERT_TRUE(f.pending());
  for (uint32_t t = 9000; t < 13000; t += 1000) TEST_ASSERT_FALSE(f.update(pcPort(), t));
  TEST_ASSERT_TRUE(f.update(pcPort(), 13000));
}

void test_filter_current_only_needs_long_debounce() {
  // A resting current alone may be a stale reading of the sleeping gauge.
  PowerSourceFilter f;
  TEST_ASSERT_FALSE(f.update(fullOnCable(), 0));
  TEST_ASSERT_TRUE(f.pending());
  TEST_ASSERT_TRUE(f.pendingWeak());
  for (uint32_t t = 1000; t < 25000; t += 1000) TEST_ASSERT_FALSE(f.update(fullOnCable(), t));
  TEST_ASSERT_FALSE(f.mains());
  TEST_ASSERT_TRUE(f.update(fullOnCable(), 25000));
  TEST_ASSERT_TRUE(f.mains());
  TEST_ASSERT_FALSE(f.pendingWeak());
}

void test_filter_strong_signal_shortens_weak_debounce() {
  PowerSourceFilter f;
  f.update(fullOnCable(), 0);
  f.update(fullOnCable(), 1000);
  // The PC enumerates the device: strong evidence, the 5 s window applies.
  TEST_ASSERT_FALSE(f.update(pcPort(), 2000));
  TEST_ASSERT_TRUE(f.pending());
  TEST_ASSERT_FALSE(f.pendingWeak());
  TEST_ASSERT_TRUE(f.update(pcPort(), 5000));
}

void test_filter_charging_and_no_chassis_are_strong() {
  PowerSourceFilter f;
  f.update(charging(), 0);
  TEST_ASSERT_FALSE(f.pendingWeak());
  PowerSourceFilter g;
  g.update(onBattery(), 0);
  g.update(noChassis(), 1000);
  TEST_ASSERT_TRUE(g.pending());
  TEST_ASSERT_FALSE(g.pendingWeak());
}

void test_filter_zero_debounce_switches_at_once() {
  PowerSourceConfig cfg;
  cfg.debounceMs = 0;
  cfg.weakDebounceMs = 0;
  PowerSourceFilter f(cfg);
  TEST_ASSERT_TRUE(f.update(pcPort(), 0));
  TEST_ASSERT_TRUE(f.mains());
  TEST_ASSERT_FALSE(f.pending());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_raw_no_chassis_is_mains);
  RUN_TEST(test_raw_gauge_without_current_sense);
  RUN_TEST(test_filter_gauge_without_current_sense_stays_on_battery);
  RUN_TEST(test_raw_discharging_is_battery);
  RUN_TEST(test_raw_charging_is_mains);
  RUN_TEST(test_raw_full_battery_on_cable_is_mains);
  RUN_TEST(test_raw_current_hysteresis);
  RUN_TEST(test_raw_usb_host_is_mains);
  RUN_TEST(test_filter_starts_on_battery);
  RUN_TEST(test_filter_battery_samples_stay_battery);
  RUN_TEST(test_filter_mains_needs_debounce);
  RUN_TEST(test_filter_one_battery_sample_cancels_pending);
  RUN_TEST(test_filter_unplug_needs_debounce);
  RUN_TEST(test_filter_hysteresis_holds_mains);
  RUN_TEST(test_filter_usb_host_alone_is_mains);
  RUN_TEST(test_filter_no_chassis_at_cold_boot_is_mains_at_once);
  RUN_TEST(test_filter_no_chassis_without_cold_boot_needs_debounce);
  RUN_TEST(test_filter_cold_boot_arm_only_affects_first_sample);
  RUN_TEST(test_filter_gauge_lost_later_needs_debounce);
  RUN_TEST(test_filter_battery_after_gaugeless_boot_returns_to_battery);
  RUN_TEST(test_filter_survives_millis_wrap);
  RUN_TEST(test_filter_sample_gap_restarts_debounce);
  RUN_TEST(test_filter_current_only_needs_long_debounce);
  RUN_TEST(test_filter_strong_signal_shortens_weak_debounce);
  RUN_TEST(test_filter_charging_and_no_chassis_are_strong);
  RUN_TEST(test_filter_zero_debounce_switches_at_once);
  return UNITY_END();
}
