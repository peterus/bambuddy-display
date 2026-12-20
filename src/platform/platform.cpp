#include "platform/platform.h"

#include <string.h>

namespace pocket {

const char* wifiResultName(WifiResult r) {
  switch (r) {
    case WifiResult::Connected:
      return "Connected";
    case WifiResult::NoSsid:
      return "NoSsid";
    case WifiResult::AuthFailed:
      return "AuthFailed";
    case WifiResult::Timeout:
      return "Timeout";
    case WifiResult::NoModule:
      return "NoModule";
    case WifiResult::NotConfigured:
      return "NotConfigured";
  }
  return "?";
}

const char* wifiSecurityName(WifiSecurity s) {
  switch (s) {
    case WifiSecurity::Open:
      return "open";
    case WifiSecurity::Wep:
      return "WEP";
    case WifiSecurity::WpaPsk:
      return "WPA2";
    case WifiSecurity::Wpa3Sae:
      return "WPA3";
    case WifiSecurity::Enterprise:
      return "EAP";
    case WifiSecurity::Other:
      break;
  }
  return "other";
}

void WifiScanList::add(const WifiScanEntry& in) {
  WifiScanEntry e = in;
  e.ssid[sizeof e.ssid - 1] = '\0';
  if (e.ssid[0] == '\0') return;  // hidden network
  // Merge with the same SSID (another access point of the network).
  for (uint8_t i = 0; i < count; ++i) {
    if (strcmp(items[i].ssid, e.ssid) != 0) continue;
    if (items[i].rssi >= e.rssi) return;
    for (uint8_t j = i; j + 1 < count; ++j) items[j] = items[j + 1];
    --count;
    break;
  }
  uint8_t pos = 0;
  while (pos < count && items[pos].rssi >= e.rssi) ++pos;
  if (pos >= kWifiScanMax) return;  // full and weaker than all
  const uint8_t last = count < kWifiScanMax ? count : kWifiScanMax - 1;
  for (uint8_t j = last; j > pos; --j) items[j] = items[j - 1];
  items[pos] = e;
  if (count < kWifiScanMax) ++count;
}

const char* wakeCauseName(WakeCause c) {
  switch (c) {
    case WakeCause::PowerOn:
      return "PowerOn";
    case WakeCause::Timer:
      return "Timer";
    case WakeCause::Button:
      return "Button";
    case WakeCause::Watchdog:
      return "Watchdog";
    case WakeCause::Motion:
      return "Motion";
  }
  return "?";
}

}  // namespace pocket
