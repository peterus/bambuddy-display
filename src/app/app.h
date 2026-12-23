#pragma once
// Main state machine (design §Goals, §Power strategy).
//
//   begin() ── wake(cause) ──► cycle: [Wi-Fi] → [SNTP] → poll (+ AMS) →
//                               queue → [today's prints, display on only] →
//                               evaluate alerts → persist
//        new alerts ─────────► Alerting   (display on, beep unless quiet hours,
//                                          repeat until ack / kAlertBeepMaxSec)
//        touch / power-on ───► Interactive (display on, refresh every
//                                          kInteractiveRefreshSec, input → view)
//        otherwise ──────────► sleep
//   Interactive/Alerting ── idle / alert timeout ──► sleep
//   sleep: plan wake (core scheduler) → persist → display off → radio off →
//          IPower::sleep(); if that returns (host fakes), the next loop()
//          pass calls wake(cause).
//
// On boards where the MCU resets on wake, IPower::sleep() never returns (see
// docs/power.md) and the next boot calls begin() with the stored cause. All
// state that must survive lives in PersistentState and is saved before every
// sleep and after every poll.
//
// Mains mode (external power, core/power_source.h): the fuel gauge and USB
// are sampled every kPowerSampleMs while awake. Once external power is
// confirmed the device never sleeps: Interactive/Alerting continue without
// idle or alert timeout to sleep (an alert stops beeping after
// kAlertBeepMaxSec and stays unacknowledged), Wi-Fi stays up (a dropped link
// is rejoined by the next refresh), data refreshes every kMainsRefreshSec and
// SNTP repeats every kMainsNtpResyncSec. The display is on, except in quiet
// hours: there it is off unless a key was pressed within kIdleTimeoutSec or
// an alert is active. A touch while it is off only switches it on (the rest
// of that gesture is swallowed: no click-through).
// Unplugging returns to the battery rules with a fresh idle period (display
// on). A background wake whose power source is still being debounced on a
// strong signal (USB host, no chassis, charging) stays awake (display off)
// until the decision is made; a resting battery current alone does not keep
// it awake (stale fuel-gauge reading after sleep, see docs/power.md).
//
// Watchdog: a hang in the Wi-Fi co-processor's RPC makes the watchdog reset
// the MCU. After kMaxWatchdogStreak watchdog resets in a row without a
// completed cycle, background wakes skip the network once and sleep for the
// poll interval (counted as a failed poll), so a broken radio cannot drain
// the battery in a reset loop (also on external power: that sleep is the
// back-off). Touch wakes always try. A completed poll cycle clears the
// streak.
//
// Settings (core/settings.h): the AppConfig given to the constructor holds
// the defaults; the settings pages override the user-facing part of it
// (including the touch calibration, handed to ITouch).
// They are stored in flash (AppExtras::flash, platform/flash_log.h) and
// cached in PersistentState, so a normal wake does not touch the flash; it
// is read only when backup RAM was lost (power-on). Edits are applied at
// once and written to flash kSettingsSaveDelayMs after the last change (or
// before sleep).
//
// Learned values: the battery consumption (core/battery_estimate.h, the
// countdown on the device page) and the RTC rate (core/rtc_rate.h) live in
// PersistentState and are copied to flash every kLearnedCheckpointSec, so a
// power loss does not reset them. The RTC rate converts each planned sleep
// into RTC ticks: the ULP oscillator that clocks the RTC may be off by tens
// of percent (docs/power.md, timer wake).
//
// Firmware update (AppExtras::ota): the settings entry
// "Firmware-Update" asks for the manifest (ViewAction::OtaCheck, joining
// Wi-Fi if needed); its install button (OtaInstall) checks
// the battery (>= otaMinBatteryPercent or a USB host right now; a fuel
// gauge that answered earlier in this boot but not now counts as empty),
// rejoins Wi-Fi if needed, downloads, checks the battery again,
// checkpoints the learned values and
// verifies the image with progress on screen, persists the state and hands
// over to the installer, which copies it and resets (it returns only on
// failure). On external power the manifest is also checked every
// otaCheckSec; a newer version is only announced (ViewModel::ota.announced),
// never installed without the user's tap.
//
// Power log (platform/power_log.h, AppExtras::powerLog): one Wake record
// right after the first power sample of a wake and one Sleep record right
// before IPower::sleep(). A failing log never stops the wake.
//
// Auto brightness (core/brightness.h): while the display is on, the light
// sensor (AppExtras::light) is read every kLightSampleMs and the filtered
// level handed to IView::setBrightness(); otherwise the manual level.
//
// Device config (app/config_service.h, AppExtras::config): Wi-Fi, server,
// API key, NTP server and time zone. begin() hands it to the network
// objects (IWifi::setCredentials(), IBambuddyClient::setServer(), ...) and
// derives AppConfig::sourceId and the time zone from it. A change made
// from another thread (the serial shell) is picked up by loop(): saved to
// flash, applied without a reboot (a changed network drops the connection
// and rejoins, a changed server URL drops the data of the old one) and
// followed by an immediate refresh. A refresh or connection test the user
// asks for (ViewAction::RefreshNow / RetryConnection) first applies a change
// made in the same pass (the GUI's setup wizard and settings pages), so it
// tests the new values. Wi-Fi scans the shell or the GUI asks for run
// here too. Without Wi-Fi, server URL or API key the device is "not
// configured": no join is attempted (WifiResult::NotConfigured on the
// connection screen), no server alert is raised, wakes stay cheap.
//
// Phone setup (app/phone_setup.h, AppExtras::phone): ViewAction::PhoneSetup
// joins the configured Wi-Fi if needed (also while the config is still
// incomplete: the setup wizard's server and key steps) and starts the
// server; loop() polls it every pass. While it runs the device stays awake
// (it counts as input); it is stopped before sleep.
//
// Tones (app/tone_router.h): every beep goes to the output chosen in the
// settings (buzzer, or AppExtras::speaker at the set volume). The test tone
// (ViewAction::TestTone) plays once on it even in quiet hours or with tones
// off (the user asked for it), but not over an alert that is beeping.

