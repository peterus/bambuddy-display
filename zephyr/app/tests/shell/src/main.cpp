// Tests of the device-config shell commands (zephyr/app/src/zephyr_shell.cpp)
// on native_sim through the dummy shell backend. A thread stands in for the
// app: it saves changes and answers scan requests like App::loop(). The
// config logic itself is tested by the host tests (test/test_config).
//
// SPDX-License-Identifier: AGPL-3.0-or-later

#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/shell/shell_dummy.h>
#include <zephyr/ztest.h>

#include "app/config_service.h"
#include "core/model.h"
#include "platform/flash_log.h"
#include "zephyr_shell.h"

using namespace pocket;

namespace {

constexpr uint32_t kSector = 4096;
uint8_t g_block[8 * kSector];
K_MUTEX_DEFINE(g_mutex);

/// As zp::ZephyrLock: the shell and the "app" thread share the service.
class MutexLock : public ILock {
 public:
  void lock() override { k_mutex_lock(&g_mutex, K_FOREVER); }
  void unlock() override { k_mutex_unlock(&g_mutex); }
};
MutexLock g_lock;
MemoryNorFlash g_nor(g_block, sizeof g_block, kSector);
ConfigService* g_config;
WifiScanList g_aps;
atomic_t g_appPaused = ATOMIC_INIT(0);  ///< the app is busy (in a join, asleep)

/// The app thread's part (App::pollConfig()).
void appThread(void*, void*, void*) {
  for (;;) {
    if (g_config != nullptr && atomic_get(&g_appPaused) == 0) {
      if (g_config->takeScanRequest()) g_config->publishScan(g_aps, true);
      DeviceConfig c;
      if (g_config->takeChange(c)) g_config->save(c);
    }
    k_msleep(10);
  }
}

K_THREAD_DEFINE(g_app, 2048, appThread, nullptr, nullptr, nullptr, 5, 0, 0);

const struct shell* sh() { return shell_backend_dummy_get_ptr(); }

/// Runs `cmd` and returns its output.
const char* run(const char* cmd, int expectRc = 0) {
  shell_backend_dummy_clear_output(sh());
  zassert_equal(shell_execute_cmd(sh(), cmd), expectRc, "%s", cmd);
  size_t len;
  return shell_backend_dummy_get_output(sh(), &len);
}

void* setupSuite() {
  static ConfigService config(&g_nor, &g_lock);
  config.begin();
  g_config = &config;
  zp::shellAttach(config);
  // The shell is up once the dummy backend's thread has run.
  k_msleep(100);
  return nullptr;
}

void before(void*) {
  atomic_set(&g_appPaused, 0);
  g_config->reset();
  k_msleep(50);  // the app saved the reset
}

}  // namespace

ZTEST_SUITE(pocket_shell, nullptr, setupSuite, before, nullptr, nullptr);

ZTEST(pocket_shell, test_list_shows_keys_and_status) {
  const char* out = run("pocket config list");
  zassert_not_null(strstr(out, "wifi.ssid"), "%s", out);
  zassert_not_null(strstr(out, "bambuddy.api_key"), "%s", out);
  zassert_not_null(strstr(out, "time.zone         Europe/Vienna"), "%s", out);
  zassert_not_null(strstr(out, "(not set)"), "%s", out);
  zassert_not_null(strstr(out, "not configured"), "%s", out);
}

ZTEST(pocket_shell, test_set_secret_never_echoes_and_masks) {
  const char* out = run("pocket config set bambuddy.api_key bb_abcdefghijkl1234");
  zassert_is_null(strstr(out, "abcdefghijkl"), "%s", out);
  zassert_not_null(strstr(out, "saved and applied"), "%s", out);
  out = run("pocket config get bambuddy.api_key");
  zassert_not_null(strstr(out, "bb_...1234"), "%s", out);
  zassert_is_null(strstr(out, "abcdefghijkl"), "%s", out);
  run("pocket config set wifi.password secret-pass");
  out = run("pocket config list");
  zassert_is_null(strstr(out, "secret-pass"), "%s", out);
  zassert_not_null(strstr(out, "********"), "%s", out);
  zassert_equal(strcmp(g_config->current().wifiPassword, "secret-pass"), 0);
}

ZTEST(pocket_shell, test_set_validates_and_explains) {
  const char* out = run("pocket config set wifi.password short");
  zassert_not_null(strstr(out, "value too short"), "%s", out);
  zassert_not_null(strstr(out, "8..63"), "%s", out);  // the key's help
  out = run("pocket config set bambuddy.url https://x");
  zassert_not_null(strstr(out, "not a plain http URL"), "%s", out);
  out = run("pocket config get nope", -EINVAL);
  zassert_not_null(strstr(out, "unknown key"), "%s", out);
  out = run("pocket config set bambuddy.url http://192.0.2.5:8000");
  zassert_not_null(strstr(out, "saved and applied"), "%s", out);
  out = run("pocket config set bambuddy.url http://192.0.2.5:8000");
  zassert_not_null(strstr(out, "unchanged"), "%s", out);
  out = run("pocket config get bambuddy.url");
  zassert_not_null(strstr(out, "http://192.0.2.5:8000"), "%s", out);
}

