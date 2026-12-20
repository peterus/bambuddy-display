#pragma once
// Input of the GUI: everything a screen needs, as plain data.
//
// The view fills a UiData from the app's ViewModel (app/ui_adapter.h) each
// time the data changes; the screens only read it. Large core structs are
// referenced, not copied: pointers may be null when there is no data yet
// (e.g. before the first successful poll).

#include <stddef.h>
#include <stdint.h>

#include "config.h"
#include "core/alerts.h"
#include "core/model.h"
#include "core/scheduler.h"
#include "core/settings.h"
#include "core/time_util.h"

namespace pocket {
namespace ui {

// --- Navigation ----------------------------------------------------------------

/// Pages of the navigation rail, in rail order.
enum class Tab : uint8_t { Overview = 0, Printer, Queue, Today, Settings, Count };

/// Where the user is: the tab and the printer shown on the Drucker tab
/// (index into the poll's printers).
struct NavState {
  Tab tab = Tab::Overview;
  uint8_t printer = 0;
};

// --- Device-level inputs ---------------------------------------------------

struct BatteryInfo {
  bool present = false;     ///< battery chassis / fuel gauge detected
  uint8_t percent = 0;      ///< state of charge 0..100
  uint16_t millivolts = 0;  ///< 0 = unknown
  bool charging = false;
  /// Change of the charge in 0.1 %/h (> 0 charging), when rateKnown
  /// (gauges without current sense, MAX17048).
  int16_t rateDeciPctPerHour = 0;
  bool rateKnown = false;
  bool external = false;    ///< on external power (mains mode)
  /// On the cable without mains mode (USB host, charging): no countdown.
  bool onCable = false;
  /// Estimated time to empty (core/battery_estimate.h), -1 = not known yet.
  int32_t minutesLeft = -1;
  uint16_t remainingMah = 0;  ///< 0 = unknown
  uint16_t fullMah = 0;       ///< 0 = unknown
};

constexpr size_t kSsidLen = 33;

struct WifiInfo {
  bool connected = false;
  int16_t rssi = 0;  ///< dBm; meaningful only when connected
  char ssid[kSsidLen] = {};
};

/// Counters for battery-life tuning (device page). They survive sleep and
/// MCU resets (not a power loss).
struct DeviceStats {
  uint32_t wakes = 0;
  uint32_t polls = 0;
  uint32_t pollFailures = 0;
  uint32_t wifiFailures = 0;    ///< Wi-Fi joins that failed
  uint32_t ntpFailures = 0;     ///< SNTP syncs that failed
  uint32_t watchdogResets = 0;  ///< hangs recovered by the watchdog
};

/// Diagnostics of the info page (Einstellungen > Info).
struct DeviceInfo {
  const char* firmware = "";
  char ip[16] = {};                 ///< "" = not connected
  const char* radioFirmware = "";   ///< "" = unknown
  /// Learned average consumption (milli-mAh per hour), 0 = not learned yet.
  uint32_t consumptionMilliMahPerHour = 0;
  /// Learned RTC rate deviation in ppm (+ = RTC slow), and whether known.
  int32_t rtcDeviationPpm = 0;
  bool rtcRateKnown = false;
  bool flashOk = false;             ///< settings flash answered
  uint32_t awakeMs = 0;             ///< time awake since this boot / wake
  uint32_t freeHeap = 0;            ///< free heap in bytes (0 = unknown)
  uint32_t largestFreeBlock = 0;    ///< largest free heap block in bytes
  uint32_t minFreeHeap = 0;         ///< lowest free heap since boot
  /// Power log: records, oldest record's epoch (0 = unknown), failed
  /// writes this boot, drain of the last sleep (milli-mAh/h, -1 = unknown).
  bool powerLog = false;            ///< the device has one
  uint32_t powerLogCount = 0;
  int64_t powerLogSinceEpoch = 0;
  uint32_t powerLogErrors = 0;
  int32_t sleepDrainMilliMahPerHour = -1;
};

// --- Connection screen -------------------------------------------------------

enum class ConnStep : uint8_t { Wifi = 0, Server, ApiKey, Data, Count };

enum class StepState : uint8_t {
  Pending = 0,  ///< not started yet
  Active,       ///< in progress
  Ok,
  Failed,
};

/// Why a connection step failed; the UI owns the German texts.
enum class ConnError : uint8_t {
  None = 0,
  WifiNotFound,     ///< SSID not visible
  WifiAuth,         ///< wrong password / association rejected
  WifiTimeout,
  WifiModule,       ///< Wi-Fi co-processor did not respond
  ServerUnreachable,
  ServerTimeout,
  HttpError,        ///< unexpected HTTP status (see httpStatus)
  KeyRejected,      ///< HTTP 401
  BadResponse,      ///< unparsable / unexpected JSON
  NotConfigured,    ///< no Wi-Fi / server / API key set on the device
};

struct ConnectionInfo {
  StepState steps[static_cast<size_t>(ConnStep::Count)] = {};
  ConnError error = ConnError::None;
  int16_t httpStatus = 0;  ///< for HttpError / KeyRejected
  /// Shown on the server step, e.g. "192.168.1.10:8000" (no secrets).
  char server[72] = {};  // host (up to 63 chars) + ":port"

