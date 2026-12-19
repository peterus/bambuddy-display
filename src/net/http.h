#pragma once
// Minimal HTTP/1.0 client building blocks, hardware independent.
//
// The device talks plain HTTP to Bambuddy on the LAN. Instead of a full HTTP
// library it sends one `GET … HTTP/1.0` (or body-less `POST`) request with
// `Connection: close` and reads the response head itself:
//   - HTTP/1.0 means the server must not use chunked transfer encoding; the
//     body ends at Content-Length or when the server closes the connection.
//   - Everything here works on ByteSource / plain buffers, so it is unit
//     tested on the host; the platform layer only provides the TCP socket.
//
// Hardening: every input is bounded (URL parts, header line length, header
// count, total head size) and values that end up in the request (host, path,
// API key) are rejected if they contain control characters, so a bad config
// value cannot inject extra headers.

#include <stddef.h>
#include <stdint.h>

#include "core/json_parse.h"

namespace pocket {

constexpr size_t kUrlHostLen = 64;
constexpr size_t kUrlPathLen = 64;

/// Base URL split into the parts a socket and the request line need.
struct UrlParts {
  char host[kUrlHostLen] = {};
  uint16_t port = 80;
  /// Path prefix without trailing slash ("" or e.g. "/bambuddy").
  char basePath[kUrlPathLen] = {};
};

/// Parses "http://host[:port][/prefix][/]". Only plain http is supported
/// (returns false for https and anything malformed: empty host, bad port,
/// over-long parts, control characters, spaces, user-info, query/fragment).
bool parseBaseUrl(const char* url, UrlParts& out);

/// True if `s` is non-empty and only contains printable ASCII without
/// spaces (0x21..0x7E): safe to place into a request line or header.
bool isHeaderSafe(const char* s);

enum class HttpMethod : uint8_t {
  Get = 0,
  Post,  ///< always with an empty body (`Content-Length: 0`)
};

constexpr const char* kAcceptJson = "application/json";

/// Writes the complete request (request line, Host, X-API-Key, Accept,
/// User-Agent, Connection: close, for POST `Content-Length: 0`, blank line)
/// for `url.basePath + path`. Returns the request length, or 0 if the buffer
/// is too small or a value is not header safe (`path` must start with '/').
size_t buildRequest(char* buf, size_t size, HttpMethod method, const UrlParts& url,
                    const char* path, const char* apiKey, const char* accept = kAcceptJson);

/// GET without X-API-Key, for servers other than Bambuddy (OTA updates):
/// the API key must never leave towards them.
size_t buildPlainGetRequest(char* buf, size_t size, const UrlParts& url, const char* path,
                            const char* accept);

/// buildRequest() for a GET accepting JSON.
size_t buildGetRequest(char* buf, size_t size, const UrlParts& url, const char* path,
                       const char* apiKey);

/// Status line and the headers the client cares about.
struct HttpHead {
  int16_t status = 0;
  int32_t contentLength = -1;  ///< -1 = not sent
  bool chunked = false;        ///< Transfer-Encoding: chunked (unsupported)
};

enum class HeadResult : uint8_t {
  Ok = 0,
  Eof,        ///< stream ended (or timed out) before the blank line
  Malformed,  ///< not an HTTP/1.x response or a bad header value
  TooLarge,   ///< head exceeds kMaxHeadBytes / kMaxHeaderLines
};

constexpr size_t kMaxHeadBytes = 8 * 1024;
constexpr size_t kMaxHeaderLines = 64;
/// Longer header lines are accepted but only this many bytes are inspected.
constexpr size_t kHeaderLineInspect = 128;

/// Reads the status line and headers up to and including the blank line.
/// The stream is then positioned at the first body byte.
HeadResult readResponseHead(ByteSource& in, HttpHead& out);

/// ByteSource over a response body: stops after Content-Length bytes (when
/// known) and never yields more than `cap` bytes. If the body is longer than
/// `cap`, exceeded() becomes true once the cap is hit (one extra byte is read
/// to tell "exactly cap bytes" from "more").
class BodySource : public ByteSource {
 public:
  BodySource(ByteSource& inner, int32_t contentLength, size_t cap);

  int read() override;
  size_t readBytes(char* buffer, size_t length) override;

  bool exceeded() const { return exceeded_; }
  size_t consumed() const { return consumed_; }

 private:
  size_t remaining() const;

  ByteSource& inner_;
  size_t limit_;
  size_t cap_;
  size_t consumed_ = 0;
  bool exceeded_ = false;
};

}  // namespace pocket
