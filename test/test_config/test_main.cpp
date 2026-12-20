// Unit tests for the device configuration (core/device_config.*) and its
// store / thread hand-over (app/config_service.*).

#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <unity.h>

#include <string>

#include "app/config_service.h"
#include "core/device_config.h"
#include "core/model.h"
#include "platform/flash_log.h"
#include "platform/persist.h"

using namespace pocket;

void setUp() {}
void tearDown() {}

namespace {

ConfigError set(DeviceConfig& c, const char* key, const char* value) {
  ConfigKey k;
  if (!findConfigKey(key, k)) return ConfigError::UnknownKey;
  return setConfigValue(c, k, value);
}

std::string get(const DeviceConfig& c, ConfigKey k, bool masked) {
  char buf[256];
  configValue(c, k, masked, buf, sizeof buf);
  return buf;
}

DeviceConfig complete() {
  DeviceConfig c = defaultDeviceConfig();
  TEST_ASSERT_EQUAL(ConfigError::Ok, set(c, "wifi.ssid", "home"));
  TEST_ASSERT_EQUAL(ConfigError::Ok, set(c, "wifi.password", "secret-pass"));
  TEST_ASSERT_EQUAL(ConfigError::Ok, set(c, "bambuddy.url", "http://192.0.2.5:8000"));
  TEST_ASSERT_EQUAL(ConfigError::Ok, set(c, "bambuddy.api_key", "bb_abcdefghijkl1234"));
  return c;
}

}  // namespace

// --- Model -------------------------------------------------------------------------

void test_defaults_are_empty_network_and_config_h_time() {
  const DeviceConfig c = defaultDeviceConfig();
  TEST_ASSERT_EQUAL_STRING("", c.wifiSsid);
  TEST_ASSERT_EQUAL_STRING("", c.wifiPassword);
  TEST_ASSERT_EQUAL_STRING("", c.serverUrl);
  TEST_ASSERT_EQUAL_STRING("", c.apiKey);
  TEST_ASSERT_EQUAL_STRING(config::kNtpServer, c.ntpServer);
  TEST_ASSERT_EQUAL_STRING(config::kTimeZoneName, c.timeZone);
  TEST_ASSERT_EQUAL_INT16(config::kUtcOffsetMin, c.utcOffsetMin);
  TEST_ASSERT_EQUAL(config::kUseEuDst, c.euDst);
  TEST_ASSERT_FALSE(configComplete(c));
  DeviceConfig d = c;
  TEST_ASSERT_FALSE(sanitizeConfig(d));
  DeviceConfig e = complete();
  setDefaults(e);
  TEST_ASSERT_EQUAL_MEMORY(&c, &e, sizeof c);
}

void test_complete_needs_ssid_url_and_key() {
  DeviceConfig c = complete();
  TEST_ASSERT_TRUE(configComplete(c));
  // An open network has no password.
  TEST_ASSERT_EQUAL(ConfigError::Ok, set(c, "wifi.password", ""));
  TEST_ASSERT_TRUE(configComplete(c));
  DeviceConfig a = c;
  set(a, "wifi.ssid", "");
  TEST_ASSERT_FALSE(configComplete(a));
  DeviceConfig b = c;
  set(b, "bambuddy.url", "");
  TEST_ASSERT_FALSE(configComplete(b));
  DeviceConfig d = c;
  set(d, "bambuddy.api_key", "");
  TEST_ASSERT_FALSE(configComplete(d));
}

void test_keys_round_trip_by_name() {
  for (size_t i = 0; i < kConfigKeyCount; ++i) {
    const ConfigKey k = static_cast<ConfigKey>(i);
    ConfigKey found = ConfigKey::Count;
    TEST_ASSERT_TRUE(findConfigKey(configKeyName(k), found));
    TEST_ASSERT_EQUAL(k, found);
    TEST_ASSERT_TRUE(strlen(configKeyHelp(k)) > 0);
  }
  ConfigKey k;
  TEST_ASSERT_FALSE(findConfigKey("wifi", k));
  TEST_ASSERT_FALSE(findConfigKey("wifi.ssid.x", k));
  TEST_ASSERT_FALSE(findConfigKey("", k));
  TEST_ASSERT_FALSE(findConfigKey(nullptr, k));
  TEST_ASSERT_EQUAL_STRING("unknown key", configErrorText(ConfigError::UnknownKey));
  TEST_ASSERT_TRUE(configKeySecret(ConfigKey::WifiPassword));
  TEST_ASSERT_TRUE(configKeySecret(ConfigKey::ApiKey));
  TEST_ASSERT_FALSE(configKeySecret(ConfigKey::WifiSsid));
  TEST_ASSERT_FALSE(configKeySecret(ConfigKey::ServerUrl));
}

void test_ssid_validation() {
  DeviceConfig c = defaultDeviceConfig();
  TEST_ASSERT_EQUAL(ConfigError::Ok, set(c, "wifi.ssid", "My Wifi 2.4"));  // spaces ok
  TEST_ASSERT_EQUAL_STRING("My Wifi 2.4", c.wifiSsid);
  TEST_ASSERT_EQUAL(ConfigError::Ok, set(c, "wifi.ssid", "Caf\xC3\xA9"));  // UTF-8
  const std::string max(kWifiSsidMax, 'a');
  TEST_ASSERT_EQUAL(ConfigError::Ok, set(c, "wifi.ssid", max.c_str()));
  TEST_ASSERT_EQUAL(ConfigError::TooLong, set(c, "wifi.ssid", (max + "a").c_str()));
  TEST_ASSERT_EQUAL_STRING(max.c_str(), c.wifiSsid);  // unchanged on error
  TEST_ASSERT_EQUAL(ConfigError::BadChars, set(c, "wifi.ssid", "a\nb"));
  TEST_ASSERT_EQUAL(ConfigError::BadChars, set(c, "wifi.ssid", "a\x7f"));
  TEST_ASSERT_EQUAL(ConfigError::BadChars, set(c, "wifi.ssid", nullptr));
}