  StepState& step(ConnStep s) { return steps[static_cast<size_t>(s)]; }
  StepState step(ConnStep s) const { return steps[static_cast<size_t>(s)]; }
};

// --- Camera snapshot -----------------------------------------------------------

enum class CameraState : uint8_t {
  Loading = 0,   ///< request running
  Shown,         ///< the image is on the panel (not re-rendered)
  NoCamera,      ///< printer has no camera / Bambuddy has no stream (404)
  Unauthorized,  ///< API key may not use the camera (401/403)
  Unreachable,   ///< Wi-Fi down, server unreachable or timeout
  Failed,        ///< other HTTP error, undecodable or oversized image
};

struct CameraInfo {
  CameraState state = CameraState::Loading;
  /// Short technical detail for Failed ("HTTP 500", "Bild zu groß"), or "".
  char detail[40] = {};
};

// --- Firmware update -----------------------------------------------------------

/// Where the update flow stands (mirrors net/ota_updater.h OtaPhase).
enum class OtaPhase : uint8_t {
  Idle = 0,     ///< nothing started yet (the check follows right away)
  Checking,     ///< manifest request running
  UpToDate,     ///< `version` on the server is not newer
  Available,    ///< newer `version` (`size` bytes); PRESS installs
  Downloading,  ///< `percent` of the image loaded
  Installing,   ///< verified; the device copies the image and restarts
  Failed,       ///< see `error`
};

/// Why the update failed (mirrors net/ota_updater.h OtaError); the UI owns
/// the German texts.
enum class OtaError : uint8_t {
  None = 0,
  NotConfigured,
  WifiDown,
  Unreachable,
  HttpStatus,    ///< see `httpStatus`
  BadManifest,
  BadSignature,
  TooLarge,
  SizeMismatch,
  HashMismatch,
  FlashError,
  NotStaged,
  NotBootable,
  LowBattery,
  InstallFailed,
};

constexpr size_t kOtaVersionTextLen = 16;

struct OtaInfo {
  /// An update URL is built in; if not, the page says how to set one up.
  bool configured = false;
  OtaPhase phase = OtaPhase::Idle;
  OtaError error = OtaError::None;
  int16_t httpStatus = 0;
  char version[kOtaVersionTextLen] = {};  ///< version on the server
  uint32_t size = 0;                      ///< image bytes
  uint8_t percent = 0;                    ///< Downloading: 0..100
  /// Newer version found by the background check ("" = none); shown in the
  /// settings.
  char announced[kOtaVersionTextLen] = {};
};

// --- Everything together ---------------------------------------------------

struct UiData {
  /// Current UTC time; values before 2020 count as "clock not set".
  int64_t now = 0;
  TimeZone tz;

  WifiInfo wifi;
  BatteryInfo battery;
  ConnectionInfo connection;
  DeviceStats stats;

  /// Last *successful* poll (outcome Ok), or null if there was none.
  const PollSnapshot* poll = nullptr;
  /// Pending queue from the same poll, or null if not fetched.
  const QueueSnapshot* queue = nullptr;
  /// Alert history, or null.
  const AlertLog* alerts = nullptr;
  /// AMS data of `poll` (index-aligned with its printers), or null if it
  /// was not fetched during this wake.
  const AmsSnapshot* ams = nullptr;
  /// Prints that ended today, or null if not fetched during this wake.
  const HistorySnapshot* history = nullptr;
  /// State of the camera screen.
  CameraInfo camera;

  /// UTC time of the last successful poll (0 = never).
  int64_t lastSuccessEpoch = 0;
  /// Outcome and time of the most recent poll attempt (0 = none yet).
  PollOutcome lastOutcome = PollOutcome::Ok;
  int64_t lastAttemptEpoch = 0;

  bool hasNextWake = false;
  WakePlan nextWake;

  uint32_t pollIntervalSec = config::kPollIntervalSec;

  /// Current settings (settings pages). Never null
  /// after toUiData(); defaults when the app passed none.
  const Settings* settings = nullptr;
  DeviceInfo info;
  /// Firmware update page; the running version is
  /// `info.firmware`.
  OtaInfo ota;

  bool clockValid() const { return now >= 1577836800;  /* 2020-01-01 */ }
  uint8_t printerCount() const { return poll != nullptr ? poll->printerCount : 0; }
  size_t alertCount() const { return alerts != nullptr ? alerts->size() : 0; }
  size_t unacknowledgedAlerts() const {
    return alerts != nullptr ? alerts->unacknowledgedCount() : 0;
  }
  size_t queueCount() const { return queue != nullptr ? queue->count : 0; }
  size_t historyCount() const { return history != nullptr ? history->count : 0; }
  /// AMS data of printer `i` of `poll`, or null.
  const AmsInfo* amsOf(uint8_t i) const {
    return ams != nullptr && i < printerCount() ? &ams->printers[i] : nullptr;
  }
};

}  // namespace ui
}  // namespace pocket
