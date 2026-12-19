// Unit tests for the settings model (core/settings.*) and the flash record
// store (platform/flash_log.*).

#include <stddef.h>
#include <string.h>
#include <unity.h>

#include "core/settings.h"
#include "platform/lis3dh.h"
#include "platform/flash_log.h"

using namespace pocket;

void setUp() {}
void tearDown() {}

namespace {

constexpr uint32_t kSector = 512;

struct Flash {
  uint8_t block[4 * kSector];
  MemoryNorFlash nor{block, sizeof block, kSector};
};

struct Rec {
  uint32_t a = 0;
  uint32_t b = 0;
};

}  // namespace

// --- Settings model ----------------------------------------------------------------

void test_defaults_come_from_config_and_are_valid() {
  Settings s = defaultSettings();
  TEST_ASSERT_EQUAL_UINT32(config::kPollIntervalSec, s.pollIntervalSec());
  TEST_ASSERT_EQUAL_UINT16(config::kIdleTimeoutSec, s.idleTimeoutSec);
  TEST_ASSERT_EQUAL_UINT16(config::kPreFinishLeadMin, s.preFinishLeadMin);
  TEST_ASSERT_EQUAL_UINT16(config::kMainsRefreshSec, s.mainsRefreshSec);
  TEST_ASSERT_EQUAL(config::kMainsMode, s.mainsMode);
  TEST_ASSERT_EQUAL_UINT16(config::kQuietStartMinute, s.quietStartMin);
  // Every default must be one of its options, or sanitize() would change it.
  TEST_ASSERT_FALSE(sanitize(s));
  for (uint8_t k = 1; k <= static_cast<uint8_t>(AlertKind::AuthRejected); ++k) {
    TEST_ASSERT_TRUE(s.alertEnabled(static_cast<AlertKind>(k)));
  }
}

void test_sanitize_repairs_garbage_fields() {
  Settings s;
  memset(static_cast<void*>(&s), 0xA5, sizeof s);  // every byte garbage, incl. the bools
  TEST_ASSERT_TRUE(sanitize(s));
  Settings d;
  TEST_ASSERT_EQUAL_UINT16(d.pollIntervalMin, s.pollIntervalMin);
  TEST_ASSERT_EQUAL_UINT16(d.idleTimeoutSec, s.idleTimeoutSec);
  TEST_ASSERT_EQUAL_UINT16(d.quietStartMin, s.quietStartMin);
  TEST_ASSERT_EQUAL_UINT8(d.brightness, s.brightness);
  TEST_ASSERT_EQUAL(d.quietEnabled, s.quietEnabled);
  TEST_ASSERT_EQUAL(d.flipped, s.flipped);
  TEST_ASSERT_EQUAL(d.startPage, s.startPage);
  TEST_ASSERT_EQUAL_UINT16(0, s.disabledAlerts);
  TEST_ASSERT_FALSE(sanitize(s));  // stable
}

void test_set_choice_accepts_only_options() {
  Settings s;
  s.pollIntervalMin = 5;
  TEST_ASSERT_TRUE(setSetting(s, SettingId::PollInterval, 15));
  TEST_ASSERT_EQUAL_UINT16(15, s.pollIntervalMin);
  TEST_ASSERT_EQUAL_INT32(15, settingValue(s, SettingId::PollInterval));
  TEST_ASSERT_FALSE(setSetting(s, SettingId::PollInterval, 15));  // unchanged
  TEST_ASSERT_FALSE(setSetting(s, SettingId::PollInterval, 7));   // not an option
  TEST_ASSERT_FALSE(setSetting(s, SettingId::PollInterval, -5));
  TEST_ASSERT_EQUAL_UINT16(15, s.pollIntervalMin);
  TEST_ASSERT_TRUE(setSetting(s, SettingId::Brightness, 40));
  TEST_ASSERT_EQUAL_UINT8(40, s.brightness);
  TEST_ASSERT_FALSE(setSetting(s, SettingId::Brightness, 45));
  TEST_ASSERT_FALSE(setSetting(s, SettingId::Brightness, 0));
  TEST_ASSERT_TRUE(setSetting(s, SettingId::MainsRefresh, 120));
  TEST_ASSERT_EQUAL_INT32(120, settingValue(s, SettingId::MainsRefresh));
  TEST_ASSERT_TRUE(setSetting(s, SettingId::IdleTimeout, 300));
  TEST_ASSERT_TRUE(setSetting(s, SettingId::PreFinishLead, 30));
  TEST_ASSERT_FALSE(sanitize(s));  // whatever setSetting accepts, sanitize keeps
}

