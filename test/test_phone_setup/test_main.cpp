// Unit tests for the phone setup server ("Am Handy eingeben"): the HTTP
// request parser and form decoder (net/http_server.*) and the server with
// its PIN, lockout, Host check and config hand-over (app/phone_setup.*).

#include <stdint.h>
#include <string.h>
#include <unity.h>

#include <deque>
#include <string>
#include <vector>

#include "app/config_service.h"
#include "app/phone_setup.h"
#include "app/phone_setup_page.h"
#include "core/sha256.h"
#include "fake_phone.h"
#include "net/http_server.h"

using namespace pocket;

void setUp() {}
void tearDown() {}

namespace {

std::vector<std::string> g_log;
void logLine(const char* line) { g_log.push_back(line); }

struct Rig {
  FakeListener net;
  LanWifi wifi;
  FakeClock clock;
  FakeRandom random;
  ConfigService config{nullptr};
  char buf[kPhoneSetupBufferBytes];
  PhoneSetup server{net, wifi, clock, random, config, buf, sizeof buf, logLine};

  Rig() {
    g_log.clear();
    wifi.connected = true;
    random.values = {123456};
  }
  PhoneSetupStatus status() {
    PhoneSetupStatus s;
    server.status(s);
    return s;
  }
  /// Runs poll() until the open connection is answered (or `passes`).
  void pump(int passes = 8) {
    for (int i = 0; i < passes; ++i) server.poll();
  }
  /// The last answer (status line + body).
  std::string last() const { return net.closed.empty() ? "" : net.closed.back(); }
};

std::string post(const std::string& body, const std::string& host = "192.168.1.50",
                 bool setupHeader = true,
                 const char* type = "application/x-www-form-urlencoded") {
  std::string r = "POST /setup HTTP/1.1\r\nHost: " + host +
                  "\r\nUser-Agent: test\r\nContent-Type: " + type + "\r\n";
  if (setupHeader) r += "X-Pocket-Setup: 1\r\n";
  r += "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
  return r;
}

std::string get(const std::string& path, const std::string& host = "192.168.1.50") {
  return "GET " + path + " HTTP/1.1\r\nHost: " + host + "\r\nAccept: */*\r\n\r\n";
}

bool startsWith(const std::string& s, const char* p) { return s.rfind(p, 0) == 0; }
bool has(const std::string& s, const char* p) { return s.find(p) != std::string::npos; }

void setupConfig(ConfigService& c) {
  TEST_ASSERT_EQUAL(ConfigError::Ok, c.set("wifi.ssid", "home"));
  TEST_ASSERT_EQUAL(ConfigError::Ok, c.set("wifi.password", "secret-pass"));
  TEST_ASSERT_EQUAL(ConfigError::Ok, c.set("bambuddy.url", "http://192.0.2.5:8000"));
  TEST_ASSERT_EQUAL(ConfigError::Ok, c.set("bambuddy.api_key", "bb_storedkeyvalue9876"));
}

}  // namespace

// --- Request parser -------------------------------------------------------------------

void test_parse_get_with_query_and_headers() {
  const char* req = "GET /?x=1 HTTP/1.1\r\nhost: 10.0.0.2\r\nX-Other: a:b\r\n\r\n";
  ServerRequest r;
  TEST_ASSERT_EQUAL(HeadParse::Ok, parseRequestHead(req, strlen(req), r));
  TEST_ASSERT_EQUAL(ServerMethod::Get, r.method);
  TEST_ASSERT_EQUAL_STRING("/", r.path);
  TEST_ASSERT_EQUAL_STRING("10.0.0.2", r.host);
  TEST_ASSERT_EQUAL_INT32(-1, r.contentLength);
  TEST_ASSERT_EQUAL(strlen(req), r.headBytes);
}

void test_parse_post_headers() {
  const char* req =
      "POST /setup HTTP/1.0\nHost:  10.0.0.2:80 \nContent-Type: Application/X-WWW-Form-Urlencoded;"
      " charset=UTF-8\nContent-Length: 12\nx-pocket-setup: 1\n\nabc";
  ServerRequest r;
  TEST_ASSERT_EQUAL(HeadParse::Ok, parseRequestHead(req, strlen(req), r));
  TEST_ASSERT_EQUAL(ServerMethod::Post, r.method);
  TEST_ASSERT_EQUAL_STRING("/setup", r.path);
  TEST_ASSERT_EQUAL_STRING("10.0.0.2:80", r.host);
  TEST_ASSERT_EQUAL_INT32(12, r.contentLength);
  TEST_ASSERT_TRUE(r.formBody);
  TEST_ASSERT_TRUE(r.setupHeader);
  TEST_ASSERT_EQUAL(strlen(req) - 3, r.headBytes);
}

void test_parse_incomplete_and_too_large() {
  ServerRequest r;
  const char* part = "GET / HTTP/1.1\r\nHost: a\r\n";
  TEST_ASSERT_EQUAL(HeadParse::Incomplete, parseRequestHead(part, strlen(part), r));
  std::string big = "GET / HTTP/1.1\r\nX-Pad: " + std::string(kServerMaxHead, 'a') + "\r\n\r\n";
  TEST_ASSERT_EQUAL(HeadParse::TooLarge, parseRequestHead(big.data(), big.size(), r));
  std::string many = "GET / HTTP/1.1\r\n";
  for (size_t i = 0; i < kServerMaxHeaderLines + 2; ++i) many += "A: b\r\n";
  many += "\r\n";
  TEST_ASSERT_EQUAL(HeadParse::TooLarge, parseRequestHead(many.data(), many.size(), r));
  std::string path = "GET /" + std::string(kServerMaxPath, 'p') + " HTTP/1.1\r\n\r\n";
  TEST_ASSERT_EQUAL(HeadParse::TooLarge, parseRequestHead(path.data(), path.size(), r));
}

