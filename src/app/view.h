#pragma once
// View interface between the app state machine and the screens.
//
// The app (src/app/app.h) owns all data and decides *when* something is
// shown; an IView decides *how*. The real implementation is UiView
// (src/app/ui_view.h, drawing the src/ui/ screens); src/app/log_view.h writes
// one-line summaries to the serial port, and tests use a recording fake.
//
// Contract:
//   - All calls come from the main loop. A ViewModel reference passed in
//     stays valid for the App's lifetime (it is a member of App); its
//     contents only change between view calls, so a view may keep the
//     pointer for redraws in tick().
//   - setDisplayOn(false) must switch the backlight off AND put the panel to
//     sleep (e.g. a controller sleep-in command) — the app calls it right before deep sleep.
//     setDisplayOn(true) wakes the panel and switches the backlight on.
//   - showConnection() is called for each connection step while the user is
//     looking (button / power-on wake). Background wakes keep the display
//     off and only call show*() if an alert switches it on.
//   - showData() means "data or status changed, update the screens";
//     showAlerts() means "show the unacknowledged alerts" (new alerts, or
//     unacknowledged alerts on wake): a modal with an acknowledge button.
//   - touch() gets every touch sample the app does not consume itself (the
//     first touch on a dark display only switches it on). tick() runs the
//     GUI every loop pass while the display is on and returns the action the
//     user asked for since the last call (one per call; None if nothing).
//   - page()/restorePage() let the app persist the last viewed page across
//     sleep; the value is opaque to the app.
//   - Camera: tick() returns ViewAction::Camera after the view put up the
//     camera screen. The app then asks cameraSink() for the printer and the
//     sink that draws the JPEG, fetches the snapshot through it (blocking)
//     and reports the outcome with showCamera().
//   - Settings: the view shows ViewModel::settings and reports a change as
//     ViewAction::EditSetting (details via settingEdit()), a new touch
//     calibration as ViewAction::SaveCalibration (calibration()), or
//     ViewAction::FactoryReset (after its own confirmation dialog); the app
//     changes, applies and stores them. applySettings() hands the
//     display-related settings (rotation, start page) to the view; call it
//     before restorePage() so the start page applies. setBrightness() sets
//     the backlight level (percent).
//   - Firmware update: the update page returns ViewAction::OtaCheck when it
//     opens and ViewAction::OtaInstall on its install button. The app runs
//     the step (blocking) and reports every state change with showOta()
//     (ViewModel::ota).
//   - ViewAction::Acknowledge: the user acknowledged the alerts (the app
//     acknowledges all of them and calls showData()).

#include <stdint.h>

#include "core/alerts.h"
#include "core/model.h"
#include "core/scheduler.h"
#include "core/time_util.h"
#include "net/bambuddy_client.h"
#include "net/ota_updater.h"
#include "core/settings.h"
#include "platform/platform.h"
#include "platform/touch.h"
#include "platform/wifi_join.h"

