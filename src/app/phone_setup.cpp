#include "app/phone_setup.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "app/phone_setup_page.h"
#include "net/http_server.h"
#include "ui/format.h"

namespace pocket {

namespace {

/// Largest multiple of 10^6 that fits 32 bits: values above are redrawn, so
/// every PIN is equally likely.
constexpr uint32_t kPinRange = 1000000u;
constexpr uint32_t kPinLimit = 4294000000u;

const char* keyLabel(ConfigKey k) {
  switch (k) {
    case ConfigKey::ServerUrl: return "Bambuddy-Adresse";
    case ConfigKey::ApiKey: return "API-Schlüssel";
    case ConfigKey::WifiSsid: return "WLAN-Name";
    case ConfigKey::WifiPassword: return "WLAN-Passwort";
    default: break;
  }
  return configKeyName(k);
}

/// Overwrites a buffer that held a secret (not optimised away).
void wipe(void* p, size_t n) {
  volatile unsigned char* v = static_cast<volatile unsigned char*>(p);
  while (n-- > 0) *v++ = 0;
}

}  // namespace

bool pinMatches(const char* expected, const char* given) {
  // Constant time over the PIN digits: the position of the first wrong
  // digit is not given away by the time an answer takes.
  const size_t n = strnlen(given, kPhoneSetupPinDigits + 1);
  unsigned diff = n != kPhoneSetupPinDigits ? 1u : 0u;
  for (size_t i = 0; i < kPhoneSetupPinDigits; ++i) {
    const unsigned char g = i < n ? static_cast<unsigned char>(given[i]) : 0;
    diff |= static_cast<unsigned>(static_cast<unsigned char>(expected[i]) ^ g);
  }
  return diff == 0 && expected[0] != '\0';
}

PhoneSetup::PhoneSetup(ITcpListener& net, IWifi& wifi, IClock& clock, IRandom& random,
                       ConfigService& config, char* buf, size_t size, LogFn log)
    : net_(net),
      wifi_(wifi),
      clock_(clock),
      random_(random),
      config_(config),
      buf_(buf),
      size_(size),
      log_(log) {}

void PhoneSetup::log(const char* fmt, ...) const {
  if (log_ == nullptr) return;
  char line[96];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(line, sizeof line, fmt, ap);
  va_end(ap);
  log_(line);
}

bool PhoneSetup::newPin() {
  for (int i = 0; i < 16; ++i) {
    uint32_t v = 0;
    if (!random_.fill(&v, sizeof v)) return false;
    if (v >= kPinLimit) continue;
    snprintf(pin_, sizeof pin_, "%06u", static_cast<unsigned>(v % kPinRange));
    return true;
  }
  return false;
}

bool PhoneSetup::start() {
  stop();
  tries_ = 0;
  lockouts_ = 0;
  locked_ = false;
  wifiChanged_ = false;
  serverChanged_ = false;
  bump();
  if (size_ < kPhoneSetupBufferBytes || !wifi_.isConnected() || !wifi_.localIp(ip_, sizeof ip_) ||
      ip_[0] == '\0') {
    state_ = size_ < kPhoneSetupBufferBytes ? PhoneSetupState::Failed : PhoneSetupState::NoWifi;
    log("phone setup: not started (%s)", size_ < kPhoneSetupBufferBytes ? "no buffer" : "no Wi-Fi");
    return false;
  }
  if (!newPin()) {
    state_ = PhoneSetupState::Failed;
    log("phone setup: not started (no random source)");
    return false;
  }
  if (!net_.open(kPhoneSetupPort)) {
    wipe(pin_, sizeof pin_);
    state_ = PhoneSetupState::Failed;
    log("phone setup: not started (cannot listen on port %u)", kPhoneSetupPort);
    return false;
  }
  startMs_ = clock_.millis();
  state_ = PhoneSetupState::Waiting;
  log("phone setup: listening on http://%s/ for %u s", ip_,
      static_cast<unsigned>(kPhoneSetupMaxMs / 1000));
  return true;
}

void PhoneSetup::stop() {
  const bool running = state_ == PhoneSetupState::Waiting || state_ == PhoneSetupState::Testing ||
                       conn_ != Conn::None;
  if (conn_ == Conn::Held) {
    // The phone still waits: one last try to tell it (whatever fits the
    // socket buffer now).
    now_ = clock_.millis();
    respondJson(200, true, false, "Gespeichert. Das Ergebnis des Verbindungstests zeigt das Display.");
    flush();
  }
  // A Wi-Fi change the phone was already told about is kept.
  if (applyPending_) {
    applyWifi();  // Done (stored) or Expired
    if (running) log("phone setup: stopped");
    return;
  }
  closeConn();
  net_.close();
  wipe(pin_, sizeof pin_);
  if (running) log("phone setup: stopped");
  if (state_ != PhoneSetupState::Off) {
    state_ = PhoneSetupState::Off;
    bump();
  }
}

void PhoneSetup::end(PhoneSetupState s) {
  closeConn();
  net_.close();
  wipe(pin_, sizeof pin_);
  state_ = s;
  bump();
}

bool PhoneSetup::active() const {
  return state_ == PhoneSetupState::Waiting || state_ == PhoneSetupState::Testing ||
         conn_ != Conn::None;
}

void PhoneSetup::status(PhoneSetupStatus& out) const {
  out = PhoneSetupStatus{};
  out.state = state_;
  out.seq = seq_;
  out.wifiChanged = wifiChanged_;
  out.serverChanged = serverChanged_;
  if (state_ != PhoneSetupState::Waiting) return;
  snprintf(out.url, sizeof out.url, "http://%s/", ip_);
  memcpy(out.pin, pin_, sizeof out.pin);
  const uint32_t now = clock_.millis();
  const uint32_t elapsed = now - startMs_;
  out.remainingSec = elapsed < kPhoneSetupMaxMs ? (kPhoneSetupMaxMs - elapsed + 999) / 1000 : 0;
  if (locked_ && now - lockMs_ < kPhoneSetupLockMs) {
    out.lockedSec = (kPhoneSetupLockMs - (now - lockMs_) + 999) / 1000;
  }
}

void PhoneSetup::closeConn() {
  if (conn_ != Conn::None) net_.drop();
  conn_ = Conn::None;
  if (rx_ > 0) wipe(buf_, rx_ < size_ ? rx_ : size_);  // may hold a key
  rx_ = 0;
  outLen_ = out2Len_ = 0;
  out_ = out2_ = nullptr;
}

bool PhoneSetup::hostOk(const char* host) const {
  const size_t n = strlen(ip_);
  if (n == 0 || strncmp(host, ip_, n) != 0) return false;
  return host[n] == '\0' || strcmp(host + n, ":80") == 0;
}

void PhoneSetup::poll() {
  if (state_ != PhoneSetupState::Waiting && state_ != PhoneSetupState::Testing &&
      conn_ == Conn::None) {
    return;
  }
  // One clock reading per pass: every deadline below and every time
  // stamp taken in handle() / respond() use it (no wrap-around between two
  // readings).
  now_ = clock_.millis();
  const uint32_t now = now_;
  if (locked_ && now - lockMs_ >= kPhoneSetupLockMs) {
    locked_ = false;
    bump();
  }
  if (applyPending_ && conn_ == Conn::None && now - applyMs_ >= kPhoneSetupApplyDelayMs) {
    applyWifi();
    return;
  }
  if (state_ == PhoneSetupState::Waiting && !applyPending_ && now - startMs_ >= kPhoneSetupMaxMs) {
    log("phone setup: time is up");
    end(PhoneSetupState::Expired);
    return;
  }
  if (conn_ == Conn::None) {
    if (state_ != PhoneSetupState::Waiting || applyPending_ || !net_.accept()) return;
    conn_ = Conn::Reading;
    connMs_ = now;
    rx_ = 0;
  }

  if (conn_ == Conn::Reading) {
    // Read first: after a long pass of the app (a connection test) the
    // request may be complete although its deadline has passed.
    bool eof = false;
    while (rx_ + 1 < size_) {
      const int n = net_.read(buf_ + rx_, size_ - 1 - rx_);
      if (n < 0) {
        eof = true;  // closed (maybe only its sending half) or an error
        break;
      }
      if (n == 0) break;
      rx_ += static_cast<size_t>(n);
    }
    if (rx_ > 0) handle();
    if (conn_ == Conn::Reading) {
      // An idle connection (a browser's speculative pre-connect) must not
      // block the one that carries the request for long.
      const uint32_t limit = rx_ == 0 ? kPhoneSetupIdleMs : kPhoneSetupReadMs;
      if (eof || now - connMs_ >= limit) {
        closeConn();  // no answer
        return;
      }
    }
  }

  if (conn_ == Conn::Held && now - connMs_ >= kPhoneSetupResultMs) {
    // The GUI never reported (its screen went): the display has the result.
    state_ = PhoneSetupState::Done;
    bump();
    respondJson(200, true, false,
                "Gespeichert. Das Ergebnis des Verbindungstests zeigt das Display.");
  }

  if (conn_ == Conn::Writing) {
    if (!flush() && now - connMs_ < kPhoneSetupReadMs) return;  // try again next pass
    closeConn();
    // A final answer: the server goes with it.
    if (state_ != PhoneSetupState::Waiting) net_.close();
  }
}

bool PhoneSetup::flush() {
  {
    while (outLen_ > 0 || out2Len_ > 0) {
      const bool first = outLen_ > 0;
      const char* p = first ? out_ : out2_;
      size_t& left = first ? outLen_ : out2Len_;
      const int w = net_.write(p, left);
      if (w < 0) return true;  // gone: nothing more to send
      if (w == 0) return false;  // send buffer full
      const size_t sent = static_cast<size_t>(w) < left ? static_cast<size_t>(w) : left;
      if (first) {
        out_ += sent;
      } else {
        out2_ += sent;
      }
      left -= sent;
    }
  }
  return true;
}

void PhoneSetup::handle() {
  ServerRequest r;
  const HeadParse pr = parseRequestHead(buf_, rx_, r);
  if (pr == HeadParse::Incomplete) {
    if (rx_ + 1 >= size_) respondJson(431, false, true, "Anfrage zu groß.");
    return;
  }
  if (pr == HeadParse::TooLarge) {
    respondJson(431, false, true, "Anfrage zu groß.");
    return;
  }
  if (pr == HeadParse::Malformed) {
    respondJson(400, false, true, "Ungültige Anfrage.");
    return;
  }
  // A body is read completely before anything is answered.
  size_t bodyLen = 0;
  if (r.method == ServerMethod::Post) {
    if (r.chunked || r.contentLength < 0) {
      respondJson(411, false, true, "Ungültige Anfrage.");
      return;
    }
    if (static_cast<size_t>(r.contentLength) > kPhoneSetupMaxBody ||
        r.headBytes + static_cast<size_t>(r.contentLength) + 1 > size_) {
      respondJson(413, false, true, "Eingaben zu lang.");
      return;
    }
    bodyLen = static_cast<size_t>(r.contentLength);
    if (rx_ < r.headBytes + bodyLen) return;  // more to come
  }
  if (!hostOk(r.host)) {
    // A page under another name (DNS rebinding) or a proxy: not ours.
    log("phone setup: request for another host refused");
    respondJson(421, false, false, "Bitte die Adresse vom Display verwenden.");
    return;
  }
  const bool root = strcmp(r.path, "/") == 0;
  const bool setup = strcmp(r.path, "/setup") == 0;
  if (root && r.method == ServerMethod::Get) {
    respond(200, "text/html; charset=utf-8", kPhoneSetupPage, sizeof kPhoneSetupPage - 1);
    return;
  }
  if (root || setup) {
    if (!setup || r.method != ServerMethod::Post) {
      respond(405, "text/plain; charset=utf-8", nullptr, 0, root ? "Allow: GET" : "Allow: POST");
      return;
    }
    if (!r.formBody || !r.setupHeader) {
      respondJson(415, false, false, "Ungültige Anfrage.");
      return;
    }
    handleSubmit(buf_ + r.headBytes, bodyLen);
    return;
  }
  respond(404, "text/plain; charset=utf-8", nullptr, 0);
}

void PhoneSetup::handleSubmit(const char* body, size_t len) {
  const uint32_t now = now_;
  char msg[160];
  if (locked_) {
    snprintf(msg, sizeof msg,
             "Zu viele falsche PINs. Die neue PIN steht am Display; in %u s erneut versuchen.",
             static_cast<unsigned>((kPhoneSetupLockMs - (now - lockMs_) + 999) / 1000));
    respondJson(429, false, true, msg);
    return;
  }

  char pin[kPhoneSetupPinDigits + 2];
  const FormResult pr = formValue(body, len, "pin", pin, sizeof pin);
  if (pr != FormResult::Ok || !pinMatches(pin_, pin)) {
    ++tries_;
    log("phone setup: wrong PIN (%u of %u)", tries_, kPhoneSetupMaxTries);
    if (tries_ < kPhoneSetupMaxTries) {
      snprintf(msg, sizeof msg, "Falsche PIN (noch %u Versuche).",
               static_cast<unsigned>(kPhoneSetupMaxTries - tries_));
      respondJson(403, false, true, msg);
      return;
    }
    tries_ = 0;
    if (++lockouts_ >= kPhoneSetupMaxLockouts) {
      log("phone setup: too many wrong PINs, stopped");
      state_ = PhoneSetupState::Expired;
      wipe(pin_, sizeof pin_);
      bump();
      respondJson(403, false, false,
                  "Zu viele falsche PINs. Am Gerät erneut „Am Handy eingeben“ wählen.");
      return;
    }
    if (!newPin()) {
      state_ = PhoneSetupState::Failed;
      wipe(pin_, sizeof pin_);
      bump();
      respondJson(403, false, false, "Falsche PIN.");
      return;
    }
    locked_ = true;
    lockMs_ = now;
    bump();
    snprintf(msg, sizeof msg,
             "Falsche PIN. Die neue PIN steht am Display; in %u s erneut versuchen.",
             static_cast<unsigned>(kPhoneSetupLockMs / 1000));
    respondJson(403, false, true, msg);
    return;
  }

  // The PIN is right: the values (empty = unchanged).
  char url[kServerUrlMax + 2];
  char key[kApiKeyMax + 2];
  char ssid[kWifiSsidMax + 2];
  char pass[kWifiPasswordMax + 2];
  struct Field {
    const char* name;
    char* out;
    size_t size;
    ConfigKey key;
  } fields[] = {{"url", url, sizeof url, ConfigKey::ServerUrl},
                {"key", key, sizeof key, ConfigKey::ApiKey},
                {"ssid", ssid, sizeof ssid, ConfigKey::WifiSsid},
                {"pass", pass, sizeof pass, ConfigKey::WifiPassword}};
  const char* bad = nullptr;
  for (Field& f : fields) {
    const FormResult fr = formValue(body, len, f.name, f.out, f.size);
    if (fr == FormResult::Bad || fr == FormResult::Duplicate) {
      if (bad == nullptr) bad = keyLabel(f.key);
    }
  }
  ConfigAssignment list[4];
  size_t n = 0;
  if (bad != nullptr) {
    snprintf(msg, sizeof msg, "%s: zu lang oder ungültige Zeichen.", bad);
  } else if (ssid[0] == '\0' && pass[0] != '\0') {
    snprintf(msg, sizeof msg, "WLAN-Passwort ohne WLAN-Namen.");
    bad = msg;
  } else {
    if (url[0] != '\0') list[n++] = {configKeyName(ConfigKey::ServerUrl), url};
    if (key[0] != '\0') list[n++] = {configKeyName(ConfigKey::ApiKey), key};
    if (ssid[0] != '\0') {
      list[n++] = {configKeyName(ConfigKey::WifiSsid), ssid};
      list[n++] = {configKeyName(ConfigKey::WifiPassword), pass};
    }
    if (n == 0) {
      snprintf(msg, sizeof msg, "Nichts eingegeben.");
      bad = msg;
    }
  }
  ConfigError e = ConfigError::Ok;
  size_t failed = 0;
  const bool wifi = ssid[0] != '\0';
  if (bad == nullptr && wifi) {
    // A new network is stored only after the answer is out (applyWifi()):
    // once stored, the app leaves the network the phone is on. Checked now
    // on a copy, so the phone hears about a bad value.
    DeviceConfig c = config_.current();
    for (size_t i = 0; i < n && e == ConfigError::Ok; ++i) {
      ConfigKey k = ConfigKey::Count;
      findConfigKey(list[i].key, k);
      e = setConfigValue(c, k, list[i].value);
      failed = i;
    }
    wipe(&c, sizeof c);
  } else if (bad == nullptr) {
    e = config_.set(list, n, &failed);
  }
  if (bad == nullptr) {
    if (e != ConfigError::Ok) {
      ConfigKey k = ConfigKey::Count;
      findConfigKey(list[failed].key, k);
      snprintf(msg, sizeof msg, "%s: %s", keyLabel(k), ui::configErrorGerman(k, e));
      bad = msg;
    }
  }
  if (bad == nullptr && wifi) {
    snprintf(pendUrl_, sizeof pendUrl_, "%s", url);
    snprintf(pendKey_, sizeof pendKey_, "%s", key);
    snprintf(pendSsid_, sizeof pendSsid_, "%s", ssid);
    snprintf(pendPass_, sizeof pendPass_, "%s", pass);
  }
  const bool haveUrl = url[0] != '\0';
  const bool haveKey = key[0] != '\0';
  wipe(key, sizeof key);
  wipe(pass, sizeof pass);
  wipe(pin, sizeof pin);
  if (bad != nullptr) {
    // The PIN was right: it stays valid for the corrected values.
    log("phone setup: values rejected");
    respondJson(422, false, true, msg);
    return;
  }

  // Stored: the PIN is used up, no further submission is taken.
  wipe(pin_, sizeof pin_);
  wifiChanged_ = wifi;
  serverChanged_ = haveUrl || haveKey;
  log("phone setup: stored%s%s%s", haveUrl ? " url" : "", haveKey ? " api_key" : "",
      wifi ? " wifi" : "");
  if (wifi) {
    applyPending_ = true;
    applyMs_ = now;
    respondJson(200, true, false,
                "Gespeichert. Das Gerät wechselt jetzt ins neue WLAN; das Ergebnis des "
                "Verbindungstests zeigt das Display.");
    return;
  }
  state_ = PhoneSetupState::Testing;
  bump();
  wipe(buf_, rx_);
  rx_ = 0;
  conn_ = Conn::Held;
  connMs_ = now;
  // Nothing more is accepted: the listening socket goes (one network
  // context less while the connection test runs).
  net_.stopListening();
}

void PhoneSetup::applyWifi() {
  applyPending_ = false;
  ConfigAssignment list[4];
  size_t n = 0;
  if (pendUrl_[0] != '\0') list[n++] = {configKeyName(ConfigKey::ServerUrl), pendUrl_};
  if (pendKey_[0] != '\0') list[n++] = {configKeyName(ConfigKey::ApiKey), pendKey_};
  list[n++] = {configKeyName(ConfigKey::WifiSsid), pendSsid_};
  list[n++] = {configKeyName(ConfigKey::WifiPassword), pendPass_};
  const ConfigError e = config_.set(list, n);
  wipePending();
  if (e != ConfigError::Ok) {
    // Changed in the meantime (the serial shell): nothing stored.
    log("phone setup: values rejected");
    end(PhoneSetupState::Expired);
    return;
  }
  end(PhoneSetupState::Done);
}

void PhoneSetup::wipePending() {
  wipe(pendUrl_, sizeof pendUrl_);
  wipe(pendKey_, sizeof pendKey_);
  wipe(pendSsid_, sizeof pendSsid_);
  wipe(pendPass_, sizeof pendPass_);
}

void PhoneSetup::finish(bool ok, const char* message) {
  if (state_ != PhoneSetupState::Testing) return;
  now_ = clock_.millis();
  state_ = PhoneSetupState::Done;
  bump();
  if (conn_ == Conn::Held) {
    respondJson(200, ok, false, message);
    poll();  // most of it goes out now
  } else {
    end(PhoneSetupState::Done);
  }
}

void PhoneSetup::respondJson(int status, bool ok, bool retry, const char* msg) {
  char esc[320];
  if (jsonEscape(msg, esc, sizeof esc) == 0) esc[0] = '\0';
  char body[400];
  const int n = snprintf(body, sizeof body, "{\"ok\":%s,\"retry\":%s,\"msg\":\"%s\"}",
                         ok ? "true" : "false", retry ? "true" : "false", esc);
  const size_t len = n > 0 && static_cast<size_t>(n) < sizeof body ? static_cast<size_t>(n) : 0;
  respond(status, "application/json", body, len);
}

void PhoneSetup::respond(int status, const char* type, const char* body, size_t bodyLen,
                         const char* extra) {
  // The request (it may hold a key) is gone before the answer is built.
  if (rx_ > 0) wipe(buf_, rx_ < size_ ? rx_ : size_);
  rx_ = 0;
  const size_t head = formatResponseHead(buf_, size_, status, type, bodyLen, extra,
                                        body == kPhoneSetupPage ? kPhoneSetupCsp : kStrictCsp);
  out_ = buf_;
  outLen_ = head;
  out2_ = nullptr;
  out2Len_ = 0;
  if (body != nullptr && bodyLen > 0) {
    if (body == kPhoneSetupPage) {
      out2_ = body;  // static, sent from flash
      out2Len_ = bodyLen;
    } else if (head + bodyLen <= size_) {
      memcpy(buf_ + head, body, bodyLen);
      outLen_ += bodyLen;
    } else {
      outLen_ = 0;  // cannot happen with the bodies used here
    }
  }
  conn_ = Conn::Writing;
  connMs_ = now_;
}

}  // namespace pocket