void test_set_toggles_and_enums() {
  Settings s;
  TEST_ASSERT_TRUE(setSetting(s, SettingId::Beep, 0));
  TEST_ASSERT_FALSE(s.beepEnabled);
  TEST_ASSERT_EQUAL_INT32(0, settingValue(s, SettingId::Beep));
  TEST_ASSERT_FALSE(setSetting(s, SettingId::Beep, 2));  // not a bool
  TEST_ASSERT_TRUE(setSetting(s, SettingId::Flip, 1));
  TEST_ASSERT_TRUE(s.flipped);
  TEST_ASSERT_TRUE(setSetting(s, SettingId::StartPageId, static_cast<int32_t>(StartPage::Today)));
  TEST_ASSERT_EQUAL(StartPage::Today, s.startPage);
  TEST_ASSERT_FALSE(setSetting(s, SettingId::StartPageId, static_cast<int32_t>(StartPage::Count)));
  TEST_ASSERT_TRUE(setSetting(s, SettingId::BeepStyleId, 1));
  TEST_ASSERT_EQUAL(BeepStyle::Gentle, s.beepStyle);
  TEST_ASSERT_FALSE(setSetting(s, SettingId::Count, 1));
  TEST_ASSERT_EQUAL(SettingKind::Toggle, settingKind(SettingId::Flip));
  TEST_ASSERT_EQUAL(SettingKind::Choice, settingKind(SettingId::QuietEnd));
  TEST_ASSERT_FALSE(sanitize(s));
}

void test_value_roundtrip_for_every_setting() {
  // settingValue() of the defaults must be accepted by setSetting() (as a
  // no-op): the GUI shows settingValue() and writes back what it shows.
  for (size_t i = 0; i < kSettingCount; ++i) {
    Settings s;
    const SettingId id = static_cast<SettingId>(i);
    TEST_ASSERT_FALSE(setSetting(s, id, settingValue(s, id)));
    TEST_ASSERT_FALSE(sanitize(s));
  }
}

void test_quiet_time_on_grid() {
  Settings s;
  TEST_ASSERT_TRUE(setSetting(s, SettingId::QuietStart, 23 * 60 + 30));
  TEST_ASSERT_EQUAL_UINT16(23 * 60 + 30, s.quietStartMin);
  TEST_ASSERT_TRUE(setSetting(s, SettingId::QuietEnd, 0));
  TEST_ASSERT_EQUAL_INT32(0, settingValue(s, SettingId::QuietEnd));
  TEST_ASSERT_FALSE(setSetting(s, SettingId::QuietStart, 24 * 60));
  TEST_ASSERT_FALSE(setSetting(s, SettingId::QuietStart, 7 * 60 + 15));  // off grid
  TEST_ASSERT_TRUE(setSetting(s, SettingId::QuietEnabled, !s.quietEnabled ? 1 : 0));
  TEST_ASSERT_EQUAL(!config::kQuietHoursEnabled, s.quietEnabled);
}

void test_server_switch_covers_auth_rejected() {
  Settings s;
  TEST_ASSERT_TRUE(setSetting(s, SettingId::AlertServer, 0));
  TEST_ASSERT_FALSE(s.alertEnabled(AlertKind::ServerUnreachable));
  TEST_ASSERT_FALSE(s.alertEnabled(AlertKind::AuthRejected));
  TEST_ASSERT_TRUE(s.alertEnabled(AlertKind::PrintFailed));
  TEST_ASSERT_EQUAL_INT32(0, settingValue(s, SettingId::AlertServer));
  TEST_ASSERT_FALSE(setSetting(s, SettingId::AlertServer, 0));
  TEST_ASSERT_TRUE(setSetting(s, SettingId::AlertServer, 1));
  TEST_ASSERT_TRUE(s.alertEnabled(AlertKind::AuthRejected));
}

