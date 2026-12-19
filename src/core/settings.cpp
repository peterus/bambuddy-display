#include "core/settings.h"

#include <stddef.h>
#include <string.h>

namespace pocket {

static_assert(offsetof(Settings, uiDensity) == kSettingsV2Bytes,
              "version 2 records must stay a prefix of Settings");
static_assert(offsetof(Settings, toneOutput) == kSettingsV3Bytes,
              "version 3 records must stay a prefix of Settings");
// sizeof the old structs: their fields rounded up to the alignment of
// Settings (2), which is what FlashLog saved.
static_assert(kSettingsV2Bytes % alignof(Settings) == 0, "version 2 had no tail padding");
static_assert(kSettingsV3RecordBytes ==
                  (kSettingsV3Bytes + alignof(Settings) - 1) / alignof(Settings) * alignof(Settings),
              "version 3 record size is sizeof its Settings");

namespace {

template <typename T, size_t N>
bool inList(T v, const T (&list)[N]) {
  for (T o : list) {
    if (o == v) return true;
  }
  return false;
}

/// A persisted bool may hold any byte; reading it as bool would be UB.
/// Checks the object representation and repairs it.
bool fixBool(bool& b, bool def) {
  unsigned char raw;
  memcpy(&raw, &b, 1);
  if (raw <= 1) return false;
  b = def;
  return true;
}

template <typename E>
bool fixEnum(E& e, E count, E def) {
  if (static_cast<uint8_t>(e) < static_cast<uint8_t>(count)) return false;
  e = def;
  return true;
}

uint16_t alertBit(AlertKind k) { return static_cast<uint16_t>(1u << static_cast<uint8_t>(k)); }

constexpr uint16_t kAlertMask = (1u << (static_cast<uint8_t>(AlertKind::AuthRejected) + 1)) - 2;

template <typename T, size_t N>
bool setFromList(T& field, const T (&list)[N], int32_t value) {
  for (T o : list) {
    if (static_cast<int32_t>(o) == value) {
      if (field == o) return false;
      field = o;
      return true;
    }
  }
  return false;
}

bool setBool(bool& field, int32_t value) {
  if (value != 0 && value != 1) return false;
  if (field == (value == 1)) return false;
  field = value == 1;
  return true;
}

template <typename E>
bool setEnum(E& field, E count, int32_t value) {
  if (value < 0 || value >= static_cast<int32_t>(count)) return false;
  if (static_cast<int32_t>(field) == value) return false;
  field = static_cast<E>(value);
  return true;
}

bool setQuiet(uint16_t& minute, int32_t value) {
  if (value < 0 || value >= 24 * 60 || value % kQuietStepMin != 0) return false;
  if (minute == value) return false;
  minute = static_cast<uint16_t>(value);
  return true;
}

/// Alert switches: 1 = enabled. The server alert also covers AuthRejected.
bool setAlert(Settings& s, AlertKind k, int32_t value) {
  if (value != 0 && value != 1) return false;
  if (s.alertEnabled(k) == (value == 1)) return false;
  uint16_t bits = alertBit(k);
  if (k == AlertKind::ServerUnreachable) bits |= alertBit(AlertKind::AuthRejected);
  if (value == 1) {
    s.disabledAlerts = static_cast<uint16_t>(s.disabledAlerts & ~bits);
  } else {
    s.disabledAlerts = static_cast<uint16_t>(s.disabledAlerts | bits);
  }
  return true;
}

AlertKind alertOf(SettingId id) {
  switch (id) {
    case SettingId::AlertPreFinish: return AlertKind::PreFinish;
    case SettingId::AlertFinished: return AlertKind::PrintFinished;
    case SettingId::AlertFailed: return AlertKind::PrintFailed;
    case SettingId::AlertPaused: return AlertKind::PrintPaused;
    case SettingId::AlertHms: return AlertKind::HmsError;
    case SettingId::AlertOffline: return AlertKind::PrinterOffline;
    default: return AlertKind::ServerUnreachable;
  }
}

int32_t absDiff(int32_t a, int32_t b) { return a < b ? b - a : a - b; }

}  // namespace

bool Settings::alertEnabled(AlertKind k) const {
  if (k == AlertKind::AuthRejected) k = AlertKind::ServerUnreachable;
  return (disabledAlerts & alertBit(k)) == 0;
}

SettingKind settingKind(SettingId id) {
  switch (id) {
    case SettingId::PollInterval:
    case SettingId::PreFinishLead:
    case SettingId::IdleTimeout:
    case SettingId::QuietStart:
    case SettingId::QuietEnd:
    case SettingId::BeepStyleId:
    case SettingId::Brightness:
    case SettingId::StartPageId:
    case SettingId::MainsRefresh:
    case SettingId::MotionSensitivityId:
    case SettingId::UiDensityId:
    case SettingId::ToneOutputId:
    case SettingId::Volume:
      return SettingKind::Choice;
    default:
      break;
  }
  return SettingKind::Toggle;
}

Settings defaultSettings() { return Settings{}; }

bool sanitize(Settings& s) {
  const Settings d;
  bool changed = false;
  auto fix = [&changed](bool bad, auto& field, auto def) {
    if (bad) {
      field = def;
      changed = true;
    }
  };
  fix(!inList(s.pollIntervalMin, kPollIntervalOptionsMin), s.pollIntervalMin, d.pollIntervalMin);
  fix(!inList(s.idleTimeoutSec, kIdleTimeoutOptionsSec), s.idleTimeoutSec, d.idleTimeoutSec);
  fix(s.quietStartMin >= 24 * 60 || s.quietStartMin % kQuietStepMin != 0, s.quietStartMin,
      d.quietStartMin);
  fix(s.quietEndMin >= 24 * 60 || s.quietEndMin % kQuietStepMin != 0, s.quietEndMin,
      d.quietEndMin);
  fix(!inList(s.preFinishLeadMin, kPreFinishLeadOptionsMin), s.preFinishLeadMin,
      d.preFinishLeadMin);
  fix(!inList(s.mainsRefreshSec, kMainsRefreshOptionsSec), s.mainsRefreshSec, d.mainsRefreshSec);
  fix(!inList(s.brightness, kBrightnessOptions), s.brightness, d.brightness);
  fix(!inList(s.volume, kVolumeOptions), s.volume, d.volume);
  fix((s.disabledAlerts & ~kAlertMask) != 0, s.disabledAlerts, d.disabledAlerts);
  changed = fixBool(s.quietEnabled, d.quietEnabled) || changed;
  changed = fixBool(s.beepEnabled, d.beepEnabled) || changed;
  changed = fixBool(s.beepRepeat, d.beepRepeat) || changed;
  changed = fixBool(s.mainsMode, d.mainsMode) || changed;
  changed = fixBool(s.autoBrightness, d.autoBrightness) || changed;
  changed = fixBool(s.flipped, d.flipped) || changed;
  changed = fixEnum(s.beepStyle, BeepStyle::Count, d.beepStyle) || changed;
  changed = fixEnum(s.startPage, StartPage::Count, d.startPage) || changed;
  changed = fixEnum(s.uiDensity, UiDensity::Count, d.uiDensity) || changed;
  changed = fixEnum(s.toneOutput, ToneOutput::Count, d.toneOutput) || changed;
  changed = fixBool(s.motionWake, d.motionWake) || changed;
  const uint8_t sens = static_cast<uint8_t>(s.motionSensitivity);
  fix(sens < static_cast<uint8_t>(MotionSensitivity::Low) ||
          sens >= static_cast<uint8_t>(MotionSensitivity::End),
      s.motionSensitivity, d.motionSensitivity);
  changed = fixBool(s.touchCalibrated, d.touchCalibrated) || changed;
  changed = fixBool(s.touchSwapXY, d.touchSwapXY) || changed;
  // A calibration must span a real panel (platform/touch.h
  // calibrationFromTaps() never stores less); else back to config.h.
  constexpr int32_t kMinTouchSpan = 300;
  if (s.touchCalibrated && (absDiff(s.touchXLeft, s.touchXRight) < kMinTouchSpan ||
                            absDiff(s.touchYTop, s.touchYBottom) < kMinTouchSpan)) {
    s.touchCalibrated = false;
    changed = true;
  }
  if (!s.touchCalibrated &&
      (s.touchSwapXY || s.touchXLeft != 0 || s.touchXRight != 0 || s.touchYTop != 0 ||
       s.touchYBottom != 0)) {
    s.touchSwapXY = false;
    s.touchXLeft = s.touchXRight = s.touchYTop = s.touchYBottom = 0;
    changed = true;
  }
  return changed;
}

int32_t settingValue(const Settings& s, SettingId id) {
  switch (id) {
    case SettingId::PollInterval: return s.pollIntervalMin;
    case SettingId::PreFinishLead: return s.preFinishLeadMin;
    case SettingId::IdleTimeout: return s.idleTimeoutSec;
    case SettingId::QuietEnabled: return s.quietEnabled ? 1 : 0;
    case SettingId::QuietStart: return s.quietStartMin;
    case SettingId::QuietEnd: return s.quietEndMin;
    case SettingId::Beep: return s.beepEnabled ? 1 : 0;
    case SettingId::BeepRepeat: return s.beepRepeat ? 1 : 0;
    case SettingId::BeepStyleId: return static_cast<int32_t>(s.beepStyle);
    case SettingId::AlertPreFinish:
    case SettingId::AlertFinished:
    case SettingId::AlertFailed:
    case SettingId::AlertPaused:
    case SettingId::AlertHms:
    case SettingId::AlertOffline:
    case SettingId::AlertServer:
      return s.alertEnabled(alertOf(id)) ? 1 : 0;
    case SettingId::Brightness: return s.brightness;
    case SettingId::AutoBrightness: return s.autoBrightness ? 1 : 0;
    case SettingId::Flip: return s.flipped ? 1 : 0;
    case SettingId::StartPageId: return static_cast<int32_t>(s.startPage);
    case SettingId::MainsMode: return s.mainsMode ? 1 : 0;
    case SettingId::MainsRefresh: return s.mainsRefreshSec;
    case SettingId::MotionWakeId: return s.motionWake ? 1 : 0;
    case SettingId::MotionSensitivityId: return static_cast<int32_t>(s.motionSensitivity);
    case SettingId::UiDensityId: return static_cast<int32_t>(s.uiDensity);
    case SettingId::ToneOutputId: return static_cast<int32_t>(s.toneOutput);
    case SettingId::Volume: return s.volume;
    case SettingId::Count: break;
  }
  return 0;
}

bool setSetting(Settings& s, SettingId id, int32_t value) {
  switch (id) {
    case SettingId::PollInterval:
      return setFromList(s.pollIntervalMin, kPollIntervalOptionsMin, value);
    case SettingId::PreFinishLead:
      return setFromList(s.preFinishLeadMin, kPreFinishLeadOptionsMin, value);
    case SettingId::IdleTimeout: return setFromList(s.idleTimeoutSec, kIdleTimeoutOptionsSec, value);
    case SettingId::QuietEnabled: return setBool(s.quietEnabled, value);
    case SettingId::QuietStart: return setQuiet(s.quietStartMin, value);
    case SettingId::QuietEnd: return setQuiet(s.quietEndMin, value);
    case SettingId::Beep: return setBool(s.beepEnabled, value);
    case SettingId::BeepRepeat: return setBool(s.beepRepeat, value);
    case SettingId::BeepStyleId: return setEnum(s.beepStyle, BeepStyle::Count, value);
    case SettingId::AlertPreFinish:
    case SettingId::AlertFinished:
    case SettingId::AlertFailed:
    case SettingId::AlertPaused:
    case SettingId::AlertHms:
    case SettingId::AlertOffline:
    case SettingId::AlertServer:
      return setAlert(s, alertOf(id), value);
    case SettingId::Brightness: return setFromList(s.brightness, kBrightnessOptions, value);
    case SettingId::AutoBrightness: return setBool(s.autoBrightness, value);
    case SettingId::Flip: return setBool(s.flipped, value);
    case SettingId::StartPageId: return setEnum(s.startPage, StartPage::Count, value);
    case SettingId::MainsMode: return setBool(s.mainsMode, value);
    case SettingId::MainsRefresh: return setFromList(s.mainsRefreshSec, kMainsRefreshOptionsSec, value);
    case SettingId::MotionWakeId: return setBool(s.motionWake, value);
    case SettingId::MotionSensitivityId:
      return setFromList(s.motionSensitivity, kMotionSensitivityOptions, value);
    case SettingId::UiDensityId: return setEnum(s.uiDensity, UiDensity::Count, value);
    case SettingId::ToneOutputId: return setEnum(s.toneOutput, ToneOutput::Count, value);
    case SettingId::Volume: return setFromList(s.volume, kVolumeOptions, value);
    case SettingId::Count: break;
  }
  return false;
}

void filterAlerts(const Settings& s, AlertEventList& events) {
  uint8_t kept = 0;
  for (uint8_t i = 0; i < events.count; ++i) {
    if (!s.alertEnabled(events.items[i].kind)) continue;
    if (kept != i) events.items[kept] = events.items[i];
    ++kept;
  }
  events.count = kept;
}

}  // namespace pocket
