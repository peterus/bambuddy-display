// Unit tests for src/net/http (URL, request, response head, body caps) and
// BambuddyHttpClient over a scripted TCP connection.

#include <string.h>
#include <unity.h>

#include <string>

#include "fake_tcp.h"
#include "fixtures.h"
#include "net/bambuddy_http_client.h"
#include "net/http.h"

using namespace pocket;

void setUp() {}
void tearDown() {}

namespace {

const char* kKey = "bb_testkey123";

std::string ok200(const std::string& body, bool withLength = true) {
  std::string r = "HTTP/1.1 200 OK\r\ncontent-type: application/json\r\n";
  if (withLength) r += "content-length: " + std::to_string(body.size()) + "\r\n";
  return r + "\r\n" + body;
}

HeadResult head(const char* text, HttpHead& h) {
  MemorySource src(text, strlen(text));
  return readResponseHead(src, h);
}

std::string tokenBody(const std::string& token) { return "{\"token\": \"" + token + "\"}"; }

/// Snapshot sink that records the body and returns a scripted result.
class RecordingSink : public ISnapshotSink {
 public:
  ParseResult result = ParseResult::Ok;
  /// Bytes to read before returning (-1 = until the end of the body).
  long readLimit = -1;
  std::string body;
  int calls = 0;

  ParseResult consume(ByteSource& in) override {
    ++calls;
    body.clear();
    int c;
    while ((readLimit < 0 || static_cast<long>(body.size()) < readLimit) && (c = in.read()) >= 0) {
      body.push_back(static_cast<char>(c));
    }
    return result;
  }
};

}  // namespace

// --- parseBaseUrl --------------------------------------------------------------

void test_url_host_port() {
  UrlParts u;
  TEST_ASSERT_TRUE(parseBaseUrl("http://192.0.2.5:8000", u));
  TEST_ASSERT_EQUAL_STRING("192.0.2.5", u.host);
  TEST_ASSERT_EQUAL_UINT16(8000, u.port);
  TEST_ASSERT_EQUAL_STRING("", u.basePath);
}

void test_url_default_port_and_prefix() {
  UrlParts u;
  TEST_ASSERT_TRUE(parseBaseUrl("HTTP://bambuddy.lan/sub/dir//", u));
  TEST_ASSERT_EQUAL_STRING("bambuddy.lan", u.host);
  TEST_ASSERT_EQUAL_UINT16(80, u.port);
  TEST_ASSERT_EQUAL_STRING("/sub/dir", u.basePath);
  TEST_ASSERT_TRUE(parseBaseUrl("http://h/", u));
  TEST_ASSERT_EQUAL_STRING("", u.basePath);
}

void test_url_rejects_bad_input() {
  UrlParts u;
  TEST_ASSERT_FALSE(parseBaseUrl(nullptr, u));
  TEST_ASSERT_FALSE(parseBaseUrl("https://h:8000", u));
  TEST_ASSERT_FALSE(parseBaseUrl("h:8000", u));
  TEST_ASSERT_FALSE(parseBaseUrl("http://", u));
  TEST_ASSERT_FALSE(parseBaseUrl("http://:80", u));
  TEST_ASSERT_FALSE(parseBaseUrl("http://h:", u));
  TEST_ASSERT_FALSE(parseBaseUrl("http://h:0", u));
  TEST_ASSERT_FALSE(parseBaseUrl("http://h:65536", u));
  TEST_ASSERT_FALSE(parseBaseUrl("http://h:80x", u));
  TEST_ASSERT_FALSE(parseBaseUrl("http://user@h", u));
  TEST_ASSERT_FALSE(parseBaseUrl("http://h x", u));
  TEST_ASSERT_FALSE(parseBaseUrl("http://h\r\nX: y", u));
  TEST_ASSERT_FALSE(parseBaseUrl("http://h/a?b", u));
  std::string longHost = "http://" + std::string(kUrlHostLen, 'a');
  TEST_ASSERT_FALSE(parseBaseUrl(longHost.c_str(), u));
  std::string longPath = "http://h/" + std::string(kUrlPathLen, 'p');
  TEST_ASSERT_FALSE(parseBaseUrl(longPath.c_str(), u));
}

// --- buildGetRequest -------------------------------------------------------------

void test_request_format() {
  UrlParts u;
  TEST_ASSERT_TRUE(parseBaseUrl("http://192.0.2.5:8000/bb", u));
  char buf[384];
  const size_t n = buildGetRequest(buf, sizeof buf, u, "/api/v1/printers/", kKey);
  TEST_ASSERT_EQUAL(strlen(buf), n);
  std::string req(buf);
  TEST_ASSERT_EQUAL(0u, req.find("GET /bb/api/v1/printers/ HTTP/1.0\r\n"));
  TEST_ASSERT_NOT_EQUAL(std::string::npos, req.find("\r\nHost: 192.0.2.5:8000\r\n"));
  TEST_ASSERT_NOT_EQUAL(std::string::npos, req.find("\r\nX-API-Key: bb_testkey123\r\n"));
  TEST_ASSERT_NOT_EQUAL(std::string::npos, req.find("\r\nConnection: close\r\n"));
  TEST_ASSERT_EQUAL(req.size() - 4, req.find("\r\n\r\n"));
}

void test_request_host_without_default_port() {
  UrlParts u;
  TEST_ASSERT_TRUE(parseBaseUrl("http://bambuddy", u));
  char buf[384];
  TEST_ASSERT_TRUE(buildGetRequest(buf, sizeof buf, u, "/x", kKey) > 0);
  TEST_ASSERT_NOT_NULL(strstr(buf, "\r\nHost: bambuddy\r\n"));
}

void test_request_rejects_unsafe_values_and_small_buffer() {
  UrlParts u;
  TEST_ASSERT_TRUE(parseBaseUrl("http://h:1", u));
  char buf[384];
  TEST_ASSERT_EQUAL(0u, buildGetRequest(buf, sizeof buf, u, "/x", "key\r\nEvil: 1"));
  TEST_ASSERT_EQUAL(0u, buildGetRequest(buf, sizeof buf, u, "/x", ""));
  TEST_ASSERT_EQUAL(0u, buildGetRequest(buf, sizeof buf, u, "/x", nullptr));
  TEST_ASSERT_EQUAL(0u, buildGetRequest(buf, sizeof buf, u, "x", kKey));
  TEST_ASSERT_EQUAL(0u, buildGetRequest(buf, sizeof buf, u, "/a b", kKey));
  TEST_ASSERT_EQUAL(0u, buildGetRequest(buf, 40, u, "/x", kKey));
  TEST_ASSERT_EQUAL_STRING("", buf);
  TEST_ASSERT_EQUAL(0u, buildGetRequest(nullptr, 10, u, "/x", kKey));
}