void test_filter_alerts_keeps_order() {
  Settings s;
  setSetting(s, SettingId::AlertPaused, 0);
  AlertEventList l;
  const AlertKind kinds[] = {AlertKind::PrintFailed, AlertKind::PrintPaused,
                             AlertKind::HmsError, AlertKind::PrintPaused};
  for (AlertKind k : kinds) l.items[l.count++].kind = k;
  filterAlerts(s, l);
  TEST_ASSERT_EQUAL_UINT8(2, l.count);
  TEST_ASSERT_EQUAL(AlertKind::PrintFailed, l.items[0].kind);
  TEST_ASSERT_EQUAL(AlertKind::HmsError, l.items[1].kind);
}

void test_touch_calibration_sanitized() {
  Settings s;
  TEST_ASSERT_FALSE(s.touchCalibrated);
  s.touchCalibrated = true;
  s.touchXLeft = 3800;
  s.touchXRight = 250;
  s.touchYTop = 300;
  s.touchYBottom = 3700;
  TEST_ASSERT_FALSE(sanitize(s));  // a real (inverted) span is fine
  s.touchXRight = 3700;            // span of 100 counts: not a panel
  TEST_ASSERT_TRUE(sanitize(s));
  TEST_ASSERT_FALSE(s.touchCalibrated);
  TEST_ASSERT_EQUAL_INT16(0, s.touchXLeft);
  TEST_ASSERT_FALSE(sanitize(s));
  // Leftovers without the flag are cleared.
  s.touchSwapXY = true;
  TEST_ASSERT_TRUE(sanitize(s));
  TEST_ASSERT_FALSE(s.touchSwapXY);
}

void test_motion_settings() {
  Settings s;
  TEST_ASSERT_EQUAL(config::kMotionWake, s.motionWake);
  TEST_ASSERT_EQUAL(MotionSensitivity::Medium, s.motionSensitivity);
  TEST_ASSERT_TRUE(setSetting(s, SettingId::MotionWakeId, 1));
  TEST_ASSERT_TRUE(s.motionWake);
  TEST_ASSERT_TRUE(setSetting(s, SettingId::MotionSensitivityId,
                              static_cast<int32_t>(MotionSensitivity::Low)));
  TEST_ASSERT_EQUAL(MotionSensitivity::Low, s.motionSensitivity);
  TEST_ASSERT_FALSE(setSetting(s, SettingId::MotionSensitivityId, 0));
  TEST_ASSERT_FALSE(setSetting(s, SettingId::MotionSensitivityId,
                               static_cast<int32_t>(MotionSensitivity::End)));
  s.motionSensitivity = MotionSensitivity::End;
  TEST_ASSERT_TRUE(sanitize(s));
  TEST_ASSERT_EQUAL(MotionSensitivity::Medium, s.motionSensitivity);
}

void test_ui_density_setting() {
  Settings s;
  TEST_ASSERT_EQUAL(UiDensity::Auto, s.uiDensity);
  TEST_ASSERT_EQUAL(SettingKind::Choice, settingKind(SettingId::UiDensityId));
  TEST_ASSERT_TRUE(setSetting(s, SettingId::UiDensityId, static_cast<int32_t>(UiDensity::Compact)));
  TEST_ASSERT_EQUAL(UiDensity::Compact, s.uiDensity);
  TEST_ASSERT_EQUAL_INT32(static_cast<int32_t>(UiDensity::Compact),
                          settingValue(s, SettingId::UiDensityId));
  TEST_ASSERT_FALSE(
      setSetting(s, SettingId::UiDensityId, static_cast<int32_t>(UiDensity::Compact)));
  TEST_ASSERT_FALSE(setSetting(s, SettingId::UiDensityId, static_cast<int32_t>(UiDensity::Count)));
  TEST_ASSERT_FALSE(setSetting(s, SettingId::UiDensityId, -1));
  TEST_ASSERT_TRUE(setSetting(s, SettingId::UiDensityId, static_cast<int32_t>(UiDensity::Auto)));
  // A foreign byte falls back to the board's size.
  s.uiDensity = static_cast<UiDensity>(7);
  TEST_ASSERT_TRUE(sanitize(s));
  TEST_ASSERT_EQUAL(UiDensity::Auto, s.uiDensity);
}

