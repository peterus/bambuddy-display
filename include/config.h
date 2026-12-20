#pragma once
// Compile-time tunables. The values marked [setting] are only the defaults
// of the on-device settings menu (core/settings.h, stored in flash); the
// rest needs a rebuild. Wi-Fi, Bambuddy URL, API key, NTP server and time
// zone are the device config (core/device_config.h), set on the device;
// include/secrets.h only seeds it on a developer's build.

#include <stdint.h>

namespace pocket {
namespace config {

// --- Polling / wake --------------------------------------------------------

/// [setting] Background poll interval while the display is off (5/10/15/30/60 min).
constexpr uint32_t kPollIntervalSec = 15 * 60;
/// Refresh interval while the user is looking at the display.
constexpr uint32_t kInteractiveRefreshSec = 30;
/// Today's prints ("Heute" page) are fetched only while the display is on,
/// at most this often (and on PRESS / a new day).
constexpr uint32_t kHistoryRefreshSec = 5 * 60;
/// [setting] Display off (and back to sleep) after this much idle time.
constexpr uint32_t kIdleTimeoutSec = 30;
/// Never schedule a wake closer than this (protects against wake storms).
constexpr uint32_t kMinSleepSec = 60;

// --- Mains mode (external power, core/power_source.h) ------------------------

/// [setting] Detect external power and stay awake on it. false: always the battery
/// rules (e.g. to measure the sleep current with a USB power meter).
constexpr bool kMainsMode = true;
/// [setting] Refresh interval on external power (the device never sleeps there).
constexpr uint32_t kMainsRefreshSec = 30;
/// On external power, wait this long before the next refresh after a failed
/// Wi-Fi join or an unreachable server (a join blocks for up to ~24 s, an
/// HTTP timeout kHttpTimeoutMs; keys wait meanwhile).
constexpr uint32_t kMainsWifiRetrySec = 2 * 60;
/// SNTP again after this long on external power (the RTC runs from the
/// inaccurate ULP oscillator; on battery every wake syncs).
constexpr uint32_t kMainsNtpResyncSec = 60 * 60;
/// How often the fuel gauge and USB are sampled while awake.
constexpr uint32_t kPowerSampleMs = 1000;
/// A change between battery and mains must hold this long.
constexpr uint32_t kPowerDebounceMs = 5000;
/// ...or this long when the only sign of mains is a resting battery current:
/// the BQ27441 samples only every 20 s in its own SLEEP mode, so right after
/// a wake its average may still show the sleep draw. Such evidence also never
/// keeps a background wake awake (see App).
constexpr uint32_t kPowerWeakDebounceMs = 25000;
/// Average battery current (mA) at or above which the battery counts as
/// "on the cable" (full and resting, or charging)...
constexpr int16_t kMainsEnterCurrentMa = -5;
/// ...and below which it counts as discharging again once on mains.
constexpr int16_t kMainsExitCurrentMa = -20;

// --- Alerts ----------------------------------------------------------------

/// [setting] Pre-finish alert lead time: wake at ETA − this many minutes.
constexpr uint16_t kPreFinishLeadMin = 5;
/// Extra minutes accepted on the pre-finish wake (printer ETAs drift and
/// remaining_time is rounded to whole minutes).
constexpr uint16_t kPreFinishToleranceMin = 2;
/// Consecutive failed polls (unreachable / 401) before alerting.
constexpr uint8_t kServerFailureThreshold = 3;
/// Beep for at most this long per alert.
constexpr uint32_t kAlertBeepMaxSec = 2 * 60;
/// Pause between beep bursts while an alert is unacknowledged.
constexpr uint32_t kAlertBeepRepeatSec = 10;

// --- Quiet hours (local time; alerts light the display but do not beep) ----

/// [setting] Quiet hours on/off, start and end (30-minute steps).
constexpr bool kQuietHoursEnabled = true;
constexpr uint16_t kQuietStartMinute = 22 * 60;  // 22:00
constexpr uint16_t kQuietEndMinute = 7 * 60;     // 07:00
/// [setting] Alerts beep at all (off: they only light the display).
constexpr bool kBeepEnabled = true;
/// [setting] Speaker volume (percent, 10..100 in steps of 10; boards with
/// an I2S speaker only, alias speaker0).
constexpr uint8_t kSpeakerVolumePercent = 40;

// --- Time zone -------------------------------------------------------------
// Defaults of the device config (time.zone, time.utc_offset, time.eu_dst;
// core/device_config.h), set on the device.

/// Standard-time offset from UTC in minutes (Austria: CET = +60).
constexpr int16_t kUtcOffsetMin = 60;
/// Apply EU daylight-saving rules (last Sunday of March/October, 01:00 UTC).
constexpr bool kUseEuDst = true;
/// The same zone as IANA name, sent to Bambuddy where it computes calendar
/// days ("Heute" page). Must match the two values above.
constexpr const char* kTimeZoneName = "Europe/Vienna";

// --- Data freshness --------------------------------------------------------

/// Data is shown as stale when the last successful poll is older than this
/// many poll intervals.
constexpr uint8_t kStaleAfterPollIntervals = 2;

// --- Touch screen (platform/touch.h) -----------------------------------------

/// Default XPT2046 raw readings (12 bit) at the edges of the landscape
/// picture, until the panel is calibrated (Einstellungen > Anzeige > Touch
/// kalibrieren; stored in the settings). Only used by resistive controllers
/// (XPT2046-style); capacitive panels such as the CrowPanel's GT911 need none.
constexpr int16_t kTouchRawXLeft = 200;
constexpr int16_t kTouchRawXRight = 3700;
constexpr int16_t kTouchRawYTop = 240;
constexpr int16_t kTouchRawYBottom = 3800;
/// The controller's X axis runs along the screen's y axis.
constexpr bool kTouchSwapXY = false;
/// No contact for this long ends a touch (bridges resistive dropouts).
constexpr uint32_t kTouchReleaseMs = 60;

// --- Display -----------------------------------------------------------------

/// [setting] Manual backlight level (percent, 10..100 in steps of 10).
constexpr uint8_t kBacklightPercent = 100;
/// [setting] Backlight from the light sensor (core/brightness.h). Off by
/// default until the PWM backlight is verified on the device: at 100 % the
/// backlight is a plain GPIO as before.
constexpr bool kAutoBrightness = false;
/// How often the light sensor is read while the display is on.
constexpr uint32_t kLightSampleMs = 1000;

// --- Wake by motion ------------------------------------------------------------

/// [setting] Wake when the device is picked up (LIS3DH INT1, see
/// docs/power.md "Wake by motion"). Off by default until verified on the
/// device; while on, the 5-way PRESS no longer wakes (it shares EXTINT5
/// with the accelerometer's INT1).
constexpr bool kMotionWake = false;
/// Motion wakes in a row without a key press after which the detector stays
/// off until the next key press (a device carried in a bag).
constexpr uint8_t kMotionWakeMaxStreak = 4;

// --- Settings ----------------------------------------------------------------

/// Changed settings are written to flash this long after the last change
/// (and before sleep), so stepping through values costs one write.
constexpr uint32_t kSettingsSaveDelayMs = 3000;
/// Learned values (battery consumption, RTC rate) are copied from backup RAM
/// to flash at most this often, so they survive a power loss.
constexpr uint32_t kLearnedCheckpointSec = 12 * 60 * 60;

// --- Diagnostics -----------------------------------------------------------

/// Also write one-line summaries of every screen update and key press to the
/// USB serial port (115200 baud). Only visible while awake: USB is off
/// during sleep.
constexpr bool kSerialLogView = true;

// --- Network ---------------------------------------------------------------

// Wi-Fi join (platform/wifi_join.h). Every value must stay well below the
// 16 s watchdog: the driver's join call blocks without feeding it.
/// Fast reconnect on the cached channel. Off: measured on the former Wio
/// Terminal port (RTL8720 eRPC fw 2.1.3), WiFi.begin(ssid, pass, channel) is rejected within ~190 ms
/// every time, and the failed attempt would use up the retry of the full
/// join. The channel is still learned (cheap) should a firmware fix it.
constexpr bool kWifiFastJoin = false;
/// Budget of the fast reconnect on the channel of the last join. It covers
/// DHCP too, so it is not short: a slow DHCP server must not make the fast
/// attempt fail (that would drop the cache and force a full scan every
/// wake). A channel without the network fails early anyway, as soon as the
/// driver's join call returns.
constexpr uint32_t kWifiFastJoinTimeoutMs = 10000;
/// Budget of one full join (scan all channels + associate + DHCP).
constexpr uint32_t kWifiJoinTimeoutMs = 12000;
/// Join attempts per wake (2 = one retry after a timeout). A failed fast
/// attempt counts as one: with a cached channel, 2 = fast + one full join.
constexpr uint8_t kWifiJoinAttempts = 2;
/// Whole-request budget (connect + send + head + body) per HTTP request.
constexpr uint32_t kHttpTimeoutMs = 8000;
/// SNTP request timeout.
constexpr uint32_t kNtpTimeoutMs = 3000;
/// Default SNTP server of the device config (time.ntp_server).
constexpr const char* kNtpServer = "pool.ntp.org";
/// Budget of a Wi-Fi scan asked for by the shell (`pocket wifi scan`).
constexpr uint32_t kWifiScanTimeoutMs = 10000;

/// Maximum response body per endpoint. The status JSON is ~5 KB and the
/// pending-only queue a few KB; the caps leave head room for many HMS errors
/// or a long queue while bounding the time a bad server can keep us awake.
/// A Content-Length above the cap is rejected without reading the body.
constexpr uint32_t kMaxPrintersBodyBytes = 16 * 1024;
constexpr uint32_t kMaxStatusBodyBytes = 32 * 1024;
constexpr uint32_t kMaxQueueBodyBytes = 128 * 1024;
/// Today's prints (`/archives/prints`, ~1 KB per print). Requested with
/// limit kHistoryFetchLimit, so the cap is never reached on a sane server.
constexpr uint32_t kMaxHistoryBodyBytes = 64 * 1024;
/// Bambuddy returns the day's prints oldest first: on a day with more prints
/// the newest are missing; the "Heute" summary then says the list is cut.
constexpr int kHistoryFetchLimit = 40;

// Firmware update over Wi-Fi. The manifest URL is
// POCKET_OTA_URL in secrets.h.
/// Whole-request budget of the image download (~500 KB at worst). The
/// connection feeds the watchdog while it waits within this deadline.
constexpr uint32_t kOtaDownloadTimeoutMs = 180000;
/// No update on battery below this charge (unless on external power): a
/// power loss while the image is copied leaves only the USB bootloader.
constexpr uint8_t kOtaMinBatteryPercent = 30;
/// On external power the manifest is checked this often (announce only).
constexpr uint32_t kOtaCheckIntervalSec = 24 * 60 * 60;
/// Write + verify attempts per internal flash block when installing.
constexpr uint8_t kOtaBlockAttempts = 3;

// Camera (snapshot page): a stream token, then one JPEG frame.
/// Whole-request budget of the snapshot request (the token request uses
/// kHttpTimeoutMs). The TCP connection's waitForData feeds the watchdog while
/// data arrives, so this may exceed the 16 s watchdog period. 10 s was too
/// short for a P2S frame over the Wio's rpcWiFi (deadline hit halfway).
constexpr uint32_t kCameraTimeoutMs = 25000;
/// Snapshot body cap. The decoder streams straight to the panel (no JPEG
/// buffer) and stops reading after the last visible row, so the cap only
/// guards against endless bodies; kCameraTimeoutMs bounds the time. 384 KB
/// was too small for a Bambu P2S frame on the device ("Bild zu groß").
constexpr uint32_t kMaxSnapshotBodyBytes = 3 * 1024 * 1024;
/// `{"token": "…"}` of the stream-token request.
constexpr uint32_t kMaxCameraTokenBodyBytes = 1024;

}  // namespace config
}  // namespace pocket