void test_parse_rejects_malformed() {
  const char* bad[] = {
      "GET / HTTP/2.0\r\n\r\n",
      "GET /\r\n\r\n",
      "GET x HTTP/1.1\r\n\r\n",
      "G(T / HTTP/1.1\r\n\r\n",
      "GET / HTTP/1.1\r\nHost: a\r\nHost: b\r\n\r\n",
      "GET / HTTP/1.1\r\nContent-Length: 1\r\nContent-Length: 1\r\n\r\n",
      "GET / HTTP/1.1\r\nContent-Length: -1\r\n\r\n",
      "GET / HTTP/1.1\r\nContent-Length: 12345678\r\n\r\n",
      "GET / HTTP/1.1\r\nX: a\r\n folded\r\n\r\n",
      "GET / HTTP/1.1\r\nNoColon\r\n\r\n",
      "GET / HTTP/1.1\r\nBad Name: a\r\n\r\n",
      "GET / HTTP/1.1\r\nHost: a b\r\n\r\n",
      "GET / HTTP/1.1\r\nX: a\x01" "b\r\n\r\n",
  };
  for (const char* req : bad) {
    ServerRequest r;
    TEST_ASSERT_EQUAL_MESSAGE(HeadParse::Malformed, parseRequestHead(req, strlen(req), r), req);
  }
}

void test_parse_other_method_and_chunked() {
  const char* req = "PUT /setup HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n";
  ServerRequest r;
  TEST_ASSERT_EQUAL(HeadParse::Ok, parseRequestHead(req, strlen(req), r));
  TEST_ASSERT_EQUAL(ServerMethod::Other, r.method);
  TEST_ASSERT_TRUE(r.chunked);
}

// --- Form decoding ----------------------------------------------------------------------

