#include "net/ota_manifest.h"

#include <ArduinoJson.h>
#include <stdio.h>
#include <string.h>

namespace pocket {

namespace {

bool isDigit(char c) { return c >= '0' && c <= '9'; }

int hexValue(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

/// Characters allowed in an image reference / URL path.
bool isUrlChar(char c) {
  return c > 0x20 && c < 0x7F && c != '?' && c != '#' && c != '\\' && c != '"' && c != '<' &&
         c != '>';
}

/// True if `path` contains a "." or ".." segment.
bool hasDotSegment(const char* path) {
  const char* seg = path;
  for (const char* p = path;; ++p) {
    if (*p == '/' || *p == '\0') {
      const size_t len = static_cast<size_t>(p - seg);
      if ((len == 1 && seg[0] == '.') || (len == 2 && seg[0] == '.' && seg[1] == '.')) return true;
      if (*p == '\0') return false;
      seg = p + 1;
    }
  }
}

bool copyString(const char* s, char* out, size_t size) {
  const size_t len = strlen(s);
  if (len >= size) return false;
  memcpy(out, s, len + 1);
  return true;
}

}  // namespace

bool parseVersion(const char* s, FwVersion& out) {
  out = FwVersion{};
  if (s == nullptr) return false;
  uint16_t parts[3] = {};
  for (int i = 0; i < 3; ++i) {
    if (!isDigit(*s)) return false;
    uint32_t v = 0;
    int digits = 0;
    while (isDigit(*s)) {
      v = v * 10 + static_cast<uint32_t>(*s - '0');
      if (v > 65535 || ++digits > 5) return false;
      ++s;
    }
    parts[i] = static_cast<uint16_t>(v);
    if (i < 2) {
      if (*s != '.') return false;
      ++s;
    }
  }
  if (*s != '\0') return false;
  out.major = parts[0];
  out.minor = parts[1];
  out.patch = parts[2];
  return true;
}

int compareVersions(const FwVersion& a, const FwVersion& b) {
  if (a.major != b.major) return a.major < b.major ? -1 : 1;
  if (a.minor != b.minor) return a.minor < b.minor ? -1 : 1;
  if (a.patch != b.patch) return a.patch < b.patch ? -1 : 1;
  return 0;
}

const char* manifestResultName(ManifestResult r) {
  switch (r) {
    case ManifestResult::Ok: return "ok";
    case ManifestResult::InvalidJson: return "invalid-json";
    case ManifestResult::Missing: return "missing-field";
    case ManifestResult::BadVersion: return "bad-version";
    case ManifestResult::BadSize: return "bad-size";
    case ManifestResult::BadHash: return "bad-hash";
    case ManifestResult::BadUrl: return "bad-url";
    case ManifestResult::BadSignature: return "bad-signature";
  }
  return "?";
}

bool hexDecode(const char* hex, uint8_t* out, size_t maxLen, size_t& n) {
  n = 0;
  if (hex == nullptr) return false;
  const size_t len = strlen(hex);
  if (len % 2 != 0 || len / 2 > maxLen) return false;
  for (size_t i = 0; i < len / 2; ++i) {
    const int hi = hexValue(hex[2 * i]);
    const int lo = hexValue(hex[2 * i + 1]);
    if (hi < 0 || lo < 0) return false;
    out[i] = static_cast<uint8_t>((hi << 4) | lo);
  }
  n = len / 2;
  return true;
}

void hexEncode(const uint8_t* in, size_t n, char* out) {
  static const char kDigits[] = "0123456789abcdef";
  for (size_t i = 0; i < n; ++i) {
    out[2 * i] = kDigits[in[i] >> 4];
    out[2 * i + 1] = kDigits[in[i] & 0x0F];
  }
  out[2 * n] = '\0';
}

ManifestResult parseManifest(ByteSource& in, uint32_t maxSize, OtaManifest& out) {
  out = OtaManifest{};
  JsonDocument filter;
  filter["version"] = true;
  filter["size"] = true;
  filter["sha256"] = true;
  filter["url"] = true;
  filter["sig"] = true;
  JsonDocument doc;
  const DeserializationError err = deserializeJson(doc, in, DeserializationOption::Filter(filter));
  if (err || !doc.is<JsonObject>()) return ManifestResult::InvalidJson;

  OtaManifest m;
  const char* version = doc["version"].as<const char*>();
  const char* hash = doc["sha256"].as<const char*>();
  const char* url = doc["url"].as<const char*>();
  if (version == nullptr || hash == nullptr || url == nullptr || !doc["size"].is<uint32_t>()) {
    return ManifestResult::Missing;
  }
  if (!parseVersion(version, m.parsed) || !copyString(version, m.version, sizeof m.version)) {
    return ManifestResult::BadVersion;
  }
  m.size = doc["size"].as<uint32_t>();
  if (m.size < kOtaMinImageSize || m.size > maxSize) return ManifestResult::BadSize;
  size_t n = 0;
  if (!hexDecode(hash, m.sha256, sizeof m.sha256, n) || n != kSha256Len) return ManifestResult::BadHash;
  if (*url == '\0' || !copyString(url, m.url, sizeof m.url)) return ManifestResult::BadUrl;
  for (const char* p = url; *p != '\0'; ++p) {
    if (!isUrlChar(*p)) return ManifestResult::BadUrl;
  }
  if (!doc["sig"].isNull()) {
    const char* sig = doc["sig"].as<const char*>();
    if (sig == nullptr || *sig == '\0' || !hexDecode(sig, m.sig, sizeof m.sig, n)) {
      return ManifestResult::BadSignature;
    }
    m.sigLen = static_cast<uint8_t>(n);
  }
  out = m;
  return ManifestResult::Ok;
}

ManifestResult parseManifest(const char* json, size_t length, uint32_t maxSize, OtaManifest& out) {
  MemorySource src(json, length);
  return parseManifest(src, maxSize, out);
}

bool parseHttpUrl(const char* url, HttpTarget& out) {
  out = HttpTarget{};
  if (url == nullptr || strncmp(url, "http://", 7) != 0) return false;
  const char* slash = strchr(url + 7, '/');
  if (slash == nullptr) return false;
  // Host and port: parseBaseUrl() on the part before the path.
  char origin[kUrlHostLen + 16];
  const size_t originLen = static_cast<size_t>(slash - url);
  if (originLen >= sizeof origin) return false;
  memcpy(origin, url, originLen);
  origin[originLen] = '\0';
  if (!parseBaseUrl(origin, out.host)) return false;
  for (const char* p = slash; *p != '\0'; ++p) {
    if (!isUrlChar(*p)) return false;
  }
  if (!copyString(slash, out.path, sizeof out.path)) return false;
  return true;
}

bool resolveImageUrl(const char* manifestUrl, const char* ref, char* out, size_t size) {
  if (out == nullptr || size == 0) return false;
  out[0] = '\0';
  if (manifestUrl == nullptr || ref == nullptr || *ref == '\0') return false;
  for (const char* p = ref; *p != '\0'; ++p) {
    if (!isUrlChar(*p)) return false;
  }
  HttpTarget base;
  if (!parseHttpUrl(manifestUrl, base)) return false;

  int n;
  if (strncmp(ref, "http://", 7) == 0) {
    n = snprintf(out, size, "%s", ref);
  } else if (strstr(ref, "://") != nullptr || strncmp(ref, "//", 2) == 0) {
    return false;  // another scheme or a scheme-relative URL
  } else {
    const size_t originLen = static_cast<size_t>(strchr(manifestUrl + 7, '/') - manifestUrl);
    if (ref[0] == '/') {
      n = snprintf(out, size, "%.*s%s", static_cast<int>(originLen), manifestUrl, ref);
    } else {
      // Directory of the manifest: everything up to its last '/'.
      const size_t dirLen = static_cast<size_t>(strrchr(manifestUrl, '/') - manifestUrl) + 1;
      n = snprintf(out, size, "%.*s%s", static_cast<int>(dirLen), manifestUrl, ref);
    }
  }
  HttpTarget check;
  if (n < 0 || static_cast<size_t>(n) >= size || !parseHttpUrl(out, check) ||
      hasDotSegment(check.path)) {
    out[0] = '\0';
    return false;
  }
  return true;
}

size_t otaSignedMessage(const OtaManifest& m, char* buf, size_t size) {
  if (buf == nullptr || size == 0) return 0;
  char hex[2 * kSha256Len + 1];
  hexEncode(m.sha256, kSha256Len, hex);
  const int n = snprintf(buf, size, "bambuddy-pocket-ota\n%s\n%lu\n%s\n", m.version,
                         static_cast<unsigned long>(m.size), hex);
  if (n < 0 || static_cast<size_t>(n) >= size) {
    buf[0] = '\0';
    return 0;
  }
  return static_cast<size_t>(n);
}

bool imageLooksBootable(const uint8_t* first8, uint32_t appStart, uint32_t appEnd,
                        uint32_t ramStart, uint32_t ramEnd) {
  if (first8 == nullptr) return false;
  const uint32_t sp = static_cast<uint32_t>(first8[0]) | (static_cast<uint32_t>(first8[1]) << 8) |
                      (static_cast<uint32_t>(first8[2]) << 16) |
                      (static_cast<uint32_t>(first8[3]) << 24);
  const uint32_t reset = static_cast<uint32_t>(first8[4]) |
                         (static_cast<uint32_t>(first8[5]) << 8) |
                         (static_cast<uint32_t>(first8[6]) << 16) |
                         (static_cast<uint32_t>(first8[7]) << 24);
  const bool spOk = sp % 4 == 0 && sp > ramStart && sp <= ramEnd;
  const bool resetOk = (reset & 1u) != 0 && reset > appStart && reset < appEnd;
  return spOk && resetOk;
}

bool otaPowerOk(bool batteryPresent, uint8_t percent, bool external, uint8_t minPercent) {
  return external || !batteryPresent || percent >= minPercent;
}

}  // namespace pocket
