#pragma once
// User settings (settings pages of the GUI, persisted in flash).
//
// The compile-time values in include/config.h are the defaults. Settings
// are stored as one record (platform/flash_log.h) and validated on load:
// CRC and version by the store, every field by sanitize() (a value outside
// its option list falls back to its default), so a corrupted or foreign
// record can never configure absurd intervals.
//
// Each setting the GUI edits has a SettingId; the GUI sets absolute values
// (switch, slider, dropdown) through setSetting(), validated against the
// same option lists as sanitize(). The German labels live in the GUI.
// Bump kSettingsVersion whenever the layout of Settings changes: old records
// then load as defaults — unless a migration reads them (new fields are
// appended, so an old record is a prefix of the new layout; see
// kSettingsV2Bytes, kSettingsV3Bytes).

#include <stddef.h>
#include <stdint.h>

#include "config.h"
#include "core/alerts.h"
#include "core/motion.h"

namespace pocket {

/// Start page after a wake by touch (Last = the page shown before sleep).
enum class StartPage : uint8_t { Last = 0, Overview, Printer, Queue, Today, Count };

/// Beep style: the usual patterns, or one short beep for everything.
enum class BeepStyle : uint8_t { Normal = 0, Gentle, Count };

/// Size of the GUI on the 800x480 panels ("Anzeigegröße"). Auto = the
/// board's own (ui::GuiCaps::density: Compact on the 7", Normal on the 5").
enum class UiDensity : uint8_t { Auto = 0, Compact, Normal, Large, Count };

/// Where the alarm tones play ("Ton"): the buzzer, or the I2S speaker
/// (boards with one only; without it they stay on the buzzer).
enum class ToneOutput : uint8_t { Buzzer = 0, Speaker, Count };

struct Settings {
  uint16_t pollIntervalMin = config::kPollIntervalSec / 60;
  uint16_t idleTimeoutSec = config::kIdleTimeoutSec;
  bool quietEnabled = config::kQuietHoursEnabled;
  uint16_t quietStartMin = config::kQuietStartMinute;
  uint16_t quietEndMin = config::kQuietEndMinute;
  bool beepEnabled = config::kBeepEnabled;
  bool beepRepeat = true;  ///< repeat until acknowledged (Problem / Done)
  BeepStyle beepStyle = BeepStyle::Normal;
  /// Bit (1 << AlertKind) set = alert disabled. AuthRejected follows
  /// ServerUnreachable.
  uint16_t disabledAlerts = 0;
  uint16_t preFinishLeadMin = config::kPreFinishLeadMin;
  bool mainsMode = config::kMainsMode;
  uint16_t mainsRefreshSec = config::kMainsRefreshSec;
  uint8_t brightness = config::kBacklightPercent;  ///< manual level, percent
  bool autoBrightness = config::kAutoBrightness;
  bool flipped = false;  ///< display rotated by 180 degrees
  StartPage startPage = StartPage::Last;
  /// Wake by picking the device up (core/motion.h; boards with an
  /// accelerometer only).
  bool motionWake = config::kMotionWake;
  MotionSensitivity motionSensitivity = MotionSensitivity::Medium;
  /// Touch calibration measured on the device (platform/touch.h
  /// TouchCalibration); config.h defaults while touchCalibrated is false.
  bool touchCalibrated = false;
  bool touchSwapXY = false;
  int16_t touchXLeft = 0;
  int16_t touchXRight = 0;
  int16_t touchYTop = 0;
  int16_t touchYBottom = 0;
  // --- Version 3 ---
  UiDensity uiDensity = UiDensity::Auto;
  // --- Version 4 ---
  ToneOutput toneOutput = ToneOutput::Buzzer;
  uint8_t volume = config::kSpeakerVolumePercent;  ///< speaker, percent

