#pragma once
// Wi-Fi join strategy on top of IWifi (one attempt per IWifi::join call).
//
// A full join scans every channel for the network before associating, which
// dominates the wake time on a slow radio (docs/power.md). The channel of the
// last successful join is therefore cached in the persisted state and the
// next wake tries it first:
//
//   cached AP?  ── yes ──► fast attempt (short budget) ── ok ──► done
//        │                       │ failed: drop cache, disconnect
//        no                      ▼
//        └──────────────► full attempt ── ok ──► cache AP ──► done
//                                │ Timeout / NoSsid: disconnect
//                                ▼
//                         full attempt (retry) ── ok ──► cache AP ──► done
//
// A failed fast attempt counts as the first attempt: after it, only one full
// join runs. That bounds the Wi-Fi time of a wake to fast + one full budget
// (or two full budgets without a cache), each driver call below the 16 s
// watchdog.
//
// AuthFailed and NoModule are not retried: another attempt cannot fix a
// wrong password or a dead co-processor. The cache is keyed by a hash of the
// SSID, so a firmware with another network ignores it.

#include <stdint.h>

#include "config.h"
#include "platform/platform.h"

namespace pocket {

/// Persisted (part of PersistentState): trivially copyable.
struct WifiCache {
  uint32_t ssidHash = 0;  ///< crc32 of the SSID the AP belongs to
  WifiAp ap;              ///< ap.channel == 0: empty
};

struct WifiJoinPolicy {
  /// Budget of the fast attempt with the cached AP.
  uint32_t fastTimeoutMs = config::kWifiFastJoinTimeoutMs;
  /// Budget of each full attempt (scan + associate + DHCP).
  uint32_t fullTimeoutMs = config::kWifiJoinTimeoutMs;
  /// Full attempts when the first one times out (1 = no retry). A failed
  /// fast attempt uses up one of them; at least one full join always runs.
  uint8_t fullAttempts = config::kWifiJoinAttempts;
  /// Try the cached AP first. Off by default (config::kWifiFastJoin).
  bool fastJoin = config::kWifiFastJoin;
};

enum class WifiJoinPath : uint8_t {
  None = 0,  ///< not connected
  Fast,      ///< fast attempt with the cached AP
  Full,      ///< first full attempt
  Retry,     ///< a later full attempt
};

const char* wifiJoinPathName(WifiJoinPath p);

struct WifiJoinOutcome {
  WifiResult result = WifiResult::Timeout;
  WifiJoinPath path = WifiJoinPath::None;
  uint8_t attempts = 0;  ///< IWifi::join calls made
};

/// Disconnect reasons that tell why a join failed (ESP-IDF wifi_err_reason_t
/// values, as rpcWiFi reports them in its STA_DISCONNECTED event).
constexpr uint8_t kWifiReasonNoApFound = 201;
constexpr uint8_t kWifiReasonAuthFail = 202;
constexpr uint8_t kWifiReasonAssocFail = 203;

/// Result of a failed join attempt: the disconnect `reason` (0 = none) when
/// it tells (no AP found -> NoSsid, auth/assoc failure -> AuthFailed, as
/// rpcWiFi maps it), otherwise `statusResult`, the driver status mapped.
WifiResult wifiFailureResult(uint8_t reason, WifiResult statusResult);

/// Hash stored in WifiCache::ssidHash.
uint32_t wifiSsidHash(const char* ssid);

/// Joins the network, trying `cache` first, and updates `cache`: refreshed
/// after a successful join, cleared when the cached AP failed or belongs to
/// another SSID. The caller persists it.
WifiJoinOutcome joinWifi(IWifi& wifi, WifiCache& cache, const WifiJoinPolicy& policy = {});

}  // namespace pocket