/// A version 2 record is the prefix of Settings up to uiDensity.
void test_settings_v2_prefix_layout() {
  TEST_ASSERT_EQUAL_size_t(kSettingsV2Bytes, offsetof(Settings, uiDensity));
  TEST_ASSERT_TRUE(sizeof(Settings) > kSettingsV2Bytes);
  Flash f;
  FlashLog log(f.nor, 0, 4, 256);
  Settings old;
  old.brightness = 30;
  old.startPage = StartPage::Queue;
  old.touchYBottom = 3810;
  TEST_ASSERT_TRUE(log.save(kSettingsV2, &old, kSettingsV2Bytes));
  Settings back;
  back.uiDensity = UiDensity::Large;  // untouched by the old record
  TEST_ASSERT_EQUAL(LoadResult::Ok, log.load(kSettingsV2, &back, kSettingsV2Bytes));
  TEST_ASSERT_EQUAL_UINT8(30, back.brightness);
  TEST_ASSERT_EQUAL(StartPage::Queue, back.startPage);
  TEST_ASSERT_EQUAL_INT16(3810, back.touchYBottom);
  TEST_ASSERT_EQUAL(UiDensity::Large, back.uiDensity);
  // The current version does not read it.
  TEST_ASSERT_EQUAL(LoadResult::BadVersion, log.loadValue(kSettingsVersion, back));
}

void test_settings_roundtrip_through_flash() {
  Flash f;
  FlashLog log(f.nor, 0, 4, 256);
  Settings s;
  s.motionWake = true;
  s.touchCalibrated = true;
  s.touchXLeft = 210;
  s.touchXRight = 3690;
  s.touchYTop = 250;
  s.touchYBottom = 3810;
  TEST_ASSERT_TRUE(log.saveValue(kSettingsVersion, s));
  Settings back;
  TEST_ASSERT_EQUAL(LoadResult::Ok, log.loadValue(kSettingsVersion, back));
  TEST_ASSERT_FALSE(sanitize(back));
  TEST_ASSERT_TRUE(back.motionWake);
  TEST_ASSERT_TRUE(back.touchCalibrated);
  TEST_ASSERT_EQUAL_INT16(3810, back.touchYBottom);
}

void test_motion_wake_streak_limit() {
  MotionWake m = motionWakeFor(true, MotionSensitivity::High, 0, 4);
  TEST_ASSERT_TRUE(m.enabled);
  TEST_ASSERT_EQUAL(MotionSensitivity::High, m.sensitivity);
  TEST_ASSERT_TRUE(motionWakeFor(true, MotionSensitivity::High, 3, 4).enabled);
  TEST_ASSERT_FALSE(motionWakeFor(true, MotionSensitivity::High, 4, 4).enabled);
  TEST_ASSERT_FALSE(motionWakeFor(true, MotionSensitivity::High, 255, 4).enabled);
  TEST_ASSERT_FALSE(motionWakeFor(false, MotionSensitivity::High, 0, 4).enabled);
}

// --- LIS3DH register values ----------------------------------------------------------

void test_lis3dh_thresholds_ordered_by_sensitivity() {
  using namespace lis3dh;
  const Int1Threshold lo = thresholdFor(MotionSensitivity::Low);
  const Int1Threshold mid = thresholdFor(MotionSensitivity::Medium);
  const Int1Threshold hi = thresholdFor(MotionSensitivity::High);
  TEST_ASSERT_TRUE(lo.ths > mid.ths && mid.ths > hi.ths);
  TEST_ASSERT_TRUE(lo.duration >= mid.duration && mid.duration >= hi.duration);
  // Above hand tremor / desk vibration, below a deliberate lift (docs/power.md).
  TEST_ASSERT_EQUAL_UINT16(128, mid.ths * kThsLsbMg);
  TEST_ASSERT_TRUE(hi.ths * kThsLsbMg >= 48);
  TEST_ASSERT_TRUE(lo.ths * kThsLsbMg <= 320);
  // INT1_THS and INT1_DURATION are 7-bit registers.
  const Int1Threshold all[] = {lo, mid, hi};
  for (Int1Threshold t : all) {
    TEST_ASSERT_TRUE(t.ths > 0 && t.ths < 0x80);
    TEST_ASSERT_TRUE(t.duration < 0x80);
  }
  // Unknown values behave like Medium.
  TEST_ASSERT_EQUAL_UINT8(mid.ths, thresholdFor(MotionSensitivity::End).ths);
  TEST_ASSERT_EQUAL_UINT8(mid.ths, thresholdFor(static_cast<MotionSensitivity>(0)).ths);
}