void test_password_validation() {
  DeviceConfig c = defaultDeviceConfig();
  TEST_ASSERT_EQUAL(ConfigError::TooShort, set(c, "wifi.password", "1234567"));
  TEST_ASSERT_EQUAL(ConfigError::Ok, set(c, "wifi.password", "12345678"));
  TEST_ASSERT_EQUAL(ConfigError::Ok, set(c, "wifi.password", "pass with spaces"));
  const std::string p63(63, 'x');
  TEST_ASSERT_EQUAL(ConfigError::Ok, set(c, "wifi.password", p63.c_str()));
  // 64 characters only as a raw hex PSK.
  TEST_ASSERT_EQUAL(ConfigError::BadChars, set(c, "wifi.password", (p63 + "x").c_str()));
  const std::string hex(64, 'a');
  TEST_ASSERT_EQUAL(ConfigError::Ok, set(c, "wifi.password", hex.c_str()));
  TEST_ASSERT_EQUAL(ConfigError::TooLong, set(c, "wifi.password", (hex + "a").c_str()));
  TEST_ASSERT_EQUAL(ConfigError::BadChars, set(c, "wifi.password", "12345678\t"));
  TEST_ASSERT_EQUAL(ConfigError::BadChars, set(c, "wifi.password", "1234567\xC3\xA9"));
  TEST_ASSERT_EQUAL(ConfigError::Ok, set(c, "wifi.password", ""));
}

void test_url_validation_uses_the_client_parser() {
  DeviceConfig c = defaultDeviceConfig();
  TEST_ASSERT_EQUAL(ConfigError::Ok, set(c, "bambuddy.url", "http://bambuddy.lan"));
  TEST_ASSERT_EQUAL(ConfigError::Ok, set(c, "bambuddy.url", "http://192.0.2.5:8000/bb/"));
  TEST_ASSERT_EQUAL(ConfigError::BadUrl, set(c, "bambuddy.url", "https://192.0.2.5"));
  TEST_ASSERT_EQUAL(ConfigError::BadUrl, set(c, "bambuddy.url", "192.0.2.5:8000"));
  TEST_ASSERT_EQUAL(ConfigError::BadUrl, set(c, "bambuddy.url", "http://:80"));
  TEST_ASSERT_EQUAL(ConfigError::BadUrl, set(c, "bambuddy.url", "http://a b"));
  TEST_ASSERT_EQUAL(ConfigError::BadUrl, set(c, "bambuddy.url", "http://h:99999"));
  const std::string longUrl = "http://h/" + std::string(kServerUrlMax, 'p');
  TEST_ASSERT_EQUAL(ConfigError::TooLong, set(c, "bambuddy.url", longUrl.c_str()));
  TEST_ASSERT_EQUAL_STRING("http://192.0.2.5:8000/bb/", c.serverUrl);
}

void test_api_key_validation() {
  DeviceConfig c = defaultDeviceConfig();
  TEST_ASSERT_EQUAL(ConfigError::Ok, set(c, "bambuddy.api_key", "bb_x"));
  TEST_ASSERT_EQUAL(ConfigError::BadChars, set(c, "bambuddy.api_key", "bb x"));
  TEST_ASSERT_EQUAL(ConfigError::BadChars, set(c, "bambuddy.api_key", "bb\r\nX-Evil: 1"));
  const std::string max(kApiKeyMax, 'k');
  TEST_ASSERT_EQUAL(ConfigError::Ok, set(c, "bambuddy.api_key", max.c_str()));
  TEST_ASSERT_EQUAL(ConfigError::TooLong, set(c, "bambuddy.api_key", (max + "k").c_str()));
}

void test_ntp_server_validation() {
  DeviceConfig c = defaultDeviceConfig();
  TEST_ASSERT_EQUAL(ConfigError::Ok, set(c, "time.ntp_server", "192.0.2.1"));
  TEST_ASSERT_EQUAL(ConfigError::Ok, set(c, "time.ntp_server", "ntp-1.example.org"));
  TEST_ASSERT_EQUAL(ConfigError::BadChars, set(c, "time.ntp_server", "ntp_1.example"));
  TEST_ASSERT_EQUAL(ConfigError::BadChars, set(c, "time.ntp_server", "a b"));
  const std::string max(kNtpServerMax, 'n');
  TEST_ASSERT_EQUAL(ConfigError::Ok, set(c, "time.ntp_server", max.c_str()));
  TEST_ASSERT_EQUAL(ConfigError::TooLong, set(c, "time.ntp_server", (max + "n").c_str()));
  // Empty: only the second server (Kconfig) is asked.
  TEST_ASSERT_EQUAL(ConfigError::Ok, set(c, "time.ntp_server", ""));
  TEST_ASSERT_EQUAL_STRING("", c.ntpServer);
}