void test_request_post_has_empty_body() {
  UrlParts u;
  TEST_ASSERT_TRUE(parseBaseUrl("http://192.0.2.5:8000/bb", u));
  char buf[384];
  const size_t n = buildRequest(buf, sizeof buf, HttpMethod::Post, u, kCameraTokenPath, kKey);
  TEST_ASSERT_EQUAL(strlen(buf), n);
  std::string req(buf);
  TEST_ASSERT_EQUAL(0u, req.find("POST /bb/api/v1/printers/camera/stream-token HTTP/1.0\r\n"));
  TEST_ASSERT_NOT_EQUAL(std::string::npos, req.find("\r\nX-API-Key: bb_testkey123\r\n"));
  TEST_ASSERT_NOT_EQUAL(std::string::npos, req.find("\r\nContent-Length: 0\r\n"));
  TEST_ASSERT_EQUAL(req.size() - 4, req.find("\r\n\r\n"));
  // GET: no Content-Length; GET via buildRequest == buildGetRequest.
  char get[384];
  TEST_ASSERT_TRUE(buildGetRequest(get, sizeof get, u, "/x", kKey) > 0);
  TEST_ASSERT_NULL(strstr(get, "Content-Length"));
  TEST_ASSERT_TRUE(buildRequest(buf, sizeof buf, HttpMethod::Get, u, "/x", kKey) > 0);
  TEST_ASSERT_EQUAL_STRING(get, buf);
}

void test_request_accept_header() {
  UrlParts u;
  TEST_ASSERT_TRUE(parseBaseUrl("http://h", u));
  char buf[384];
  TEST_ASSERT_TRUE(buildRequest(buf, sizeof buf, HttpMethod::Get, u, "/s", kKey, "image/jpeg") > 0);
  TEST_ASSERT_NOT_NULL(strstr(buf, "\r\nAccept: image/jpeg\r\n"));
  TEST_ASSERT_EQUAL(0u, buildRequest(buf, sizeof buf, HttpMethod::Get, u, "/s", kKey, "a\r\nX: y"));
  TEST_ASSERT_EQUAL(0u, buildRequest(buf, sizeof buf, HttpMethod::Post, u, "/s", kKey, nullptr));
}

void test_plain_request_has_no_api_key() {
  UrlParts u;
  TEST_ASSERT_TRUE(parseBaseUrl("http://192.0.2.7:8080", u));
  char buf[384];
  const size_t n = buildPlainGetRequest(buf, sizeof buf, u, "/pocket/fw.bin", "application/octet-stream");
  TEST_ASSERT_EQUAL(strlen(buf), n);
  const std::string req(buf);
  TEST_ASSERT_EQUAL(0u, req.find("GET /pocket/fw.bin HTTP/1.0\r\nHost: 192.0.2.7:8080\r\n"));
  TEST_ASSERT_EQUAL(std::string::npos, req.find("X-API-Key"));
  TEST_ASSERT_NOT_EQUAL(std::string::npos, req.find("\r\nAccept: application/octet-stream\r\n"));
  TEST_ASSERT_EQUAL(req.size() - 4, req.find("\r\n\r\n"));
  // Same validation as buildRequest(); a null key there is still an error.
  TEST_ASSERT_EQUAL(0u, buildPlainGetRequest(buf, sizeof buf, u, "x", "a/b"));
  TEST_ASSERT_EQUAL(0u, buildPlainGetRequest(buf, sizeof buf, u, "/a b", "a/b"));
  TEST_ASSERT_EQUAL(0u, buildPlainGetRequest(buf, sizeof buf, u, "/x", "a\r\nX: y"));
  TEST_ASSERT_EQUAL(0u, buildPlainGetRequest(buf, 30, u, "/x", "a/b"));
  TEST_ASSERT_EQUAL(0u, buildRequest(buf, sizeof buf, HttpMethod::Get, u, "/x", nullptr));
}

// --- readResponseHead --------------------------------------------------------------

void test_head_ok_with_length() {
  HttpHead h;
  TEST_ASSERT_EQUAL(HeadResult::Ok,
                    head("HTTP/1.1 200 OK\r\nContent-Type: x\r\nCONTENT-LENGTH:  42 \r\n\r\n", h));
  TEST_ASSERT_EQUAL(200, h.status);
  TEST_ASSERT_EQUAL(42, h.contentLength);
  TEST_ASSERT_FALSE(h.chunked);
}

void test_head_bare_lf_and_no_reason() {
  HttpHead h;
  TEST_ASSERT_EQUAL(HeadResult::Ok, head("HTTP/1.0 401\n\n", h));
  TEST_ASSERT_EQUAL(401, h.status);
  TEST_ASSERT_EQUAL(-1, h.contentLength);
}

void test_head_positions_stream_at_body() {
  const char* text = "HTTP/1.1 200 OK\r\n\r\n[1]";
  MemorySource src(text, strlen(text));
  HttpHead h;
  TEST_ASSERT_EQUAL(HeadResult::Ok, readResponseHead(src, h));
  TEST_ASSERT_EQUAL('[', src.read());
}

void test_head_chunked() {
  HttpHead h;
  TEST_ASSERT_EQUAL(HeadResult::Ok,
                    head("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n", h));
  TEST_ASSERT_TRUE(h.chunked);
  TEST_ASSERT_EQUAL(HeadResult::Ok,
                    head("HTTP/1.1 200 OK\r\nTransfer-Encoding: identity\r\n\r\n", h));
  TEST_ASSERT_FALSE(h.chunked);
}

