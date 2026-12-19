// Bambuddy Pocket — firmware entry point (every board).
//
// Wires the board's platform layer (platform/board.h), the Bambuddy HTTP client and the LVGL
// GUI (src/app/lvgl_view.h) into the app state machine (src/app/app.h). setup() handles the current
// wake completely: a background wake polls and sleeps again without
// returning to loop(); a button / power-on wake or an alert stays awake in
// loop() until the idle or alert timeout sends the device back to sleep.
// Sleep ends in an MCU reset (ESP32 deep sleep), so every wake starts here
// (docs/power.md).
//
// Build flag POCKET_DEMO (env `cyd_demo`): no Wi-Fi and no server; a
// scripted demo story drives the same app and screens (src/app/demo.h).
// config::kSerialLogView adds a serial log of every screen update.

#include <Arduino.h>
#include <TFT_eSPI.h>

#include "app/app.h"
#include "app/log_view.h"
#include "app/power_log_dump.h"
#include "app/tee_view.h"
#include "app/lvgl_view.h"
#include "config.h"
#include "core/version.h"
#include "platform/board.h"
#include "platform/board_display.h"
#include "platform/power_log.h"
#include "ui/tft_panel.h"

#ifdef POCKET_DEMO
#include "app/demo.h"
#else
#include "net/bambuddy_http_client.h"
#include "net/ota_updater.h"
#if __has_include("secrets.h")
#include "secrets.h"
#else
// CI and first builds: placeholders from the committed example. The device
// will fail to join Wi-Fi and show that on the connection screen.
#warning "include/secrets.h missing - building with secrets.example.h placeholders"
#include "secrets.example.h"
#endif
#endif

namespace {

using namespace pocket;

// The persisted record must fit the board's state store (ESP32: RTC slow
// memory), otherwise every save would fail silently.
static_assert(sizeof(PersistentState) + sizeof(RecordHeader) <= board::kStateStoreBytes,
              "PersistentState does not fit the state store");

/// First line of this boot; printed from loop() once a terminal is
/// attached, since setup() runs before the host reopens the port.
char g_bootLine[96];
bool g_bootLinePrinted = false;

void serialLine(const char* line) {
  // Only with a terminal attached (board::serialAttached(); always true
  // on the UART of the ESP32 boards).
  if (board::serialAttached()) Serial.println(line);
}

board::Power g_power;
board::Clock g_clock;
board::StateStore g_store;
board::Touch g_touch;
board::Buzzer g_buzzer;
board::Battery g_battery;
board::NorFlash g_flash(board::kSettingsFlash);  // settings + learned values (survives reflashing)
board::Light g_light;
// Wake / sleep records for battery diagnostics; `powerlog` on the serial
// port dumps them (docs/power.md, "Power log").
board::NorFlash g_powerLogFlash(board::kPowerLogFlash);
PowerLog g_powerLog(g_powerLogFlash);
PowerLogDump g_powerLogDump(g_powerLog, serialLine);

#ifdef POCKET_DEMO
DemoWifi g_wifi;
DemoTimeSync g_timeSync(g_clock);
DemoClient g_client;
constexpr const char* kServerLabel = "Demo";
#else
board::Wifi g_wifi(POCKET_WIFI_SSID, POCKET_WIFI_PASSWORD);
board::TimeSync g_timeSync(config::kNtpServer);
board::TcpConnection g_tcp;
BambuddyHttpClient g_client(g_tcp, POCKET_BAMBUDDY_URL, POCKET_BAMBUDDY_API_KEY,
                            config::kHttpTimeoutMs);
char g_serverLabelBuf[kUrlHostLen + 7];  // host + ":65535"
const char* const kServerLabel = g_serverLabelBuf;

// Firmware update over Wi-Fi (docs/ota.md): POCKET_OTA_URL plus either a
// public key (POCKET_OTA_PUBKEY, signed manifests) or the explicit opt-in
// POCKET_OTA_ALLOW_UNSIGNED (SHA-256 only). Otherwise the menu entry shows
// "nicht eingerichtet".
#ifdef POCKET_OTA_URL
constexpr const char* kOtaUrl = POCKET_OTA_URL;
#else
constexpr const char* kOtaUrl = nullptr;
#endif
board::NorFlash g_otaStage(board::kOtaStageFlash);
board::OtaInstaller g_otaInstaller;
#ifdef POCKET_OTA_PUBKEY
board::SignatureVerifier g_otaVerifier(POCKET_OTA_PUBKEY);
ISignatureVerifier* const kOtaVerifier = &g_otaVerifier;
#else
ISignatureVerifier* const kOtaVerifier = nullptr;
#endif

OtaConfig otaConfig() {
  OtaConfig c;
  c.maxImageSize = board::kMaxImageSize;
#ifdef POCKET_OTA_ALLOW_UNSIGNED
  c.allowUnsigned = true;
#endif
  return c;
}

OtaUpdater g_ota(g_tcp, g_otaStage, kOtaUrl, kOtaVerifier, &g_otaInstaller, otaConfig());
#endif

TFT_eSPI g_tft;
// TFT_WIDTH x TFT_HEIGHT is the portrait size of the controller.
ui::TftPanel g_display(g_tft, TFT_HEIGHT, TFT_WIDTH);

UiContext uiContext() {
  UiContext c;
  c.server = kServerLabel;
  c.heap = [](uint32_t& freeBytes, uint32_t& largest, uint32_t& minFree) {
    board::heapStats(freeBytes, largest, minFree);
  };
  return c;
}

ui::GuiCaps guiCaps() {
  ui::GuiCaps c;
  c.lightSensor = board::kHasLightSensor;
  c.touchCalibration = g_touch.calibratable();
  c.motion = board::kHasMotion;
  return c;
}

LvglView g_uiView(g_display, g_clock, uiContext(), guiCaps());
LogView g_logView(serialLine);  // never touches the display
TeeView g_teeView(g_uiView, g_logView);
IView& g_view = config::kSerialLogView ? static_cast<IView&>(g_teeView) : g_uiView;

#ifndef POCKET_DEMO
/// Optional static IPv4 from secrets.h (POCKET_WIFI_STATIC_IP etc.); DHCP
/// when not defined or unparsable. Returns the boot-line label.
const char* configureStaticIp() {
#ifdef POCKET_WIFI_STATIC_IP
  IPAddress ip, gateway, subnet, dns;
  if (!ip.fromString(POCKET_WIFI_STATIC_IP) || !gateway.fromString(POCKET_WIFI_STATIC_GATEWAY) ||
      !subnet.fromString(POCKET_WIFI_STATIC_SUBNET) || !dns.fromString(POCKET_WIFI_STATIC_DNS)) {
    return "INVALID";
  }
  board::StaticIp cfg;
  cfg.ip = static_cast<uint32_t>(ip);
  cfg.gateway = static_cast<uint32_t>(gateway);
  cfg.subnet = static_cast<uint32_t>(subnet);
  cfg.dns = static_cast<uint32_t>(dns);
  g_wifi.setStaticIp(cfg);
  return "static";
#else
  return "dhcp";
#endif
}
#endif

AppConfig appConfig() {
  AppConfig c;
#ifdef POCKET_DEMO
  c.sourceId = 0xDE70DE70u;
#else
  c.sourceId = crc32(POCKET_BAMBUDDY_URL, strlen(POCKET_BAMBUDDY_URL));
#endif
  return c;
}

AppExtras appExtras() {
  AppExtras x;
  x.flash = &g_flash;
  x.light = &g_light;
  x.powerLog = &g_powerLog;
#ifndef POCKET_DEMO
  x.ota = &g_ota;
#endif
  return x;
}

App g_app(AppDeps{g_clock, g_wifi, g_timeSync, g_client, g_power, g_store, g_touch, g_buzzer,
                  g_battery, g_view},
          appConfig(), appExtras());

}  // namespace

