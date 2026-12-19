// Unit tests for the Wi-Fi join strategy (src/platform/wifi_join.*):
// fast reconnect with the cached AP, fallback to a full join, retry after a
// timeout and cache invalidation.

#include <unity.h>

#include "fake_platform.h"
#include "platform/wifi_join.h"

using namespace pocket;

void setUp() {}
void tearDown() {}

namespace {

constexpr WifiJoinPolicy kPolicy{1000, 9000, 2, true};

WifiCache cachedFor(const char* ssid, uint8_t channel) {
  WifiCache c;
  c.ssidHash = wifiSsidHash(ssid);
  c.ap.channel = channel;
  return c;
}

void assertSameAp(const WifiAp& expected, const WifiAp& actual) {
  TEST_ASSERT_EQUAL_UINT8(expected.channel, actual.channel);
}

}  // namespace

void test_empty_cache_does_full_join_and_fills_cache() {
  FakeWifi wifi;
  WifiCache cache;
  const WifiJoinOutcome o = joinWifi(wifi, cache, kPolicy);
  TEST_ASSERT_EQUAL(WifiResult::Connected, o.result);
  TEST_ASSERT_EQUAL(WifiJoinPath::Full, o.path);
  TEST_ASSERT_EQUAL_UINT8(1, o.attempts);
  TEST_ASSERT_EQUAL_UINT(1, wifi.hints.size());
  TEST_ASSERT_EQUAL_UINT8(0, wifi.hints[0].channel);  // no hint
  TEST_ASSERT_EQUAL_UINT32(9000, wifi.timeouts[0]);
  TEST_ASSERT_EQUAL_UINT32(wifiSsidHash("testnet"), cache.ssidHash);
  assertSameAp(wifi.ap, cache.ap);
  TEST_ASSERT_EQUAL_UINT(0, wifi.disconnects);
}

void test_cached_ap_joins_fast() {
  FakeWifi wifi;
  WifiCache cache = cachedFor("testnet", 36);
  const WifiCache before = cache;
  wifi.ap = before.ap;
  const WifiJoinOutcome o = joinWifi(wifi, cache, kPolicy);
  TEST_ASSERT_EQUAL(WifiResult::Connected, o.result);
  TEST_ASSERT_EQUAL(WifiJoinPath::Fast, o.path);
  TEST_ASSERT_EQUAL_UINT8(1, o.attempts);
  TEST_ASSERT_EQUAL_UINT(1, wifi.hints.size());
  assertSameAp(before.ap, wifi.hints[0]);
  TEST_ASSERT_EQUAL_UINT32(1000, wifi.timeouts[0]);
  assertSameAp(before.ap, cache.ap);
  TEST_ASSERT_EQUAL_UINT(0, wifi.disconnects);
}

void test_fast_join_refreshes_cache_from_current_ap() {
  // Same network, but the driver reports a different AP / channel (roamed).
  FakeWifi wifi;
  WifiCache cache = cachedFor("testnet", 1);
  wifi.ap.channel = 11;
  joinWifi(wifi, cache, kPolicy);
  assertSameAp(wifi.ap, cache.ap);
}

void test_fast_failure_falls_back_to_full_join() {
  FakeWifi wifi;
  wifi.script = {WifiResult::Timeout, WifiResult::Connected};
  wifi.ap.channel = 44;  // the AP moved to another channel
  WifiCache cache = cachedFor("testnet", 36);
  const WifiJoinOutcome o = joinWifi(wifi, cache, kPolicy);
  TEST_ASSERT_EQUAL(WifiResult::Connected, o.result);
  TEST_ASSERT_EQUAL(WifiJoinPath::Full, o.path);
  TEST_ASSERT_EQUAL_UINT8(2, o.attempts);
  TEST_ASSERT_EQUAL_UINT(2, wifi.hints.size());
  TEST_ASSERT_EQUAL_UINT8(36, wifi.hints[0].channel);
  TEST_ASSERT_EQUAL_UINT8(0, wifi.hints[1].channel);
  TEST_ASSERT_EQUAL_UINT32(9000, wifi.timeouts[1]);
  TEST_ASSERT_EQUAL_UINT(1, wifi.disconnects);  // between fast and full
  assertSameAp(wifi.ap, cache.ap);              // refreshed
}

void test_fast_auth_failure_still_tries_full_join() {
  FakeWifi wifi;
  wifi.script = {WifiResult::AuthFailed, WifiResult::Connected};
  WifiCache cache = cachedFor("testnet", 6);
  const WifiJoinOutcome o = joinWifi(wifi, cache, kPolicy);
  TEST_ASSERT_EQUAL(WifiResult::Connected, o.result);
  TEST_ASSERT_EQUAL(WifiJoinPath::Full, o.path);
}