void test_form_value_decodes() {
  const char* body = "pin=012345&url=http%3A%2F%2Fa.b%3A8000&pass=a+b%26c%3d&empty=&flag";
  char out[64];
  const size_t n = strlen(body);
  TEST_ASSERT_EQUAL(FormResult::Ok, formValue(body, n, "pin", out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("012345", out);
  TEST_ASSERT_EQUAL(FormResult::Ok, formValue(body, n, "url", out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("http://a.b:8000", out);
  TEST_ASSERT_EQUAL(FormResult::Ok, formValue(body, n, "pass", out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("a b&c=", out);
  TEST_ASSERT_EQUAL(FormResult::Ok, formValue(body, n, "empty", out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("", out);
  TEST_ASSERT_EQUAL(FormResult::Ok, formValue(body, n, "flag", out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("", out);
  TEST_ASSERT_EQUAL(FormResult::Missing, formValue(body, n, "key", out, sizeof out));
  TEST_ASSERT_EQUAL(FormResult::Missing, formValue(body, n, "pi", out, sizeof out));
  // UTF-8 passes.
  const char* utf = "ssid=Caf%C3%A9";
  TEST_ASSERT_EQUAL(FormResult::Ok, formValue(utf, strlen(utf), "ssid", out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("Caf\xC3\xA9", out);
}

void test_form_value_rejects() {
  char out[8];
  const char* cases[] = {"a=%", "a=%4", "a=%zz", "a=%00", "a=x%0Dy", "a=%7F", "a=\x01"};
  for (const char* c : cases) {
    TEST_ASSERT_EQUAL_MESSAGE(FormResult::Bad, formValue(c, strlen(c), "a", out, sizeof out), c);
    TEST_ASSERT_EQUAL_STRING("", out);
  }
  TEST_ASSERT_EQUAL(FormResult::Duplicate, formValue("a=1&a=2", 7, "a", out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("", out);
  // Exactly size - 1 bytes fit, one more does not.
  TEST_ASSERT_EQUAL(FormResult::Ok, formValue("a=1234567", 9, "a", out, sizeof out));
  TEST_ASSERT_EQUAL(FormResult::Bad, formValue("a=12345678", 10, "a", out, sizeof out));
  // The body is not NUL terminated at `len`.
  TEST_ASSERT_EQUAL(FormResult::Ok, formValue("a=12&b=3", 4, "a", out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("12", out);
  TEST_ASSERT_EQUAL(FormResult::Missing, formValue("a=12&b=3", 4, "b", out, sizeof out));
}

void test_json_escape_and_head() {
  char buf[32];
  TEST_ASSERT_EQUAL(13u, jsonEscape("a\"b\\c\n", buf, sizeof buf));
  TEST_ASSERT_EQUAL_STRING("a\\\"b\\\\c\\u000a", buf);
  TEST_ASSERT_EQUAL(0u, jsonEscape("0123456789", buf, 10));
  char head[1024];
  const size_t n = formatResponseHead(head, sizeof head, 405, "text/plain", 0, "Allow: POST");
  TEST_ASSERT_TRUE(n > 0);
  const std::string h(head, n);
  TEST_ASSERT_TRUE(startsWith(h, "HTTP/1.1 405 Method Not Allowed\r\n"));
  TEST_ASSERT_TRUE(has(h, "Allow: POST\r\n"));
  TEST_ASSERT_TRUE(has(h, "Cache-Control: no-store"));
  TEST_ASSERT_TRUE(has(h, "Content-Security-Policy:"));
  TEST_ASSERT_FALSE(has(h, "Access-Control"));
  TEST_ASSERT_TRUE(has(h, "\r\n\r\n"));
  TEST_ASSERT_EQUAL(0u, formatResponseHead(head, 64, 200, "text/plain", 0));
}

// --- PIN -------------------------------------------------------------------------------

void test_pin_matches() {
  TEST_ASSERT_TRUE(pinMatches("012345", "012345"));
  TEST_ASSERT_FALSE(pinMatches("012345", "012346"));
  TEST_ASSERT_FALSE(pinMatches("012345", "01234"));
  TEST_ASSERT_FALSE(pinMatches("012345", "0123456"));
  TEST_ASSERT_FALSE(pinMatches("012345", ""));
  TEST_ASSERT_FALSE(pinMatches("\0\0\0\0\0\0", ""));
}

void test_pin_is_uniform_six_digits() {
  Rig r;
  // Above the largest multiple of 10^6: drawn again.
  r.random.values = {4294000000u, 4294967295u, 1000123u};
  TEST_ASSERT_TRUE(r.server.start());
  TEST_ASSERT_EQUAL_STRING("000123", r.status().pin);
  TEST_ASSERT_EQUAL_STRING("http://192.168.1.50/", r.status().url);
  TEST_ASSERT_EQUAL(PhoneSetupState::Waiting, r.status().state);
  TEST_ASSERT_EQUAL_UINT16(80, r.net.port);
  TEST_ASSERT_EQUAL_UINT32(300, r.status().remainingSec);
}

void test_start_needs_wifi_random_and_socket() {
  {
    Rig r;
    r.wifi.connected = false;
    TEST_ASSERT_FALSE(r.server.start());
    TEST_ASSERT_EQUAL(PhoneSetupState::NoWifi, r.status().state);
    TEST_ASSERT_EQUAL(0u, r.net.opens);
    TEST_ASSERT_FALSE(r.server.active());
  }
  {
    Rig r;
    r.random.ok = false;
    TEST_ASSERT_FALSE(r.server.start());
    TEST_ASSERT_EQUAL(PhoneSetupState::Failed, r.status().state);
  }
  {
    Rig r;
    r.random.values = {4294967295u, 4294967295u, 4294967295u, 4294967295u, 4294967295u,
                       4294967295u, 4294967295u, 4294967295u, 4294967295u, 4294967295u,
                       4294967295u, 4294967295u, 4294967295u, 4294967295u, 4294967295u,
                       4294967295u};
    TEST_ASSERT_FALSE(r.server.start());
    TEST_ASSERT_EQUAL(PhoneSetupState::Failed, r.status().state);
  }
  {
    Rig r;
    r.net.openOk = false;
    TEST_ASSERT_FALSE(r.server.start());
    TEST_ASSERT_EQUAL(PhoneSetupState::Failed, r.status().state);
    TEST_ASSERT_EQUAL_STRING("", r.status().pin);
  }
}

// --- Serving ------------------------------------------------------------------------------

void test_get_serves_page_without_secrets() {
  Rig r;
  setupConfig(r.config);
  TEST_ASSERT_TRUE(r.server.start());
  r.net.push(get("/"));
  r.pump();
  const std::string a = r.last();
  TEST_ASSERT_TRUE(startsWith(a, "HTTP/1.1 200 OK\r\n"));
  TEST_ASSERT_TRUE(has(a, "Content-Type: text/html; charset=utf-8"));
  TEST_ASSERT_TRUE(has(a, "<form"));
  TEST_ASSERT_FALSE(has(a, "bb_storedkeyvalue9876"));
  TEST_ASSERT_FALSE(has(a, "secret-pass"));
  TEST_ASSERT_FALSE(has(a, "192.0.2.5"));
  TEST_ASSERT_FALSE(has(a, "Access-Control"));
  // Content-Length matches the body.
  const size_t body = a.find("\r\n\r\n") + 4;
  TEST_ASSERT_TRUE(has(a, ("Content-Length: " + std::to_string(a.size() - body)).c_str()));
  // Still listening.
  TEST_ASSERT_TRUE(r.net.opened);
  TEST_ASSERT_EQUAL(PhoneSetupState::Waiting, r.status().state);
}

void test_other_paths_and_methods() {
  Rig r;
  TEST_ASSERT_TRUE(r.server.start());
  r.net.push(get("/favicon.ico"));
  r.pump();
  TEST_ASSERT_TRUE(startsWith(r.last(), "HTTP/1.1 404 "));
  r.net.push(get("/setup"));
  r.pump();
  TEST_ASSERT_TRUE(startsWith(r.last(), "HTTP/1.1 405 "));
  TEST_ASSERT_TRUE(has(r.last(), "Allow: POST"));
  r.net.push("POST / HTTP/1.1\r\nHost: 192.168.1.50\r\nContent-Length: 0\r\n\r\n");
  r.pump();
  TEST_ASSERT_TRUE(startsWith(r.last(), "HTTP/1.1 405 "));
  TEST_ASSERT_TRUE(has(r.last(), "Allow: GET"));
  r.net.push("DELETE /setup HTTP/1.1\r\nHost: 192.168.1.50\r\n\r\n");
  r.pump();
  TEST_ASSERT_TRUE(startsWith(r.last(), "HTTP/1.1 405 "));
  r.net.push("garbage\r\n\r\n");
  r.pump();
  TEST_ASSERT_TRUE(startsWith(r.last(), "HTTP/1.1 400 "));
}

void test_host_must_be_the_device_ip() {
  Rig r;
  TEST_ASSERT_TRUE(r.server.start());
  r.net.push(get("/", "evil.example"));
  r.pump();
  TEST_ASSERT_TRUE(startsWith(r.last(), "HTTP/1.1 421 "));
  r.net.push(get("/", "192.168.1.5"));
  r.pump();
  TEST_ASSERT_TRUE(startsWith(r.last(), "HTTP/1.1 421 "));
  r.net.push(get("/", "192.168.1.50:8080"));
  r.pump();
  TEST_ASSERT_TRUE(startsWith(r.last(), "HTTP/1.1 421 "));
  r.net.push("GET / HTTP/1.0\r\n\r\n");
  r.pump();
  TEST_ASSERT_TRUE(startsWith(r.last(), "HTTP/1.1 421 "));
  r.net.push(get("/", "192.168.1.50:80"));
  r.pump();
  TEST_ASSERT_TRUE(startsWith(r.last(), "HTTP/1.1 200 "));
  // A rebinding page posting the right PIN gets nowhere either.
  r.net.push(post("pin=123456&key=bb_x1234567890", "evil.example"));
  r.pump();
  TEST_ASSERT_TRUE(startsWith(r.last(), "HTTP/1.1 421 "));
  TEST_ASSERT_EQUAL_STRING("", r.config.current().apiKey);
}

void test_post_needs_form_type_and_setup_header() {
  Rig r;
  TEST_ASSERT_TRUE(r.server.start());
  r.net.push(post("pin=123456&key=bb_x1234567890", "192.168.1.50", false));
  r.pump();
  TEST_ASSERT_TRUE(startsWith(r.last(), "HTTP/1.1 415 "));
  r.net.push(post("pin=123456&key=bb_x1234567890", "192.168.1.50", true, "text/plain"));
  r.pump();
  TEST_ASSERT_TRUE(startsWith(r.last(), "HTTP/1.1 415 "));
  TEST_ASSERT_EQUAL_STRING("", r.config.current().apiKey);
  // Neither counts as a PIN attempt.
  TEST_ASSERT_EQUAL_UINT32(0, r.status().lockedSec);
}

void test_post_limits() {
  Rig r;
  TEST_ASSERT_TRUE(r.server.start());
  // Over the body limit: refused before the body is read.
  r.net.push("POST /setup HTTP/1.1\r\nHost: 192.168.1.50\r\nContent-Length: 1025\r\n\r\n");
  r.pump();
  TEST_ASSERT_TRUE(startsWith(r.last(), "HTTP/1.1 413 "));
  r.net.push("POST /setup HTTP/1.1\r\nHost: 192.168.1.50\r\nTransfer-Encoding: chunked\r\n\r\n");
  r.pump();
  TEST_ASSERT_TRUE(startsWith(r.last(), "HTTP/1.1 411 "));
  r.net.push("POST /setup HTTP/1.1\r\nHost: 192.168.1.50\r\n\r\n");
  r.pump();
  TEST_ASSERT_TRUE(startsWith(r.last(), "HTTP/1.1 411 "));
  // A head that fills the buffer.
  r.net.push("GET / HTTP/1.1\r\nX-Pad: " + std::string(kPhoneSetupBufferBytes, 'a'));
  r.pump(20);
  TEST_ASSERT_TRUE(startsWith(r.last(), "HTTP/1.1 431 "));
}

void test_body_in_pieces() {
  Rig r;
  TEST_ASSERT_TRUE(r.server.start());
  r.net.push(post("pin=123456&url=http%3A%2F%2F10.0.0.9%3A8000"), 7);
  r.pump(200);
  TEST_ASSERT_EQUAL_STRING("http://10.0.0.9:8000", r.config.current().serverUrl);
  TEST_ASSERT_EQUAL(PhoneSetupState::Testing, r.status().state);
}

void test_slow_connection_is_dropped_without_answer() {
  Rig r;
  TEST_ASSERT_TRUE(r.server.start());
  r.net.push("GET / HTTP/1.1\r\nHost: 192.168.1.50\r\n");
  r.pump();
  TEST_ASSERT_TRUE(r.net.connected);
  r.clock.advanceMs(kPhoneSetupReadMs);
  r.pump();
  TEST_ASSERT_FALSE(r.net.connected);
  TEST_ASSERT_EQUAL_STRING("", r.last().c_str());
  // The next one is served.
  r.net.push(get("/"));
  r.pump();
  TEST_ASSERT_TRUE(startsWith(r.last(), "HTTP/1.1 200 "));
}

void test_partial_writes() {
  Rig r;
  TEST_ASSERT_TRUE(r.server.start());
  r.net.writeCap = 100;
  r.net.push(get("/"));
  r.pump(200);
  TEST_ASSERT_TRUE(startsWith(r.last(), "HTTP/1.1 200 "));
  TEST_ASSERT_TRUE(has(r.last(), "</html>"));
  // A peer that never reads: given up after the timeout.
  r.net.writeFull = true;
  r.net.push(get("/"));
  r.pump();
  TEST_ASSERT_TRUE(r.net.connected);
  r.clock.advanceMs(kPhoneSetupReadMs);
  r.pump();
  TEST_ASSERT_FALSE(r.net.connected);
}

// --- Submissions -------------------------------------------------------------------------

void test_store_server_and_key_then_answer_with_the_test() {
  Rig r;
  TEST_ASSERT_TRUE(r.server.start());
  const uint32_t seq = r.status().seq;
  const uint32_t change = r.config.changeSeq();
  r.net.push(post("pin=123456&url=http%3A%2F%2F10.0.0.9%3A8000&key=bb_newkey12345678&ssid=&pass="));
  r.pump();
  const DeviceConfig c = r.config.current();
  TEST_ASSERT_EQUAL_STRING("http://10.0.0.9:8000", c.serverUrl);
  TEST_ASSERT_EQUAL_STRING("bb_newkey12345678", c.apiKey);
  TEST_ASSERT_NOT_EQUAL(change, r.config.changeSeq());
  PhoneSetupStatus s = r.status();
  TEST_ASSERT_EQUAL(PhoneSetupState::Testing, s.state);
  TEST_ASSERT_TRUE(s.serverChanged);
  TEST_ASSERT_FALSE(s.wifiChanged);
  TEST_ASSERT_NOT_EQUAL(seq, s.seq);
  TEST_ASSERT_EQUAL_STRING("", s.pin);
  // Held open, no answer yet; no other connection is taken.
  TEST_ASSERT_TRUE(r.net.connected);
  TEST_ASSERT_TRUE(r.net.out.empty());
  r.net.push(get("/"));
  r.pump();
  TEST_ASSERT_EQUAL(1u, r.net.waiting.size());
  // The request (with the key) is gone from the buffer.
  TEST_ASSERT_NULL(memmem(r.buf, sizeof r.buf, "bb_newkey", 9));
  // The test's outcome goes to the phone, then the server stops.
  r.server.finish(false, "API-Schlüssel abgelehnt (\"401\")");
  r.pump();
  TEST_ASSERT_EQUAL(1u, r.net.closed.size());
  const std::string a = r.last();
  TEST_ASSERT_TRUE(startsWith(a, "HTTP/1.1 200 "));
  TEST_ASSERT_TRUE(has(a, "{\"ok\":false,\"retry\":false,\"msg\":\"API-Schlüssel abgelehnt (\\\"401\\\")\"}"));
  TEST_ASSERT_EQUAL(PhoneSetupState::Done, r.status().state);
  TEST_ASSERT_FALSE(r.net.opened);
  TEST_ASSERT_FALSE(r.server.active());
  // Nothing is logged in clear text.
  for (const std::string& l : g_log) TEST_ASSERT_FALSE(has(l, "bb_newkey"));
  TEST_ASSERT_FALSE(has(g_log.back(), "123456"));
}

void test_result_wait_times_out() {
  Rig r;
  TEST_ASSERT_TRUE(r.server.start());
  r.net.push(post("pin=123456&key=bb_newkey12345678"));
  r.pump();
  TEST_ASSERT_EQUAL(PhoneSetupState::Testing, r.status().state);
  r.clock.advanceMs(kPhoneSetupResultMs);
  r.pump();
  TEST_ASSERT_TRUE(has(r.last(), "\"ok\":true"));
  TEST_ASSERT_TRUE(has(r.last(), "Display"));
  TEST_ASSERT_EQUAL(PhoneSetupState::Done, r.status().state);
  TEST_ASSERT_FALSE(r.net.opened);
  r.server.finish(true, "late");  // no effect
  TEST_ASSERT_EQUAL(1u, r.net.closed.size());
}

void test_wifi_change_answers_at_once() {
  Rig r;
  setupConfig(r.config);
  TEST_ASSERT_TRUE(r.server.start());
  const uint32_t change = r.config.changeSeq();
  r.net.push(post("pin=123456&ssid=Neues+Netz&pass=geheim123&key=bb_newkey12345678"));
  r.pump();
  // Answered first; stored only once the answer is out (storing it makes
  // the device leave the phone's network).
  TEST_ASSERT_TRUE(startsWith(r.last(), "HTTP/1.1 200 "));
  TEST_ASSERT_TRUE(has(r.last(), "\"ok\":true"));
  TEST_ASSERT_FALSE(has(r.last(), "geheim123"));
  TEST_ASSERT_EQUAL_UINT32(change, r.config.changeSeq());
  TEST_ASSERT_EQUAL_STRING("home", r.config.current().wifiSsid);
  TEST_ASSERT_EQUAL(PhoneSetupState::Waiting, r.status().state);
  TEST_ASSERT_EQUAL_STRING("", r.status().pin);  // used up
  // No other request meanwhile.
  r.net.push(get("/"));
  r.clock.advanceMs(kPhoneSetupApplyDelayMs - 1);
  r.pump();
  TEST_ASSERT_EQUAL(1u, r.net.waiting.size());
  TEST_ASSERT_EQUAL_STRING("home", r.config.current().wifiSsid);
  r.clock.advanceMs(1);
  r.pump();
  TEST_ASSERT_EQUAL_STRING("Neues Netz", r.config.current().wifiSsid);
  TEST_ASSERT_EQUAL_STRING("geheim123", r.config.current().wifiPassword);
  TEST_ASSERT_EQUAL_STRING("bb_newkey12345678", r.config.current().apiKey);
  // Nothing of it left in the object.
  TEST_ASSERT_NULL(memmem(&r.server, sizeof r.server, "geheim123", 9));
  TEST_ASSERT_NULL(memmem(&r.server, sizeof r.server, "bb_newkey", 9));
  const PhoneSetupStatus s = r.status();
  TEST_ASSERT_EQUAL(PhoneSetupState::Done, s.state);
  TEST_ASSERT_TRUE(s.wifiChanged);
  TEST_ASSERT_TRUE(s.serverChanged);
  TEST_ASSERT_FALSE(r.net.opened);
}

void test_wifi_change_with_a_bad_password_is_refused_at_once() {
  Rig r;
  setupConfig(r.config);
  TEST_ASSERT_TRUE(r.server.start());
  r.net.push(post("pin=123456&ssid=Neu&pass=kurz"));
  r.pump();
  TEST_ASSERT_TRUE(startsWith(r.last(), "HTTP/1.1 422 "));
  TEST_ASSERT_TRUE(has(r.last(), "WLAN-Passwort: Mindestens 8 Zeichen"));
  r.clock.advanceMs(kPhoneSetupApplyDelayMs);
  r.pump();
  TEST_ASSERT_EQUAL_STRING("home", r.config.current().wifiSsid);
  TEST_ASSERT_EQUAL_STRING("123456", r.status().pin);
}

void test_stop_with_a_pending_wifi_change_keeps_it() {
  Rig r;
  setupConfig(r.config);
  TEST_ASSERT_TRUE(r.server.start());
  r.net.push(post("pin=123456&ssid=Neu&pass=geheim123"));
  r.pump();
  TEST_ASSERT_TRUE(has(r.last(), "\"ok\":true"));
  // Cancelled within the delay: the phone was told "stored", so it is.
  r.server.stop();
  TEST_ASSERT_EQUAL_STRING("Neu", r.config.current().wifiSsid);
  TEST_ASSERT_EQUAL(PhoneSetupState::Done, r.status().state);
  TEST_ASSERT_TRUE(r.status().wifiChanged);
  TEST_ASSERT_FALSE(r.net.opened);
  r.clock.advanceMs(kPhoneSetupApplyDelayMs);
  r.pump();
  TEST_ASSERT_EQUAL_STRING("Neu", r.config.current().wifiSsid);
  TEST_ASSERT_NULL(memmem(&r.server, sizeof r.server, "geheim123", 9));
}

void test_open_network_and_password_without_name() {
  Rig r;
  TEST_ASSERT_TRUE(r.server.start());
  r.net.push(post("pin=123456&pass=geheim123"));
  r.pump();
  TEST_ASSERT_TRUE(startsWith(r.last(), "HTTP/1.1 422 "));
  TEST_ASSERT_TRUE(has(r.last(), "\"retry\":true"));
  r.net.push(post("pin=123456&ssid=Cafe&pass="));
  r.pump();
  r.clock.advanceMs(kPhoneSetupApplyDelayMs);
  r.pump();
  TEST_ASSERT_EQUAL_STRING("Cafe", r.config.current().wifiSsid);
  TEST_ASSERT_EQUAL_STRING("", r.config.current().wifiPassword);
}

void test_invalid_values_keep_the_pin() {
  Rig r;
  setupConfig(r.config);
  TEST_ASSERT_TRUE(r.server.start());
  const uint32_t change = r.config.changeSeq();
  // All or nothing: a bad URL stores the key neither.
  r.net.push(post("pin=123456&url=ftp%3A%2F%2Fx&key=bb_newkey12345678"));
  r.pump();
  TEST_ASSERT_TRUE(startsWith(r.last(), "HTTP/1.1 422 "));
  TEST_ASSERT_TRUE(has(r.last(), "Bambuddy-Adresse: Keine gültige Adresse"));
  TEST_ASSERT_EQUAL_STRING("bb_storedkeyvalue9876", r.config.current().apiKey);
  TEST_ASSERT_EQUAL_UINT32(change, r.config.changeSeq());
  r.net.push(post("pin=123456&ssid=x&pass=short"));
  r.pump();
  TEST_ASSERT_TRUE(has(r.last(), "WLAN-Passwort: Mindestens 8 Zeichen"));
  r.net.push(post("pin=123456&key=" + std::string(kApiKeyMax + 1, 'k')));
  r.pump();
  TEST_ASSERT_TRUE(has(r.last(), "API-Schlüssel: Zu lang"));
  r.net.push(post("pin=123456&key=a%00b"));
  r.pump();
  TEST_ASSERT_TRUE(startsWith(r.last(), "HTTP/1.1 422 "));
  r.net.push(post("pin=123456&url=&key="));
  r.pump();
  TEST_ASSERT_TRUE(has(r.last(), "Nichts eingegeben"));
  TEST_ASSERT_EQUAL(PhoneSetupState::Waiting, r.status().state);
  TEST_ASSERT_EQUAL_STRING("123456", r.status().pin);
  // Still good for the corrected values.
  r.net.push(post("pin=123456&key=bb_newkey12345678"));
  r.pump();
  TEST_ASSERT_EQUAL_STRING("bb_newkey12345678", r.config.current().apiKey);
  TEST_ASSERT_EQUAL(PhoneSetupState::Testing, r.status().state);
}

void test_wrong_pins_lock_out_with_a_new_pin() {
  Rig r;
  r.random.values = {123456, 654321, 111111, 222222};
  TEST_ASSERT_TRUE(r.server.start());
  for (unsigned i = 1; i < kPhoneSetupMaxTries; ++i) {
    r.net.push(post("pin=000000&key=bb_attack1234567"));
    r.pump();
    TEST_ASSERT_TRUE(startsWith(r.last(), "HTTP/1.1 403 "));
    TEST_ASSERT_TRUE(has(r.last(), "\"retry\":true"));
    TEST_ASSERT_EQUAL_STRING("123456", r.status().pin);
  }
  const uint32_t seq = r.status().seq;
  r.net.push(post("key=bb_attack1234567"));  // no PIN at all counts too
  r.pump();
  PhoneSetupStatus s = r.status();
  TEST_ASSERT_EQUAL_STRING("654321", s.pin);
  TEST_ASSERT_EQUAL_UINT32(kPhoneSetupLockMs / 1000, s.lockedSec);
  TEST_ASSERT_NOT_EQUAL(seq, s.seq);
  // Locked: even the right PIN is refused.
  r.net.push(post("pin=654321&key=bb_attack1234567"));
  r.pump();
  TEST_ASSERT_TRUE(startsWith(r.last(), "HTTP/1.1 429 "));
  TEST_ASSERT_EQUAL_STRING("", r.config.current().apiKey);
  // The old PIN is gone for good.
  r.clock.advanceMs(kPhoneSetupLockMs);
  r.pump();
  TEST_ASSERT_EQUAL_UINT32(0, r.status().lockedSec);
  r.net.push(post("pin=123456&key=bb_attack1234567"));
  r.pump();
  TEST_ASSERT_TRUE(startsWith(r.last(), "HTTP/1.1 403 "));
  r.net.push(post("pin=654321&key=bb_newkey12345678"));
  r.pump();
  TEST_ASSERT_EQUAL_STRING("bb_newkey12345678", r.config.current().apiKey);
}

void test_too_many_lockouts_stop_the_server() {
  Rig r;
  r.random.values = {123456, 1, 2, 3};
  TEST_ASSERT_TRUE(r.server.start());
  for (unsigned lock = 0; lock < kPhoneSetupMaxLockouts; ++lock) {
    for (unsigned i = 0; i < kPhoneSetupMaxTries; ++i) {
      r.net.push(post("pin=999999"));
      r.pump();
    }
    r.clock.advanceMs(kPhoneSetupLockMs);
    r.pump();
  }
  TEST_ASSERT_EQUAL(PhoneSetupState::Expired, r.status().state);
  TEST_ASSERT_TRUE(has(r.last(), "\"retry\":false"));
  TEST_ASSERT_FALSE(r.net.opened);
  TEST_ASSERT_FALSE(r.server.active());
}

void test_expires_after_five_minutes() {
  Rig r;
  TEST_ASSERT_TRUE(r.server.start());
  r.clock.advanceMs(kPhoneSetupMaxMs - 1000);
  r.pump();
  TEST_ASSERT_EQUAL(PhoneSetupState::Waiting, r.status().state);
  TEST_ASSERT_EQUAL_UINT32(1, r.status().remainingSec);
  r.clock.advanceMs(1000);
  r.pump();
  TEST_ASSERT_EQUAL(PhoneSetupState::Expired, r.status().state);
  TEST_ASSERT_FALSE(r.net.opened);
  TEST_ASSERT_EQUAL_STRING("", r.status().pin);
  r.net.push(post("pin=123456&key=bb_newkey12345678"));
  r.pump();
  TEST_ASSERT_EQUAL_STRING("", r.config.current().apiKey);
}

void test_stop_closes_everything() {
  Rig r;
  TEST_ASSERT_TRUE(r.server.start());
  r.net.push("GET / HTTP/1.1\r\n");
  r.pump();
  TEST_ASSERT_TRUE(r.net.connected);
  r.server.stop();
  TEST_ASSERT_FALSE(r.net.connected);
  TEST_ASSERT_FALSE(r.net.opened);
  TEST_ASSERT_EQUAL(PhoneSetupState::Off, r.status().state);
  TEST_ASSERT_FALSE(r.server.active());
  // A new start: a new PIN.
  r.random.values = {777777};
  TEST_ASSERT_TRUE(r.server.start());
  TEST_ASSERT_EQUAL_STRING("777777", r.status().pin);
}

// --- Round-1 review regressions -----------------------------------------------------------

namespace {

/// A clock that moves on with every reading (as a real one between two
/// calls in the same pass).
class TickingClock : public FakeClock {
 public:
  uint32_t millis() override { return ms++; }
};

std::string base64(const uint8_t* p, size_t n) {
  static const char* a = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  for (size_t i = 0; i < n; i += 3) {
    uint32_t v = static_cast<uint32_t>(p[i]) << 16;
    if (i + 1 < n) v |= static_cast<uint32_t>(p[i + 1]) << 8;
    if (i + 2 < n) v |= p[i + 2];
    out += a[(v >> 18) & 63];
    out += a[(v >> 12) & 63];
    out += i + 1 < n ? a[(v >> 6) & 63] : '=';
    out += i + 2 < n ? a[v & 63] : '=';
  }
  return out;
}

}  // namespace

void test_held_answer_survives_a_moving_clock() {
  FakeListener net;
  LanWifi wifi;
  wifi.connected = true;
  TickingClock clock;
  FakeRandom random;
  random.values = {123456};
  ConfigService config{nullptr};
  static char buf[kPhoneSetupBufferBytes];
  PhoneSetup server{net, wifi, clock, random, config, buf, sizeof buf};
  TEST_ASSERT_TRUE(server.start());
  net.push(post("pin=123456&key=bb_newkey12345678"));
  for (int i = 0; i < 8; ++i) server.poll();
  PhoneSetupStatus s;
  server.status(s);
  TEST_ASSERT_EQUAL(PhoneSetupState::Testing, s.state);
  TEST_ASSERT_TRUE(net.connected);
  TEST_ASSERT_TRUE(net.out.empty());  // not the timeout answer
  server.finish(true, "Verbindung erfolgreich");
  for (int i = 0; i < 4; ++i) server.poll();
  TEST_ASSERT_TRUE(has(net.closed.back(), "Verbindung erfolgreich"));
}

void test_listening_stops_while_the_test_runs() {
  Rig r;
  TEST_ASSERT_TRUE(r.server.start());
  r.net.push(post("pin=123456&key=bb_newkey12345678"));
  r.pump();
  TEST_ASSERT_EQUAL(PhoneSetupState::Testing, r.status().state);
  TEST_ASSERT_FALSE(r.net.opened);
  TEST_ASSERT_TRUE(r.net.connected);
}

void test_idle_connection_gives_way_sooner() {
  Rig r;
  TEST_ASSERT_TRUE(r.server.start());
  r.net.push("");  // a pre-connect
  r.net.push(get("/"));
  r.pump();
  TEST_ASSERT_TRUE(r.net.connected);
  r.clock.advanceMs(kPhoneSetupIdleMs - 1);
  r.pump();
  TEST_ASSERT_TRUE(r.net.closed.empty());
  r.clock.advanceMs(1);
  r.pump();  // dropped without an answer, the next one served
  TEST_ASSERT_EQUAL(2u, r.net.closed.size());
  TEST_ASSERT_EQUAL_STRING("", r.net.closed[0].c_str());
  TEST_ASSERT_TRUE(startsWith(r.last(), "HTTP/1.1 200 "));
}

void test_request_read_after_a_long_pass() {
  Rig r;
  TEST_ASSERT_TRUE(r.server.start());
  r.net.holdReads = true;
  r.net.push(get("/"));
  r.pump();
  TEST_ASSERT_TRUE(r.net.connected);
  // The app blocked for seconds (a connection test); the request is there.
  r.clock.advanceMs(kPhoneSetupReadMs + 1000);
  r.net.holdReads = false;
  r.pump();
  TEST_ASSERT_TRUE(startsWith(r.last(), "HTTP/1.1 200 "));
}

void test_half_closed_client_is_answered() {
  Rig r;
  TEST_ASSERT_TRUE(r.server.start());
  FakeListener::Peer p;
  p.in = get("/");
  p.closeAfter = true;
  r.net.waiting.push_back(p);
  r.pump();
  TEST_ASSERT_TRUE(startsWith(r.last(), "HTTP/1.1 200 "));
}

void test_stop_answers_a_waiting_phone() {
  Rig r;
  TEST_ASSERT_TRUE(r.server.start());
  r.net.push(post("pin=123456&key=bb_newkey12345678"));
  r.pump();
  TEST_ASSERT_EQUAL(PhoneSetupState::Testing, r.status().state);
  r.server.stop();
  TEST_ASSERT_TRUE(has(r.last(), "\"ok\":true"));
  TEST_ASSERT_TRUE(has(r.last(), "Display"));
  TEST_ASSERT_FALSE(r.server.active());
}

void test_page_script_matches_the_csp_hash() {
  const std::string page = kPhoneSetupPage;
  const size_t a = page.find("<script>") + 8;
  const size_t b = page.find("</script>");
  TEST_ASSERT_TRUE(a > 8 && b != std::string::npos);
  uint8_t d[kSha256Len];
  sha256(page.data() + a, b - a, d);
  const std::string want = "'sha256-" + base64(d, sizeof d) + "'";
  TEST_ASSERT_TRUE_MESSAGE(has(kPhoneSetupCsp, want.c_str()), want.c_str());
  TEST_ASSERT_FALSE(has(kPhoneSetupCsp, "unsafe-inline'; connect") && has(kPhoneSetupCsp, "script-src 'unsafe-inline'"));
  // No inline event handlers (the hash does not cover them).
  TEST_ASSERT_FALSE(has(page, " onclick=") || has(page, " onchange=") || has(page, " onsubmit="));
  Rig r;
  TEST_ASSERT_TRUE(r.server.start());
  r.net.push(get("/"));
  r.pump();
  TEST_ASSERT_TRUE(has(r.last(), want.c_str()));
  r.net.push(get("/x"));
  r.pump();
  TEST_ASSERT_TRUE(has(r.last(), "Content-Security-Policy: default-src 'none'; frame-ancestors"));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_parse_get_with_query_and_headers);
  RUN_TEST(test_parse_post_headers);
  RUN_TEST(test_parse_incomplete_and_too_large);
  RUN_TEST(test_parse_rejects_malformed);
  RUN_TEST(test_parse_other_method_and_chunked);
  RUN_TEST(test_form_value_decodes);
  RUN_TEST(test_form_value_rejects);
  RUN_TEST(test_json_escape_and_head);
  RUN_TEST(test_pin_matches);
  RUN_TEST(test_pin_is_uniform_six_digits);
  RUN_TEST(test_start_needs_wifi_random_and_socket);
  RUN_TEST(test_get_serves_page_without_secrets);
  RUN_TEST(test_other_paths_and_methods);
  RUN_TEST(test_host_must_be_the_device_ip);
  RUN_TEST(test_post_needs_form_type_and_setup_header);
  RUN_TEST(test_post_limits);
  RUN_TEST(test_body_in_pieces);
  RUN_TEST(test_slow_connection_is_dropped_without_answer);
  RUN_TEST(test_partial_writes);
  RUN_TEST(test_store_server_and_key_then_answer_with_the_test);
  RUN_TEST(test_result_wait_times_out);
  RUN_TEST(test_wifi_change_answers_at_once);
  RUN_TEST(test_open_network_and_password_without_name);
  RUN_TEST(test_invalid_values_keep_the_pin);
  RUN_TEST(test_wrong_pins_lock_out_with_a_new_pin);
  RUN_TEST(test_too_many_lockouts_stop_the_server);
  RUN_TEST(test_expires_after_five_minutes);
  RUN_TEST(test_stop_closes_everything);
  RUN_TEST(test_wifi_change_with_a_bad_password_is_refused_at_once);
  RUN_TEST(test_stop_with_a_pending_wifi_change_keeps_it);
  RUN_TEST(test_held_answer_survives_a_moving_clock);
  RUN_TEST(test_listening_stops_while_the_test_runs);
  RUN_TEST(test_idle_connection_gives_way_sooner);
  RUN_TEST(test_request_read_after_a_long_pass);
  RUN_TEST(test_half_closed_client_is_answered);
  RUN_TEST(test_stop_answers_a_waiting_phone);
  RUN_TEST(test_page_script_matches_the_csp_hash);
  return UNITY_END();
}