#include <stdint.h>

#include "app/config_service.h"
#include "app/phone_setup.h"
#include "app/tone_router.h"
#include "app/view.h"
#include "config.h"
#include "core/alerts.h"
#include "core/battery_estimate.h"
#include "core/brightness.h"
#include "core/charge_rate.h"
#include "core/model.h"
#include "core/power_source.h"
#include "core/rtc_rate.h"
#include "core/scheduler.h"
#include "core/settings.h"
#include "core/time_util.h"
#include "net/bambuddy_client.h"
#include "net/ota_updater.h"
#include "platform/flash_log.h"
#include "platform/persist.h"
#include "platform/platform.h"
#include "platform/power_log.h"
#include "platform/touch.h"
#include "platform/wifi_join.h"

namespace pocket {

/// Everything that survives sleep / reset. Trivially copyable; stored with
/// magic/version/CRC (platform/persist.h). Bump kPersistentStateVersion
/// whenever the layout of this struct or anything inside it changes.
struct PersistentState {
  AlertState alerts;
  AlertLog log;
  PollSnapshot lastGoodPoll;      ///< last poll with outcome Ok
  int64_t lastSuccessEpoch = 0;   ///< epoch of lastGoodPoll (0 = never)
  WakePlan nextWake;
  DeviceCounters counters;
  int32_t clockCorrectionSec = 0;
  uint8_t viewPage = 0;
  uint8_t watchdogStreak = 0;
  /// Motion wakes in a row without a touch (core/motion.h).
  uint8_t motionStreak = 0;
  uint32_t sourceId = 0;          ///< AppConfig::sourceId of the build that wrote this
  WifiCache wifi;                 ///< AP of the last Wi-Fi join (fast reconnect)
  Settings settings;              ///< copy of the flash settings (valid if settingsValid)
  bool settingsValid = false;
  BatteryEstimate battery;        ///< learned consumption (battery countdown)
  RtcRate rtc;                    ///< learned RTC rate
  SocTrend socTrend;              ///< charge rate of a gauge that reports none (MAX17043)
  int64_t lastSyncEpoch = 0;      ///< SNTP time set at the last sync (0 = none)
  /// RTC calibration window summed over consecutive syncs (RTC ticks and
  /// real seconds), learned once both reach RtcRateConfig::minWindowSec.
  int32_t rtcWindowTicks = 0;
  int32_t rtcWindowReal = 0;
  int64_t learnedSavedEpoch = 0;  ///< last copy of the learned values to flash
  bool flashFailed = false;       ///< the last flash load / save failed (info page)
  bool settingsUnsaved = false;   ///< settings changed but not yet in flash
  uint8_t settingsSaveFails = 0;  ///< failed saves of that change (across wakes)
  int64_t otaCheckEpoch = 0;      ///< last daily update check on external power (0 = never)
  char otaAnnounced[kOtaVersionLen] = {};  ///< newer firmware found by it ("" = none)
};

constexpr uint16_t kPersistentStateVersion = 11;

/// Learned values as copied to flash (survive a power loss).
struct LearnedValues {
  BatteryEstimate battery;
  RtcRate rtc;
};

constexpr uint16_t kLearnedVersion = 1;

/// Flash layout inside AppExtras::flash: two record stores of two sectors
/// each (settings, learned values), slots of 64 bytes.
constexpr uint8_t kFlashLogSectors = 2;
constexpr uint16_t kFlashSlotBytes = 64;
static_assert(sizeof(Settings) + sizeof(FlashSlotHeader) <= kFlashSlotBytes,
              "Settings outgrew its flash slot: every save would fail");
static_assert(sizeof(LearnedValues) + sizeof(FlashSlotHeader) <= kFlashSlotBytes,
              "LearnedValues outgrew its flash slot: every save would fail");
static_assert(kConfigFirstSector >= 2 * kFlashLogSectors,
              "the device config overlaps the settings / learned values");
/// Save attempts for one settings change, counted across wakes (every wake
/// is a boot): a broken flash is not retried on every poll.
constexpr uint8_t kMaxSettingsSaveTries = 3;
/// Watchdog resets in a row before a background wake skips the network.
constexpr uint8_t kMaxWatchdogStreak = 2;

enum class AppMode : uint8_t { Boot = 0, Interactive, Alerting, Sleeping };

const char* appModeName(AppMode m);

struct AppDeps {
  IClock& clock;
  IWifi& wifi;
  ITimeSync& timeSync;
  IBambuddyClient& client;
  IPower& power;
  IStateStore& store;
  ITouch& touch;
  IBuzzer& buzzer;
  IBattery& battery;
  IView& view;
};

/// Optional hardware / services (nullptr = not present): settings flash,
/// light sensor, firmware update, power log, speaker (alarm tones there
/// when the settings choose it, app/tone_router.h), device config (without
/// it the network objects keep what they were constructed with and the
/// device counts as configured: demo, host tests).
struct AppExtras {
  ConfigService* config = nullptr;
  INorFlash* flash = nullptr;
  IAmbientLight* light = nullptr;
  IOtaService* ota = nullptr;
  PowerLog* powerLog = nullptr;
  IBuzzer* speaker = nullptr;
  PhoneSetup* phone = nullptr;  ///< "Am Handy eingeben" (ViewAction::PhoneSetup)
};

struct AppConfig {
  AlertConfig alerts;
  SchedulerConfig scheduler;
  TimeZone timeZone;
  QuietHours quietHours;
  uint32_t interactiveRefreshSec = config::kInteractiveRefreshSec;
  bool mainsMode = config::kMainsMode;  ///< false: never enter mains mode
  uint32_t mainsRefreshSec = config::kMainsRefreshSec;
  uint32_t mainsWifiRetrySec = config::kMainsWifiRetrySec;
  uint32_t mainsNtpResyncSec = config::kMainsNtpResyncSec;
  uint32_t powerSampleMs = config::kPowerSampleMs;
  PowerSourceConfig power;
  uint32_t historyRefreshSec = config::kHistoryRefreshSec;
  uint32_t idleTimeoutSec = config::kIdleTimeoutSec;
  uint32_t alertMaxSec = config::kAlertBeepMaxSec;
  uint32_t alertRepeatSec = config::kAlertBeepRepeatSec;
  WifiJoinPolicy wifi;
  uint32_t ntpTimeoutMs = config::kNtpTimeoutMs;
  /// Settings are written to flash this long after the last edit.
  uint32_t settingsSaveDelayMs = config::kSettingsSaveDelayMs;
  /// Firmware update: no install below this charge on battery; on external
  /// power the manifest is checked this often.
  uint8_t otaMinBatteryPercent = config::kOtaMinBatteryPercent;
  uint32_t otaCheckSec = config::kOtaCheckIntervalSec;
  /// Identifies where the data comes from (demo build vs. a server URL).
  /// Backup RAM survives flashing; a record from another source is dropped.
  uint32_t sourceId = 0;
};

class App {
 public:
  App(const AppDeps& deps, const AppConfig& cfg = AppConfig{},
      const AppExtras& extras = AppExtras{});

