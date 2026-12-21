// Bambuddy Pocket — Zephyr entry point (docs/zephyr.md).
//
// Entry point: the app state machine (src/app/app.h), Bambuddy client and
// LVGL GUI (src/app/lvgl_view.h), wired to the Zephyr platform layer
// (zephyr_platform.h). The board is described by its devicetree only; this file has no pin
// or board knowledge.
//
// CONFIG_POCKET_DEMO: no Wi-Fi and no server; the scripted demo story of
// src/app/demo.h drives the same app and screens (native_sim default).
//
// Otherwise Wi-Fi, server, API key, NTP server and time zone come from the
// device config in flash (src/app/config_service.h), set with the serial
// shell (`pocket config`, zephyr_shell.cpp). include/secrets.h is optional:
// if present, it seeds an empty config on the first boot.

#include <stdio.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/storage/flash_map.h>

#include "app/app.h"
#include "app/log_view.h"
#include "app/lvgl_view.h"
#include "app/tee_view.h"
#include "config.h"
#include "core/version.h"
#include "platform/persist.h"
#include "platform/power_log.h"
#include "perf.h"
#include "zephyr_platform.h"

#ifdef CONFIG_POCKET_DEMO
#include "app/demo.h"
#else
#include "app/config_port.h"
#include "app/config_service.h"
#include "net/bambuddy_http_client.h"
#include "zephyr_shell.h"
#if __has_include("secrets.h")
// A developer's build: seeds an empty config (never a stored one).
#include "secrets.h"
#define POCKET_HAVE_SECRETS 1
#endif
#endif

// The serial log view formats with %f (src/app/log_view.cpp). native_sim
// links the host libc, so only this check catches a device libc without
// float printf (it prints "*float*").
#if defined(CONFIG_PICOLIBC) && !defined(CONFIG_PICOLIBC_IO_FLOAT)
#error "CONFIG_PICOLIBC_IO_FLOAT=y needed: the log view prints floats"
#endif
#if defined(CONFIG_MINIMAL_LIBC) && !defined(CONFIG_CBPRINTF_FP_SUPPORT)
#error "CONFIG_CBPRINTF_FP_SUPPORT=y needed: the log view prints floats"
#endif

LOG_MODULE_REGISTER(pocket, LOG_LEVEL_INF);