void test_head_malformed() {
  HttpHead h;
  TEST_ASSERT_EQUAL(HeadResult::Malformed, head("SSH-2.0-OpenSSH\r\n\r\n", h));
  TEST_ASSERT_EQUAL(HeadResult::Malformed, head("HTTP/2 200\r\n\r\n", h));
  TEST_ASSERT_EQUAL(HeadResult::Malformed, head("HTTP/1.1 20\r\n\r\n", h));
  TEST_ASSERT_EQUAL(HeadResult::Malformed, head("HTTP/1.1 2000\r\n\r\n", h));
  TEST_ASSERT_EQUAL(HeadResult::Malformed, head("HTTP/1.1 200 OK\r\nContent-Length: -1\r\n\r\n", h));
  TEST_ASSERT_EQUAL(HeadResult::Malformed,
                    head("HTTP/1.1 200 OK\r\nContent-Length: 99999999999\r\n\r\n", h));
  TEST_ASSERT_EQUAL(HeadResult::Malformed,
                    head("HTTP/1.1 200 OK\r\nContent-Length: 5\r\nContent-Length: 6\r\n\r\n", h));
}

void test_head_eof() {
  HttpHead h;
  TEST_ASSERT_EQUAL(HeadResult::Eof, head("", h));
  TEST_ASSERT_EQUAL(HeadResult::Eof, head("HTTP/1.1 200 OK\r\nX: y\r\n", h));
}

void test_head_too_large() {
  HttpHead h;
  std::string many = "HTTP/1.1 200 OK\r\n";
  for (size_t i = 0; i <= kMaxHeaderLines; ++i) many += "X: y\r\n";
  many += "\r\n";
  TEST_ASSERT_EQUAL(HeadResult::TooLarge, head(many.c_str(), h));
  std::string huge = "HTTP/1.1 200 OK\r\nX: " + std::string(kMaxHeadBytes, 'a') + "\r\n\r\n";
  TEST_ASSERT_EQUAL(HeadResult::TooLarge, head(huge.c_str(), h));
}

void test_head_long_line_is_truncated_not_rejected() {
  HttpHead h;
  std::string text = "HTTP/1.1 200 OK\r\nX-Long: " + std::string(1000, 'a') +
                     "\r\nContent-Length: 3\r\n\r\n";
  TEST_ASSERT_EQUAL(HeadResult::Ok, head(text.c_str(), h));
  TEST_ASSERT_EQUAL(3, h.contentLength);
}

// --- BodySource ------------------------------------------------------------------

void test_body_stops_at_content_length() {
  const char* data = "abcdef";
  MemorySource src(data, 6);
  BodySource body(src, 4, 100);
  char buf[10];
  TEST_ASSERT_EQUAL(4u, body.readBytes(buf, sizeof buf));
  TEST_ASSERT_EQUAL(-1, body.read());
  TEST_ASSERT_FALSE(body.exceeded());
}

void test_body_cap_exact_is_not_exceeded() {
  const char* data = "abcd";
  MemorySource src(data, 4);
  BodySource body(src, -1, 4);
  char buf[10];
  TEST_ASSERT_EQUAL(4u, body.readBytes(buf, sizeof buf));
  TEST_ASSERT_EQUAL(0u, body.readBytes(buf, sizeof buf));
  TEST_ASSERT_FALSE(body.exceeded());
}

void test_body_cap_exceeded() {
  const char* data = "abcdef";
  MemorySource src(data, 6);
  BodySource body(src, -1, 4);
  TEST_ASSERT_EQUAL('a', body.read());
  char buf[10];
  TEST_ASSERT_EQUAL(3u, body.readBytes(buf, sizeof buf));
  TEST_ASSERT_EQUAL(-1, body.read());
  TEST_ASSERT_TRUE(body.exceeded());
}

// --- BambuddyHttpClient ------------------------------------------------------------

void test_client_fetch_printers_fixture() {
  FakeTcpConnection tcp;
  tcp.response = ok200(loadFixture("bambuddy-1.4.0/printers.json"));
  BambuddyHttpClient client(tcp, "http://192.0.2.5:8000", kKey, 1234);
  PrinterList list;
  FetchResult r = client.fetchPrinters(list);
  TEST_ASSERT_TRUE(r.ok());
  TEST_ASSERT_EQUAL(200, r.httpStatus);
  TEST_ASSERT_TRUE(list.count >= 1);
  TEST_ASSERT_EQUAL_STRING("192.0.2.5", tcp.host.c_str());
  TEST_ASSERT_EQUAL_UINT16(8000, tcp.port);
  TEST_ASSERT_EQUAL_UINT32(1234, tcp.timeoutMs);
  TEST_ASSERT_EQUAL(0u, tcp.sent.find("GET /api/v1/printers/ HTTP/1.0\r\n"));
  TEST_ASSERT_EQUAL(1u, tcp.stops);
}

void test_client_fetch_status_fixture_without_length() {
  FakeTcpConnection tcp;
  tcp.response = ok200(loadFixture("bambuddy-1.4.0/printer_1_status_running.json"), false);
  BambuddyHttpClient client(tcp, "http://h:8000", kKey, 1000);
  PrinterStatus st;
  FetchResult r = client.fetchStatus(1, st);
  TEST_ASSERT_TRUE(r.ok());
  TEST_ASSERT_EQUAL(PrintState::Running, st.state);
  TEST_ASSERT_EQUAL(0u, tcp.sent.find("GET /api/v1/printers/1/status HTTP/1.0"));
}

void test_client_fetch_queue_fixture() {
  FakeTcpConnection tcp;
  tcp.response = ok200(loadFixture("bambuddy-1.4.0/queue_all.json"));
  BambuddyHttpClient client(tcp, "http://h:8000", kKey, 1000);
  QueueSnapshot q;
  FetchResult r = client.fetchPendingQueue(-1, q);
  TEST_ASSERT_TRUE(r.ok());
  TEST_ASSERT_EQUAL(0u, tcp.sent.find("GET /api/v1/queue/?status=pending HTTP/1.0"));
  r = client.fetchPendingQueue(3, q);
  TEST_ASSERT_TRUE(r.ok());
  TEST_ASSERT_EQUAL(0u, tcp.sent.find("GET /api/v1/queue/?printer_id=3&status=pending HTTP/1.0"));
}