void setup() {
#ifdef POCKET_WAIT_SERIAL_MS
  // Debug builds: give the host time to open the port so the log of this
  // wake is not lost (runs before the watchdog starts).
  for (uint32_t t0 = millis(); !board::serialAttached() && millis() - t0 < POCKET_WAIT_SERIAL_MS;) {
    delay(10);
  }
#endif
  g_power.begin();  // reset cause, RTC, watchdog — first
  board::begin();
  // The ESP32 boards log on UART0 at 115200.
  Serial.begin(115200);
  g_touch.begin();
  g_buzzer.begin();
  // The backlight pin floats after a reset until driven. A watchdog reset
  // may have hit while the display was on: put the panel to sleep now, not
  // only at the end of this wake (which may hang again).
  if (g_power.wakeCause() == WakeCause::Watchdog) {
    g_display.forcePanelSleep();
  } else {
    g_display.setBacklight(false);
  }
  g_display.parkPins();  // no floating panel inputs during a background wake

#ifdef POCKET_DEMO
  snprintf(g_bootLine, sizeof g_bootLine, "Bambuddy Pocket %s DEMO wake=%s", kFirmwareVersion,
           wakeCauseName(g_power.wakeCause()));
#else
  formatServerLabel(POCKET_BAMBUDDY_URL, g_serverLabelBuf, sizeof g_serverLabelBuf);
  const char* ipMode = configureStaticIp();
  snprintf(g_bootLine, sizeof g_bootLine, "Bambuddy Pocket %s wake=%s url=%s key=%s ip=%s",
           kFirmwareVersion,
           wakeCauseName(g_power.wakeCause()), g_client.urlValid() ? "ok" : "INVALID",
           g_client.keyValid() ? "ok" : "INVALID", ipMode);
#endif

#ifdef POCKET_DEMO
  g_client.setPollCounter(&g_app.state().counters.polls);
#endif
#ifdef POCKET_WAIT_SERIAL_MS
  serialLine(g_bootLine);
  g_bootLinePrinted = true;
#endif
  g_app.begin();
}

void loop() {
  if (!g_bootLinePrinted && board::serialAttached()) {
    serialLine(g_bootLine);
    g_bootLinePrinted = true;
  }
  // Serial commands (powerlog): only with a terminal attached.
  if (board::serialAttached()) {
    while (Serial.available() > 0) g_powerLogDump.feed(static_cast<char>(Serial.read()));
    g_powerLogDump.poll();
  }
  g_app.loop();
  board::loop(millis());
  delay(10);
}