void test_lis3dh_motion_setup_sequence() {
  using namespace lis3dh;
  RegWrite w[kMotionSetupCount];
  motionSetup(MotionSensitivity::Low, w);
  // The interrupt is disabled before anything else changes.
  TEST_ASSERT_EQUAL_HEX8(kInt1Cfg, w[0].reg);
  TEST_ASSERT_EQUAL_HEX8(0, w[0].value);
  auto valueOf = [&w](uint8_t reg) -> int {
    for (const RegWrite& x : w) {
      if (x.reg == reg) return x.value;
    }
    return -1;
  };
  TEST_ASSERT_EQUAL_HEX8(0x3F, valueOf(kCtrlReg1));  // 25 Hz, low-power, XYZ
  TEST_ASSERT_EQUAL_HEX8(0x01, valueOf(kCtrlReg2));  // HP filter on IA1
  TEST_ASSERT_EQUAL_HEX8(0x40, valueOf(kCtrlReg3));  // IA1 -> INT1
  TEST_ASSERT_EQUAL_HEX8(0x00, valueOf(kCtrlReg4));  // ±2 g
  TEST_ASSERT_EQUAL_HEX8(0x08, valueOf(kCtrlReg5));  // latch INT1
  TEST_ASSERT_EQUAL_HEX8(0x00, valueOf(kCtrlReg6));  // active high
  TEST_ASSERT_EQUAL_HEX8(16, valueOf(kInt1Ths));
  TEST_ASSERT_EQUAL_HEX8(3, valueOf(kInt1Duration));
  // INT1_CFG is enabled by the driver only after the filter reset.
  for (size_t i = 1; i < kMotionSetupCount; ++i) TEST_ASSERT_NOT_EQUAL(kInt1Cfg, w[i].reg);
  TEST_ASSERT_EQUAL_HEX8(0x2A, kInt1CfgMotion);  // XHIE | YHIE | ZHIE, OR
}

void test_lis3dh_power_down_releases_int1() {
  using namespace lis3dh;
  bool cfgOff = false, intOff = false, odrOff = false;
  for (const RegWrite& w : kPowerDown) {
    cfgOff = cfgOff || (w.reg == kInt1Cfg && w.value == 0);
    intOff = intOff || (w.reg == kCtrlReg3 && w.value == 0);
    odrOff = odrOff || (w.reg == kCtrlReg1 && (w.value & 0xF0) == 0);
  }
  TEST_ASSERT_TRUE(cfgOff && intOff && odrOff);
}

void test_lis3dh_state_after_reset() {
  using namespace lis3dh;
  // A watchdog reset during I2C latches Failed (keeps On: it may run).
  TEST_ASSERT_EQUAL_HEX8(kStateOn | kStateFailed,
                         stateAfterReset(kStateOn | kStateBusy, ResetKind::Watchdog));
  // A watchdog reset elsewhere changes nothing.
  TEST_ASSERT_EQUAL_HEX8(kStateOn, stateAfterReset(kStateOn, ResetKind::Watchdog));
  TEST_ASSERT_EQUAL_HEX8(kStateOn | kStateFailed,
                         stateAfterReset(kStateOn | kStateFailed, ResetKind::Watchdog));
  // Any other reset drops a stale Busy, keeps Failed.
  TEST_ASSERT_EQUAL_HEX8(kStateOn, stateAfterReset(kStateOn | kStateBusy, ResetKind::Other));
  TEST_ASSERT_EQUAL_HEX8(kStateOn | kStateFailed,
                         stateAfterReset(kStateOn | kStateFailed | kStateBusy, ResetKind::Other));
  // Power-on: try again, but remember a sensor that may still run.
  TEST_ASSERT_EQUAL_HEX8(kStateOn,
                         stateAfterReset(kStateOn | kStateFailed | kStateBusy, ResetKind::PowerOn));
  TEST_ASSERT_EQUAL_HEX8(0, stateAfterReset(kStateFailed, ResetKind::PowerOn));
}

void test_lis3dh_action_before_sleep() {
  using namespace lis3dh;
  TEST_ASSERT_EQUAL(Action::None, actionFor(0, false));  // never used: no I2C
  TEST_ASSERT_EQUAL(Action::Arm, actionFor(0, true));
  TEST_ASSERT_EQUAL(Action::Arm, actionFor(kStateOn, true));
  TEST_ASSERT_EQUAL(Action::PowerDown, actionFor(kStateOn, false));
  TEST_ASSERT_EQUAL(Action::None, actionFor(kStateOn | kStateFailed, true));
  TEST_ASSERT_EQUAL(Action::None, actionFor(kStateOn | kStateFailed, false));
}

