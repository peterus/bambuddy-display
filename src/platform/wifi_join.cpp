#include "platform/wifi_join.h"

#include <string.h>

#include "platform/persist.h"

namespace pocket {

namespace {

bool retryable(WifiResult r) { return r == WifiResult::Timeout || r == WifiResult::NoSsid; }

void remember(IWifi& wifi, WifiCache& cache, uint32_t ssidHash) {
  WifiAp ap;
  if (wifi.currentAp(ap) && ap.channel != 0) {
    cache.ssidHash = ssidHash;
    cache.ap = ap;
  } else {
    cache = WifiCache{};
  }
}

}  // namespace

const char* wifiJoinPathName(WifiJoinPath p) {
  switch (p) {
    case WifiJoinPath::None:
      return "none";
    case WifiJoinPath::Fast:
      return "fast";
    case WifiJoinPath::Full:
      return "full";
    case WifiJoinPath::Retry:
      return "retry";
  }
  return "?";
}

WifiResult wifiFailureResult(uint8_t reason, WifiResult statusResult) {
  switch (reason) {
    case kWifiReasonNoApFound:
      return WifiResult::NoSsid;
    case kWifiReasonAuthFail:
    case kWifiReasonAssocFail:
      return WifiResult::AuthFailed;
    default:
      return statusResult;
  }
}

uint32_t wifiSsidHash(const char* ssid) {
  return crc32(ssid, ssid != nullptr ? strlen(ssid) : 0);
}

WifiJoinOutcome joinWifi(IWifi& wifi, WifiCache& cache, const WifiJoinPolicy& policy) {
  WifiJoinOutcome out;
  const uint32_t ssidHash = wifiSsidHash(wifi.ssid());
  if (cache.ssidHash != ssidHash) cache = WifiCache{};

  if (policy.fastJoin && cache.ap.channel != 0) {
    const WifiAp hint = cache.ap;
    ++out.attempts;
    out.result = wifi.join(&hint, policy.fastTimeoutMs);
    if (out.result == WifiResult::Connected) {
      out.path = WifiJoinPath::Fast;
      remember(wifi, cache, ssidHash);
      return out;
    }
    // The AP moved or is gone: forget it, a full join finds the new one.
    cache = WifiCache{};
    if (out.result == WifiResult::NoModule) return out;
    wifi.disconnect();
  }

  uint8_t attempts = policy.fullAttempts;
  if (out.attempts > 0 && attempts > 0) --attempts;  // the fast one counted
  if (attempts == 0) attempts = 1;
  for (uint8_t i = 0; i < attempts; ++i) {
    if (i > 0) wifi.disconnect();
    ++out.attempts;
    out.result = wifi.join(nullptr, policy.fullTimeoutMs);
    if (out.result == WifiResult::Connected) {
      out.path = i == 0 ? WifiJoinPath::Full : WifiJoinPath::Retry;
      remember(wifi, cache, ssidHash);
      return out;
    }
    if (!retryable(out.result)) break;
  }
  return out;
}

}  // namespace pocket