  /// Restores persisted state and handles the current wake (blocking network
  /// I/O). Call once from setup().
  void begin();
  /// One pass of the main loop: input, buzzer, refresh and timeouts; in
  /// Sleeping mode (sleep() returned) it handles the wake.
  void loop();

  AppMode mode() const { return mode_; }
  /// Running on external power (mains mode), see the header comment.
  bool onMains() const { return mains_; }
  const PersistentState& state() const { return state_; }
  const ViewModel& model() const { return model_; }
  /// Result of restoring the persisted state in begin().
  LoadResult stateLoadResult() const { return loadResult_; }
  /// Events raised by the most recent poll.
  const AlertEventList& lastEvents() const { return events_; }
  const Settings& settings() const { return settings_; }
  /// Effective configuration (AppConfig with the settings applied).
  const AppConfig& config() const { return cfg_; }
  /// Result of reading the settings from flash (Empty if not read).
  LoadResult settingsLoadResult() const { return settingsLoad_; }
  /// Wi-Fi, server URL and API key are configured (always true without
  /// AppExtras::config).
  bool configured() const { return configured_; }

 private:
  void wake(WakeCause cause);
  /// Runs one poll cycle; returns the number of new alert events.
  /// `firstOfWake`: the scheduled poll of this wake (on mains: the first
  /// refresh of each poll interval). Only that one counts a
  /// failure towards the server alert; later refreshes count successes only.
  uint8_t runCycle(bool showSteps, bool firstOfWake);
  void connectWifi(bool showSteps);
  void syncTime();
  /// Reads the fuel gauge and USB and feeds the power-source filter.
  /// The gauge's reading, with the rate and charging measured by the app
  /// for gauges that report only the charge (core/charge_rate.h).
  BatteryInfo readBattery();
  void samplePower();
  /// Applies a changed power-source decision.
  void onPowerChange();
  /// Mains mode: display on or off by quiet hours, input and alerts.
  void applyMainsDisplay(uint32_t ms);
  void setDisplay(bool on);
  /// Redraws after the display came on: alerts first while unacknowledged.
  void showCurrent();
  bool quietNow();
  void enterInteractive();
  void enterAlerting();
  void goToSleep();
  /// Input policy for one touch sample (idle timer, wake-only first touch,
  /// beeper), then on to the view.
  void handleTouch(const TouchSample& t);
  /// Runs what the view asked for.
  void handleAction(ViewAction action);
  /// The pending queue. Its own frame (not inlined): the snapshot local
  /// must not sit under pollAll() on the main thread's stack.
  __attribute__((noinline)) void fetchQueue();
  /// Today's prints, if due (display on, clock set; see kHistoryRefreshSec).
  /// Not inlined, as fetchQueue().
  __attribute__((noinline)) void fetchHistory(bool force);
  /// Fetches the camera snapshot the view asked for and reports it.
  void runCamera();
  /// Settings from the GUI: apply, mark for saving.
  void onSettingsChanged();
  /// Copies settings_ into cfg_ and the view.
  void applySettings();
  /// Hands the device config to the network objects, the time zone and
  /// the source id. `atBoot`: before the persisted state is loaded (nothing
  /// to drop or rejoin yet).
  void applyDeviceConfig(const DeviceConfig& c, bool atBoot);
  /// applyDeviceConfig() of the stored config at boot. Not inlined: the
  /// config copy must not stay in begin()'s frame under the first wake.
  __attribute__((noinline)) void applyStoredConfig();
  /// Runs a requested Wi-Fi scan (`scans`) and saves and applies a config
  /// change made by another thread (AppExtras::config).
  void pollConfig(bool scans);
  void saveSettings();
  /// Copies the learned values to flash when due (`force`: now, e.g.
  /// before a firmware update).
  void checkpointLearned(bool force = false);
  /// Backlight level: manual setting or the light sensor.
  void updateBrightness(uint32_t ms, bool immediate);
  /// Firmware update steps (ViewAction::OtaCheck / OtaInstall).
  void runOtaCheck();
  /// ViewAction::PhoneSetup: Wi-Fi up (joined if needed), server started.
  void startPhoneSetup();
  void runOtaInstall();
  /// Battery at or above otaMinBatteryPercent, or a USB host right now, or
  /// never a battery this boot (USB powered). Samples the power first.
  bool otaPowerAllowed();
  /// On external power: checks the manifest when otaCheckSec is due.
  void dailyOtaCheck();
  /// Remembers `m` as announced if it is newer than this firmware.
  void announceOta(const OtaManifest& m);
  /// Battery countdown from the last fuel gauge reading.
  int32_t minutesLeft() const;
  void beepForEvents();
  /// Power log records (no-ops without AppExtras::powerLog).
  PowerEvent powerEvent(PowerEventType type, const BatteryInfo& b);
  void logWake();
  void logSleep(WakeReason reason, uint32_t seconds, const MotionWake& motion);
  void persist();
  void refreshModel();
  int64_t now();
  uint32_t awakeMs();

