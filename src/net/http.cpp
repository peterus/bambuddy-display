#include "net/http.h"

#include <stdio.h>
#include <string.h>

#include "core/version.h"

namespace pocket {

namespace {

bool isSafeChar(char c) { return c > 0x20 && c < 0x7F; }

char lower(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }

/// Case-insensitive prefix match; returns the position after the prefix.
const char* matchPrefixCi(const char* s, const char* prefix) {
  while (*prefix != '\0') {
    if (lower(*s) != lower(*prefix)) return nullptr;
    ++s;
    ++prefix;
  }
  return s;
}

const char* skipSpaces(const char* s) {
  while (*s == ' ' || *s == '\t') ++s;
  return s;
}

/// Parses a non-negative decimal up to INT32_MAX followed only by spaces.
bool parseDecimal(const char* s, int32_t& out) {
  s = skipSpaces(s);
  if (*s < '0' || *s > '9') return false;
  int64_t v = 0;
  while (*s >= '0' && *s <= '9') {
    v = v * 10 + (*s - '0');
    if (v > INT32_MAX) return false;
    ++s;
  }
  if (*skipSpaces(s) != '\0') return false;
  out = static_cast<int32_t>(v);
  return true;
}

}  // namespace

bool isHeaderSafe(const char* s) {
  if (s == nullptr || *s == '\0') return false;
  for (; *s != '\0'; ++s) {
    if (!isSafeChar(*s)) return false;
  }
  return true;
}

bool parseBaseUrl(const char* url, UrlParts& out) {
  out = UrlParts{};
  if (url == nullptr) return false;
  const char* p = matchPrefixCi(url, "http://");
  if (p == nullptr) return false;

  // Host: up to ':' or '/' or end.
  size_t hostLen = 0;
  while (p[hostLen] != '\0' && p[hostLen] != ':' && p[hostLen] != '/') {
    const char c = p[hostLen];
    if (!isSafeChar(c) || c == '@' || c == '?' || c == '#') return false;
    ++hostLen;
  }
  if (hostLen == 0 || hostLen >= sizeof out.host) return false;
  memcpy(out.host, p, hostLen);
  out.host[hostLen] = '\0';
  p += hostLen;

  if (*p == ':') {
    ++p;
    uint32_t port = 0;
    size_t digits = 0;
    while (*p >= '0' && *p <= '9') {
      port = port * 10 + static_cast<uint32_t>(*p - '0');
      if (port > 65535) return false;
      ++p;
      ++digits;
    }
    if (digits == 0 || port == 0) return false;
    out.port = static_cast<uint16_t>(port);
  }

  if (*p != '\0' && *p != '/') return false;
  size_t pathLen = strlen(p);
  while (pathLen > 0 && p[pathLen - 1] == '/') --pathLen;  // strip trailing slashes
  if (pathLen >= sizeof out.basePath) return false;
  for (size_t i = 0; i < pathLen; ++i) {
    if (!isSafeChar(p[i]) || p[i] == '?' || p[i] == '#') return false;
  }
  memcpy(out.basePath, p, pathLen);
  out.basePath[pathLen] = '\0';
  return true;
}

namespace {

/// buildRequest() with an optional API key (nullptr: no X-API-Key header).
size_t formatRequest(char* buf, size_t size, HttpMethod method, const UrlParts& url,
                     const char* path, const char* apiKey, const char* accept) {
  if (buf == nullptr || size == 0) return 0;
  buf[0] = '\0';
  if (path == nullptr || path[0] != '/' || !isHeaderSafe(path)) return 0;
  if (!isHeaderSafe(url.host) || !isHeaderSafe(accept)) return 0;
  if (apiKey != nullptr && !isHeaderSafe(apiKey)) return 0;
  if (url.basePath[0] != '\0' && !isHeaderSafe(url.basePath)) return 0;

  char hostHeader[kUrlHostLen + 8];
  if (url.port == 80) {
    snprintf(hostHeader, sizeof hostHeader, "%s", url.host);
  } else {
    snprintf(hostHeader, sizeof hostHeader, "%s:%u", url.host, static_cast<unsigned>(url.port));
  }
  const bool post = method == HttpMethod::Post;
  const int n = snprintf(buf, size,
                         "%s %s%s HTTP/1.0\r\n"
                         "Host: %s\r\n"
                         "%s%s%s"
                         "Accept: %s\r\n"
                         "User-Agent: BambuddyPocket/%s\r\n"
                         "Connection: close\r\n"
                         "%s"
                         "\r\n",
                         post ? "POST" : "GET", url.basePath, path, hostHeader,
                         apiKey != nullptr ? "X-API-Key: " : "", apiKey != nullptr ? apiKey : "",
                         apiKey != nullptr ? "\r\n" : "", accept, kFirmwareVersion,
                         post ? "Content-Length: 0\r\n" : "");
  if (n < 0 || static_cast<size_t>(n) >= size) {
    buf[0] = '\0';
    return 0;
  }
  return static_cast<size_t>(n);
}

}  // namespace

size_t buildRequest(char* buf, size_t size, HttpMethod method, const UrlParts& url,
                    const char* path, const char* apiKey, const char* accept) {
  if (apiKey == nullptr) {
    if (buf != nullptr && size > 0) buf[0] = '\0';
    return 0;  // a missing key is a configuration error here, never "no header"
  }
  return formatRequest(buf, size, method, url, path, apiKey, accept);
}

size_t buildPlainGetRequest(char* buf, size_t size, const UrlParts& url, const char* path,
                            const char* accept) {
  return formatRequest(buf, size, HttpMethod::Get, url, path, nullptr, accept);
}

size_t buildGetRequest(char* buf, size_t size, const UrlParts& url, const char* path,
                       const char* apiKey) {
  return buildRequest(buf, size, HttpMethod::Get, url, path, apiKey);
}

HeadResult readResponseHead(ByteSource& in, HttpHead& out) {
  out = HttpHead{};
  char line[kHeaderLineInspect + 1];
  size_t total = 0;
  size_t lines = 0;
  bool haveStatus = false;

  for (;;) {
    // Read one line (terminated by LF, optional CR before it).
    size_t len = 0;
    bool gotLf = false;
    while (!gotLf) {
      const int c = in.read();
      if (c < 0) return HeadResult::Eof;
      if (++total > kMaxHeadBytes) return HeadResult::TooLarge;
      if (c == '\n') {
        gotLf = true;
      } else if (len < kHeaderLineInspect) {
        line[len++] = static_cast<char>(c);
      }
    }
    if (len > 0 && line[len - 1] == '\r') --len;
    line[len] = '\0';

    if (!haveStatus) {
      // "HTTP/1.x NNN reason"
      const char* p = matchPrefixCi(line, "HTTP/1.");
      if (p == nullptr || (*p != '0' && *p != '1') || p[1] != ' ') return HeadResult::Malformed;
      p += 2;
      if (!(p[0] >= '1' && p[0] <= '5' && p[1] >= '0' && p[1] <= '9' && p[2] >= '0' &&
            p[2] <= '9') ||
          (p[3] != '\0' && p[3] != ' ')) {
        return HeadResult::Malformed;
      }
      out.status = static_cast<int16_t>((p[0] - '0') * 100 + (p[1] - '0') * 10 + (p[2] - '0'));
      haveStatus = true;
      continue;
    }

    if (len == 0) return HeadResult::Ok;  // blank line: end of head
    if (++lines > kMaxHeaderLines) return HeadResult::TooLarge;

    if (const char* v = matchPrefixCi(line, "content-length:")) {
      int32_t n = 0;
      if (!parseDecimal(v, n)) return HeadResult::Malformed;
      if (out.contentLength >= 0 && out.contentLength != n) return HeadResult::Malformed;
      out.contentLength = n;
    } else if (const char* v = matchPrefixCi(line, "transfer-encoding:")) {
      v = skipSpaces(v);
      // Anything other than identity means the body is framed in a way this
      // client does not decode.
      if (matchPrefixCi(v, "identity") == nullptr) out.chunked = true;
    }
  }
}

// --- BodySource ----------------------------------------------------------------

BodySource::BodySource(ByteSource& inner, int32_t contentLength, size_t cap)
    : inner_(inner),
      limit_(contentLength >= 0 && static_cast<size_t>(contentLength) < cap
                 ? static_cast<size_t>(contentLength)
                 : cap),
      cap_(cap) {}

size_t BodySource::remaining() const { return limit_ - consumed_; }

int BodySource::read() {
  if (remaining() == 0) {
    // At the cap (not at a smaller Content-Length): more data means too large.
    if (limit_ == cap_ && !exceeded_ && inner_.read() >= 0) exceeded_ = true;
    return -1;
  }
  const int c = inner_.read();
  if (c >= 0) ++consumed_;
  return c;
}

size_t BodySource::readBytes(char* buffer, size_t length) {
  if (length == 0) return 0;
  if (remaining() == 0) {
    read();  // flags exceeded() if data follows the cap
    return 0;
  }
  if (length > remaining()) length = remaining();
  const size_t got = inner_.readBytes(buffer, length);
  consumed_ += got;
  return got;
}

}  // namespace pocket