void test_time_zone_presets_set_offset_and_dst() {
  DeviceConfig c = defaultDeviceConfig();
  TEST_ASSERT_EQUAL(ConfigError::Ok, set(c, "time.zone", "Europe/London"));
  TEST_ASSERT_EQUAL_STRING("Europe/London", c.timeZone);
  TEST_ASSERT_EQUAL_INT16(0, c.utcOffsetMin);
  TEST_ASSERT_TRUE(c.euDst);
  TEST_ASSERT_EQUAL(ConfigError::Ok, set(c, "time.zone", "Europe/Helsinki"));
  TEST_ASSERT_EQUAL_INT16(120, c.utcOffsetMin);
  TEST_ASSERT_EQUAL(ConfigError::Ok, set(c, "time.zone", "UTC"));
  TEST_ASSERT_EQUAL_INT16(0, c.utcOffsetMin);
  TEST_ASSERT_FALSE(c.euDst);
  size_t n = 0;
  const TimeZonePreset* p = timeZonePresets(n);
  TEST_ASSERT_TRUE(n >= 3);
  for (size_t i = 0; i < n; ++i) {
    TEST_ASSERT_EQUAL_PTR(&p[i], findTimeZonePreset(p[i].name));
    TEST_ASSERT_TRUE(strlen(p[i].name) <= kTimeZoneNameMax);
  }
  TEST_ASSERT_NULL(findTimeZonePreset("Mars/Olympus"));
  TEST_ASSERT_NULL(findTimeZonePreset(nullptr));
}

void test_other_time_zone_keeps_offset_until_set() {
  DeviceConfig c = defaultDeviceConfig();
  TEST_ASSERT_EQUAL(ConfigError::Ok, set(c, "time.zone", "America/New_York"));
  TEST_ASSERT_EQUAL_INT16(config::kUtcOffsetMin, c.utcOffsetMin);
  TEST_ASSERT_EQUAL(ConfigError::Ok, set(c, "time.utc_offset", "-300"));
  TEST_ASSERT_EQUAL(ConfigError::Ok, set(c, "time.eu_dst", "off"));
  TEST_ASSERT_EQUAL_INT16(-300, c.utcOffsetMin);
  TEST_ASSERT_FALSE(c.euDst);
  TEST_ASSERT_EQUAL(ConfigError::Ok, set(c, "time.zone", "Etc/GMT+5"));
  TEST_ASSERT_EQUAL(ConfigError::BadChars, set(c, "time.zone", "Europe/Vienna;rm"));
  TEST_ASSERT_EQUAL(ConfigError::BadChars, set(c, "time.zone", ""));
  const std::string max(kTimeZoneNameMax, 'z');
  TEST_ASSERT_EQUAL(ConfigError::TooLong, set(c, "time.zone", (max + "z").c_str()));
}

void test_utc_offset_and_dst_parsing() {
  DeviceConfig c = defaultDeviceConfig();
  TEST_ASSERT_EQUAL(ConfigError::Ok, set(c, "time.utc_offset", "330"));  // India
  TEST_ASSERT_EQUAL_INT16(330, c.utcOffsetMin);
  TEST_ASSERT_EQUAL(ConfigError::Ok, set(c, "time.utc_offset", "+345"));  // Nepal
  TEST_ASSERT_EQUAL(ConfigError::Ok, set(c, "time.utc_offset", "-720"));
  TEST_ASSERT_EQUAL(ConfigError::Ok, set(c, "time.utc_offset", "840"));
  TEST_ASSERT_EQUAL(ConfigError::OutOfRange, set(c, "time.utc_offset", "845"));
  TEST_ASSERT_EQUAL(ConfigError::OutOfRange, set(c, "time.utc_offset", "-735"));
  TEST_ASSERT_EQUAL(ConfigError::OutOfRange, set(c, "time.utc_offset", "61"));  // 15-min steps
  TEST_ASSERT_EQUAL(ConfigError::BadNumber, set(c, "time.utc_offset", "60m"));
  TEST_ASSERT_EQUAL(ConfigError::BadNumber, set(c, "time.utc_offset", ""));
  TEST_ASSERT_EQUAL(ConfigError::BadNumber, set(c, "time.utc_offset", "-"));
  TEST_ASSERT_EQUAL(ConfigError::BadNumber, set(c, "time.utc_offset", "99999999999"));
  TEST_ASSERT_EQUAL_INT16(840, c.utcOffsetMin);
  const char* on[] = {"1", "on", "ON", "true", "yes"};
  const char* off[] = {"0", "off", "false", "No"};
  for (const char* v : on) {
    c.euDst = false;
    TEST_ASSERT_EQUAL(ConfigError::Ok, set(c, "time.eu_dst", v));
    TEST_ASSERT_TRUE(c.euDst);
  }
  for (const char* v : off) {
    c.euDst = true;
    TEST_ASSERT_EQUAL(ConfigError::Ok, set(c, "time.eu_dst", v));
    TEST_ASSERT_FALSE(c.euDst);
  }
  TEST_ASSERT_EQUAL(ConfigError::BadNumber, set(c, "time.eu_dst", "maybe"));
  TEST_ASSERT_EQUAL_STRING("off", get(c, ConfigKey::EuDst, false).c_str());
  TEST_ASSERT_EQUAL_STRING("840", get(c, ConfigKey::UtcOffset, false).c_str());
}