// --- Flash log ---------------------------------------------------------------------

void test_flash_empty_then_roundtrip() {
  Flash f;
  FlashLog log(f.nor, 0, 2, 32);
  Rec r;
  TEST_ASSERT_EQUAL(LoadResult::Empty, log.loadValue(1, r));
  r.a = 7;
  TEST_ASSERT_TRUE(log.saveValue(1, r));
  Rec out;
  FlashLog fresh(f.nor, 0, 2, 32);  // = after a reboot
  TEST_ASSERT_EQUAL(LoadResult::Ok, fresh.loadValue(1, out));
  TEST_ASSERT_EQUAL_UINT32(7, out.a);
}

void test_flash_newest_wins_and_wear_spreads() {
  Flash f;
  FlashLog log(f.nor, 0, 2, 32);
  const uint32_t perSector = kSector / 32;
  for (uint32_t i = 1; i <= 5 * perSector; ++i) {
    Rec r;
    r.a = i;
    TEST_ASSERT_TRUE(log.saveValue(1, r));
    FlashLog fresh(f.nor, 0, 2, 32);
    Rec out;
    TEST_ASSERT_EQUAL(LoadResult::Ok, fresh.loadValue(1, out));
    TEST_ASSERT_EQUAL_UINT32(i, out.a);
  }
  // One erase per sector's worth of saves, not one per save.
  TEST_ASSERT_EQUAL_UINT32(5, f.nor.erases);
}

void test_flash_version_and_size_mismatch() {
  Flash f;
  FlashLog log(f.nor, 0, 2, 32);
  Rec r;
  r.a = 1;
  log.saveValue(1, r);
  Rec out;
  out.a = 99;
  TEST_ASSERT_EQUAL(LoadResult::BadVersion, log.loadValue(2, out));
  TEST_ASSERT_EQUAL_UINT32(99, out.a);  // untouched: caller keeps its defaults
  uint32_t small = 0;
  TEST_ASSERT_EQUAL(LoadResult::BadSize, log.loadValue(1, small));
  // A save with the new version supersedes the old record.
  r.a = 2;
  TEST_ASSERT_TRUE(log.saveValue(2, r));
  FlashLog fresh(f.nor, 0, 2, 32);
  TEST_ASSERT_EQUAL(LoadResult::Ok, fresh.loadValue(2, out));
  TEST_ASSERT_EQUAL_UINT32(2, out.a);
}

void test_flash_corruption_falls_back_to_older_record() {
  Flash f;
  FlashLog log(f.nor, 0, 2, 32);
  Rec r;
  r.a = 1;
  log.saveValue(1, r);
  r.a = 2;
  log.saveValue(1, r);
  f.block[32 + sizeof(FlashSlotHeader)] ^= 0x01;  // flip a payload bit of record 2
  FlashLog fresh(f.nor, 0, 2, 32);
  Rec out;
  TEST_ASSERT_EQUAL(LoadResult::Ok, fresh.loadValue(1, out));
  TEST_ASSERT_EQUAL_UINT32(1, out.a);
  // Saving again skips the damaged slot and still works.
  r.a = 3;
  TEST_ASSERT_TRUE(fresh.saveValue(1, r));
  FlashLog again(f.nor, 0, 2, 32);
  TEST_ASSERT_EQUAL(LoadResult::Ok, again.loadValue(1, out));
  TEST_ASSERT_EQUAL_UINT32(3, out.a);
}

void test_flash_all_garbage_is_empty() {
  Flash f;
  for (uint8_t& b : f.block) b = 0x5A;
  FlashLog log(f.nor, 0, 2, 32);
  Rec out;
  TEST_ASSERT_EQUAL(LoadResult::Empty, log.loadValue(1, out));
  Rec r;
  r.a = 4;
  TEST_ASSERT_TRUE(log.saveValue(1, r));
  FlashLog fresh(f.nor, 0, 2, 32);
  TEST_ASSERT_EQUAL(LoadResult::Ok, fresh.loadValue(1, out));
  TEST_ASSERT_EQUAL_UINT32(4, out.a);
}