namespace {

using namespace pocket;

/// The least the main loop sleeps between two passes.
constexpr int32_t kMinPassSleepMs = 2;

// Flash partitions by label (the board's or the app overlay's
// fixed-partitions); a missing one turns the feature off.
#if PARTITION_EXISTS(settings_partition)
constexpr int kSettingsArea = PARTITION_ID(settings_partition);
#else
constexpr int kSettingsArea = -1;
#endif
#if PARTITION_EXISTS(power_log_partition)
constexpr int kPowerLogArea = PARTITION_ID(power_log_partition);
#else
constexpr int kPowerLogArea = -1;
#endif

void logLine(const char* line) { printk("%s\n", line); }

zp::ZephyrPower g_power;
zp::ZephyrClock g_clock;
zp::ZephyrStateStore g_store;
zp::ZephyrBuzzer g_buzzer;
zp::ZephyrBuzzer g_speaker(zp::ZephyrBuzzer::Output::Speaker);
zp::ZephyrBattery g_battery;
zp::ZephyrNorFlash g_flash(kSettingsArea);
zp::ZephyrNorFlash g_powerLogFlash(kPowerLogArea);
PowerLog g_powerLog(g_powerLogFlash);

#ifdef CONFIG_POCKET_DEMO
DemoWifi g_wifi;
DemoTimeSync g_timeSync(g_clock);
DemoClient g_client;
constexpr const char* kServerLabel = "Demo";
#else
// Configured by App::begin() from the device config.
zp::ZephyrWifi g_wifi;
zp::ZephyrTimeSync g_timeSync;
zp::ZephyrTcpConnection g_tcp;
BambuddyHttpClient g_client(g_tcp, "", "", config::kHttpTimeoutMs);
// The server label comes with the ViewModel (App, from the config).
constexpr const char* kServerLabel = "";
K_MUTEX_DEFINE(g_configMutex);
zp::ZephyrLock g_configLock(&g_configMutex);
// ~1.6 KB that internal RAM cannot spare: in PSRAM where there is one. Only
// the app and shell threads use it, never an ISR, and the flash driver
// never reads or writes it directly (FlashLog copies through the stack).
#ifdef CONFIG_ESP_SPIRAM
__attribute__((section(".ext_ram.bss")))
#endif
ConfigService g_config(kSettingsArea >= 0 ? &g_flash : nullptr, &g_configLock);
// "Am Handy eingeben" (app/phone_setup.h): runs only while its dialog is
// up. It and its request / answer buffer (3.5 KB) in PSRAM where there is
// one; only the app thread uses them.
zp::ZephyrTcpListener g_setupSocket;
zp::ZephyrRandom g_random;
#ifdef CONFIG_ESP_SPIRAM
__attribute__((section(".ext_ram.bss")))
#endif
char g_setupBuf[kPhoneSetupBufferBytes];
// ~450 bytes (a Wi-Fi submission waits in it for its answer to go out).
#ifdef CONFIG_ESP_SPIRAM
__attribute__((section(".ext_ram.bss")))
#endif
PhoneSetup g_phone(g_setupSocket, g_wifi, g_clock, g_random, g_config, g_setupBuf,
                   sizeof g_setupBuf, logLine);
// What the GUI's setup wizard and Netzwerk / Bambuddy pages edit.
ServiceConfigPort g_configPort(g_config, &g_phone);

/// The values of include/secrets.h as a config (false: no secrets.h). The
/// values are never logged; a rejected one is named by its key only.
bool secretsSeed(DeviceConfig& c) {
#ifdef POCKET_HAVE_SECRETS
  c = defaultDeviceConfig();
  const struct {
    ConfigKey key;
    const char* value;
  } values[] = {
#ifdef POCKET_WIFI_SSID
      {ConfigKey::WifiSsid, POCKET_WIFI_SSID},
#endif
#ifdef POCKET_WIFI_PASSWORD
      {ConfigKey::WifiPassword, POCKET_WIFI_PASSWORD},
#endif
#ifdef POCKET_BAMBUDDY_URL
      {ConfigKey::ServerUrl, POCKET_BAMBUDDY_URL},
#endif
#ifdef POCKET_BAMBUDDY_API_KEY
      {ConfigKey::ApiKey, POCKET_BAMBUDDY_API_KEY},
#endif
#ifdef POCKET_NTP_SERVER
      {ConfigKey::NtpServer, POCKET_NTP_SERVER},
#endif
#ifdef POCKET_TIME_ZONE
      {ConfigKey::TimeZone, POCKET_TIME_ZONE},
#endif
      {ConfigKey::Count, nullptr},
  };
  for (const auto& v : values) {
    if (v.value == nullptr) continue;
    const ConfigError e = setConfigValue(c, v.key, v.value);
    if (e != ConfigError::Ok) {
      LOG_WRN("secrets.h: %s ignored (%s)", configKeyName(v.key), configErrorText(e));
    }
  }
  return true;
#else
  ARG_UNUSED(c);
  return false;
#endif
}

/// Loads the device config (seeded from secrets.h if there is one). Not
/// inlined, as logConfig(): main()'s frame stays under the whole app.
__attribute__((noinline)) void beginConfig() {
  DeviceConfig seed;
  const bool haveSeed = secretsSeed(seed);
  g_config.begin(haveSeed ? &seed : nullptr);
}

/// One boot line about the config; secrets masked. Not inlined: its config
/// copy must not stay in main()'s frame, below the app's whole stack.
__attribute__((noinline)) void logConfig() {
  const DeviceConfig c = g_config.current();
  char key[24];
  maskApiKey(c.apiKey, key, sizeof key);
  char ssid[kMaskedSsidLen];
  maskSsid(c.wifiSsid, ssid, sizeof ssid);  // as the [conn] lines
  printk("config: %s%s ssid=%s url=%s key=%s ntp=%s tz=%s\n", configSourceName(g_config.source()),
         configComplete(c) ? "" : " (not configured: pocket config set ...)",
         ssid[0] != '\0' ? ssid : "-", c.serverUrl[0] != '\0' ? c.serverUrl : "-",
         key[0] != '\0' ? key : "-", c.ntpServer[0] != '\0' ? c.ntpServer : "-", c.timeZone);
}
#endif

#ifdef CONFIG_POCKET_STACK_LOG
/// The main stack's high-water mark: at the first call, then once a minute
/// (docs/zephyr.md, "Main thread stack").
void logMainStack() {
  static int64_t last;
  static bool logged;
  const int64_t now = k_uptime_get();
  if (logged && now - last < 60 * 1000) return;
  logged = true;
  last = now;
  size_t unused = 0;
  if (k_thread_stack_space_get(k_current_get(), &unused) != 0) return;
  const size_t size = k_current_get()->stack_info.size;
  printk("[stack] main used=%u of %u B\n", static_cast<unsigned>(size - unused),
         static_cast<unsigned>(size));
}
#else
void logMainStack() {}
#endif

UiContext uiContext() {
  UiContext c;
  c.server = kServerLabel;
  c.heap = [](uint32_t& freeBytes, uint32_t& largest, uint32_t& minFree) {
    zp::heapStats(freeBytes, largest, minFree);
  };
#ifndef CONFIG_POCKET_DEMO
  c.config = &g_configPort;
#endif
  return c;
}

ui::GuiCaps guiCaps(const ITouch& touch, zp::ZephyrPanel& panel) {
  ui::GuiCaps c;
  c.lightSensor = false;
  c.touchCalibration = touch.calibratable();
  c.motion = false;
  // Direct mode cannot rotate the picture (docs/zephyr.md).
  c.flip = !panel.directCapable();
  c.speaker = g_speaker.ready();
  return c;
}

AppConfig appConfig() {
  AppConfig c;
#ifdef CONFIG_POCKET_DEMO
  c.sourceId = 0xDE70DE70u;
#endif
  // Otherwise App::begin() derives it from the device config's URL.
  return c;
}

AppExtras appExtras() {
  AppExtras x;
  x.flash = &g_flash;
  x.powerLog = &g_powerLog;
  if (g_speaker.ready()) x.speaker = &g_speaker;
#ifndef CONFIG_POCKET_DEMO
  x.config = &g_config;
  x.phone = &g_phone;
#endif
  return x;
}

}  // namespace

