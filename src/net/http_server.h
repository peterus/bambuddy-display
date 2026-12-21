#pragma once
// Minimal HTTP/1.x server building blocks, hardware independent: the
// request head parser, the form-body decoder and the response head of the
// one tiny server on the device (app/phone_setup.h, "Am Handy eingeben").
//
// Like the client side (net/http.h) everything works on plain buffers and is
// bounded: one request per connection (`Connection: close`), the head and
// the body each have a fixed size limit, header lines are counted, and only
// the few headers the server acts on are kept (Host, Content-Length,
// Content-Type, Transfer-Encoding, X-Pocket-Setup). Anything else is read
// over, never stored.

#include <stddef.h>
#include <stdint.h>

namespace pocket {

/// Upper limits of one request.
constexpr size_t kServerMaxHead = 2048;
constexpr size_t kServerMaxHeaderLines = 40;
constexpr size_t kServerMaxPath = 32;
constexpr size_t kServerMaxHost = 64;

enum class ServerMethod : uint8_t { Get = 0, Post, Other };

/// What parseRequestHead() kept of a request.
struct ServerRequest {
  ServerMethod method = ServerMethod::Other;
  char path[kServerMaxPath] = {};  ///< without the query ("/" for "/?x")
  char host[kServerMaxHost] = {};  ///< "" if not sent
  int32_t contentLength = -1;      ///< -1 = not sent
  bool chunked = false;            ///< any Transfer-Encoding (unsupported)
  bool formBody = false;           ///< Content-Type application/x-www-form-urlencoded
  bool setupHeader = false;        ///< X-Pocket-Setup: 1
  size_t headBytes = 0;            ///< up to and including the blank line
};

enum class HeadParse : uint8_t {
  Ok = 0,
  Incomplete,  ///< no blank line yet: read more
  Malformed,   ///< not an HTTP/1.x request, or a bad header
  TooLarge,    ///< head over kServerMaxHead / kServerMaxHeaderLines, or path too long
};

/// Parses the request line and headers at the start of `buf` (`len`
/// bytes received so far). Lines end in CRLF (a bare LF is accepted).
HeadParse parseRequestHead(const char* buf, size_t len, ServerRequest& out);

enum class FormResult : uint8_t {
  Ok = 0,
  Missing,   ///< no such field
  Bad,       ///< bad %-escape, a control character (NUL included) or too long
  Duplicate, ///< the field appears twice
};

/// Decodes field `name` of an application/x-www-form-urlencoded body
/// (`+` = space, `%XX`) into `out` (always terminated; "" unless Ok).
/// Decoded bytes below 0x20 and 0x7F are rejected; bytes from 0x80 up
/// (UTF-8) pass. More than `size - 1` bytes: Bad.
FormResult formValue(const char* body, size_t len, const char* name, char* out, size_t size);

/// Writes `s` as the inside of a JSON string ("\"", "\\", control
/// characters escaped) to `buf`. Returns the length, 0 if it does not fit.
size_t jsonEscape(const char* s, char* buf, size_t size);

/// The Content-Security-Policy of a response that runs no script.
constexpr const char* kStrictCsp = "default-src 'none'; frame-ancestors 'none'; base-uri 'none'";

/// Status line and headers of a response with a body of `bodyLen` bytes:
/// Content-Type, Content-Length, Connection: close, no caching, and the
/// security headers (no sniffing, no framing, no referrer, the
/// Content-Security-Policy `csp`). No CORS headers: other origins cannot
/// read a response or send the custom header. `extra` (may be null) is one
/// more header line without CRLF. Returns the length, 0 if it does not fit.
size_t formatResponseHead(char* buf, size_t size, int status, const char* contentType,
                          size_t bodyLen, const char* extra = nullptr,
                          const char* csp = kStrictCsp);

/// "OK", "Bad Request", ... for the status codes the server uses.
const char* statusText(int status);

}  // namespace pocket