void test_flash_power_loss_during_save_keeps_old_record() {
  const uint32_t perSector = kSector / 32;
  // Fail at every program of a run that crosses a sector boundary.
  for (uint32_t failAt = 1; failAt <= 2 * (perSector + 2); ++failAt) {
    Flash f;
    f.nor.failAtProgram = failAt;
    FlashLog log(f.nor, 0, 2, 32);
    uint32_t saved = 0;
    for (uint32_t i = 1; i <= perSector + 2; ++i) {
      Rec r;
      r.a = i;
      if (!log.saveValue(1, r)) break;
      saved = i;
    }
    FlashLog fresh(f.nor, 0, 2, 32);
    Rec out;
    const LoadResult res = fresh.loadValue(1, out);
    if (saved == 0) {
      TEST_ASSERT_EQUAL(LoadResult::Empty, res);
    } else {
      TEST_ASSERT_EQUAL(LoadResult::Ok, res);
      TEST_ASSERT_EQUAL_UINT32(saved, out.a);
    }
  }
}

void test_flash_respects_base_and_geometry() {
  Flash f;
  FlashLog log(f.nor, 2, 2, 32);
  Rec r;
  r.a = 5;
  TEST_ASSERT_TRUE(log.saveValue(1, r));
  for (uint32_t i = 0; i < 2 * kSector; ++i) TEST_ASSERT_EQUAL_HEX8(0xFF, f.block[i]);
  FlashLog other(f.nor, 0, 2, 32);
  Rec out;
  TEST_ASSERT_EQUAL(LoadResult::Empty, other.loadValue(1, out));
  // Invalid geometries fail cleanly.
  FlashLog tooBig(f.nor, 3, 2, 32);
  TEST_ASSERT_FALSE(tooBig.saveValue(1, r));
  FlashLog oneSector(f.nor, 0, 1, 32);
  TEST_ASSERT_EQUAL(LoadResult::StoreError, oneSector.loadValue(1, out));
  FlashLog slotTooSmall(f.nor, 0, 2, 16);
  TEST_ASSERT_FALSE(slotTooSmall.saveValue(1, r));
}

void test_flash_settings_record_fits() {
  Flash f;
  FlashLog log(f.nor, 0, 2, 64);
  Settings s;
  s.pollIntervalMin = 30;
  TEST_ASSERT_TRUE(log.saveValue(kSettingsVersion, s));
  Settings out;
  TEST_ASSERT_EQUAL(LoadResult::Ok, log.loadValue(kSettingsVersion, out));
  TEST_ASSERT_EQUAL_UINT16(30, out.pollIntervalMin);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_defaults_come_from_config_and_are_valid);
  RUN_TEST(test_sanitize_repairs_garbage_fields);
  RUN_TEST(test_set_choice_accepts_only_options);
  RUN_TEST(test_set_toggles_and_enums);
  RUN_TEST(test_value_roundtrip_for_every_setting);
  RUN_TEST(test_quiet_time_on_grid);
  RUN_TEST(test_server_switch_covers_auth_rejected);
  RUN_TEST(test_filter_alerts_keeps_order);
  RUN_TEST(test_touch_calibration_sanitized);
  RUN_TEST(test_motion_settings);
  RUN_TEST(test_settings_roundtrip_through_flash);
  RUN_TEST(test_motion_wake_streak_limit);
  RUN_TEST(test_lis3dh_thresholds_ordered_by_sensitivity);
  RUN_TEST(test_lis3dh_motion_setup_sequence);
  RUN_TEST(test_lis3dh_power_down_releases_int1);
  RUN_TEST(test_lis3dh_state_after_reset);
  RUN_TEST(test_lis3dh_action_before_sleep);
  RUN_TEST(test_flash_empty_then_roundtrip);
  RUN_TEST(test_flash_newest_wins_and_wear_spreads);
  RUN_TEST(test_flash_version_and_size_mismatch);
  RUN_TEST(test_flash_corruption_falls_back_to_older_record);
  RUN_TEST(test_flash_all_garbage_is_empty);
  RUN_TEST(test_flash_power_loss_during_save_keeps_old_record);
  RUN_TEST(test_flash_respects_base_and_geometry);
  RUN_TEST(test_flash_settings_record_fits);
  RUN_TEST(test_ui_density_setting);
  RUN_TEST(test_settings_v2_prefix_layout);
  return UNITY_END();
}
