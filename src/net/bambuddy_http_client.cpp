#include "net/bambuddy_http_client.h"

#include <ArduinoJson.h>
#include <stdio.h>
#include <string.h>

namespace pocket {

namespace {

/// Longest path: the history path with a 63-character zone (~155) or the
/// snapshot path with a kMaxCameraTokenLen token (147).
constexpr size_t kPathBufLen = 256;  // history: a long, encoded zone name
/// Request line + headers. Worst case with a kUrlPathLen base path, a
/// kPathBufLen path, a kUrlHostLen host and a kMaxApiKeyLen key is ~660.
constexpr size_t kRequestBufLen = 704;

/// Closes the connection on every exit path.
class StopGuard {
 public:
  explicit StopGuard(ITcpConnection& tcp) : tcp_(tcp) {}
  ~StopGuard() { tcp_.stop(); }
  StopGuard(const StopGuard&) = delete;
  StopGuard& operator=(const StopGuard&) = delete;

 private:
  ITcpConnection& tcp_;
};

bool isTokenChar(char c) {
  return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' ||
         c == '_' || c == '.' || c == '~';
}

}  // namespace

bool isValidCameraToken(const char* token) {
  if (token == nullptr || *token == '\0') return false;
  size_t n = 0;
  for (; token[n] != '\0'; ++n) {
    if (n >= kMaxCameraTokenLen || !isTokenChar(token[n])) return false;
  }
  return true;
}

ParseResult parseCameraToken(ByteSource& in, char* token, size_t size) {
  if (token == nullptr || size == 0) return ParseResult::NoMemory;
  token[0] = '\0';
  JsonDocument filter;
  filter["token"] = true;
  JsonDocument doc;
  const DeserializationError err =
      deserializeJson(doc, in, DeserializationOption::Filter(filter));
  if (err == DeserializationError::NoMemory) return ParseResult::NoMemory;
  if (err) return ParseResult::InvalidJson;
  const char* value = doc["token"].as<const char*>();
  if (value == nullptr || *value == '\0') return ParseResult::WrongShape;
  const size_t len = strlen(value);
  if (len > kMaxCameraTokenLen || len >= size) return ParseResult::TooLarge;
  if (!isValidCameraToken(value)) return ParseResult::WrongShape;
  memcpy(token, value, len + 1);
  return ParseResult::Ok;
}

bool buildCameraSnapshotPath(int32_t printerId, const char* token, char* buf, size_t size) {
  if (buf == nullptr || size == 0) return false;
  buf[0] = '\0';
  const bool withToken = token != nullptr && *token != '\0';
  if (withToken && !isValidCameraToken(token)) return false;
  const int n = snprintf(buf, size, "/api/v1/printers/%ld/camera/snapshot%s%s",
                         static_cast<long>(printerId), withToken ? "?token=" : "",
                         withToken ? token : "");
  if (n < 0 || static_cast<size_t>(n) >= size) {
    buf[0] = '\0';
    return false;
  }
  return true;
}

BambuddyHttpClient::BambuddyHttpClient(ITcpConnection& tcp, const char* baseUrl,
                                       const char* apiKey, uint32_t timeoutMs,
                                       const BodyCaps& caps)
    : tcp_(tcp), timeoutMs_(timeoutMs), caps_(caps) {
  setServer(baseUrl, apiKey);
  setTimeZoneName(config::kTimeZoneName);
}

void BambuddyHttpClient::setServer(const char* baseUrl, const char* apiKey) {
  urlValid_ = baseUrl != nullptr && parseBaseUrl(baseUrl, url_);
  keyValid_ = apiKey != nullptr && isHeaderSafe(apiKey) && strlen(apiKey) <= kMaxApiKeyLen;
  // An invalid key is never sent (send() checks keyValid_); keep none.
  copyString(apiKey_, keyValid_ ? apiKey : "");
}

void BambuddyHttpClient::setTimeZoneName(const char* name) {
  copyString(timeZone_, name != nullptr ? name : "");
}

template <typename Parse>
FetchResult BambuddyHttpClient::get(const char* path, size_t cap, Parse&& parse) {
  return send(Request{HttpMethod::Get, path, cap, timeoutMs_, kAcceptJson}, parse);
}

template <typename Parse>
FetchResult BambuddyHttpClient::send(const Request& req, Parse&& parse) {
  if (!urlValid_) return FetchResult{FetchError::Unreachable};
  // A key that cannot be sent is as good as a rejected one; report it as such
  // without putting anything on the wire.
  if (!keyValid_) return FetchResult{FetchError::Unauthorized};
  if (!tcp_.linkUp()) return FetchResult{FetchError::WifiDown};

  char request[kRequestBufLen];
  const size_t len =
      buildRequest(request, sizeof request, req.method, url_, req.path, apiKey_, req.accept);
  if (len == 0) return FetchResult{FetchError::Unreachable};

  StopGuard guard(tcp_);
  if (!tcp_.connect(url_.host, url_.port, req.timeoutMs)) return FetchResult{FetchError::Unreachable};
  if (!tcp_.write(request, len)) return FetchResult{FetchError::Unreachable};

  HttpHead head;
  const HeadResult hr = readResponseHead(tcp_, head);
  if (hr != HeadResult::Ok) return FetchResult{FetchError::Unreachable};

  FetchResult res;
  res.httpStatus = head.status;
  if (head.status == 401 || head.status == 403) {
    res.error = FetchError::Unauthorized;
    return res;
  }
  if (head.status < 200 || head.status > 299) {
    res.error = FetchError::HttpStatus;
    return res;
  }
  if (head.chunked) {
    res.error = FetchError::Parse;
    res.parse = ParseResult::InvalidJson;
    return res;
  }
  if (head.contentLength >= 0 && static_cast<size_t>(head.contentLength) > req.cap) {
    res.error = FetchError::Parse;
    res.parse = ParseResult::TooLarge;
    return res;
  }

  BodySource body(tcp_, head.contentLength, req.cap);
  const ParseResult pr = parse(body);
  if (pr == ParseResult::Ok && !body.exceeded()) {
    // Complete. Without Content-Length a reader may still have waited for
    // more bytes (TJpgDec refills 512 at a time) until the deadline; the
    // result is whole anyway.
  } else if (tcp_.timedOut()) {
    res.error = FetchError::Unreachable;
  } else if (body.exceeded()) {
    res.error = FetchError::Parse;
    res.parse = ParseResult::TooLarge;
  } else if (pr != ParseResult::Ok) {
    res.error = FetchError::Parse;
    res.parse = pr;
  }
  // A body cut off before Content-Length shows up as an InvalidJson parse
  // result; bytes after a complete JSON value (or after the last visible
  // row of a snapshot) are ignored.
  return res;
}

FetchResult BambuddyHttpClient::fetchPrinters(PrinterList& out) {
  return get(kPrintersPath, caps_.printers, [&out](ByteSource& b) { return parsePrinters(b, out); });
}

FetchResult BambuddyHttpClient::fetchStatus(int32_t printerId, PrinterStatus& out,
                                            AmsInfo* ams) {
  char path[kPathBufLen];
  if (!buildStatusPath(printerId, path, sizeof path)) return FetchResult{FetchError::Unreachable};
  return get(path, caps_.status,
             [&out, ams](ByteSource& b) { return parsePrinterStatus(b, out, ams); });
}

FetchResult BambuddyHttpClient::fetchPendingQueue(int32_t printerId, QueueSnapshot& out) {
  char path[kPathBufLen];
  if (!buildPendingQueuePath(printerId, path, sizeof path)) {
    return FetchResult{FetchError::Unreachable};
  }
  return get(path, caps_.queue, [&out](ByteSource& b) { return parseQueue(b, out); });
}

FetchResult BambuddyHttpClient::fetchHistory(const char* day, int64_t dayStartEpoch,
                                             int64_t dayEndEpoch, HistorySnapshot& out) {
  char path[kPathBufLen];
  if (!buildHistoryPath(day, timeZone_, config::kHistoryFetchLimit, path,
                        sizeof path)) {
    return FetchResult{FetchError::Unreachable};
  }
  return get(path, caps_.history, [&](ByteSource& b) {
    return parseHistory(b, dayStartEpoch, dayEndEpoch, out);
  });
}

FetchResult BambuddyHttpClient::fetchCameraToken(char* token, size_t size) {
  if (token == nullptr || size == 0) return FetchResult{FetchError::Parse, 0, ParseResult::NoMemory};
  token[0] = '\0';
  const FetchResult r =
      send(Request{HttpMethod::Post, kCameraTokenPath, caps_.cameraToken, timeoutMs_, kAcceptJson},
           [token, size](ByteSource& b) { return parseCameraToken(b, token, size); });
  if (!r.ok()) token[0] = '\0';  // e.g. parsed, but the deadline hit afterwards
  return r;
}

FetchResult BambuddyHttpClient::fetchCameraSnapshot(int32_t printerId, const char* token,
                                                    ISnapshotSink& sink) {
  char path[kPathBufLen];
  if (!buildCameraSnapshotPath(printerId, token, path, sizeof path)) {
    return FetchResult{FetchError::Unreachable};
  }
  return send(Request{HttpMethod::Get, path, caps_.snapshot, cameraTimeoutMs_, "image/jpeg"},
              [&sink](ByteSource& b) { return sink.consume(b); });
}

}  // namespace pocket