void test_masking_hides_secrets() {
  DeviceConfig c = complete();
  TEST_ASSERT_EQUAL_STRING("********", get(c, ConfigKey::WifiPassword, true).c_str());
  TEST_ASSERT_EQUAL_STRING("secret-pass", get(c, ConfigKey::WifiPassword, false).c_str());
  TEST_ASSERT_EQUAL_STRING("bb_...1234", get(c, ConfigKey::ApiKey, true).c_str());
  TEST_ASSERT_EQUAL_STRING("bb_abcdefghijkl1234", get(c, ConfigKey::ApiKey, false).c_str());
  // Not secret: shown as is.
  TEST_ASSERT_EQUAL_STRING("home", get(c, ConfigKey::WifiSsid, true).c_str());
  TEST_ASSERT_EQUAL_STRING("http://192.0.2.5:8000", get(c, ConfigKey::ServerUrl, true).c_str());
  // A short key shows nothing of itself; no prefix without '_' near the start.
  set(c, "bambuddy.api_key", "bb_short");
  TEST_ASSERT_EQUAL_STRING("********", get(c, ConfigKey::ApiKey, true).c_str());
  set(c, "bambuddy.api_key", "bb_abcde1234");  // 12: would show 7 of 9 secret chars
  TEST_ASSERT_EQUAL_STRING("********", get(c, ConfigKey::ApiKey, true).c_str());
  set(c, "bambuddy.api_key", "bb_abcdefgh1234");  // 15: 8 stay hidden
  TEST_ASSERT_EQUAL_STRING("bb_...1234", get(c, ConfigKey::ApiKey, true).c_str());
  set(c, "bambuddy.api_key", "abcdefghijk");  // 11, no prefix
  TEST_ASSERT_EQUAL_STRING("********", get(c, ConfigKey::ApiKey, true).c_str());
  set(c, "bambuddy.api_key", "abcdefghijklmnop");
  TEST_ASSERT_EQUAL_STRING("...mnop", get(c, ConfigKey::ApiKey, true).c_str());
  // Unset secrets stay empty (the shell shows "(not set)").
  set(c, "wifi.password", "");
  set(c, "bambuddy.api_key", "");
  TEST_ASSERT_EQUAL_STRING("", get(c, ConfigKey::WifiPassword, true).c_str());
  TEST_ASSERT_EQUAL_STRING("", get(c, ConfigKey::ApiKey, true).c_str());
  // Small buffers are always terminated.
  char tiny[4];
  configValue(complete(), ConfigKey::ApiKey, true, tiny, sizeof tiny);
  TEST_ASSERT_EQUAL_STRING("bb_", tiny);
  configValue(complete(), ConfigKey::ApiKey, true, tiny, 0);  // no crash
}

void test_sanitize_repairs_every_field() {
  DeviceConfig c = complete();
  DeviceConfig ok = c;
  TEST_ASSERT_FALSE(sanitizeConfig(ok));
  TEST_ASSERT_EQUAL_MEMORY(&c, &ok, sizeof c);

  DeviceConfig bad;
  memset(static_cast<void*>(&bad), 'G', sizeof bad);  // nothing terminated
  bad.utcOffsetMin = 9999;
  TEST_ASSERT_TRUE(sanitizeConfig(bad));
  const DeviceConfig d = defaultDeviceConfig();
  TEST_ASSERT_EQUAL_STRING(std::string(kWifiSsidMax, 'G').c_str(), bad.wifiSsid);  // valid
  TEST_ASSERT_EQUAL_STRING("", bad.wifiPassword);  // 64 x 'G' is no hex PSK
  TEST_ASSERT_EQUAL_STRING("", bad.serverUrl);
  TEST_ASSERT_EQUAL_STRING(std::string(kApiKeyMax, 'G').c_str(), bad.apiKey);
  TEST_ASSERT_EQUAL_STRING(std::string(kNtpServerMax, 'G').c_str(), bad.ntpServer);
  TEST_ASSERT_EQUAL_STRING(std::string(kTimeZoneNameMax, 'G').c_str(), bad.timeZone);
  TEST_ASSERT_EQUAL_INT16(d.utcOffsetMin, bad.utcOffsetMin);

  DeviceConfig ctl = complete();
  ctl.wifiSsid[1] = '\n';
  ctl.ntpServer[0] = ' ';
  ctl.timeZone[0] = '\0';
  memcpy(&ctl.euDst, "\x07", 1);  // not a valid bool
  TEST_ASSERT_TRUE(sanitizeConfig(ctl));
  TEST_ASSERT_EQUAL_STRING("", ctl.wifiSsid);
  TEST_ASSERT_EQUAL_STRING(d.ntpServer, ctl.ntpServer);
  TEST_ASSERT_EQUAL_STRING(d.timeZone, ctl.timeZone);
  uint8_t raw;
  memcpy(&raw, &ctl.euDst, 1);
  TEST_ASSERT_EQUAL_UINT8(d.euDst ? 1 : 0, raw);
}

void test_source_id_follows_the_url() {
  DeviceConfig a = complete();
  DeviceConfig b = a;
  TEST_ASSERT_EQUAL_UINT32(configSourceId(a), configSourceId(b));
  TEST_ASSERT_EQUAL_UINT32(crc32(a.serverUrl, strlen(a.serverUrl)), configSourceId(a));
  set(b, "bambuddy.api_key", "bb_other_key_0000");
  TEST_ASSERT_EQUAL_UINT32(configSourceId(a), configSourceId(b));
  set(b, "bambuddy.url", "http://192.0.2.6:8000");
  TEST_ASSERT_NOT_EQUAL(configSourceId(a), configSourceId(b));
}


// --- Store, seeding, hand-over (ConfigService) -------------------------------------

namespace {

constexpr uint32_t kSector = 4096;

/// The device's settings flash: 8 sectors (native_sim; the device has 16).
struct Flash {
  uint8_t block[8 * kSector];
  MemoryNorFlash nor{block, sizeof block, kSector};
};

class CountingLock : public ILock {
 public:
  int depth = 0;
  unsigned locks = 0;
  void lock() override {
    TEST_ASSERT_EQUAL_INT(0, depth);  // not recursive
    ++depth;
    ++locks;
  }
  void unlock() override {
    TEST_ASSERT_EQUAL_INT(1, depth);
    --depth;
  }
};

/// set() + the app's pick-up and save, as App::loop() does it.
void setAndCommit(ConfigService& s, const char* key, const char* value) {
  TEST_ASSERT_EQUAL(ConfigError::Ok, s.set(key, value));
  DeviceConfig c;
  TEST_ASSERT_TRUE(s.takeChange(c));
  TEST_ASSERT_TRUE(s.save(c));
}

}  // namespace