void test_client_unauthorized() {
  FakeTcpConnection tcp;
  tcp.response = "HTTP/1.1 401 Unauthorized\r\ncontent-length: 2\r\n\r\n{}";
  BambuddyHttpClient client(tcp, "http://h:8000", kKey, 1000);
  PrinterList list;
  FetchResult r = client.fetchPrinters(list);
  TEST_ASSERT_EQUAL(FetchError::Unauthorized, r.error);
  TEST_ASSERT_EQUAL(401, r.httpStatus);
  tcp.response = "HTTP/1.1 403 Forbidden\r\n\r\n";
  TEST_ASSERT_EQUAL(FetchError::Unauthorized, client.fetchPrinters(list).error);
  TEST_ASSERT_EQUAL(2u, tcp.stops);
}

void test_client_http_error() {
  FakeTcpConnection tcp;
  tcp.response = "HTTP/1.1 404 Not Found\r\n\r\n{\"detail\":\"x\"}";
  BambuddyHttpClient client(tcp, "http://h:8000", kKey, 1000);
  PrinterStatus st;
  FetchResult r = client.fetchStatus(9, st);
  TEST_ASSERT_EQUAL(FetchError::HttpStatus, r.error);
  TEST_ASSERT_EQUAL(404, r.httpStatus);
}

void test_client_wifi_down_sends_nothing() {
  FakeTcpConnection tcp;
  tcp.link = false;
  BambuddyHttpClient client(tcp, "http://h:8000", kKey, 1000);
  PrinterList list;
  TEST_ASSERT_EQUAL(FetchError::WifiDown, client.fetchPrinters(list).error);
  TEST_ASSERT_EQUAL(0u, tcp.connects);
}

void test_client_connect_and_write_failures() {
  FakeTcpConnection tcp;
  tcp.connectOk = false;
  BambuddyHttpClient client(tcp, "http://h:8000", kKey, 1000);
  PrinterList list;
  TEST_ASSERT_EQUAL(FetchError::Unreachable, client.fetchPrinters(list).error);
  TEST_ASSERT_EQUAL(1u, tcp.stops);
  tcp.connectOk = true;
  tcp.writeOk = false;
  TEST_ASSERT_EQUAL(FetchError::Unreachable, client.fetchPrinters(list).error);
  TEST_ASSERT_EQUAL(2u, tcp.stops);
}

void test_client_garbage_or_silent_server_is_unreachable() {
  FakeTcpConnection tcp;
  BambuddyHttpClient client(tcp, "http://h:8000", kKey, 1000);
  PrinterList list;
  tcp.response = "";
  TEST_ASSERT_EQUAL(FetchError::Unreachable, client.fetchPrinters(list).error);
  tcp.response = "garbage\r\n\r\n";
  TEST_ASSERT_EQUAL(FetchError::Unreachable, client.fetchPrinters(list).error);
}

void test_client_timeout_mid_body_is_unreachable() {
  FakeTcpConnection tcp;
  std::string body = loadFixture("bambuddy-1.4.0/printer_1_status_running.json");
  tcp.response = ok200(body);
  tcp.timeoutAfter = static_cast<long>(tcp.response.size() - body.size() / 2);
  BambuddyHttpClient client(tcp, "http://h:8000", kKey, 1000);
  PrinterStatus st;
  FetchResult r = client.fetchStatus(1, st);
  TEST_ASSERT_EQUAL(FetchError::Unreachable, r.error);
}

void test_client_content_length_over_cap_not_read() {
  FakeTcpConnection tcp;
  tcp.response = "HTTP/1.1 200 OK\r\nContent-Length: 999999\r\n\r\n[]";
  BodyCaps caps;
  caps.printers = 1000;
  BambuddyHttpClient client(tcp, "http://h:8000", kKey, 1000, caps);
  PrinterList list;
  FetchResult r = client.fetchPrinters(list);
  TEST_ASSERT_EQUAL(FetchError::Parse, r.error);
  TEST_ASSERT_EQUAL(ParseResult::TooLarge, r.parse);
  TEST_ASSERT_EQUAL(tcp.response.size() - 2, tcp.delivered);  // body untouched
}

void test_client_streamed_body_over_cap() {
  FakeTcpConnection tcp;
  // Valid JSON longer than the cap without Content-Length: the parser sees a
  // truncated document, the client reports TooLarge rather than InvalidJson.
  std::string body = "[" + std::string(200, ' ') + "]";
  tcp.response = ok200(body, false);
  BodyCaps caps;
  caps.printers = 100;
  BambuddyHttpClient client(tcp, "http://h:8000", kKey, 1000, caps);
  PrinterList list;
  FetchResult r = client.fetchPrinters(list);
  TEST_ASSERT_EQUAL(FetchError::Parse, r.error);
  TEST_ASSERT_EQUAL(ParseResult::TooLarge, r.parse);
}

void test_client_invalid_json() {
  FakeTcpConnection tcp;
  tcp.response = ok200("{not json");
  BambuddyHttpClient client(tcp, "http://h:8000", kKey, 1000);
  PrinterStatus st;
  FetchResult r = client.fetchStatus(1, st);
  TEST_ASSERT_EQUAL(FetchError::Parse, r.error);
  TEST_ASSERT_EQUAL(ParseResult::InvalidJson, r.parse);
}

void test_client_chunked_rejected() {
  FakeTcpConnection tcp;
  tcp.response = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n2\r\n[]\r\n0\r\n\r\n";
  BambuddyHttpClient client(tcp, "http://h:8000", kKey, 1000);
  PrinterList list;
  FetchResult r = client.fetchPrinters(list);
  TEST_ASSERT_EQUAL(FetchError::Parse, r.error);
}

void test_client_invalid_config_never_connects() {
  FakeTcpConnection tcp;
  BambuddyHttpClient badUrl(tcp, "https://h", kKey, 1000);
  TEST_ASSERT_FALSE(badUrl.urlValid());
  PrinterList list;
  TEST_ASSERT_EQUAL(FetchError::Unreachable, badUrl.fetchPrinters(list).error);
  BambuddyHttpClient badKey(tcp, "http://h", "bad key", 1000);
  TEST_ASSERT_FALSE(badKey.keyValid());
  TEST_ASSERT_EQUAL(FetchError::Unauthorized, badKey.fetchPrinters(list).error);
  TEST_ASSERT_EQUAL(0u, tcp.connects);
}

