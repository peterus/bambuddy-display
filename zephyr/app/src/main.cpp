// Bambuddy Pocket — Zephyr entry point (docs/zephyr.md).
//
// Entry point: the app state machine (src/app/app.h), Bambuddy client and
// LVGL GUI (src/app/lvgl_view.h), wired to the Zephyr platform layer
// (zephyr_platform.h). The board is described by its devicetree only; this file has no pin
// or board knowledge.
//
// CONFIG_POCKET_DEMO: no Wi-Fi and no server; the scripted demo story of
// src/app/demo.h drives the same app and screens (native_sim default).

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
#include "net/bambuddy_http_client.h"
#if __has_include("secrets.h")
#include "secrets.h"
#else
// CI and first builds: placeholders from the committed example. The device
// will fail to join Wi-Fi and show that on the connection screen.
#warning "include/secrets.h missing - building with secrets.example.h placeholders"
#include "secrets.example.h"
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
zp::ZephyrWifi g_wifi(POCKET_WIFI_SSID, POCKET_WIFI_PASSWORD);
zp::ZephyrTimeSync g_timeSync(config::kNtpServer);
zp::ZephyrTcpConnection g_tcp;
BambuddyHttpClient g_client(g_tcp, POCKET_BAMBUDDY_URL, POCKET_BAMBUDDY_API_KEY,
                            config::kHttpTimeoutMs);
char g_serverLabelBuf[kUrlHostLen + 7];  // host + ":65535"
const char* const kServerLabel = g_serverLabelBuf;
#endif

UiContext uiContext() {
  UiContext c;
  c.server = kServerLabel;
  c.heap = [](uint32_t& freeBytes, uint32_t& largest, uint32_t& minFree) {
    zp::heapStats(freeBytes, largest, minFree);
  };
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
#else
  c.sourceId = crc32(POCKET_BAMBUDDY_URL, strlen(POCKET_BAMBUDDY_URL));
#endif
  return c;
}

AppExtras appExtras() {
  AppExtras x;
  x.flash = &g_flash;
  x.powerLog = &g_powerLog;
  if (g_speaker.ready()) x.speaker = &g_speaker;
  return x;
}

}  // namespace

int main() {
  g_power.begin();  // reset cause, watchdog — first
  g_clock.begin();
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
  formatServerLabel(POCKET_BAMBUDDY_URL, g_serverLabelBuf, sizeof g_serverLabelBuf);
  printk("Bambuddy Pocket %s (Zephyr) wake=%s url=%s key=%s\n", kFirmwareVersion,
         wakeCauseName(g_power.wakeCause()), g_client.urlValid() ? "ok" : "INVALID",
         g_client.keyValid() ? "ok" : "INVALID");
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
    k_msleep(10);
  }
  return 0;
}