void test_empty_store_without_seed_boots_with_defaults() {
  Flash f;
  ConfigService s(&f.nor);
  TEST_ASSERT_EQUAL(LoadResult::Empty, s.begin());
  TEST_ASSERT_EQUAL(ConfigSource::Defaults, s.source());
  const DeviceConfig c = s.current();
  TEST_ASSERT_FALSE(configComplete(c));
  TEST_ASSERT_EQUAL_STRING(config::kNtpServer, c.ntpServer);
  DeviceConfig x;
  TEST_ASSERT_FALSE(s.takeChange(x));  // nothing to apply
  TEST_ASSERT_EQUAL_UINT32(0, f.nor.programs);  // nothing written
}

void test_seed_fills_an_empty_store_once() {
  Flash f;
  const DeviceConfig seed = complete();
  {
    ConfigService s(&f.nor);
    TEST_ASSERT_EQUAL(LoadResult::Empty, s.begin(&seed));
    TEST_ASSERT_EQUAL(ConfigSource::Seeded, s.source());
    TEST_ASSERT_EQUAL_STRING("home", s.current().wifiSsid);
  }
  // Next boot with another seed (a rebuilt secrets.h): the store wins.
  DeviceConfig other = complete();
  set(other, "wifi.ssid", "elsewhere");
  ConfigService s(&f.nor);
  TEST_ASSERT_EQUAL(LoadResult::Ok, s.begin(&other));
  TEST_ASSERT_EQUAL(ConfigSource::Stored, s.source());
  TEST_ASSERT_EQUAL_STRING("home", s.current().wifiSsid);
  TEST_ASSERT_EQUAL_STRING("secret-pass", s.current().wifiPassword);
}

void test_incomplete_seed_is_not_used() {
  Flash f;
  DeviceConfig seed = defaultDeviceConfig();
  set(seed, "wifi.ssid", "home");
  ConfigService s(&f.nor);
  s.begin(&seed);
  TEST_ASSERT_EQUAL(ConfigSource::Defaults, s.source());
  TEST_ASSERT_EQUAL_STRING("", s.current().wifiSsid);
  TEST_ASSERT_EQUAL_UINT32(0, f.nor.programs);
}

void test_set_get_and_persist_across_boots() {
  Flash f;
  {
    ConfigService s(&f.nor);
    s.begin();
    TEST_ASSERT_EQUAL_UINT32(0, s.changeSeq());
    setAndCommit(s, "wifi.ssid", "home");
    setAndCommit(s, "bambuddy.api_key", "bb_abcdefghijkl1234");
    char buf[64];
    TEST_ASSERT_EQUAL(ConfigError::Ok, s.get("bambuddy.api_key", true, buf, sizeof buf));
    TEST_ASSERT_EQUAL_STRING("bb_...1234", buf);
    TEST_ASSERT_EQUAL(ConfigError::Ok, s.get("bambuddy.api_key", false, buf, sizeof buf));
    TEST_ASSERT_EQUAL_STRING("bb_abcdefghijkl1234", buf);
    TEST_ASSERT_EQUAL(ConfigError::UnknownKey, s.get("nope", true, buf, sizeof buf));
    TEST_ASSERT_EQUAL_STRING("", buf);
    TEST_ASSERT_EQUAL(ConfigError::UnknownKey, s.set("nope", "x"));
    TEST_ASSERT_EQUAL(ConfigError::TooShort, s.set("wifi.password", "short"));
  }
  ConfigService s(&f.nor);
  TEST_ASSERT_EQUAL(LoadResult::Ok, s.begin());
  TEST_ASSERT_EQUAL_STRING("home", s.current().wifiSsid);
  TEST_ASSERT_EQUAL_STRING("bb_abcdefghijkl1234", s.current().apiKey);
  TEST_ASSERT_FALSE(s.complete());  // no URL yet
  TEST_ASSERT_EQUAL(ConfigError::Ok, s.set("bambuddy.url", "http://h"));
  TEST_ASSERT_TRUE(s.complete());
}

void test_change_hand_over_and_saved_status() {
  Flash f;
  ConfigService s(&f.nor);
  s.begin();
  TEST_ASSERT_EQUAL(ConfigError::Ok, s.set("wifi.ssid", "a"));
  TEST_ASSERT_EQUAL(ConfigError::Ok, s.set("wifi.ssid", "b"));  // coalesced
  const uint32_t seq = s.changeSeq();
  bool ok = false;
  TEST_ASSERT_FALSE(s.savedChange(seq, ok));
  DeviceConfig c;
  TEST_ASSERT_TRUE(s.takeChange(c));
  TEST_ASSERT_EQUAL_STRING("b", c.wifiSsid);
  TEST_ASSERT_FALSE(s.takeChange(c));
  TEST_ASSERT_FALSE(s.savedChange(seq, ok));
  TEST_ASSERT_TRUE(s.save(c));
  TEST_ASSERT_TRUE(s.savedChange(seq, ok));
  TEST_ASSERT_TRUE(ok);
  // Setting the same value again is no change.
  TEST_ASSERT_EQUAL(ConfigError::Ok, s.set("wifi.ssid", "b"));
  TEST_ASSERT_EQUAL_UINT32(seq, s.changeSeq());
  TEST_ASSERT_FALSE(s.takeChange(c));
  // A newer change is not saved by the older save.
  TEST_ASSERT_EQUAL(ConfigError::Ok, s.set("wifi.ssid", "c"));
  TEST_ASSERT_FALSE(s.savedChange(s.changeSeq(), ok));
}

