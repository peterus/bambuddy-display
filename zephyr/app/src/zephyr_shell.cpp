// Serial shell commands for the device config (zephyr_shell.h).
//
// Secrets: `get`/`list` mask them, `set` never echoes a value back, and
// `set <key>` without a value reads it without echo (shell bypass mode), so
// it is not left on the terminal either. Values are never logged.

#include "zephyr_shell.h"

#include <errno.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/sys/atomic.h>

#include "config.h"

namespace pocket {
namespace zp {

namespace {

atomic_ptr_t g_config = ATOMIC_PTR_INIT(nullptr);

/// How long `set` waits for the app to save the change.
constexpr int32_t kSaveWaitMs = 3000;
/// How long `wifi scan` waits: the scan plus a cycle the app may be in
/// (Wi-Fi join, HTTP requests).
constexpr int32_t kScanWaitMs = static_cast<int32_t>(config::kWifiScanTimeoutMs) + 30000;

ConfigService* configOf(const struct shell* sh) {
  auto* c = static_cast<ConfigService*>(atomic_ptr_get(&g_config));
  if (c == nullptr) shell_error(sh, "not ready yet, try again in a moment");
  return c;
}

/// Waits (bounded) until the app has saved change `seq` and reports it.
void reportSave(const struct shell* sh, ConfigService& c, uint32_t seq) {
  bool ok = false;
  for (int32_t t = 0; t < kSaveWaitMs; t += 100) {
    if (c.savedChange(seq, ok)) {
      if (ok) {
        shell_print(sh, "saved and applied");
      } else {
        shell_error(sh, "applied, but not saved to flash (lost at the next reboot)");
      }
      return;
    }
    k_msleep(100);
  }
  shell_print(sh, "accepted; the app saves and applies it when it is free (busy or asleep now)");
}

void reportError(const struct shell* sh, const char* key, ConfigError e) {
  shell_error(sh, "%s: %s", key, configErrorText(e));
  ConfigKey k;
  if (e != ConfigError::UnknownKey && findConfigKey(key, k)) {
    shell_print(sh, "  %s", configKeyHelp(k));
  }
}

/// Sets `key` and reports; never prints the value.
void doSet(const struct shell* sh, ConfigService& c, const char* key, const char* value) {
  const uint32_t before = c.changeSeq();
  const ConfigError e = c.set(key, value);
  if (e != ConfigError::Ok) {
    reportError(sh, key, e);
    return;
  }
  const uint32_t seq = c.changeSeq();
  if (seq == before) {
    shell_print(sh, "unchanged");
    return;
  }
  reportSave(sh, c, seq);
}

// --- Hidden entry (set <key> without a value) --------------------------------------

char g_entry[kApiKeyMax + 2];
size_t g_entryLen = 0;
bool g_entryOverflow = false;
/// A CRLF terminal ends the command line with CR (which ran the command)
/// and LF, and that LF reaches the entry first: it must not end the entry,
/// or the secret would then be typed into the normal, echoing command line.
/// So one LF is skipped if it is the entry's first byte and arrives at once
/// (the same burst); a later LF is the Enter of an LF-only terminal.
bool g_entryStarted = false;
int64_t g_entryStartMs = 0;
constexpr int64_t kCrlfTailMs = 100;
ConfigKey g_entryKey = ConfigKey::Count;

void wipeEntry() {
  volatile char* p = g_entry;
  for (size_t i = 0; i < sizeof g_entry; ++i) p[i] = '\0';
  g_entryLen = 0;
  g_entryOverflow = false;
  g_entryStarted = false;
}

void finishEntry(const struct shell* sh, bool accept) {
  shell_set_bypass(sh, nullptr, nullptr);
  ConfigService* c = static_cast<ConfigService*>(atomic_ptr_get(&g_config));
  if (!accept) {
    shell_print(sh, "\ncancelled");
  } else if (g_entryLen == 0 && !g_entryOverflow) {
    // A stray Enter must not clear a secret; clearing stays explicit.
    shell_print(sh, "\nnothing entered, unchanged (to clear: pocket config set %s \"\")",
                configKeyName(g_entryKey));
  } else if (g_entryOverflow) {
    shell_print(sh, "");
    reportError(sh, configKeyName(g_entryKey), ConfigError::TooLong);
  } else if (c != nullptr) {
    g_entry[g_entryLen] = '\0';
    shell_print(sh, "");
    doSet(sh, *c, configKeyName(g_entryKey), g_entry);
  }
  wipeEntry();
}

void onEntryBytes(const struct shell* sh, uint8_t* data, size_t len, void* /*user*/) {
  for (size_t i = 0; i < len; ++i) {
    const uint8_t ch = data[i];
    if (!g_entryStarted) {
      g_entryStarted = true;
      if (ch == '\n' && k_uptime_get() - g_entryStartMs < kCrlfTailMs) continue;
    }
    if (ch == '\r' || ch == '\n') {
      finishEntry(sh, true);
      return;
    }
    if (ch == 0x03) {  // Ctrl-C
      finishEntry(sh, false);
      return;
    }
    if (ch == 0x7F || ch == 0x08) {  // backspace
      if (g_entryLen > 0) --g_entryLen;
      continue;
    }
    if (g_entryLen < sizeof g_entry - 1) {
      g_entry[g_entryLen++] = static_cast<char>(ch);
    } else {
      g_entryOverflow = true;
    }
  }
}

// --- Commands ------------------------------------------------------------------------

int cmdList(const struct shell* sh, size_t /*argc*/, char** /*argv*/) {
  ConfigService* c = configOf(sh);
  if (c == nullptr) return -EAGAIN;
  char value[kApiKeyMax + 1];
  for (size_t i = 0; i < kConfigKeyCount; ++i) {
    const char* name = configKeyName(static_cast<ConfigKey>(i));
    c->get(name, true, value, sizeof value);
    shell_print(sh, "%-17s %s", name, value[0] != '\0' ? value : "(not set)");
  }
  shell_print(sh, "%s", c->complete() ? "configured" : "not configured: wifi.ssid, bambuddy.url and bambuddy.api_key are needed");
  return 0;
}

int cmdGet(const struct shell* sh, size_t /*argc*/, char** argv) {
  ConfigService* c = configOf(sh);
  if (c == nullptr) return -EAGAIN;
  char value[kApiKeyMax + 1];
  const ConfigError e = c->get(argv[1], true, value, sizeof value);
  if (e != ConfigError::Ok) {
    reportError(sh, argv[1], e);
    return -EINVAL;
  }
  shell_print(sh, "%s", value[0] != '\0' ? value : "(not set)");
  return 0;
}

int cmdSet(const struct shell* sh, size_t argc, char** argv) {
  ConfigService* c = configOf(sh);
  if (c == nullptr) return -EAGAIN;
  ConfigKey k;
  if (!findConfigKey(argv[1], k)) {
    reportError(sh, argv[1], ConfigError::UnknownKey);
    return -EINVAL;
  }
  if (argc >= 3) {
    doSet(sh, *c, argv[1], argv[2]);
    return 0;
  }
  wipeEntry();
  g_entryKey = k;
  g_entryStartMs = k_uptime_get();
  shell_print(sh, "%s: type the value (not shown), Enter to save, Ctrl-C to cancel", argv[1]);
  shell_set_bypass(sh, onEntryBytes, nullptr);
  return 0;
}

int cmdReset(const struct shell* sh, size_t /*argc*/, char** /*argv*/) {
  ConfigService* c = configOf(sh);
  if (c == nullptr) return -EAGAIN;
  c->reset();
  shell_print(sh, "Wi-Fi, server and API key cleared, NTP server and time zone back to defaults");
  reportSave(sh, *c, c->changeSeq());
  return 0;
}

/// An SSID as received over the air: control characters as '?', so a
/// crafted name cannot drive the terminal.
void printableSsid(const char* in, char* out, size_t size) {
  size_t n = 0;
  for (; *in != '\0' && n + 1 < size; ++in) {
    const auto ch = static_cast<unsigned char>(*in);
    out[n++] = ch < 0x20 || ch == 0x7F ? '?' : static_cast<char>(ch);
  }
  out[n] = '\0';
}

int cmdScan(const struct shell* sh, size_t /*argc*/, char** /*argv*/) {
  ConfigService* c = configOf(sh);
  if (c == nullptr) return -EAGAIN;
  const uint32_t before = c->scanSeq();
  c->requestScan();
  shell_print(sh, "scanning...");
  int32_t waited = 0;
  while (c->scanSeq() == before) {
    if (waited >= kScanWaitMs) {
      shell_error(sh, "no result: the device is busy or asleep, try again");
      return -ETIMEDOUT;
    }
    k_msleep(100);
    waited += 100;
  }
  WifiScanEntry e;
  if (!c->scanEntry(0, e)) {
    if (!c->scanOk()) {
      shell_error(sh, "the radio could not scan");
      return -EIO;
    }
    shell_print(sh, "no networks found");
  }
  char ssid[sizeof e.ssid];
  for (uint8_t i = 0; c->scanEntry(i, e); ++i) {
    printableSsid(e.ssid, ssid, sizeof ssid);
    shell_print(sh, "%4d dBm  ch %2u  %-5s  %s", e.rssi, e.channel, wifiSecurityName(e.security),
                ssid);
  }
  return 0;
}

/// Tab completion of the keys.
void keyName(size_t idx, struct shell_static_entry* entry) {
  entry->syntax = idx < kConfigKeyCount ? configKeyName(static_cast<ConfigKey>(idx)) : nullptr;
  entry->handler = nullptr;
  entry->subcmd = nullptr;
  entry->help = idx < kConfigKeyCount ? configKeyHelp(static_cast<ConfigKey>(idx)) : nullptr;
}

SHELL_DYNAMIC_CMD_CREATE(dsub_keys, keyName);

SHELL_STATIC_SUBCMD_SET_CREATE(sub_config,
                               SHELL_CMD_ARG(list, NULL, "Show all keys (secrets masked)",
                                             cmdList, 1, 0),
                               SHELL_CMD_ARG(get, &dsub_keys, "get <key>", cmdGet, 2, 0),
                               SHELL_CMD_ARG(set, &dsub_keys,
                                             "set <key> [<value>] (no value: hidden entry)",
                                             cmdSet, 2, 1),
                               SHELL_CMD_ARG(reset, NULL, "Clear the device config",
                                             cmdReset, 1, 0),
                               SHELL_SUBCMD_SET_END);

SHELL_STATIC_SUBCMD_SET_CREATE(sub_wifi,
                               SHELL_CMD_ARG(scan, NULL, "List the networks in range",
                                             cmdScan, 1, 0),
                               SHELL_SUBCMD_SET_END);

SHELL_STATIC_SUBCMD_SET_CREATE(sub_pocket,
                               SHELL_CMD(config, &sub_config, "Device config", NULL),
                               SHELL_CMD(wifi, &sub_wifi, "Wi-Fi", NULL),
                               SHELL_SUBCMD_SET_END);

SHELL_CMD_REGISTER(pocket, &sub_pocket, "Bambuddy Pocket", NULL);

}  // namespace

void shellAttach(ConfigService& config) { atomic_ptr_set(&g_config, &config); }

}  // namespace zp
}  // namespace pocket