ZTEST(pocket_shell, test_hidden_entry_reads_without_echo) {
  const char* out = run("pocket config set wifi.password");
  zassert_not_null(strstr(out, "not shown"), "%s", out);
  shell_backend_dummy_clear_output(sh());
  // Typed with a typo fixed by backspace, then Enter.
  const char typed[] = "hidden-passX\x7f" "word\r";
  shell_backend_dummy_push_input(sh(), typed, sizeof typed - 1);
  k_msleep(300);
  size_t len;
  out = shell_backend_dummy_get_output(sh(), &len);
  zassert_is_null(strstr(out, "hidden"), "%s", out);
  zassert_not_null(strstr(out, "saved and applied"), "%s", out);
  zassert_equal(strcmp(g_config->current().wifiPassword, "hidden-password"), 0, "%s",
                g_config->current().wifiPassword);
  // Ctrl-C cancels.
  run("pocket config set wifi.password");
  shell_backend_dummy_clear_output(sh());
  shell_backend_dummy_push_input(sh(), "nope\x03", 5);
  k_msleep(300);
  out = shell_backend_dummy_get_output(sh(), &len);
  zassert_not_null(strstr(out, "cancelled"), "%s", out);
  zassert_equal(strcmp(g_config->current().wifiPassword, "hidden-password"), 0);
  // A CRLF terminal: the LF after the command line must not end the entry
  // (the secret would then be typed into the echoing command line).
  shell_backend_dummy_clear_output(sh());
  const char crlf[] = "pocket config set wifi.password\r\n";
  shell_backend_dummy_push_input(sh(), crlf, sizeof crlf - 1);
  k_msleep(300);
  const char value[] = "crlf-password\r\n";
  shell_backend_dummy_push_input(sh(), value, sizeof value - 1);
  k_msleep(300);
  out = shell_backend_dummy_get_output(sh(), &len);
  zassert_not_null(strstr(out, "not shown"), "%s", out);
  zassert_is_null(strstr(out, "crlf-password"), "%s", out);
  zassert_not_null(strstr(out, "saved and applied"), "%s", out);
  zassert_equal(strcmp(g_config->current().wifiPassword, "crlf-password"), 0, "%s",
                g_config->current().wifiPassword);
  // An LF-only terminal: the command ends with LF (no tail to skip), and a
  // later bare Enter (LF) ends the empty entry instead of waiting on.
  shell_backend_dummy_clear_output(sh());
  const char lfOnly[] = "pocket config set wifi.password\n";
  shell_backend_dummy_push_input(sh(), lfOnly, sizeof lfOnly - 1);
  k_msleep(300);
  shell_backend_dummy_push_input(sh(), "\n", 1);
  k_msleep(300);
  out = shell_backend_dummy_get_output(sh(), &len);
  zassert_not_null(strstr(out, "nothing entered, unchanged"), "%s", out);
  zassert_equal(strcmp(g_config->current().wifiPassword, "crlf-password"), 0);
  // A stray Enter does not clear the secret.
  run("pocket config set wifi.password");
  shell_backend_dummy_clear_output(sh());
  shell_backend_dummy_push_input(sh(), "\r", 1);
  k_msleep(300);
  out = shell_backend_dummy_get_output(sh(), &len);
  zassert_not_null(strstr(out, "nothing entered, unchanged"), "%s", out);
  zassert_equal(strcmp(g_config->current().wifiPassword, "crlf-password"), 0);
}

ZTEST(pocket_shell, test_reset_clears) {
  run("pocket config set wifi.ssid home");
  const char* out = run("pocket config reset");
  zassert_not_null(strstr(out, "cleared"), "%s", out);
  zassert_not_null(strstr(out, "saved and applied"), "%s", out);
  zassert_equal(g_config->current().wifiSsid[0], '\0');
}

ZTEST(pocket_shell, test_busy_app_is_reported) {
  atomic_set(&g_appPaused, 1);
  k_msleep(50);
  const char* out = run("pocket config set wifi.ssid busy");
  zassert_not_null(strstr(out, "accepted"), "%s", out);
  atomic_set(&g_appPaused, 0);
  k_msleep(50);  // picked up now
  zassert_equal(strcmp(g_config->current().wifiSsid, "busy"), 0);
}

ZTEST(pocket_shell, test_wifi_scan_lists_sorted_and_safe) {
  g_aps = WifiScanList{};
  WifiScanEntry a;
  copyString(a.ssid, "weak");
  a.rssi = -80;
  a.channel = 1;
  a.security = WifiSecurity::Open;
  WifiScanEntry b;
  copyString(b.ssid, "evil\x1b[2Jname");
  b.rssi = -40;
  b.channel = 11;
  b.security = WifiSecurity::WpaPsk;
  g_aps.add(a);
  g_aps.add(b);
  const char* out = run("pocket wifi scan");
  const char* evil = strstr(out, "evil?[2Jname");
  const char* weak = strstr(out, "weak");
  zassert_not_null(evil, "%s", out);
  zassert_not_null(weak, "%s", out);
  zassert_true(evil < weak, "strongest first: %s", out);
  zassert_is_null(strstr(out, "\x1b"), "%s", out);
  zassert_not_null(strstr(out, " -40 dBm  ch 11  WPA2"), "%s", out);
  g_aps = WifiScanList{};
  out = run("pocket wifi scan");
  zassert_not_null(strstr(out, "no networks found"), "%s", out);
}
