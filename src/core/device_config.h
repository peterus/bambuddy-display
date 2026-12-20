#pragma once
// Device configuration: what ties the device to one network and one
// Bambuddy server (Wi-Fi, server URL, API key) and the place it runs in
// (NTP server, time zone). Set on the device (serial shell `pocket config`,
// later the GUI wizard), stored in flash (app/config_service.h); no
// rebuild needed. include/secrets.h, if present, only seeds an empty store
// (docs/zephyr.md "Device configuration").
//
// The user-facing behaviour (intervals, alerts, display) stays in the
// settings (core/settings.h). The time zone belongs here, not there: it is
// a string (the IANA name, sent to Bambuddy) plus the offset rule, set once
// per installation like the network, while settings are small integers
// picked from option lists.
//
// Every value is edited through a key/value API (setConfigValue(),
// configValue()) that validates it; a stored record is checked field by
// field on load (sanitizeConfig()). Secrets (Wi-Fi password, API key) are
// masked by configValue(masked = true) and must never be logged in clear
// text.
//
// Bump kDeviceConfigVersion whenever the layout of DeviceConfig changes and
// add a migration that reads the old record (app/config_service.cpp).

#include <stddef.h>
#include <stdint.h>

#include "config.h"

namespace pocket {

/// Field limits (characters, without the terminating NUL).
constexpr size_t kWifiSsidMax = 32;      ///< IEEE 802.11 SSID: up to 32 bytes
constexpr size_t kWifiPasswordMax = 64;  ///< WPA2: 8..63 characters or 64 hex digits
constexpr size_t kServerUrlMax = 127;
constexpr size_t kApiKeyMax = 128;       ///< = kMaxApiKeyLen (net/bambuddy_http_client.h)
constexpr size_t kNtpServerMax = 63;
constexpr size_t kTimeZoneNameMax = 47;
/// time.utc_offset range in minutes (UTC-12:00 .. UTC+14:00, 15-minute steps).
constexpr int16_t kUtcOffsetMinMin = -12 * 60;
constexpr int16_t kUtcOffsetMinMax = 14 * 60;

/// Stored as one flash record: trivially copyable, every string NUL
/// terminated within its array. The layout is the same on every target.
struct DeviceConfig {
  char wifiSsid[kWifiSsidMax + 1] = {};
  char wifiPassword[kWifiPasswordMax + 1] = {};
  char serverUrl[kServerUrlMax + 1] = {};
  char apiKey[kApiKeyMax + 1] = {};
  char ntpServer[kNtpServerMax + 1] = {};
  char timeZone[kTimeZoneNameMax + 1] = {};  ///< IANA name, sent to Bambuddy
  int16_t utcOffsetMin = config::kUtcOffsetMin;  ///< standard time
  bool euDst = config::kUseEuDst;
};

constexpr uint16_t kDeviceConfigVersion = 1;

/// Empty network and server, NTP server and time zone from include/config.h.
DeviceConfig defaultDeviceConfig();
/// The same in place (no temporary copy on a small stack).
void setDefaults(DeviceConfig& c);

/// Wi-Fi, a valid server URL and an API key are set: the app may go online.
bool configComplete(const DeviceConfig& c);

/// Identifies the data source (crc32 of the server URL): data in backup RAM
/// of another source is dropped (AppConfig::sourceId).
uint32_t configSourceId(const DeviceConfig& c);

/// Terminates every string and replaces every invalid field with its
/// default (a corrupted or foreign record never reaches the network code).
/// Returns true if anything was changed.
bool sanitizeConfig(DeviceConfig& c);

enum class ConfigKey : uint8_t {
  WifiSsid = 0,
  WifiPassword,
  ServerUrl,
  ApiKey,
  NtpServer,
  TimeZone,
  UtcOffset,
  EuDst,
  Count
};

constexpr size_t kConfigKeyCount = static_cast<size_t>(ConfigKey::Count);

/// "wifi.ssid", "wifi.password", "bambuddy.url", "bambuddy.api_key",
/// "time.ntp_server", "time.zone", "time.utc_offset", "time.eu_dst".
const char* configKeyName(ConfigKey k);
/// One line of help for the shell (English).
const char* configKeyHelp(ConfigKey k);
/// The value is a secret: masked by configValue(), never echoed or logged.
bool configKeySecret(ConfigKey k);
/// Looks a key up by name; false if unknown.
bool findConfigKey(const char* name, ConfigKey& out);

enum class ConfigError : uint8_t {
  Ok = 0,
  UnknownKey,
  TooLong,
  TooShort,    ///< e.g. a WPA2 password under 8 characters
  BadChars,    ///< control characters, spaces where none are allowed, ...
  BadUrl,      ///< not "http://host[:port][/prefix]"
  BadNumber,   ///< not an integer / not on/off
  OutOfRange,
  StoreFailed, ///< valid, but could not be written to flash
};

/// Short English text for the shell ("value too long", ...).
const char* configErrorText(ConfigError e);

/// Validates `value` for `k` and stores it in `c` (unchanged on error).
/// An empty string clears Wi-Fi, URL, API key and NTP server. Setting
/// time.zone to a known name (findTimeZonePreset()) also sets its offset
/// and DST rule.
ConfigError setConfigValue(DeviceConfig& c, ConfigKey k, const char* value);

/// Writes the value of `k` to `buf` (always terminated). Masked secrets:
/// the password as "********", the API key as its prefix up to '_' and the
/// last 4 characters ("bb_...1234", "********" if short); an unset secret
/// stays "".
void configValue(const DeviceConfig& c, ConfigKey k, bool masked, char* buf, size_t size);

/// Masks an API key as configValue() does.
void maskApiKey(const char* key, char* buf, size_t size);

/// A built-in time zone: IANA name, standard offset and the EU DST rule.
struct TimeZonePreset {
  const char* name;
  int16_t utcOffsetMin;
  bool euDst;
};

/// The built-in zones (Europe and UTC; others: time.zone plus
/// time.utc_offset / time.eu_dst).
const TimeZonePreset* timeZonePresets(size_t& count);
const TimeZonePreset* findTimeZonePreset(const char* name);

}  // namespace pocket