namespace pocket {

/// State of one step on the connection screen.
enum class StepState : uint8_t { Pending = 0, Running, Ok, Failed, Skipped };

const char* stepStateName(StepState s);

/// Connection screen: Wi-Fi -> server -> API key -> data.
struct ConnectionView {
  StepState wifi = StepState::Pending;
  StepState server = StepState::Pending;
  StepState apiKey = StepState::Pending;
  StepState data = StepState::Pending;
  WifiResult wifiResult = WifiResult::Connected;  ///< reason when wifi == Failed
  /// Outcome of the poll (reason when server/apiKey/data == Failed).
  PollOutcome outcome = PollOutcome::Ok;
  const char* ssid = "";
  int16_t rssi = 0;
  bool timeSynced = false;  ///< SNTP succeeded on this connection
  /// Diagnostics of the last Wi-Fi join (platform/wifi_join.h).
  WifiJoinPath wifiJoinPath = WifiJoinPath::None;
  uint8_t wifiAttempts = 0;
  uint32_t wifiJoinMs = 0;
};

/// Counters for the device/status page (persisted across sleep).
struct DeviceCounters {
  uint32_t wakes = 0;           ///< every boot / wake
  uint32_t timerWakes = 0;
  uint32_t buttonWakes = 0;
  uint32_t motionWakes = 0;
  uint32_t watchdogResets = 0;
  uint32_t polls = 0;
  uint32_t pollFailures = 0;    ///< polls with outcome != Ok
  uint32_t wifiFailures = 0;
  uint32_t ntpFailures = 0;
};

struct DeviceStatus {
  BatteryInfo battery;
  bool mains = false;            ///< on external power (mains mode)
  int16_t rssi = 0;              ///< last known Wi-Fi RSSI (dBm, 0 = unknown)
  WakeCause wakeCause = WakeCause::PowerOn;
  WakePlan nextWake;             ///< planned at the last sleep
  DeviceCounters counters;
  uint32_t awakeMs = 0;          ///< time awake since this boot / wake
  /// RTC minus SNTP time at the last sync (s); drift diagnostics.
  int32_t clockCorrectionSec = 0;
  const char* firmware = "";
  /// Estimated time to empty in minutes (-1 = unknown).
  int32_t minutesLeft = -1;
  /// Last battery sample was on the cable (charging, current flowing in or
  /// a USB host), also with mains mode off: no countdown.
  bool onCable = false;
  char ip[16] = {};                ///< "" = not connected
  const char* radioFirmware = "";
  uint32_t consumptionMilliMahPerHour = 0;  ///< learned, 0 = unknown
  int32_t rtcDeviationPpm = 0;     ///< learned RTC rate (+ = slow)
  bool rtcRateKnown = false;
  bool flashOk = false;            ///< settings flash available
  /// Power log (platform/power_log.h): records, epoch of the oldest (0 =
  /// unknown), failed writes this boot, drain of the last sleep in
  /// milli-mAh per hour (-1 = unknown).
  bool powerLog = false;           ///< AppExtras::powerLog present
  uint32_t powerLogCount = 0;
  uint32_t powerLogSinceEpoch = 0;
  uint32_t powerLogErrors = 0;
  int32_t sleepDrainMilliMahPerHour = -1;
};

/// Everything a screen may show. Owned by App; see the contract above.
struct ViewModel {
  int64_t nowEpoch = 0;            ///< UTC; 0 = clock unknown
  /// Last successful poll (valid when hasData). Printers whose status
  /// failed have PrinterStatus::available == false.
  const PollSnapshot* poll = nullptr;
  bool hasData = false;
  int64_t lastSuccessEpoch = 0;    ///< 0 = never
  bool stale = true;               ///< see core isStale()
  PollOutcome lastOutcome = PollOutcome::Ok;  ///< most recent poll, may be newer than `poll`
  int64_t lastAttemptEpoch = 0;    ///< time of that poll this wake (0 = none yet)
  const QueueSnapshot* queue = nullptr;
  bool queueValid = false;         ///< queue fetched successfully this wake
  /// AMS data of `poll`'s printers (index-aligned); valid when amsValid,
  /// i.e. fetched with the last poll of this wake (not persisted).
  const AmsSnapshot* ams = nullptr;
  bool amsValid = false;
  /// Prints that ended today (local); valid when historyValid (fetched
  /// successfully during this wake).
  const HistorySnapshot* history = nullptr;
  bool historyValid = false;
  int64_t historyDayEnd = 0;       ///< end of the day `history` is for (UTC)
  const AlertLog* alerts = nullptr;
  ConnectionView connection;
  DeviceStatus device;
  const Settings* settings = nullptr;  ///< current settings (null = defaults)
  /// Firmware update flow (settings menu "Firmware-Update").
  OtaStatus ota;
  bool otaConfigured = false;  ///< an update URL (and key / opt-in) is built in
  /// Server label of the device config ("host:port", no secrets); null =
  /// UiContext::server.
  const char* server = nullptr;
  /// Time zone of the device config; null = UiContext::tz.
  const TimeZone* tz = nullptr;
};

/// What the view asks the app to do after an input.
enum class ViewAction : uint8_t {
  None = 0,
  RefreshNow,       ///< poll again now
  RetryConnection,  ///< poll again now, showing each connection step
  Camera,           ///< fetch the camera snapshot (see cameraSink())
  EditSetting,      ///< change a setting, see IView::settingEdit()
  FactoryReset,     ///< restore the default settings
  OtaCheck,         ///< look for a firmware update (view shows ViewModel::ota)
  OtaInstall,       ///< install the update found (only in OtaPhase::Available)
  Acknowledge,      ///< acknowledge all alerts
  SaveCalibration,  ///< store IView::calibration() as the touch calibration
  TestTone,         ///< play a tone on the chosen output (settings "Testton")
  PhoneSetup,       ///< start "Am Handy eingeben" (AppExtras::phone), joining Wi-Fi first
};

class IView {
 public:
  virtual ~IView() = default;
  virtual void setDisplayOn(bool on) = 0;
  virtual void showConnection(const ViewModel& m) = 0;
  virtual void showData(const ViewModel& m) = 0;
  virtual void showAlerts(const ViewModel& m) = 0;
  /// One touch sample (display on, not swallowed by the app).
  virtual void touch(const TouchSample& /*s*/) {}
  /// Every loop pass while the display is on: runs the GUI (input,
  /// animations, clock). Returns the next action the user asked for.
  virtual ViewAction tick(const ViewModel& /*m*/) { return ViewAction::None; }
  virtual uint8_t page() const = 0;
  virtual void restorePage(uint8_t page) = 0;
  /// The sink that draws a requested camera snapshot, and the printer it is
  /// for; null if no snapshot is wanted (any more).
  virtual ISnapshotSink* cameraSink(int32_t& /*printerId*/) { return nullptr; }
  /// Outcome of the snapshot request started after ViewAction::Camera.
  virtual void showCamera(const FetchResult& /*result*/, const ViewModel& /*m*/) {}
  /// Details of the last EditSetting returned by tick().
  virtual SettingEdit settingEdit() const { return SettingEdit{}; }
  /// Calibration measured on the calibration page (SaveCalibration).
  virtual TouchCalibration calibration() const { return TouchCalibration{}; }
  virtual void applySettings(const Settings& /*s*/) {}
  /// Backlight level in percent (1..100) for whenever the display is on.
  virtual void setBrightness(uint8_t /*percent*/) {}
  /// ViewModel::ota changed (check result, download progress, installing).
  /// Must draw synchronously: before the install the app does not return
  /// to the loop.
  virtual void showOta(const ViewModel& /*m*/) {}
};

}  // namespace pocket