void test_client_longest_key_fits_and_longer_is_rejected() {
  FakeTcpConnection tcp;
  tcp.response = ok200("[]");
  const std::string base = "http://" + std::string(kUrlHostLen - 1, 'h') + ":65535/" +
                           std::string(kUrlPathLen - 2, 'p');
  const std::string key(kMaxApiKeyLen, 'k');
  BambuddyHttpClient client(tcp, base.c_str(), key.c_str(), 1000);
  TEST_ASSERT_TRUE(client.urlValid());
  TEST_ASSERT_TRUE(client.keyValid());
  // The longest paths: neither request may be rejected as too long.
  QueueSnapshot q;
  TEST_ASSERT_TRUE(client.fetchPendingQueue(INT32_MIN, q).ok());
  TEST_ASSERT_EQUAL(1u, tcp.connects);
  tcp.response = ok200("{}");
  PrinterStatus st;
  client.fetchStatus(INT32_MIN, st);
  TEST_ASSERT_EQUAL(2u, tcp.connects);
  const std::string tooLong(kMaxApiKeyLen + 1, 'k');
  BambuddyHttpClient bad(tcp, "http://h", tooLong.c_str(), 1000);
  TEST_ASSERT_FALSE(bad.keyValid());
  PrinterList list;
  TEST_ASSERT_EQUAL(FetchError::Unauthorized, bad.fetchPrinters(list).error);
  TEST_ASSERT_EQUAL(2u, tcp.connects);
}

void test_client_set_server_switches_at_run_time() {
  FakeTcpConnection tcp;
  tcp.response = ok200("[]");
  BambuddyHttpClient client(tcp, "", "", 1000);  // unconfigured device
  PrinterList list;
  TEST_ASSERT_FALSE(client.urlValid());
  TEST_ASSERT_EQUAL(FetchError::Unreachable, client.fetchPrinters(list).error);
  TEST_ASSERT_EQUAL(0u, tcp.connects);
  // The caller's buffers may change afterwards: the client keeps copies.
  char url[32] = "http://192.0.2.7:8080/bb";
  char key[32] = "bb_newkey";
  client.setServer(url, key);
  memset(url, 'x', sizeof url - 1);
  memset(key, 'x', sizeof key - 1);
  TEST_ASSERT_TRUE(client.urlValid());
  TEST_ASSERT_TRUE(client.keyValid());
  TEST_ASSERT_TRUE(client.fetchPrinters(list).ok());
  TEST_ASSERT_EQUAL_STRING("192.0.2.7", tcp.host.c_str());
  TEST_ASSERT_EQUAL(8080, tcp.port);
  TEST_ASSERT_EQUAL(0u, tcp.sent.find("GET /bb/api/v1/printers/ HTTP/1.0\r\n"));
  TEST_ASSERT_TRUE(tcp.sent.find("X-API-Key: bb_newkey\r\n") != std::string::npos);
  // Back to invalid: nothing is sent, the old key is gone.
  client.setServer(nullptr, "bad key");
  TEST_ASSERT_FALSE(client.urlValid());
  TEST_ASSERT_FALSE(client.keyValid());
  client.setServer("http://h", nullptr);
  TEST_ASSERT_EQUAL(FetchError::Unauthorized, client.fetchPrinters(list).error);
  TEST_ASSERT_EQUAL(1u, tcp.connects);
}

void test_client_history_uses_the_configured_zone() {
  FakeTcpConnection tcp;
  tcp.response = ok200("{\"items\":[],\"total\":0}");
  BambuddyHttpClient client(tcp, "http://h", kKey, 1000);
  HistorySnapshot h;
  client.setTimeZoneName("America/New_York");
  TEST_ASSERT_TRUE(client.fetchHistory("2026-12-16", 0, 1, h).ok());
  TEST_ASSERT_TRUE(tcp.sent.find("&tz=America%2FNew_York&") != std::string::npos);
  // A name that cannot go into the query fails before anything is sent.
  client.setTimeZoneName("bad zone");
  TEST_ASSERT_EQUAL(FetchError::Unreachable, client.fetchHistory("2026-12-16", 0, 1, h).error);
  client.setTimeZoneName(nullptr);
  TEST_ASSERT_EQUAL(FetchError::Unreachable, client.fetchHistory("2026-12-16", 0, 1, h).error);
  TEST_ASSERT_EQUAL(1u, tcp.connects);
}

void test_client_fetch_status_passes_ams_through() {
  FakeTcpConnection tcp;
  tcp.response = ok200(loadFixture("bambuddy-1.4.0/derived/status_two_ams.json"));
  BambuddyHttpClient client(tcp, "http://h:8000", kKey, 1000);
  PrinterStatus st;
  AmsInfo ams;
  TEST_ASSERT_TRUE(client.fetchStatus(1, st, &ams).ok());
  TEST_ASSERT_TRUE(ams.unitCount >= 2);  // AMS parsed (same request)
  TEST_ASSERT_EQUAL(0u, tcp.sent.find("GET /api/v1/printers/1/status HTTP/1.0"));
}

void test_client_fetch_history() {
  FakeTcpConnection tcp;
  tcp.response = ok200(
      "{\"items\":[{\"id\":1,\"print_name\":\"A\",\"printer_name\":\"P\",\"printer_id\":1,"
      "\"status\":\"completed\",\"started_at\":\"2026-12-16T08:00:00Z\","
      "\"completed_at\":\"2026-12-16T09:00:00Z\",\"duration_seconds\":3600}],\"total\":1}");
  BambuddyHttpClient client(tcp, "http://h:8000/bb", kKey, 1000);
  HistorySnapshot h;
  FetchResult r = client.fetchHistory("2026-12-16", 1797379200, 1797465600, h);
  TEST_ASSERT_TRUE(r.ok());
  char path[192];
  TEST_ASSERT_TRUE(buildHistoryPath("2026-12-16", config::kTimeZoneName,
                                    config::kHistoryFetchLimit, path, sizeof path));
  TEST_ASSERT_EQUAL(0u, tcp.sent.find("GET /bb" + std::string(path) + " HTTP/1.0\r\n"));
  TEST_ASSERT_EQUAL_UINT8(1, h.count);
  TEST_ASSERT_EQUAL_STRING("A", h.items[0].name);
  TEST_ASSERT_EQUAL(1797411600, h.items[0].endEpoch);
  // An unsafe day is rejected before anything is sent.
  TEST_ASSERT_EQUAL(FetchError::Unreachable, client.fetchHistory("2026 12", 0, 1, h).error);
  TEST_ASSERT_EQUAL(1u, tcp.connects);
}