void test_set_several_keys_is_all_or_nothing() {
  Flash f;
  ConfigService s(&f.nor);
  s.begin();
  const ConfigAssignment ok[] = {{"wifi.ssid", "home"}, {"wifi.password", "secret-pass"}};
  size_t failed = 99;
  TEST_ASSERT_EQUAL(ConfigError::Ok, s.set(ok, 2, &failed));
  TEST_ASSERT_EQUAL_STRING("home", s.current().wifiSsid);
  TEST_ASSERT_EQUAL_STRING("secret-pass", s.current().wifiPassword);
  const uint32_t seq = s.changeSeq();
  TEST_ASSERT_NOT_EQUAL(0, seq);
  // A rejected second value leaves the first one unchanged too.
  const ConfigAssignment bad[] = {{"wifi.ssid", "other"}, {"wifi.password", "short"}};
  TEST_ASSERT_EQUAL(ConfigError::TooShort, s.set(bad, 2, &failed));
  TEST_ASSERT_EQUAL(1u, failed);
  TEST_ASSERT_EQUAL_STRING("home", s.current().wifiSsid);
  TEST_ASSERT_EQUAL_UINT32(seq, s.changeSeq());
  const ConfigAssignment unknown[] = {{"nope", "x"}};
  TEST_ASSERT_EQUAL(ConfigError::UnknownKey, s.set(unknown, 1, &failed));
  TEST_ASSERT_EQUAL(0u, failed);
  // The same values again: no change.
  TEST_ASSERT_EQUAL(ConfigError::Ok, s.set(ok, 2));
  TEST_ASSERT_EQUAL_UINT32(seq, s.changeSeq());
}

void test_reset_stores_defaults_so_the_seed_stays_out() {
  Flash f;
  const DeviceConfig seed = complete();
  {
    ConfigService s(&f.nor);
    s.begin(&seed);
    s.reset();
    DeviceConfig c;
    TEST_ASSERT_TRUE(s.takeChange(c));
    TEST_ASSERT_FALSE(configComplete(c));
    TEST_ASSERT_TRUE(s.save(c));
  }
  ConfigService s(&f.nor);
  TEST_ASSERT_EQUAL(LoadResult::Ok, s.begin(&seed));
  TEST_ASSERT_EQUAL(ConfigSource::Stored, s.source());
  TEST_ASSERT_EQUAL_STRING("", s.current().wifiSsid);
}

void test_power_loss_during_save_keeps_the_old_record() {
  Flash f;
  {
    ConfigService s(&f.nor);
    s.begin();
    setAndCommit(s, "wifi.ssid", "old");
  }
  // Every program call of the next saves fails halfway, at each step.
  for (uint32_t n = 1; n <= 2; ++n) {
    {
      ConfigService s(&f.nor);
      s.begin();
      TEST_ASSERT_EQUAL_STRING("old", s.current().wifiSsid);
      TEST_ASSERT_EQUAL(ConfigError::Ok, s.set("wifi.ssid", "new"));
      DeviceConfig c;
      TEST_ASSERT_TRUE(s.takeChange(c));
      f.nor.failAtProgram = f.nor.programCalls + n;
      TEST_ASSERT_FALSE(s.save(c));
      bool ok = true;
      TEST_ASSERT_TRUE(s.savedChange(s.changeSeq(), ok));
      TEST_ASSERT_FALSE(ok);
      f.nor.revive();
    }
    ConfigService s(&f.nor);
    TEST_ASSERT_EQUAL(LoadResult::Ok, s.begin());
    TEST_ASSERT_EQUAL_STRING("old", s.current().wifiSsid);
  }
  // Power back: many saves wrap the ring and the last one wins.
  ConfigService s(&f.nor);
  s.begin();
  char name[8];
  for (int i = 0; i < 20; ++i) {
    snprintf(name, sizeof name, "n%d", i);
    setAndCommit(s, "wifi.ssid", name);
  }
  ConfigService again(&f.nor);
  TEST_ASSERT_EQUAL(LoadResult::Ok, again.begin());
  TEST_ASSERT_EQUAL_STRING("n19", again.current().wifiSsid);
}

void test_corrupted_record_falls_back_and_newer_is_not_seeded_over() {
  const DeviceConfig seed = complete();
  {
    Flash f;
    {
      ConfigService s(&f.nor);
      s.begin();
      setAndCommit(s, "wifi.ssid", "older");
      setAndCommit(s, "wifi.ssid", "newer");
    }
    // Flip a payload bit of the newest record (second slot of sector 4):
    // the store falls back to the one before (platform/flash_log.h).
    f.block[kConfigFirstSector * kSector + kConfigSlotBytes + sizeof(FlashSlotHeader) + 1] ^= 0x01;
    ConfigService s(&f.nor);
    TEST_ASSERT_EQUAL(LoadResult::Ok, s.begin(&seed));
    TEST_ASSERT_EQUAL(ConfigSource::Stored, s.source());
    TEST_ASSERT_EQUAL_STRING("older", s.current().wifiSsid);
  }
  {
    // The only record corrupted: nothing readable is stored, so the seed
    // of a developer build may fill it.
    Flash f;
    {
      ConfigService s(&f.nor);
      s.begin();
      setAndCommit(s, "wifi.ssid", "only");
    }
    f.block[kConfigFirstSector * kSector + sizeof(FlashSlotHeader) + 1] ^= 0x01;
    ConfigService s(&f.nor);
    TEST_ASSERT_EQUAL(LoadResult::Empty, s.begin(&seed));
    TEST_ASSERT_EQUAL(ConfigSource::Seeded, s.source());
  }
  {
    // A record of a later firmware (downgrade): kept, not seeded over.
    Flash f;
    FlashLog log(f.nor, kConfigFirstSector, kConfigSectors, kConfigSlotBytes);
    const DeviceConfig future = complete();
    TEST_ASSERT_TRUE(log.saveValue(kDeviceConfigVersion + 1, future));
    ConfigService s(&f.nor);
    TEST_ASSERT_EQUAL(LoadResult::BadVersion, s.begin(&seed));
    TEST_ASSERT_EQUAL(ConfigSource::Defaults, s.source());
    TEST_ASSERT_EQUAL_STRING("", s.current().wifiSsid);
  }
}

