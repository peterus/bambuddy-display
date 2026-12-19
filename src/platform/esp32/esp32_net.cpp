// ESP32: Wi-Fi station, SNTP and TCP over the Arduino WiFi library.
// Unlike the Wio's eRPC radio, the IDF Wi-Fi driver is asynchronous: a join
// is started and then polled, so the watchdog is fed throughout.

#include <Arduino.h>
#include <esp_idf_version.h>
#include <esp_random.h>
#include <esp_wifi.h>
#include <stdio.h>

#include "config.h"
#include "platform/esp32/esp32_board.h"
#include "platform/sntp.h"
#include "platform/wifi_join.h"

namespace pocket {
namespace esp32 {

namespace {

constexpr uint32_t kPollStepMs = 50;
/// A disconnect reason in the first moments of a join is not final: without
/// a preceding scan the driver reports AUTH_FAIL (202) about 0.3 s after
/// begin() and still connects ~0.4 s later (seen on the CYD, IDF 4.4).
/// Only a reason that is still there after this grace ends the attempt early.
constexpr uint32_t kEarlyReasonGraceMs = 3000;
constexpr uint16_t kNtpLocalPort = 2390;

/// Reason of the last STA_DISCONNECTED event (0 = none since the join
/// started): WiFi.status() alone cannot tell a wrong password from a
/// missing network.
volatile uint8_t g_lastDisconnectReason = 0;

void onStaDisconnected(arduino_event_id_t /*event*/, arduino_event_info_t info) {
  g_lastDisconnectReason = info.wifi_sta_disconnected.reason;
}

static_assert(kWifiReasonNoApFound == WIFI_REASON_NO_AP_FOUND &&
                  kWifiReasonAuthFail == WIFI_REASON_AUTH_FAIL &&
                  kWifiReasonAssocFail == WIFI_REASON_ASSOC_FAIL,
              "disconnect reasons out of sync with the IDF");

WifiResult statusResult(wl_status_t status) {
  switch (status) {
    case WL_NO_SSID_AVAIL:
      return WifiResult::NoSsid;
    case WL_CONNECT_FAILED:
      return WifiResult::AuthFailed;
    case WL_NO_SHIELD:
      return WifiResult::NoModule;
    default:
      return WifiResult::Timeout;
  }
}

/// DNS lookup (a literal address is parsed without one). The core blocks for
/// up to ~31 s without a way to feed the watchdog, which is why
/// kWatchdogSec is longer than that.
bool resolve(const char* host, IPAddress& out) {
  feedWatchdog();
  const bool ok = WiFi.hostByName(host, out) == 1 && static_cast<uint32_t>(out) != 0;
  feedWatchdog();
  return ok;
}

uint64_t randomNonce() {
  // Hardware RNG; with the radio on (we are connected) it is true random.
  const uint64_t hi = esp_random();
  return (hi << 32) | esp_random();
}

}  // namespace

// --- Esp32Wifi ---------------------------------------------------------------------

WifiResult Esp32Wifi::join(const WifiAp* hint, uint32_t timeoutMs) {
  if (WiFi.status() == WL_CONNECTED) return WifiResult::Connected;
  feedWatchdog();
  if (!started_) {
    // No credentials in the IDF's NVS and no reconnects behind the app's
    // back: the app decides when to join (platform/wifi_join.h).
    WiFi.persistent(false);
    WiFi.onEvent(onStaDisconnected, ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(false);
    // The default fast scan takes the first access point of the network it
    // finds, which in a mesh is often a weak one (seen: -74 dBm chosen over
    // -41 dBm, first attempt timed out). Scan all channels, take the
    // strongest.
    WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);
    WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);
    if (staticIp_.ip != 0) {
      // On failure the station stays on DHCP.
      WiFi.config(IPAddress(staticIp_.ip), IPAddress(staticIp_.gateway),
                  IPAddress(staticIp_.subnet), IPAddress(staticIp_.dns));
    }
    started_ = true;
  } else if (WiFi.getMode() != WIFI_STA) {
    WiFi.mode(WIFI_STA);  // after powerOff()
  }
  g_lastDisconnectReason = 0;
  const uint32_t start = ::millis();
  // With a channel the driver scans only that one (fast reconnect).
  const int32_t channel = hint != nullptr ? hint->channel : 0;
  WiFi.begin(ssid_, password_, channel);
  wl_status_t last = WiFi.status();
  while (::millis() - start < timeoutMs) {
    last = WiFi.status();
    if (last == WL_CONNECTED) return WifiResult::Connected;
    // A final failure of this attempt (the status alone may still be the
    // one of an earlier attempt): no point in waiting for the rest of the
    // budget. Early reasons may be transient, see kEarlyReasonGraceMs.
    const uint8_t reason = g_lastDisconnectReason;
    if ((reason == kWifiReasonNoApFound || reason == kWifiReasonAuthFail) &&
        ::millis() - start >= kEarlyReasonGraceMs) {
      break;
    }
    feedWatchdog();
    delay(kPollStepMs);
  }
  return wifiFailureResult(g_lastDisconnectReason, statusResult(last));
}

void Esp32Wifi::disconnect() {
  feedWatchdog();
  WiFi.disconnect(false);
}

bool Esp32Wifi::currentAp(WifiAp& out) {
  if (!isConnected()) return false;
  const int32_t channel = WiFi.channel();
  if (channel <= 0 || channel > 255) return false;
  out.channel = static_cast<uint8_t>(channel);
  return true;
}

bool Esp32Wifi::isConnected() { return WiFi.status() == WL_CONNECTED; }

int16_t Esp32Wifi::rssi() { return isConnected() ? static_cast<int16_t>(WiFi.RSSI()) : 0; }

void Esp32Wifi::powerOff() {
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
}

bool Esp32Wifi::localIp(char* buf, size_t size) {
  if (size > 0) buf[0] = '\0';
  if (!isConnected() || size == 0) return false;
  const IPAddress ip = WiFi.localIP();
  snprintf(buf, size, "%u.%u.%u.%u", static_cast<unsigned>(ip[0]), static_cast<unsigned>(ip[1]),
           static_cast<unsigned>(ip[2]), static_cast<unsigned>(ip[3]));
  return true;
}

const char* Esp32Wifi::radioFirmware() { return esp_get_idf_version(); }

// --- Esp32TimeSync -----------------------------------------------------------------

bool Esp32TimeSync::sync(uint32_t timeoutMs, int64_t& epochOut) {
  if (WiFi.status() != WL_CONNECTED) return false;
  WiFiUDP udp;
  if (udp.begin(kNtpLocalPort) == 0) return false;

  uint8_t packet[kNtpPacketSize];
  // Random nonce: an off-path sender cannot guess it, so a forged reply
  // fails parseNtpReply's originate check.
  const uint64_t nonce = randomNonce();
  buildNtpRequest(packet, nonce);

  IPAddress serverIp;
  if (!resolve(server_, serverIp)) {
    udp.stop();
    return false;
  }
  bool ok = false;
  const uint32_t start = ::millis();
  if (udp.beginPacket(serverIp, 123) != 0) {
    udp.write(packet, sizeof packet);
    if (udp.endPacket() != 0) {
      while (::millis() - start < timeoutMs) {
        const int n = udp.parsePacket();
        if (n >= static_cast<int>(kNtpPacketSize)) {
          uint8_t reply[kNtpPacketSize];
          const int got = udp.read(reply, sizeof reply);
          if (got == static_cast<int>(kNtpPacketSize) &&
              parseNtpReply(reply, sizeof reply, nonce, epochOut)) {
            ok = true;
            break;
          }
        }
        feedWatchdog();
        delay(10);
      }
    }
  }
  udp.stop();
  return ok;
}

// --- Esp32TcpConnection --------------------------------------------------------------

bool Esp32TcpConnection::linkUp() { return WiFi.status() == WL_CONNECTED; }

bool Esp32TcpConnection::expired() {
  if (!timedOut_ && ::millis() - start_ >= timeoutMs_) timedOut_ = true;
  return timedOut_;
}

bool Esp32TcpConnection::connect(const char* host, uint16_t port, uint32_t timeoutMs) {
  start_ = ::millis();
  timeoutMs_ = timeoutMs;
  timedOut_ = false;
  // The DNS lookup has its own (core) timeout and counts against the
  // request deadline; the TCP handshake blocks without feeding the
  // watchdog: bound it by the normal request budget even when the
  // whole-request deadline is longer (OTA image download).
  IPAddress ip;
  if (!resolve(host, ip) || expired()) {
    expired();
    return false;
  }
  const uint32_t connectMs = timeoutMs < config::kHttpTimeoutMs ? timeoutMs : config::kHttpTimeoutMs;
  const int ok = client_.connect(ip, port, static_cast<int32_t>(connectMs));
  feedWatchdog();
  if (ok != 1) {
    expired();
    return false;
  }
  return !expired();
}

bool Esp32TcpConnection::write(const char* data, size_t length) {
  size_t sent = 0;
  while (sent < length) {
    if (expired()) return false;
    const size_t n = client_.write(reinterpret_cast<const uint8_t*>(data) + sent, length - sent);
    if (n == 0) return false;
    sent += n;
    feedWatchdog();
  }
  return true;
}

bool Esp32TcpConnection::waitForData() {
  for (;;) {
    // The deadline bounds the whole request, also while data keeps coming
    // (a large camera JPEG is decoded as it arrives); within it, feeding the
    // watchdog here is safe.
    if (expired()) return false;
    feedWatchdog();
    if (client_.available() > 0) return true;
    if (!client_.connected()) return client_.available() > 0;
    delay(2);
  }
}

int Esp32TcpConnection::read() {
  if (!waitForData()) return -1;
  return client_.read();
}

size_t Esp32TcpConnection::readBytes(char* buffer, size_t length) {
  size_t got = 0;
  while (got < length && waitForData()) {
    const int avail = client_.available();
    size_t want = length - got;
    if (avail > 0 && static_cast<size_t>(avail) < want) want = static_cast<size_t>(avail);
    const int n = client_.read(reinterpret_cast<uint8_t*>(buffer) + got, want);
    if (n <= 0) break;
    got += static_cast<size_t>(n);
  }
  return got;
}

void Esp32TcpConnection::stop() { client_.stop(); }

}  // namespace esp32
}  // namespace pocket