void test_everything_fails_clears_cache() {
  FakeWifi wifi;
  wifi.result = WifiResult::Timeout;
  WifiCache cache = cachedFor("testnet", 6);
  const WifiJoinOutcome o = joinWifi(wifi, cache, kPolicy);
  TEST_ASSERT_EQUAL(WifiResult::Timeout, o.result);
  TEST_ASSERT_EQUAL(WifiJoinPath::None, o.path);
  // The failed fast attempt counts as the first one: fast + one full join
  // (bounds the wake: fast + 1 full budget, not fast + 2).
  TEST_ASSERT_EQUAL_UINT8(2, o.attempts);
  TEST_ASSERT_EQUAL_UINT(1, wifi.disconnects);
  TEST_ASSERT_EQUAL_UINT8(0, cache.ap.channel);
  // Next wake: no fast attempt with the stale AP.
  wifi.hints.clear();
  joinWifi(wifi, cache, kPolicy);
  TEST_ASSERT_EQUAL_UINT8(0, wifi.hints[0].channel);
}

void test_full_timeout_is_retried_once_after_disconnect() {
  FakeWifi wifi;
  wifi.script = {WifiResult::Timeout, WifiResult::Connected};
  WifiCache cache;
  const WifiJoinOutcome o = joinWifi(wifi, cache, kPolicy);
  TEST_ASSERT_EQUAL(WifiResult::Connected, o.result);
  TEST_ASSERT_EQUAL(WifiJoinPath::Retry, o.path);
  TEST_ASSERT_EQUAL_UINT8(2, o.attempts);
  TEST_ASSERT_EQUAL_UINT(1, wifi.disconnects);
  TEST_ASSERT_EQUAL_UINT8(6, cache.ap.channel);
}

void test_no_ssid_is_retried() {
  FakeWifi wifi;
  wifi.script = {WifiResult::NoSsid, WifiResult::Connected};
  WifiCache cache;
  TEST_ASSERT_EQUAL(WifiJoinPath::Retry, joinWifi(wifi, cache, kPolicy).path);
}

void test_auth_failure_is_not_retried() {
  FakeWifi wifi;
  wifi.result = WifiResult::AuthFailed;
  WifiCache cache;
  const WifiJoinOutcome o = joinWifi(wifi, cache, kPolicy);
  TEST_ASSERT_EQUAL(WifiResult::AuthFailed, o.result);
  TEST_ASSERT_EQUAL_UINT8(1, o.attempts);
  TEST_ASSERT_EQUAL_UINT(0, wifi.disconnects);
}

void test_no_module_stops_at_once() {
  FakeWifi wifi;
  wifi.result = WifiResult::NoModule;
  WifiCache cache = cachedFor("testnet", 6);
  const WifiJoinOutcome o = joinWifi(wifi, cache, kPolicy);
  TEST_ASSERT_EQUAL(WifiResult::NoModule, o.result);
  TEST_ASSERT_EQUAL_UINT8(1, o.attempts);  // no full join after the fast one
  TEST_ASSERT_EQUAL_UINT8(0, cache.ap.channel);

  WifiCache empty;
  TEST_ASSERT_EQUAL_UINT8(1, joinWifi(wifi, empty, kPolicy).attempts);  // no retry
}

void test_single_attempt_policy_does_not_retry() {
  FakeWifi wifi;
  wifi.result = WifiResult::Timeout;
  WifiCache cache;
  const WifiJoinOutcome o = joinWifi(wifi, cache, WifiJoinPolicy{1000, 9000, 1, true});
  TEST_ASSERT_EQUAL_UINT8(1, o.attempts);
  WifiCache cache2;
  TEST_ASSERT_EQUAL_UINT8(1, joinWifi(wifi, cache2, WifiJoinPolicy{1000, 9000, 0, true}).attempts);
}

void test_cache_of_other_ssid_is_ignored() {
  FakeWifi wifi;
  WifiCache cache = cachedFor("othernet", 36);
  const WifiJoinOutcome o = joinWifi(wifi, cache, kPolicy);
  TEST_ASSERT_EQUAL(WifiJoinPath::Full, o.path);
  TEST_ASSERT_EQUAL_UINT8(0, wifi.hints[0].channel);
  TEST_ASSERT_EQUAL_UINT32(wifiSsidHash("testnet"), cache.ssidHash);
  TEST_ASSERT_EQUAL_UINT8(6, cache.ap.channel);
}

void test_unknown_ap_after_join_leaves_cache_empty() {
  FakeWifi wifi;
  wifi.ap.channel = 0;  // driver cannot tell the channel
  WifiCache cache = cachedFor("testnet", 6);
  const WifiJoinOutcome o = joinWifi(wifi, cache, kPolicy);
  TEST_ASSERT_EQUAL(WifiJoinPath::Fast, o.path);
  TEST_ASSERT_EQUAL_UINT8(0, cache.ap.channel);
  TEST_ASSERT_EQUAL_UINT32(0, cache.ssidHash);
}

void test_already_connected_is_a_no_op_success() {
  FakeWifi wifi;
  wifi.connected = true;
  WifiCache cache = cachedFor("testnet", 6);
  const WifiJoinOutcome o = joinWifi(wifi, cache, kPolicy);
  TEST_ASSERT_EQUAL(WifiResult::Connected, o.result);
  TEST_ASSERT_EQUAL_UINT(0, wifi.connects);
}