void test_stored_record_is_sanitized_on_load() {
  Flash f;
  FlashLog log(f.nor, kConfigFirstSector, kConfigSectors, kConfigSlotBytes);
  DeviceConfig bad = complete();
  memcpy(bad.serverUrl, "ftp://x", 8);
  bad.utcOffsetMin = 7;
  TEST_ASSERT_TRUE(log.saveValue(kDeviceConfigVersion, bad));
  ConfigService s(&f.nor);
  TEST_ASSERT_EQUAL(LoadResult::Ok, s.begin());
  const DeviceConfig c = s.current();
  TEST_ASSERT_EQUAL_STRING("", c.serverUrl);
  TEST_ASSERT_EQUAL_INT16(config::kUtcOffsetMin, c.utcOffsetMin);
  TEST_ASSERT_EQUAL_STRING("home", c.wifiSsid);
  TEST_ASSERT_FALSE(configComplete(c));
}

void test_config_sectors_leave_settings_and_learned_alone() {
  Flash f;
  // The app's stores (app.h): settings in sectors 0-1, learned values 2-3.
  FlashLog settings(f.nor, 0, 2, 64);
  FlashLog learned(f.nor, 2, 2, 64);
  const uint32_t a = 0xA5A5A5A5u;
  const uint32_t b = 0x5A5A5A5Au;
  TEST_ASSERT_TRUE(settings.saveValue(1, a));
  TEST_ASSERT_TRUE(learned.saveValue(1, b));
  ConfigService s(&f.nor);
  s.begin();
  char name[8];
  for (int i = 0; i < 12; ++i) {  // erases both config sectors
    snprintf(name, sizeof name, "n%d", i);
    setAndCommit(s, "wifi.ssid", name);
  }
  FlashLog settings2(f.nor, 0, 2, 64);
  FlashLog learned2(f.nor, 2, 2, 64);
  uint32_t x = 0;
  uint32_t y = 0;
  TEST_ASSERT_EQUAL(LoadResult::Ok, settings2.loadValue(1, x));
  TEST_ASSERT_EQUAL(LoadResult::Ok, learned2.loadValue(1, y));
  TEST_ASSERT_EQUAL_HEX32(a, x);
  TEST_ASSERT_EQUAL_HEX32(b, y);
  // The device partition (64 KB = 16 sectors) and native_sim's (32 KB = 8)
  // both hold sectors 4 and 5.
  TEST_ASSERT_TRUE(kConfigFirstSector + kConfigSectors <= 8);
}

void test_without_flash_the_seed_lives_in_ram() {
  const DeviceConfig seed = complete();
  ConfigService s(nullptr);
  TEST_ASSERT_EQUAL(LoadResult::Empty, s.begin(&seed));
  TEST_ASSERT_EQUAL(ConfigSource::Seeded, s.source());
  TEST_ASSERT_EQUAL(ConfigError::Ok, s.set("wifi.ssid", "x"));
  DeviceConfig c;
  TEST_ASSERT_TRUE(s.takeChange(c));
  TEST_ASSERT_FALSE(s.save(c));
  bool ok = true;
  TEST_ASSERT_TRUE(s.savedChange(s.changeSeq(), ok));
  TEST_ASSERT_FALSE(ok);
  TEST_ASSERT_EQUAL_STRING("x", s.current().wifiSsid);
}

void test_every_shared_call_takes_the_lock() {
  Flash f;
  CountingLock lock;
  ConfigService s(&f.nor, &lock);
  s.begin();
  unsigned before = lock.locks;
  char buf[16];
  s.set("wifi.ssid", "x");
  s.get("wifi.ssid", true, buf, sizeof buf);
  (void)s.current();
  s.changeSeq();
  bool ok;
  s.savedChange(1, ok);
  s.requestScan();
  s.scanSeq();
  WifiScanList l;
  s.scanResult(l);
  WifiScanEntry e;
  s.scanEntry(0, e);
  s.scanOk();
  s.reset();
  s.complete();
  TEST_ASSERT_EQUAL_UINT(before + 12, lock.locks);
  DeviceConfig c;
  s.takeChange(c);
  s.save(c);
  s.takeScanRequest();
  s.publishScan(l, true);
  TEST_ASSERT_EQUAL_INT(0, lock.depth);
}

void test_scan_request_and_result() {
  ConfigService s(nullptr);
  s.begin();
  TEST_ASSERT_FALSE(s.takeScanRequest());
  s.requestScan();
  TEST_ASSERT_TRUE(s.takeScanRequest());
  TEST_ASSERT_FALSE(s.takeScanRequest());
  TEST_ASSERT_EQUAL_UINT32(0, s.scanSeq());
  WifiScanList l;
  WifiScanEntry e;
  copyString(e.ssid, "home");
  e.rssi = -40;
  l.add(e);
  s.publishScan(l, true);
  TEST_ASSERT_EQUAL_UINT32(1, s.scanSeq());
  WifiScanList out;
  TEST_ASSERT_TRUE(s.scanResult(out));
  TEST_ASSERT_EQUAL_UINT8(1, out.count);
  TEST_ASSERT_EQUAL_STRING("home", out.items[0].ssid);
  WifiScanEntry one;
  TEST_ASSERT_TRUE(s.scanEntry(0, one));
  TEST_ASSERT_EQUAL_STRING("home", one.ssid);
  TEST_ASSERT_EQUAL_INT8(-40, one.rssi);
  TEST_ASSERT_FALSE(s.scanEntry(1, one));
  TEST_ASSERT_TRUE(s.scanOk());
  s.publishScan(WifiScanList{}, false);
  TEST_ASSERT_FALSE(s.scanOk());
  TEST_ASSERT_FALSE(s.scanEntry(0, one));
}