void test_client_history_cap() {
  FakeTcpConnection tcp;
  tcp.response = "HTTP/1.1 200 OK\r\nContent-Length: 70000\r\n\r\n{}";
  BambuddyHttpClient client(tcp, "http://h:8000", kKey, 1000);
  HistorySnapshot h;
  FetchResult r = client.fetchHistory("2026-12-16", 0, 1, h);
  TEST_ASSERT_EQUAL(FetchError::Parse, r.error);
  TEST_ASSERT_EQUAL(ParseResult::TooLarge, r.parse);
}

// --- Camera token ----------------------------------------------------------------

void test_camera_token_validation() {
  TEST_ASSERT_TRUE(isValidCameraToken("aZ09-_.~"));
  TEST_ASSERT_TRUE(isValidCameraToken(std::string(kMaxCameraTokenLen, 't').c_str()));
  TEST_ASSERT_FALSE(isValidCameraToken(std::string(kMaxCameraTokenLen + 1, 't').c_str()));
  TEST_ASSERT_FALSE(isValidCameraToken(""));
  TEST_ASSERT_FALSE(isValidCameraToken(nullptr));
  TEST_ASSERT_FALSE(isValidCameraToken("a b"));
  TEST_ASSERT_FALSE(isValidCameraToken("a&b"));
  TEST_ASSERT_FALSE(isValidCameraToken("a/b"));
  TEST_ASSERT_FALSE(isValidCameraToken("a%20"));
  TEST_ASSERT_FALSE(isValidCameraToken("a\r\n"));
}

void test_client_camera_token_ok() {
  FakeTcpConnection tcp;
  tcp.response = ok200("{\"expires_in\": 3600, \"token\": \"Ab-9_x.y~z\"}");
  BambuddyHttpClient client(tcp, "http://h:8000", kKey, 1234);
  char token[kMaxCameraTokenLen + 1];
  FetchResult r = client.fetchCameraToken(token, sizeof token);
  TEST_ASSERT_TRUE(r.ok());
  TEST_ASSERT_EQUAL_STRING("Ab-9_x.y~z", token);
  TEST_ASSERT_EQUAL(0u, tcp.sent.find("POST /api/v1/printers/camera/stream-token HTTP/1.0\r\n"));
  TEST_ASSERT_NOT_EQUAL(std::string::npos, tcp.sent.find("\r\nContent-Length: 0\r\n"));
  TEST_ASSERT_NOT_EQUAL(std::string::npos, tcp.sent.find("\r\nX-API-Key: bb_testkey123\r\n"));
  TEST_ASSERT_EQUAL_UINT32(1234, tcp.timeoutMs);
  TEST_ASSERT_EQUAL(1u, tcp.stops);
  // The longest accepted token.
  const std::string longest(kMaxCameraTokenLen, 'k');
  tcp.response = ok200(tokenBody(longest));
  TEST_ASSERT_TRUE(client.fetchCameraToken(token, sizeof token).ok());
  TEST_ASSERT_EQUAL_STRING(longest.c_str(), token);
}

void test_client_camera_token_unauthorized() {
  FakeTcpConnection tcp;
  tcp.response = "HTTP/1.1 401 Unauthorized\r\n\r\n" + tokenBody("abc");
  BambuddyHttpClient client(tcp, "http://h:8000", kKey, 1000);
  char token[16] = "stale";
  FetchResult r = client.fetchCameraToken(token, sizeof token);
  TEST_ASSERT_EQUAL(FetchError::Unauthorized, r.error);
  TEST_ASSERT_EQUAL(401, r.httpStatus);
  TEST_ASSERT_EQUAL_STRING("", token);
}

void test_client_camera_token_rejects_bad_values() {
  FakeTcpConnection tcp;
  BambuddyHttpClient client(tcp, "http://h:8000", kKey, 1000);
  char token[kMaxCameraTokenLen + 1];
  struct Case {
    std::string body;
    ParseResult parse;
  };
  const Case cases[] = {
      {tokenBody("a b"), ParseResult::WrongShape},
      {tokenBody("abc&x=1"), ParseResult::WrongShape},
      {tokenBody("abc\\r\\nX: y"), ParseResult::WrongShape},
      {tokenBody(""), ParseResult::WrongShape},
      {"{\"token\": 42}", ParseResult::WrongShape},
      {"{\"other\": \"abc\"}", ParseResult::WrongShape},
      {tokenBody(std::string(kMaxCameraTokenLen + 1, 'k')), ParseResult::TooLarge},
      {"not json", ParseResult::InvalidJson},
  };
  for (const Case& c : cases) {
    tcp.response = ok200(c.body);
    FetchResult r = client.fetchCameraToken(token, sizeof token);
    TEST_ASSERT_EQUAL_MESSAGE(FetchError::Parse, r.error, c.body.c_str());
    TEST_ASSERT_EQUAL_MESSAGE(c.parse, r.parse, c.body.c_str());
    TEST_ASSERT_EQUAL_STRING("", token);
  }
  // A valid token that does not fit the caller's buffer.
  tcp.response = ok200(tokenBody("abcdefgh"));
  char small[8];
  FetchResult r = client.fetchCameraToken(small, sizeof small);
  TEST_ASSERT_EQUAL(FetchError::Parse, r.error);
  TEST_ASSERT_EQUAL(ParseResult::TooLarge, r.parse);
  TEST_ASSERT_EQUAL_STRING("", small);
}

void test_client_camera_token_body_cap() {
  FakeTcpConnection tcp;
  tcp.response = ok200(tokenBody("abc") + std::string(2000, ' '), false);
  BambuddyHttpClient client(tcp, "http://h:8000", kKey, 1000);
  char token[32];
  // The JSON value ends well before the cap: trailing bytes are not read.
  TEST_ASSERT_TRUE(client.fetchCameraToken(token, sizeof token).ok());
  tcp.response = ok200("{\"pad\": \"" + std::string(2000, 'x') + "\", \"token\": \"abc\"}", false);
  FetchResult r = client.fetchCameraToken(token, sizeof token);
  TEST_ASSERT_EQUAL(FetchError::Parse, r.error);
  TEST_ASSERT_EQUAL(ParseResult::TooLarge, r.parse);
}

