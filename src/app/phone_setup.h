#pragma once
// "Am Handy eingeben": a tiny HTTP server on the LAN through which a phone
// enters what is annoying to type on the device (the Bambuddy URL, the long
// API key, optionally a new Wi-Fi network).
//
// Lifetime: the GUI starts it when its screen opens (start()) and stops it
// when the screen goes (stop()); it also stops by itself after
// kPhoneSetupMaxMs, after a stored submission has been answered, and after
// kPhoneSetupMaxLockouts lockouts. The device must already be on Wi-Fi
// (station mode): its address is shown as http://<ip>/ together with a
// random six-digit PIN.
//
// Protocol (net/http_server.h): one request per connection, one connection
// at a time, polled from the app thread (poll(), every loop pass; no thread
// of its own). GET / returns the static page (app/phone_setup_page.h);
// POST /setup takes the form (pin, url, key, ssid, pass). Nothing stored
// is ever sent back: the page has no values in it and no request reads one.
//
// Security (plain HTTP on the LAN, see docs/zephyr.md "Setup via phone"):
//   - the PIN comes from IRandom (uniform over 000000..999999), is
//     compared in constant time and is single-use: a stored submission
//     consumes it (the server then stops);
//   - kPhoneSetupMaxTries wrong PINs: a new PIN on the display and no
//     attempt for kPhoneSetupLockMs; kPhoneSetupMaxLockouts lockouts: stop;
//   - POST only for changes, Content-Type x-www-form-urlencoded plus the
//     header X-Pocket-Setup: 1 (other origins would need a CORS preflight,
//     which is never answered; no CORS headers are ever sent);
//   - Host must be the device's IP (with or without :80): a DNS-rebinding
//     page under another name is turned away;
//   - head and body have fixed limits (kServerMaxHead, kPhoneSetupMaxBody),
//     a connection that does not finish its request in kPhoneSetupReadMs
//     is dropped;
//   - values go through ConfigService::set() (validated, all or nothing);
//     the log names keys, never values.
//
// After a stored submission without a Wi-Fi change the request is held
// open (state Testing, the listening socket closed) until the GUI has run
// the connection test and reports its outcome (finish()); the phone shows
// the same result as the display. With a Wi-Fi change the values are
// checked, answered at once, and stored kPhoneSetupApplyDelayMs later (once
// stored, the device leaves the network the phone is on); then Done, and
// the display shows the test.

#include <stddef.h>
#include <stdint.h>

#include "app/config_service.h"
#include "core/phone_setup_state.h"
#include "platform/platform.h"

namespace pocket {

constexpr uint16_t kPhoneSetupPort = 80;
constexpr uint32_t kPhoneSetupMaxMs = 5 * 60 * 1000;
constexpr uint32_t kPhoneSetupReadMs = 5000;
/// A connection that has sent nothing (a browser's pre-connect) is dropped
/// sooner: only one is served at a time.
constexpr uint32_t kPhoneSetupIdleMs = 1500;
/// A new Wi-Fi network is stored this long after its answer was queued
/// (the device leaves the phone's network once it is stored).
constexpr uint32_t kPhoneSetupApplyDelayMs = 1500;
/// Longest wait for the connection test's outcome (then "see the display").
constexpr uint32_t kPhoneSetupResultMs = 90 * 1000;
constexpr uint8_t kPhoneSetupMaxTries = 5;
constexpr uint32_t kPhoneSetupLockMs = 30 * 1000;
constexpr uint8_t kPhoneSetupMaxLockouts = 3;
constexpr size_t kPhoneSetupMaxBody = 1024;
/// Receive / response buffer the caller provides (head + body).
constexpr size_t kPhoneSetupBufferBytes = 3584;

/// `given` is the six-digit PIN `expected`; constant time over the digits.
bool pinMatches(const char* expected, const char* given);

class PhoneSetup {
 public:
  using LogFn = void (*)(const char* line);

  /// `buf` (kPhoneSetupBufferBytes) holds one request and its answer;
  /// `log` (may be null) gets one line per event, never a value.
  PhoneSetup(ITcpListener& net, IWifi& wifi, IClock& clock, IRandom& random,
             ConfigService& config, char* buf, size_t size, LogFn log = nullptr);

  /// Starts listening with a new PIN (stops a running session first).
  /// False if the device has no LAN address (NoWifi) or no socket / no
  /// random source (Failed); status() says which.
  bool start();
  /// Stops listening and drops any connection (a phone waiting for the
  /// test's outcome is told to look at the display). A Wi-Fi change the
  /// phone was already told about (kPhoneSetupApplyDelayMs) is stored now
  /// (state Done, the device leaves the network); otherwise state Off.
  void stop();
  /// Every loop pass: accepts, reads, answers, times out.
  void poll();
  /// Listening, or an answer is still on its way.
  bool active() const;
  void status(PhoneSetupStatus& out) const;
  /// The outcome of the connection test the stored values asked for
  /// (state Testing): answered to the phone, then the server stops.
  void finish(bool ok, const char* message);

 private:
  enum class Conn : uint8_t { None = 0, Reading, Held, Writing };

  bool newPin();
  /// Sends what the socket takes now; true once all is out (or the peer
  /// is gone).
  bool flush();
  /// Stores the checked Wi-Fi submission (see kPhoneSetupApplyDelayMs).
  void applyWifi();
  void wipePending();
  void handle();
  void handleSubmit(const char* body, size_t len);
  /// Answer with a JSON body {"ok":..,"retry":..,"msg":".."}; `retry`:
  /// the phone may send again (the server keeps listening).
  void respondJson(int status, bool ok, bool retry, const char* msg);
  void respond(int status, const char* type, const char* body, size_t bodyLen,
               const char* extra = nullptr);
  void closeConn();
  void end(PhoneSetupState s);
  void log(const char* fmt, ...) const;
  bool hostOk(const char* host) const;
  void bump() { ++seq_; }

  ITcpListener& net_;
  IWifi& wifi_;
  IClock& clock_;
  IRandom& random_;
  ConfigService& config_;
  char* buf_;
  size_t size_;
  LogFn log_;

  PhoneSetupState state_ = PhoneSetupState::Off;
  char ip_[16] = {};
  char pin_[kPhoneSetupPinDigits + 1] = {};
  uint32_t startMs_ = 0;
  uint8_t tries_ = 0;        ///< wrong PINs for the current PIN
  uint8_t lockouts_ = 0;
  bool locked_ = false;
  uint32_t lockMs_ = 0;      ///< start of the lockout
  bool wifiChanged_ = false;
  bool serverChanged_ = false;
  uint32_t seq_ = 0;
  uint32_t now_ = 0;         ///< clock reading of the current pass

  // A checked Wi-Fi submission waiting for its answer to go out.
  bool applyPending_ = false;
  uint32_t applyMs_ = 0;
  char pendUrl_[kServerUrlMax + 2] = {};
  char pendKey_[kApiKeyMax + 2] = {};
  char pendSsid_[kWifiSsidMax + 2] = {};
  char pendPass_[kWifiPasswordMax + 2] = {};

  Conn conn_ = Conn::None;
  uint32_t connMs_ = 0;      ///< accept / hold time
  size_t rx_ = 0;            ///< bytes in buf_
  // The answer: head (and a short body) in buf_, or a static body.
  const char* out_ = nullptr;
  size_t outLen_ = 0;
  const char* out2_ = nullptr;
  size_t out2Len_ = 0;
};

}  // namespace pocket