// --- Wi-Fi scan list ------------------------------------------------------------

namespace {

WifiScanEntry ap(const char* ssid, int8_t rssi, WifiSecurity sec = WifiSecurity::WpaPsk) {
  WifiScanEntry e;
  copyString(e.ssid, ssid);
  e.rssi = rssi;
  e.security = sec;
  e.channel = 6;
  return e;
}

}  // namespace

void test_scan_list_dedupes_and_sorts_by_rssi() {
  WifiScanList l;
  l.add(ap("b", -70));
  l.add(ap("a", -50));
  l.add(ap("", -10));            // hidden: ignored
  l.add(ap("b", -60, WifiSecurity::Wpa3Sae));  // stronger AP of b: replaces
  l.add(ap("a", -80));           // weaker AP of a: ignored
  l.add(ap("c", -90, WifiSecurity::Open));
  TEST_ASSERT_EQUAL_UINT8(3, l.count);
  TEST_ASSERT_EQUAL_STRING("a", l.items[0].ssid);
  TEST_ASSERT_EQUAL_INT8(-50, l.items[0].rssi);
  TEST_ASSERT_EQUAL_STRING("b", l.items[1].ssid);
  TEST_ASSERT_EQUAL_INT8(-60, l.items[1].rssi);
  TEST_ASSERT_EQUAL(WifiSecurity::Wpa3Sae, l.items[1].security);
  TEST_ASSERT_EQUAL_STRING("c", l.items[2].ssid);
  TEST_ASSERT_EQUAL_STRING("open", wifiSecurityName(l.items[2].security));
  TEST_ASSERT_EQUAL_STRING("WPA2", wifiSecurityName(WifiSecurity::WpaPsk));
  TEST_ASSERT_EQUAL_STRING("WPA3", wifiSecurityName(WifiSecurity::Wpa3Sae));
  TEST_ASSERT_EQUAL_STRING("WEP", wifiSecurityName(WifiSecurity::Wep));
  TEST_ASSERT_EQUAL_STRING("EAP", wifiSecurityName(WifiSecurity::Enterprise));
  TEST_ASSERT_EQUAL_STRING("other", wifiSecurityName(WifiSecurity::Other));
}

void test_scan_list_keeps_the_strongest_when_full() {
  WifiScanList l;
  char name[8];
  for (int i = 0; i < kWifiScanMax + 4; ++i) {
    snprintf(name, sizeof name, "n%d", i);
    l.add(ap(name, static_cast<int8_t>(-90 + i)));  // each stronger than the last
  }
  TEST_ASSERT_EQUAL_UINT8(kWifiScanMax, l.count);
  TEST_ASSERT_EQUAL_INT8(-90 + kWifiScanMax + 3, l.items[0].rssi);
  TEST_ASSERT_EQUAL_INT8(-90 + 4, l.items[kWifiScanMax - 1].rssi);
  for (uint8_t i = 1; i < l.count; ++i) TEST_ASSERT_TRUE(l.items[i - 1].rssi >= l.items[i].rssi);
  l.add(ap("weak", -100));  // weaker than all: dropped
  TEST_ASSERT_EQUAL_INT8(-90 + 4, l.items[kWifiScanMax - 1].rssi);
  // An unterminated SSID is cut at 32 bytes.
  WifiScanEntry e = ap("x", -1);
  memset(e.ssid, 'S', sizeof e.ssid);
  l.add(e);
  TEST_ASSERT_EQUAL_size_t(32, strlen(l.items[0].ssid));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_defaults_are_empty_network_and_config_h_time);
  RUN_TEST(test_complete_needs_ssid_url_and_key);
  RUN_TEST(test_keys_round_trip_by_name);
  RUN_TEST(test_ssid_validation);
  RUN_TEST(test_password_validation);
  RUN_TEST(test_url_validation_uses_the_client_parser);
  RUN_TEST(test_api_key_validation);
  RUN_TEST(test_ntp_server_validation);
  RUN_TEST(test_time_zone_presets_set_offset_and_dst);
  RUN_TEST(test_other_time_zone_keeps_offset_until_set);
  RUN_TEST(test_utc_offset_and_dst_parsing);
  RUN_TEST(test_masking_hides_secrets);
  RUN_TEST(test_sanitize_repairs_every_field);
  RUN_TEST(test_source_id_follows_the_url);
  RUN_TEST(test_empty_store_without_seed_boots_with_defaults);
  RUN_TEST(test_seed_fills_an_empty_store_once);
  RUN_TEST(test_incomplete_seed_is_not_used);
  RUN_TEST(test_set_get_and_persist_across_boots);
  RUN_TEST(test_change_hand_over_and_saved_status);
  RUN_TEST(test_set_several_keys_is_all_or_nothing);
  RUN_TEST(test_reset_stores_defaults_so_the_seed_stays_out);
  RUN_TEST(test_power_loss_during_save_keeps_the_old_record);
  RUN_TEST(test_corrupted_record_falls_back_and_newer_is_not_seeded_over);
  RUN_TEST(test_stored_record_is_sanitized_on_load);
  RUN_TEST(test_config_sectors_leave_settings_and_learned_alone);
  RUN_TEST(test_without_flash_the_seed_lives_in_ram);
  RUN_TEST(test_every_shared_call_takes_the_lock);
  RUN_TEST(test_scan_request_and_result);
  RUN_TEST(test_scan_list_dedupes_and_sorts_by_rssi);
  RUN_TEST(test_scan_list_keeps_the_strongest_when_full);
  return UNITY_END();
}