  AppDeps d_;
  ToneRouter tone_;  ///< d_.buzzer or x_.speaker, by the settings
  AppConfig base_;  ///< the constructor's config = the default settings
  AppConfig cfg_;
  AppExtras x_;
  bool configured_ = true;
  /// crc32 of the applied Wi-Fi credentials / server URL + key / NTP
  /// server / time zone (applyDeviceConfig() acts on what changed).
  uint32_t wifiHash_ = 0;
  uint32_t serverHash_ = 0;
  uint32_t ntpHash_ = 0;
  uint32_t tzHash_ = 0;
  /// The config changed: refresh at once (showing the steps if lit).
  bool configRefresh_ = false;
  char serverLabel_[72] = {};  ///< ViewModel::server ("host:port")
  Settings settings_;
  LoadResult settingsLoad_ = LoadResult::Empty;
  FlashLog settingsLog_;
  FlashLog learnedLog_;
  bool flashOk_ = false;
  bool settingsDirty_ = false;
  uint32_t settingsChangedMs_ = 0;
  bool lastExternal_ = false;    ///< last battery sample was on the cable / charging
  BrightnessFilter brightness_;
  uint32_t lastLightMs_ = 0;
  BatteryInfo lastBattery_;
  bool batterySeen_ = false;     ///< the fuel gauge answered at least once this boot
  AppMode mode_ = AppMode::Boot;
  LoadResult loadResult_ = LoadResult::Empty;
  PersistentState state_;
  PollSnapshot current_;   ///< most recent poll of this wake
  QueueSnapshot queue_;
  bool queueValid_ = false;
  AmsSnapshot ams_;        ///< AMS of current_ (not persisted)
  bool amsValid_ = false;
  HistorySnapshot history_;
  bool historyValid_ = false;
  LocalDay historyDay_;    ///< day history_ is for
  uint32_t lastHistoryMs_ = 0;  ///< last attempt (success or not)
  bool historyTried_ = false;    ///< attempted during this wake
  bool historyForce_ = false;  ///< next cycle fetches history (refresh button)
  bool ntpTried_ = false;  ///< SNTP attempted during this wake
  AlertEventList events_;
  ViewModel model_;
  bool interactiveWake_ = false;
  PowerSourceFilter powerFilter_;
  bool mains_ = false;          ///< acted-on decision of powerFilter_
  bool displayOn_ = false;
  /// A key (or an interactive wake / unplug) started the idle period at
  /// lastInputMs_; false on background wakes.
  bool inputSeen_ = false;
  /// The touch that switched the display on: ignored until the finger lifts.
  bool swallowTouch_ = false;
  bool touchForwarded_ = false;  ///< the view saw a press and no release yet
  uint32_t lastPowerSampleMs_ = 0;
  uint32_t lastNtpMs_ = 0;
  uint32_t lastScheduledPollMs_ = 0;  ///< last runCycle with firstOfWake
  uint32_t wakeStartMs_ = 0;
  uint32_t lastInputMs_ = 0;
  uint32_t lastPollMs_ = 0;
  uint32_t alertStartMs_ = 0;
  uint32_t lastBeepMs_ = 0;
  BeepPattern alertPattern_ = BeepPattern::Short;
  bool alertBeeping_ = false;
  OtaManifest otaManifest_;  ///< result of the last manual check
  /// Drain of the sleep before this wake (power log), -1 = unknown.
  int32_t lastSleepDrain_ = -1;
};

}  // namespace pocket