void test_fast_failure_with_single_attempt_policy_still_does_full_join() {
  FakeWifi wifi;
  wifi.script = {WifiResult::NoSsid, WifiResult::Connected};
  WifiCache cache = cachedFor("testnet", 36);
  const WifiJoinOutcome o = joinWifi(wifi, cache, WifiJoinPolicy{1000, 9000, 1, true});
  TEST_ASSERT_EQUAL(WifiResult::Connected, o.result);
  TEST_ASSERT_EQUAL_UINT8(2, o.attempts);
}

void test_fast_join_disabled_skips_cached_ap() {
  // The former Wio Terminal's RTL8720 (eRPC fw 2.1.3) rejects a channel-restricted join
  // within ~190 ms, so the fast path is off by default there: a cached AP
  // must not cost an attempt, and a failed first full join is still retried.
  FakeWifi wifi;
  WifiCache cache = cachedFor(wifi.ssid(), 5);
  wifi.script = {WifiResult::Timeout, WifiResult::Connected};
  wifi.ap = WifiAp{5};
  const WifiJoinOutcome o = joinWifi(wifi, cache, WifiJoinPolicy{1000, 9000, 2, false});
  TEST_ASSERT_EQUAL(WifiResult::Connected, o.result);
  TEST_ASSERT_EQUAL(WifiJoinPath::Retry, o.path);
  TEST_ASSERT_EQUAL_UINT8(2, o.attempts);
  TEST_ASSERT_EQUAL_UINT8(0, wifi.hints[0].channel);  // no hinted join
  TEST_ASSERT_EQUAL_UINT8(0, wifi.hints[1].channel);
  TEST_ASSERT_EQUAL_UINT8(5, cache.ap.channel);       // still learned
}

void test_failure_reason_mapping() {
  // Disconnect reason first (rpcWiFi / ESP-IDF codes) ...
  TEST_ASSERT_EQUAL(WifiResult::NoSsid,
                    wifiFailureResult(kWifiReasonNoApFound, WifiResult::Timeout));
  TEST_ASSERT_EQUAL(WifiResult::AuthFailed,
                    wifiFailureResult(kWifiReasonAuthFail, WifiResult::Timeout));
  TEST_ASSERT_EQUAL(WifiResult::AuthFailed,
                    wifiFailureResult(kWifiReasonAssocFail, WifiResult::Timeout));
  // ... and it wins over the driver status.
  TEST_ASSERT_EQUAL(WifiResult::NoSsid,
                    wifiFailureResult(kWifiReasonNoApFound, WifiResult::AuthFailed));
  // No or another reason: the status decides.
  TEST_ASSERT_EQUAL(WifiResult::Timeout, wifiFailureResult(0, WifiResult::Timeout));
  TEST_ASSERT_EQUAL(WifiResult::NoModule, wifiFailureResult(0, WifiResult::NoModule));
  TEST_ASSERT_EQUAL(WifiResult::NoSsid, wifiFailureResult(0, WifiResult::NoSsid));
  TEST_ASSERT_EQUAL(WifiResult::Timeout, wifiFailureResult(204, WifiResult::Timeout));
}

void test_path_names() {
  TEST_ASSERT_EQUAL_STRING("none", wifiJoinPathName(WifiJoinPath::None));
  TEST_ASSERT_EQUAL_STRING("fast", wifiJoinPathName(WifiJoinPath::Fast));
  TEST_ASSERT_EQUAL_STRING("full", wifiJoinPathName(WifiJoinPath::Full));
  TEST_ASSERT_EQUAL_STRING("retry", wifiJoinPathName(WifiJoinPath::Retry));
  TEST_ASSERT_NOT_EQUAL(wifiSsidHash("a"), wifiSsidHash("b"));
  TEST_ASSERT_EQUAL_UINT32(0, wifiSsidHash(nullptr));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_empty_cache_does_full_join_and_fills_cache);
  RUN_TEST(test_cached_ap_joins_fast);
  RUN_TEST(test_fast_join_refreshes_cache_from_current_ap);
  RUN_TEST(test_fast_failure_falls_back_to_full_join);
  RUN_TEST(test_fast_auth_failure_still_tries_full_join);
  RUN_TEST(test_everything_fails_clears_cache);
  RUN_TEST(test_full_timeout_is_retried_once_after_disconnect);
  RUN_TEST(test_no_ssid_is_retried);
  RUN_TEST(test_auth_failure_is_not_retried);
  RUN_TEST(test_no_module_stops_at_once);
  RUN_TEST(test_single_attempt_policy_does_not_retry);
  RUN_TEST(test_cache_of_other_ssid_is_ignored);
  RUN_TEST(test_unknown_ap_after_join_leaves_cache_empty);
  RUN_TEST(test_already_connected_is_a_no_op_success);
  RUN_TEST(test_fast_failure_with_single_attempt_policy_still_does_full_join);
  RUN_TEST(test_fast_join_disabled_skips_cached_ap);
  RUN_TEST(test_failure_reason_mapping);
  RUN_TEST(test_path_names);
  return UNITY_END();
}