  uint32_t pollIntervalSec() const { return static_cast<uint32_t>(pollIntervalMin) * 60u; }
  bool alertEnabled(AlertKind k) const;
};

/// 2: touch GUI (calibration added, legacy page/header options removed).
/// 3: uiDensity appended.
/// 4: toneOutput and volume appended.
constexpr uint16_t kSettingsVersion = 4;

/// Version 2 records load as the fields before uiDensity, version 3 records
/// as the fields before toneOutput (the rest keeps its default): the same
/// layout on every target (no field wider than 2 bytes). A record is the
/// whole struct of its firmware, tail padding included: version 3 saved 40
/// bytes (kSettingsV3RecordBytes) of which the first 39 are fields.
constexpr uint16_t kSettingsV2 = 2;
constexpr size_t kSettingsV2Bytes = 38;
constexpr uint16_t kSettingsV3 = 3;
constexpr size_t kSettingsV3Bytes = 39;
constexpr size_t kSettingsV3RecordBytes = 40;

/// Settings the GUI edits one at a time (ViewAction::EditSetting).
enum class SettingId : uint8_t {
  PollInterval = 0,
  PreFinishLead,
  IdleTimeout,
  QuietEnabled,
  QuietStart,
  QuietEnd,
  Beep,
  BeepRepeat,
  BeepStyleId,
  AlertPreFinish,
  AlertFinished,
  AlertFailed,
  AlertPaused,
  AlertHms,
  AlertOffline,
  AlertServer,
  Brightness,
  AutoBrightness,
  Flip,
  StartPageId,
  MainsMode,
  MainsRefresh,
  MotionWakeId,
  MotionSensitivityId,
  UiDensityId,
  ToneOutputId,
  Volume,
  Count
};

constexpr size_t kSettingCount = static_cast<size_t>(SettingId::Count);

enum class SettingKind : uint8_t {
  Toggle,  ///< 0 = off, 1 = on (alerts: 1 = enabled)
  Choice,  ///< a value of the setting's option list (see settingValue())
};

SettingKind settingKind(SettingId id);

/// Option lists (for tests and the UI).
constexpr uint16_t kPollIntervalOptionsMin[] = {5, 10, 15, 30, 60};
constexpr uint16_t kIdleTimeoutOptionsSec[] = {15, 30, 60, 120, 300};
constexpr uint16_t kPreFinishLeadOptionsMin[] = {2, 5, 10, 15, 30};
constexpr uint16_t kMainsRefreshOptionsSec[] = {15, 30, 60, 120, 300};
constexpr uint8_t kBrightnessOptions[] = {10, 20, 30, 40, 50, 60, 70, 80, 90, 100};
constexpr uint8_t kVolumeOptions[] = {10, 20, 30, 40, 50, 60, 70, 80, 90, 100};
constexpr MotionSensitivity kMotionSensitivityOptions[] = {
    MotionSensitivity::Low, MotionSensitivity::Medium, MotionSensitivity::High};
constexpr uint16_t kQuietStepMin = 30;

Settings defaultSettings();

/// Replaces every field outside its allowed values with its default.
/// Returns true if anything was changed.
bool sanitize(Settings& s);

/// A change requested by the GUI: the new value of `id`, in the units of
/// settingValue() / setSetting().
struct SettingEdit {
  SettingId id = SettingId::Count;
  int32_t value = 0;
};

/// Current value of `id` in the units of setSetting(): minutes
/// (PollInterval, PreFinishLead, QuietStart/End as minute of the day),
/// seconds (IdleTimeout, MainsRefresh), percent (Brightness, Volume), the
/// enum value (BeepStyleId, StartPageId, MotionSensitivityId, UiDensityId,
/// ToneOutputId), 0/1 for toggles.
int32_t settingValue(const Settings& s, SettingId id);

/// Sets `id` to `value` (units as settingValue()). Values outside the
/// setting's options (sanitize()) are rejected. Returns true if the setting
/// changed.
bool setSetting(Settings& s, SettingId id, int32_t value);

/// AlertKinds whose events are dropped (not logged, no beep, no wake-up
/// display) are those disabled in `s`; removes them from `events` in place.
void filterAlerts(const Settings& s, AlertEventList& events);

}  // namespace pocket