// --- Camera snapshot ---------------------------------------------------------------

void test_snapshot_path() {
  char buf[192];
  TEST_ASSERT_TRUE(buildCameraSnapshotPath(3, "abc", buf, sizeof buf));
  TEST_ASSERT_EQUAL_STRING("/api/v1/printers/3/camera/snapshot?token=abc", buf);
  TEST_ASSERT_TRUE(buildCameraSnapshotPath(3, "", buf, sizeof buf));
  TEST_ASSERT_EQUAL_STRING("/api/v1/printers/3/camera/snapshot", buf);
  TEST_ASSERT_TRUE(buildCameraSnapshotPath(3, nullptr, buf, sizeof buf));
  TEST_ASSERT_EQUAL_STRING("/api/v1/printers/3/camera/snapshot", buf);
  TEST_ASSERT_FALSE(buildCameraSnapshotPath(3, "a&b", buf, sizeof buf));
  TEST_ASSERT_FALSE(buildCameraSnapshotPath(3, "abc", buf, 20));
  TEST_ASSERT_EQUAL_STRING("", buf);
}

void test_client_snapshot_with_token() {
  FakeTcpConnection tcp;
  const std::string jpeg("\xFF\xD8\xFF\xE0jpegdata\xFF\xD9", 14);
  tcp.response = "HTTP/1.1 200 OK\r\ncontent-type: image/jpeg\r\ncontent-length: 14\r\n\r\n" + jpeg;
  BambuddyHttpClient client(tcp, "http://h:8000/bb", kKey, 1000);
  RecordingSink sink;
  FetchResult r = client.fetchCameraSnapshot(2, "tok-1", sink);
  TEST_ASSERT_TRUE(r.ok());
  TEST_ASSERT_EQUAL(1, sink.calls);
  TEST_ASSERT_TRUE(sink.body == jpeg);
  TEST_ASSERT_EQUAL(0u, tcp.sent.find("GET /bb/api/v1/printers/2/camera/snapshot?token=tok-1 HTTP/1.0\r\n"));
  TEST_ASSERT_NOT_EQUAL(std::string::npos, tcp.sent.find("\r\nAccept: image/jpeg\r\n"));
  TEST_ASSERT_EQUAL_UINT32(config::kCameraTimeoutMs, tcp.timeoutMs);
  TEST_ASSERT_EQUAL(1u, tcp.stops);
}

void test_client_snapshot_without_token_and_timeout_setter() {
  FakeTcpConnection tcp;
  tcp.response = ok200("x");
  BambuddyHttpClient client(tcp, "http://h:8000", kKey, 1000);
  client.setCameraTimeoutMs(4321);
  RecordingSink sink;
  TEST_ASSERT_TRUE(client.fetchCameraSnapshot(7, "", sink).ok());
  TEST_ASSERT_EQUAL(0u, tcp.sent.find("GET /api/v1/printers/7/camera/snapshot HTTP/1.0\r\n"));
  TEST_ASSERT_EQUAL_UINT32(4321, tcp.timeoutMs);
  // Other requests keep the normal timeout.
  PrinterList list;
  tcp.response = ok200("[]");
  client.fetchPrinters(list);
  TEST_ASSERT_EQUAL_UINT32(1000, tcp.timeoutMs);
}

void test_client_snapshot_status_mapping() {
  FakeTcpConnection tcp;
  BambuddyHttpClient client(tcp, "http://h:8000", kKey, 1000);
  RecordingSink sink;
  tcp.response = "HTTP/1.1 401 Unauthorized\r\n\r\n";
  FetchResult r = client.fetchCameraSnapshot(1, "t", sink);
  TEST_ASSERT_EQUAL(FetchError::Unauthorized, r.error);
  tcp.response = "HTTP/1.1 403 Forbidden\r\n\r\n";
  TEST_ASSERT_EQUAL(FetchError::Unauthorized, client.fetchCameraSnapshot(1, "t", sink).error);
  tcp.response = "HTTP/1.1 503 Service Unavailable\r\n\r\n{\"detail\":\"no camera\"}";
  r = client.fetchCameraSnapshot(1, "t", sink);
  TEST_ASSERT_EQUAL(FetchError::HttpStatus, r.error);
  TEST_ASSERT_EQUAL(503, r.httpStatus);
  TEST_ASSERT_EQUAL(0, sink.calls);
  // The sink's verdict ends up in FetchResult::parse.
  tcp.response = ok200("garbage");
  sink.result = ParseResult::InvalidJson;
  r = client.fetchCameraSnapshot(1, "t", sink);
  TEST_ASSERT_EQUAL(FetchError::Parse, r.error);
  TEST_ASSERT_EQUAL(ParseResult::InvalidJson, r.parse);
  sink.result = ParseResult::NoMemory;
  TEST_ASSERT_EQUAL(ParseResult::NoMemory, client.fetchCameraSnapshot(1, "t", sink).parse);
  // Timeout mid-body: the decoder sees a truncated image.
  sink.result = ParseResult::InvalidJson;
  tcp.response = ok200(std::string(100, 'j'));
  tcp.timeoutAfter = static_cast<long>(tcp.response.size() - 50);
  TEST_ASSERT_EQUAL(FetchError::Unreachable, client.fetchCameraSnapshot(1, "t", sink).error);
  // The image was complete and the deadline only hit while the reader
  // waited for more (no Content-Length, connection left open): success.
  sink.result = ParseResult::Ok;
  TEST_ASSERT_TRUE(client.fetchCameraSnapshot(1, "t", sink).ok());
}

