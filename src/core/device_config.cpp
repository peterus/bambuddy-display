#include "core/device_config.h"

#include <stdio.h>
#include <string.h>

#include <type_traits>

#include "core/model.h"
#include "net/http.h"
#include "platform/persist.h"

namespace pocket {

namespace {

struct KeyInfo {
  const char* name;
  const char* help;
  bool secret;
};

constexpr KeyInfo kKeys[kConfigKeyCount] = {
    {"wifi.ssid", "Wi-Fi network name (2.4 GHz, up to 32 bytes)", false},
    {"wifi.password", "Wi-Fi password (8..63 characters or 64 hex digits; empty: open network)",
     true},
    {"bambuddy.url", "Bambuddy base URL, e.g. http://192.168.1.10:8000 (plain http)", false},
    {"bambuddy.api_key", "Bambuddy API key (Settings > API keys, read-only suffices)", true},
    {"time.ntp_server", "SNTP server host name or IPv4 address (empty: only the second server)",
     false},
    {"time.zone", "IANA time zone sent to Bambuddy, e.g. Europe/Vienna (known zones set the offset)",
     false},
    {"time.utc_offset", "standard-time offset from UTC in minutes, -720..840 in steps of 15",
     false},
    {"time.eu_dst", "EU daylight saving rules: on/off", false},
};

constexpr TimeZonePreset kPresets[] = {
    {"UTC", 0, false},
    {"Europe/London", 0, true},
    {"Europe/Dublin", 0, true},
    {"Europe/Lisbon", 0, true},
    {"Europe/Vienna", 60, true},
    {"Europe/Berlin", 60, true},
    {"Europe/Zurich", 60, true},
    {"Europe/Paris", 60, true},
    {"Europe/Brussels", 60, true},
    {"Europe/Amsterdam", 60, true},
    {"Europe/Luxembourg", 60, true},
    {"Europe/Rome", 60, true},
    {"Europe/Madrid", 60, true},
    {"Europe/Prague", 60, true},
    {"Europe/Bratislava", 60, true},
    {"Europe/Budapest", 60, true},
    {"Europe/Ljubljana", 60, true},
    {"Europe/Zagreb", 60, true},
    {"Europe/Warsaw", 60, true},
    {"Europe/Copenhagen", 60, true},
    {"Europe/Stockholm", 60, true},
    {"Europe/Oslo", 60, true},
    {"Europe/Helsinki", 120, true},
    {"Europe/Athens", 120, true},
    {"Europe/Bucharest", 120, true},
    {"Europe/Sofia", 120, true},
    {"Europe/Riga", 120, true},
    {"Europe/Tallinn", 120, true},
    {"Europe/Vilnius", 120, true},
};

/// Length of `s`, at most `max + 1` (= too long) characters looked at.
size_t boundedLen(const char* s, size_t max) {
  size_t n = 0;
  while (n <= max && s[n] != '\0') ++n;
  return n;
}

bool isHex(char c) {
  return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

bool isAlnum(char c) {
  return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

/// SSID: any bytes but control characters (UTF-8 allowed).
ConfigError checkSsid(const char* v) {
  if (boundedLen(v, kWifiSsidMax) > kWifiSsidMax) return ConfigError::TooLong;
  for (const char* p = v; *p != '\0'; ++p) {
    const auto c = static_cast<unsigned char>(*p);
    if (c < 0x20 || c == 0x7F) return ConfigError::BadChars;
  }
  return ConfigError::Ok;
}

/// WPA2 passphrase: 8..63 printable ASCII characters, or a raw PSK of 64
/// hex digits; empty = open network.
ConfigError checkPassword(const char* v) {
  const size_t n = boundedLen(v, kWifiPasswordMax);
  if (n > kWifiPasswordMax) return ConfigError::TooLong;
  if (n == 0) return ConfigError::Ok;
  if (n < 8) return ConfigError::TooShort;
  for (size_t i = 0; i < n; ++i) {
    const auto c = static_cast<unsigned char>(v[i]);
    if (c < 0x20 || c > 0x7E) return ConfigError::BadChars;
    if (n == kWifiPasswordMax && !isHex(v[i])) return ConfigError::BadChars;
  }
  return ConfigError::Ok;
}

ConfigError checkUrl(const char* v) {
  if (boundedLen(v, kServerUrlMax) > kServerUrlMax) return ConfigError::TooLong;
  if (*v == '\0') return ConfigError::Ok;
  UrlParts parts;
  return parseBaseUrl(v, parts) ? ConfigError::Ok : ConfigError::BadUrl;
}

/// The key goes into a header: printable ASCII without spaces.
ConfigError checkApiKey(const char* v) {
  if (boundedLen(v, kApiKeyMax) > kApiKeyMax) return ConfigError::TooLong;
  if (*v == '\0') return ConfigError::Ok;
  return isHeaderSafe(v) ? ConfigError::Ok : ConfigError::BadChars;
}

/// Host name or IPv4 address: letters, digits, '-' and '.'.
ConfigError checkNtpServer(const char* v) {
  if (boundedLen(v, kNtpServerMax) > kNtpServerMax) return ConfigError::TooLong;
  for (const char* p = v; *p != '\0'; ++p) {
    if (!isAlnum(*p) && *p != '-' && *p != '.') return ConfigError::BadChars;
  }
  return ConfigError::Ok;
}

/// IANA names: letters, digits and "/_+-"; never empty (Bambuddy needs one).
ConfigError checkTimeZone(const char* v) {
  const size_t n = boundedLen(v, kTimeZoneNameMax);
  if (n > kTimeZoneNameMax) return ConfigError::TooLong;
  if (n == 0) return ConfigError::BadChars;
  for (const char* p = v; *p != '\0'; ++p) {
    if (!isAlnum(*p) && *p != '/' && *p != '_' && *p != '+' && *p != '-') {
      return ConfigError::BadChars;
    }
  }
  return ConfigError::Ok;
}

bool offsetValid(int32_t m) {
  return m >= kUtcOffsetMinMin && m <= kUtcOffsetMinMax && m % 15 == 0;
}

ConfigError parseOffset(const char* v, int16_t& out) {
  const char* p = v;
  bool neg = false;
  if (*p == '+' || *p == '-') neg = *p++ == '-';
  if (*p == '\0') return ConfigError::BadNumber;
  int32_t n = 0;
  for (; *p != '\0'; ++p) {
    if (*p < '0' || *p > '9') return ConfigError::BadNumber;
    n = n * 10 + (*p - '0');
    if (n > 100000) return ConfigError::BadNumber;
  }
  if (neg) n = -n;
  if (!offsetValid(n)) return ConfigError::OutOfRange;
  out = static_cast<int16_t>(n);
  return ConfigError::Ok;
}

bool equalsCi(const char* a, const char* b) {
  for (; *a != '\0' && *b != '\0'; ++a, ++b) {
    char x = *a;
    char y = *b;
    if (x >= 'A' && x <= 'Z') x = static_cast<char>(x - 'A' + 'a');
    if (y >= 'A' && y <= 'Z') y = static_cast<char>(y - 'A' + 'a');
    if (x != y) return false;
  }
  return *a == *b;
}

ConfigError parseBool(const char* v, bool& out) {
  const char* on[] = {"1", "on", "true", "yes"};
  const char* off[] = {"0", "off", "false", "no"};
  for (const char* s : on) {
    if (equalsCi(v, s)) {
      out = true;
      return ConfigError::Ok;
    }
  }
  for (const char* s : off) {
    if (equalsCi(v, s)) {
      out = false;
      return ConfigError::Ok;
    }
  }
  return ConfigError::BadNumber;
}

/// Terminates `field` and resets it to `def` if `check` rejects it.
template <size_t N>
bool repair(char (&field)[N], ConfigError (*check)(const char*), const char* def) {
  bool changed = false;
  if (field[N - 1] != '\0') {
    field[N - 1] = '\0';
    changed = true;
  }
  if (check(field) != ConfigError::Ok) {
    copyString(field, def);
    changed = true;
  }
  return changed;
}

void put(char* buf, size_t size, const char* s) {
  if (size == 0) return;
  snprintf(buf, size, "%s", s);
}

}  // namespace

void setDefaults(DeviceConfig& c) {
  // In place: `c = DeviceConfig{}` builds a temporary (a 512-byte frame on
  // the shell's small stack). Trivially copyable, so zeroing is a valid
  // start; the non-zero member defaults follow.
  static_assert(std::is_trivially_copyable<DeviceConfig>::value, "flash record");
  memset(static_cast<void*>(&c), 0, sizeof c);
  c.utcOffsetMin = config::kUtcOffsetMin;
  c.euDst = config::kUseEuDst;
  copyString(c.ntpServer, config::kNtpServer);
  copyString(c.timeZone, config::kTimeZoneName);
}

DeviceConfig defaultDeviceConfig() {
  DeviceConfig c;
  setDefaults(c);
  return c;
}

bool configComplete(const DeviceConfig& c) {
  return c.wifiSsid[0] != '\0' && c.serverUrl[0] != '\0' && c.apiKey[0] != '\0' &&
         checkUrl(c.serverUrl) == ConfigError::Ok && checkApiKey(c.apiKey) == ConfigError::Ok;
}

uint32_t configSourceId(const DeviceConfig& c) {
  return crc32(c.serverUrl, boundedLen(c.serverUrl, kServerUrlMax));
}

bool sanitizeConfig(DeviceConfig& c) {
  const DeviceConfig d = defaultDeviceConfig();
  bool changed = false;
  changed |= repair(c.wifiSsid, checkSsid, d.wifiSsid);
  changed |= repair(c.wifiPassword, checkPassword, d.wifiPassword);
  changed |= repair(c.serverUrl, checkUrl, d.serverUrl);
  changed |= repair(c.apiKey, checkApiKey, d.apiKey);
  changed |= repair(c.ntpServer, checkNtpServer, d.ntpServer);
  changed |= repair(c.timeZone, checkTimeZone, d.timeZone);
  if (!offsetValid(c.utcOffsetMin)) {
    c.utcOffsetMin = d.utcOffsetMin;
    changed = true;
  }
  // A flash byte other than 0/1 is no valid bool: look at the raw byte.
  uint8_t dst = 0;
  memcpy(&dst, &c.euDst, 1);
  if (dst > 1) {
    c.euDst = d.euDst;
    changed = true;
  }
  return changed;
}

const char* configKeyName(ConfigKey k) {
  const auto i = static_cast<size_t>(k);
  return i < kConfigKeyCount ? kKeys[i].name : "?";
}

const char* configKeyHelp(ConfigKey k) {
  const auto i = static_cast<size_t>(k);
  return i < kConfigKeyCount ? kKeys[i].help : "";
}

bool configKeySecret(ConfigKey k) {
  const auto i = static_cast<size_t>(k);
  return i < kConfigKeyCount && kKeys[i].secret;
}

bool findConfigKey(const char* name, ConfigKey& out) {
  if (name == nullptr) return false;
  for (size_t i = 0; i < kConfigKeyCount; ++i) {
    if (strcmp(name, kKeys[i].name) == 0) {
      out = static_cast<ConfigKey>(i);
      return true;
    }
  }
  return false;
}

const char* configErrorText(ConfigError e) {
  switch (e) {
    case ConfigError::Ok:
      return "ok";
    case ConfigError::UnknownKey:
      return "unknown key";
    case ConfigError::TooLong:
      return "value too long";
    case ConfigError::TooShort:
      return "value too short";
    case ConfigError::BadChars:
      return "invalid characters";
    case ConfigError::BadUrl:
      return "not a plain http URL (http://host[:port][/prefix])";
    case ConfigError::BadNumber:
      return "not a valid number / on-off value";
    case ConfigError::OutOfRange:
      return "value out of range";
    case ConfigError::StoreFailed:
      return "could not be saved to flash";
  }
  return "?";
}

ConfigError setConfigValue(DeviceConfig& c, ConfigKey k, const char* value) {
  if (value == nullptr) return ConfigError::BadChars;
  ConfigError e = ConfigError::UnknownKey;
  switch (k) {
    case ConfigKey::WifiSsid:
      e = checkSsid(value);
      if (e == ConfigError::Ok) copyString(c.wifiSsid, value);
      break;
    case ConfigKey::WifiPassword:
      e = checkPassword(value);
      if (e == ConfigError::Ok) copyString(c.wifiPassword, value);
      break;
    case ConfigKey::ServerUrl:
      e = checkUrl(value);
      if (e == ConfigError::Ok) copyString(c.serverUrl, value);
      break;
    case ConfigKey::ApiKey:
      e = checkApiKey(value);
      if (e == ConfigError::Ok) copyString(c.apiKey, value);
      break;
    case ConfigKey::NtpServer:
      e = checkNtpServer(value);
      if (e == ConfigError::Ok) copyString(c.ntpServer, value);
      break;
    case ConfigKey::TimeZone:
      e = checkTimeZone(value);
      if (e == ConfigError::Ok) {
        copyString(c.timeZone, value);
        if (const TimeZonePreset* p = findTimeZonePreset(value)) {
          c.utcOffsetMin = p->utcOffsetMin;
          c.euDst = p->euDst;
        }
      }
      break;
    case ConfigKey::UtcOffset:
      e = parseOffset(value, c.utcOffsetMin);
      break;
    case ConfigKey::EuDst:
      e = parseBool(value, c.euDst);
      break;
    case ConfigKey::Count:
      break;
  }
  return e;
}

void maskApiKey(const char* key, char* buf, size_t size) {
  if (size == 0) return;
  const size_t n = strlen(key);
  if (n == 0) {
    buf[0] = '\0';
    return;
  }
  // The prefix ("bb_") is no secret; at least 8 characters between it and
  // the last 4 stay hidden, else nothing is shown.
  size_t prefix = 0;
  const char* us = strchr(key, '_');
  if (us != nullptr && us - key < 4) prefix = static_cast<size_t>(us - key) + 1;
  if (n < prefix + 4 + 8) {
    put(buf, size, "********");
    return;
  }
  snprintf(buf, size, "%.*s...%s", static_cast<int>(prefix), key, key + n - 4);
}

void configValue(const DeviceConfig& c, ConfigKey k, bool masked, char* buf, size_t size) {
  if (size == 0) return;
  char num[8];
  switch (k) {
    case ConfigKey::WifiSsid:
      put(buf, size, c.wifiSsid);
      break;
    case ConfigKey::WifiPassword:
      put(buf, size, masked && c.wifiPassword[0] != '\0' ? "********" : c.wifiPassword);
      break;
    case ConfigKey::ServerUrl:
      put(buf, size, c.serverUrl);
      break;
    case ConfigKey::ApiKey:
      if (masked) {
        maskApiKey(c.apiKey, buf, size);
      } else {
        put(buf, size, c.apiKey);
      }
      break;
    case ConfigKey::NtpServer:
      put(buf, size, c.ntpServer);
      break;
    case ConfigKey::TimeZone:
      put(buf, size, c.timeZone);
      break;
    case ConfigKey::UtcOffset:
      snprintf(num, sizeof num, "%d", static_cast<int>(c.utcOffsetMin));
      put(buf, size, num);
      break;
    case ConfigKey::EuDst:
      put(buf, size, c.euDst ? "on" : "off");
      break;
    case ConfigKey::Count:
      buf[0] = '\0';
      break;
  }
}

const TimeZonePreset* timeZonePresets(size_t& count) {
  count = sizeof kPresets / sizeof kPresets[0];
  return kPresets;
}

const TimeZonePreset* findTimeZonePreset(const char* name) {
  if (name == nullptr) return nullptr;
  for (const TimeZonePreset& p : kPresets) {
    if (strcmp(p.name, name) == 0) return &p;
  }
  return nullptr;
}

}  // namespace pocket
