#include "net/http_server.h"

#include <stdio.h>
#include <string.h>

namespace pocket {

namespace {

char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

/// `s` (`n` bytes) equals `lit` ignoring ASCII case.
bool equalsNoCase(const char* s, size_t n, const char* lit) {
  const size_t m = strlen(lit);
  if (n != m) return false;
  for (size_t i = 0; i < n; ++i) {
    if (lower(s[i]) != lower(lit[i])) return false;
  }
  return true;
}

bool isTokenChar(char c) {
  if (c >= '0' && c <= '9') return true;
  if (lower(c) >= 'a' && lower(c) <= 'z') return true;
  return strchr("!#$%&'*+-.^_`|~", c) != nullptr && c != '\0';
}

/// Trims spaces and tabs at both ends of [*s, *s + *n).
void trim(const char** s, size_t* n) {
  while (*n > 0 && (**s == ' ' || **s == '\t')) {
    ++*s;
    --*n;
  }
  while (*n > 0 && ((*s)[*n - 1] == ' ' || (*s)[*n - 1] == '\t')) --*n;
}

/// End of the line starting at `p` (its CR or LF) and the start of the next.
bool lineEnd(const char* p, const char* end, const char** eol, const char** next) {
  const char* lf = static_cast<const char*>(memchr(p, '\n', static_cast<size_t>(end - p)));
  if (lf == nullptr) return false;
  *eol = lf > p && lf[-1] == '\r' ? lf - 1 : lf;
  *next = lf + 1;
  return true;
}

int hexValue(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (lower(c) >= 'a' && lower(c) <= 'f') return lower(c) - 'a' + 10;
  return -1;
}

/// Decodes one form value [s, s + n) into `out`; false on a bad escape, a
/// control character or overflow.
bool decodeForm(const char* s, size_t n, char* out, size_t size) {
  size_t o = 0;
  for (size_t i = 0; i < n; ++i) {
    int c = static_cast<unsigned char>(s[i]);
    if (c == '+') {
      c = ' ';
    } else if (c == '%') {
      if (i + 2 >= n) return false;
      const int hi = hexValue(s[i + 1]);
      const int lo = hexValue(s[i + 2]);
      if (hi < 0 || lo < 0) return false;
      c = hi * 16 + lo;
      i += 2;
    }
    if (c < 0x20 || c == 0x7F) return false;
    if (o + 1 >= size) return false;
    out[o++] = static_cast<char>(c);
  }
  out[o] = '\0';
  return true;
}

}  // namespace

HeadParse parseRequestHead(const char* buf, size_t len, ServerRequest& out) {
  out = ServerRequest{};
  const size_t window = len < kServerMaxHead ? len : kServerMaxHead;
  const char* end = buf + window;

  // The blank line that ends the head.
  const char* p = buf;
  const char* headEnd = nullptr;
  size_t lines = 0;
  while (p < end) {
    const char* eol;
    const char* next;
    if (!lineEnd(p, end, &eol, &next)) break;
    if (eol == p) {
      headEnd = next;
      break;
    }
    if (++lines > kServerMaxHeaderLines + 1) return HeadParse::TooLarge;
    p = next;
  }
  if (headEnd == nullptr) {
    return len >= kServerMaxHead ? HeadParse::TooLarge : HeadParse::Incomplete;
  }
  out.headBytes = static_cast<size_t>(headEnd - buf);

  // Request line: METHOD SP target SP HTTP/1.x
  const char* eol;
  const char* next;
  lineEnd(buf, headEnd, &eol, &next);
  const char* sp1 = static_cast<const char*>(memchr(buf, ' ', static_cast<size_t>(eol - buf)));
  if (sp1 == nullptr || sp1 == buf) return HeadParse::Malformed;
  const char* target = sp1 + 1;
  const char* sp2 =
      static_cast<const char*>(memchr(target, ' ', static_cast<size_t>(eol - target)));
  if (sp2 == nullptr || sp2 == target) return HeadParse::Malformed;
  const char* version = sp2 + 1;
  const size_t vlen = static_cast<size_t>(eol - version);
  if (vlen != 8 || memcmp(version, "HTTP/1.", 7) != 0 || (version[7] != '0' && version[7] != '1')) {
    return HeadParse::Malformed;
  }
  const size_t mlen = static_cast<size_t>(sp1 - buf);
  for (size_t i = 0; i < mlen; ++i) {
    if (!isTokenChar(buf[i])) return HeadParse::Malformed;
  }
  if (mlen == 3 && memcmp(buf, "GET", 3) == 0) {
    out.method = ServerMethod::Get;
  } else if (mlen == 4 && memcmp(buf, "POST", 4) == 0) {
    out.method = ServerMethod::Post;
  }
  if (*target != '/') return HeadParse::Malformed;
  size_t plen = static_cast<size_t>(sp2 - target);
  const char* q = static_cast<const char*>(memchr(target, '?', plen));
  if (q != nullptr) plen = static_cast<size_t>(q - target);
  for (size_t i = 0; i < plen; ++i) {
    const unsigned char c = static_cast<unsigned char>(target[i]);
    if (c <= 0x20 || c >= 0x7F) return HeadParse::Malformed;
  }
  if (plen >= sizeof out.path) return HeadParse::TooLarge;
  memcpy(out.path, target, plen);
  out.path[plen] = '\0';

  // Headers.
  bool haveHost = false;
  for (p = next; p < headEnd;) {
    lineEnd(p, headEnd, &eol, &next);
    if (eol == p) break;  // the blank line
    if (*p == ' ' || *p == '\t') return HeadParse::Malformed;  // obsolete folding
    const char* colon = static_cast<const char*>(memchr(p, ':', static_cast<size_t>(eol - p)));
    if (colon == nullptr || colon == p) return HeadParse::Malformed;
    const size_t nlen = static_cast<size_t>(colon - p);
    for (size_t i = 0; i < nlen; ++i) {
      if (!isTokenChar(p[i])) return HeadParse::Malformed;
    }
    const char* v = colon + 1;
    size_t vn = static_cast<size_t>(eol - v);
    trim(&v, &vn);
    for (size_t i = 0; i < vn; ++i) {
      const unsigned char c = static_cast<unsigned char>(v[i]);
      if ((c < 0x20 && c != '\t') || c == 0x7F) return HeadParse::Malformed;
    }
    if (equalsNoCase(p, nlen, "host")) {
      // Twice: ambiguous (which one did a proxy check?).
      if (haveHost || vn >= sizeof out.host) return HeadParse::Malformed;
      for (size_t i = 0; i < vn; ++i) {
        if (v[i] == ' ' || v[i] == '\t') return HeadParse::Malformed;
      }
      memcpy(out.host, v, vn);
      out.host[vn] = '\0';
      haveHost = true;
    } else if (equalsNoCase(p, nlen, "content-length")) {
      if (out.contentLength >= 0 || vn == 0 || vn > 7) return HeadParse::Malformed;
      int32_t n = 0;
      for (size_t i = 0; i < vn; ++i) {
        if (v[i] < '0' || v[i] > '9') return HeadParse::Malformed;
        n = n * 10 + (v[i] - '0');
      }
      out.contentLength = n;
    } else if (equalsNoCase(p, nlen, "transfer-encoding")) {
      out.chunked = true;
    } else if (equalsNoCase(p, nlen, "content-type")) {
      const char* semi = static_cast<const char*>(memchr(v, ';', vn));
      size_t tn = semi != nullptr ? static_cast<size_t>(semi - v) : vn;
      trim(&v, &tn);
      out.formBody = equalsNoCase(v, tn, "application/x-www-form-urlencoded");
    } else if (equalsNoCase(p, nlen, "x-pocket-setup")) {
      out.setupHeader = vn == 1 && v[0] == '1';
    }
    p = next;
  }
  return HeadParse::Ok;
}

FormResult formValue(const char* body, size_t len, const char* name, char* out, size_t size) {
  if (size > 0) out[0] = '\0';
  const size_t nlen = strlen(name);
  FormResult r = FormResult::Missing;
  size_t i = 0;
  while (i <= len) {
    const char* amp = static_cast<const char*>(memchr(body + i, '&', len - i));
    const size_t pairEnd = amp != nullptr ? static_cast<size_t>(amp - body) : len;
    const char* pair = body + i;
    const size_t plen = pairEnd - i;
    const char* eq = static_cast<const char*>(memchr(pair, '=', plen));
    const size_t klen = eq != nullptr ? static_cast<size_t>(eq - pair) : plen;
    // Field names are plain ASCII here: compared as sent (no decoding).
    if (klen == nlen && memcmp(pair, name, nlen) == 0) {
      if (r != FormResult::Missing) {
        if (size > 0) out[0] = '\0';
        return FormResult::Duplicate;
      }
      const char* v = eq != nullptr ? eq + 1 : pair + plen;
      const size_t vlen = static_cast<size_t>(pair + plen - v);
      if (size == 0 || !decodeForm(v, vlen, out, size)) {
        if (size > 0) out[0] = '\0';
        return FormResult::Bad;
      }
      r = FormResult::Ok;
    }
    if (amp == nullptr) break;
    i = pairEnd + 1;
  }
  return r;
}

size_t jsonEscape(const char* s, char* buf, size_t size) {
  size_t o = 0;
  for (; *s != '\0'; ++s) {
    const unsigned char c = static_cast<unsigned char>(*s);
    char tmp[8];
    size_t n = 0;
    if (c == '"' || c == '\\') {
      tmp[0] = '\\';
      tmp[1] = static_cast<char>(c);
      n = 2;
    } else if (c < 0x20) {
      n = static_cast<size_t>(snprintf(tmp, sizeof tmp, "\\u%04x", c));
    } else {
      tmp[0] = static_cast<char>(c);
      n = 1;
    }
    if (o + n >= size) return 0;
    memcpy(buf + o, tmp, n);
    o += n;
  }
  if (size == 0) return 0;
  buf[o] = '\0';
  return o;
}

const char* statusText(int status) {
  switch (status) {
    case 200: return "OK";
    case 400: return "Bad Request";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 408: return "Request Timeout";
    case 411: return "Length Required";
    case 413: return "Payload Too Large";
    case 415: return "Unsupported Media Type";
    case 421: return "Misdirected Request";
    case 422: return "Unprocessable Content";
    case 429: return "Too Many Requests";
    case 431: return "Request Header Fields Too Large";
    case 503: return "Service Unavailable";
    default: break;
  }
  return "Error";
}

size_t formatResponseHead(char* buf, size_t size, int status, const char* contentType,
                          size_t bodyLen, const char* extra) {
  const int n = snprintf(
      buf, size,
      "HTTP/1.1 %d %s\r\n"
      "Content-Type: %s\r\n"
      "Content-Length: %u\r\n"
      "Connection: close\r\n"
      "Cache-Control: no-store\r\n"
      "X-Content-Type-Options: nosniff\r\n"
      "X-Frame-Options: DENY\r\n"
      "Referrer-Policy: no-referrer\r\n"
      "Content-Security-Policy: default-src 'none'; script-src 'unsafe-inline'; "
      "style-src 'unsafe-inline'; connect-src 'self'; form-action 'none'; "
      "frame-ancestors 'none'; base-uri 'none'\r\n"
      "%s%s"
      "\r\n",
      status, statusText(status), contentType, static_cast<unsigned>(bodyLen),
      extra != nullptr ? extra : "", extra != nullptr ? "\r\n" : "");
  if (n < 0 || static_cast<size_t>(n) >= size) return 0;
  return static_cast<size_t>(n);
}

}  // namespace pocket