void test_client_snapshot_over_cap() {
  FakeTcpConnection tcp;
  BodyCaps caps;
  caps.snapshot = 1000;
  BambuddyHttpClient client(tcp, "http://h:8000", kKey, 1000, caps);
  RecordingSink sink;
  tcp.response = "HTTP/1.1 200 OK\r\nContent-Length: 1001\r\n\r\nxx";
  FetchResult r = client.fetchCameraSnapshot(1, "t", sink);
  TEST_ASSERT_EQUAL(FetchError::Parse, r.error);
  TEST_ASSERT_EQUAL(ParseResult::TooLarge, r.parse);
  TEST_ASSERT_EQUAL(0, sink.calls);
  TEST_ASSERT_EQUAL(tcp.response.size() - 2, tcp.delivered);
  // No Content-Length, streamed past the cap.
  tcp.response = ok200(std::string(1500, 'j'), false);
  r = client.fetchCameraSnapshot(1, "t", sink);
  TEST_ASSERT_EQUAL(FetchError::Parse, r.error);
  TEST_ASSERT_EQUAL(ParseResult::TooLarge, r.parse);
  // A sink that stops early (last visible row done) never hits the cap.
  sink.readLimit = 100;
  TEST_ASSERT_TRUE(client.fetchCameraSnapshot(1, "t", sink).ok());
  TEST_ASSERT_EQUAL(100u, sink.body.size());
}

void test_client_snapshot_bad_token_sends_nothing() {
  FakeTcpConnection tcp;
  BambuddyHttpClient client(tcp, "http://h:8000", kKey, 1000);
  RecordingSink sink;
  TEST_ASSERT_EQUAL(FetchError::Unreachable, client.fetchCameraSnapshot(1, "a b", sink).error);
  const std::string tooLong(kMaxCameraTokenLen + 1, 't');
  TEST_ASSERT_EQUAL(FetchError::Unreachable,
                    client.fetchCameraSnapshot(1, tooLong.c_str(), sink).error);
  TEST_ASSERT_EQUAL(0u, tcp.connects);
}

void test_client_longest_snapshot_and_history_requests_fit() {
  FakeTcpConnection tcp;
  const std::string base = "http://" + std::string(kUrlHostLen - 1, 'h') + ":65535/" +
                           std::string(kUrlPathLen - 2, 'p');
  const std::string key(kMaxApiKeyLen, 'k');
  BambuddyHttpClient client(tcp, base.c_str(), key.c_str(), 1000);
  RecordingSink sink;
  tcp.response = ok200("x");
  const std::string token(kMaxCameraTokenLen, 't');
  TEST_ASSERT_TRUE(client.fetchCameraSnapshot(INT32_MIN, token.c_str(), sink).ok());
  TEST_ASSERT_EQUAL(1u, tcp.connects);
  tcp.response = ok200(tokenBody("abc"));
  char tok[8];
  TEST_ASSERT_TRUE(client.fetchCameraToken(tok, sizeof tok).ok());
  TEST_ASSERT_EQUAL(2u, tcp.connects);
  tcp.response = ok200("{\"items\":[],\"total\":0}");
  HistorySnapshot h;
  client.fetchHistory("2026-12-16", 0, 1, h);
  TEST_ASSERT_EQUAL(3u, tcp.connects);
}

void test_client_drives_pollAll() {
  FakeTcpConnection tcp;
  tcp.response = "HTTP/1.1 401 Unauthorized\r\n\r\n";
  BambuddyHttpClient client(tcp, "http://h:8000", kKey, 1000);
  PollSnapshot snap;
  pollAll(client, 100, snap);
  TEST_ASSERT_EQUAL(PollOutcome::Unauthorized, snap.outcome);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_url_host_port);
  RUN_TEST(test_url_default_port_and_prefix);
  RUN_TEST(test_url_rejects_bad_input);
  RUN_TEST(test_request_format);
  RUN_TEST(test_request_host_without_default_port);
  RUN_TEST(test_request_rejects_unsafe_values_and_small_buffer);
  RUN_TEST(test_request_post_has_empty_body);
  RUN_TEST(test_request_accept_header);
  RUN_TEST(test_plain_request_has_no_api_key);
  RUN_TEST(test_head_ok_with_length);
  RUN_TEST(test_head_bare_lf_and_no_reason);
  RUN_TEST(test_head_positions_stream_at_body);
  RUN_TEST(test_head_chunked);
  RUN_TEST(test_head_malformed);
  RUN_TEST(test_head_eof);
  RUN_TEST(test_head_too_large);
  RUN_TEST(test_head_long_line_is_truncated_not_rejected);
  RUN_TEST(test_body_stops_at_content_length);
  RUN_TEST(test_body_cap_exact_is_not_exceeded);
  RUN_TEST(test_body_cap_exceeded);
  RUN_TEST(test_client_fetch_printers_fixture);
  RUN_TEST(test_client_fetch_status_fixture_without_length);
  RUN_TEST(test_client_fetch_queue_fixture);
  RUN_TEST(test_client_unauthorized);
  RUN_TEST(test_client_http_error);
  RUN_TEST(test_client_wifi_down_sends_nothing);
  RUN_TEST(test_client_connect_and_write_failures);
  RUN_TEST(test_client_garbage_or_silent_server_is_unreachable);
  RUN_TEST(test_client_timeout_mid_body_is_unreachable);
  RUN_TEST(test_client_content_length_over_cap_not_read);
  RUN_TEST(test_client_streamed_body_over_cap);
  RUN_TEST(test_client_invalid_json);
  RUN_TEST(test_client_chunked_rejected);
  RUN_TEST(test_client_invalid_config_never_connects);
  RUN_TEST(test_client_longest_key_fits_and_longer_is_rejected);
  RUN_TEST(test_client_fetch_status_passes_ams_through);
  RUN_TEST(test_client_fetch_history);
  RUN_TEST(test_client_history_cap);
  RUN_TEST(test_client_set_server_switches_at_run_time);
  RUN_TEST(test_client_history_uses_the_configured_zone);
  RUN_TEST(test_camera_token_validation);
  RUN_TEST(test_client_camera_token_ok);
  RUN_TEST(test_client_camera_token_unauthorized);
  RUN_TEST(test_client_camera_token_rejects_bad_values);
  RUN_TEST(test_client_camera_token_body_cap);
  RUN_TEST(test_snapshot_path);
  RUN_TEST(test_client_snapshot_with_token);
  RUN_TEST(test_client_snapshot_without_token_and_timeout_setter);
  RUN_TEST(test_client_snapshot_status_mapping);
  RUN_TEST(test_client_snapshot_over_cap);
  RUN_TEST(test_client_snapshot_bad_token_sends_nothing);
  RUN_TEST(test_client_longest_snapshot_and_history_requests_fit);
  RUN_TEST(test_client_drives_pollAll);
  return UNITY_END();
}