int main() {
  g_power.begin();  // reset cause, watchdog — first
  g_clock.begin();
#ifndef CONFIG_POCKET_DEMO
  beginConfig();
  // From now on the shell may edit it (App applies the changes).
  zp::shellAttach(g_config);
#endif
  g_buzzer.begin();
  g_speaker.begin();
  // Constructed here, not as globals: the panel queries its driver, and
  // static constructors may run before the devices are initialised.
  static zp::ZephyrPanel display;
  if (!display.ready()) {
    // Stop for good: without the watchdog, not a silent reset loop.
    g_power.stopWatchdog();
    LOG_ERR("display missing, stopping");
    return 0;
  }
  static zp::ZephyrTouch touch(static_cast<int16_t>(display.width()),
                               static_cast<int16_t>(display.height()), &display);
  static LvglView uiView(display, g_clock, uiContext(), guiCaps(touch, display));
  static LogView logView(logLine);
  static TeeView teeView(uiView, logView);
  IView& view = config::kSerialLogView ? static_cast<IView&>(teeView) : uiView;
  static App app(AppDeps{g_clock, g_wifi, g_timeSync, g_client, g_power, g_store, touch,
                         g_buzzer, g_battery, view},
                 appConfig(), appExtras());

#ifdef CONFIG_POCKET_DEMO
  printk("Bambuddy Pocket %s (Zephyr) DEMO wake=%s\n", kFirmwareVersion,
         wakeCauseName(g_power.wakeCause()));
  g_client.setPollCounter(&app.state().counters.polls);
#else
  printk("Bambuddy Pocket %s (Zephyr) wake=%s\n", kFirmwareVersion,
         wakeCauseName(g_power.wakeCause()));
  logConfig();
#endif

  // The persisted record must fit the state store, otherwise every save
  // would fail silently.
  if (g_store.capacity() < sizeof(PersistentState) + sizeof(RecordHeader)) {
    LOG_ERR("state store too small: %u < %u", (unsigned)g_store.capacity(),
            (unsigned)(sizeof(PersistentState) + sizeof(RecordHeader)));
  }

  app.begin();
  zp::perf::attach(lv_display_get_default());
  for (;;) {
    app.loop();
    zp::perf::loopPass();
    logMainStack();
    // 10 ms, or less: a touch report (press, move, release) ends the wait,
    // so the next pass hands it to LVGL at once. A report that came during
    // the pass (a drag) would end it at once, pass after pass: the threads
    // below the main loop's priority (network, logging, shell) get a short
    // sleep then.
    const int64_t waitStart = k_uptime_get();
    if (zp::ZephyrTouch::waitEvent(10) && k_uptime_get() - waitStart < kMinPassSleepMs) {
      k_msleep(kMinPassSleepMs);
    }
  }
  return 0;
}
