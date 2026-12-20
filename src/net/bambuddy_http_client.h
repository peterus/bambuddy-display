#pragma once
// BambuddyHttpClient — IBambuddyClient over plain HTTP.
//
// Hardware independent: it talks to the network through ITcpConnection, which
// the platform layer implements over the network stack's sockets and
// the host tests implement with scripted responses. Per request it
//   1. checks the link (no Wi-Fi -> FetchError::WifiDown),
//   2. connects to the base URL's host:port (failure -> Unreachable),
//   3. sends `GET <path> HTTP/1.0` (the camera token: a body-less `POST`)
//      with `X-API-Key` and `Connection: close`,
//   4. reads the response head (timeout / garbage -> Unreachable),
//   5. maps 401/403 -> Unauthorized, other non-2xx -> HttpStatus, chunked
//      framing -> Parse (cannot happen with an HTTP/1.0 request),
//   6. streams the body through the filtered core parser (the snapshot: into
//      the ISnapshotSink), capped per endpoint (BodyCaps): a Content-Length
//      above the cap is rejected without reading, a body growing past it
//      yields Parse/TooLarge,
//   7. closes the connection.
// The whole request is bounded by `timeoutMs` (the snapshot request by the
// camera timeout instead); the connection enforces it as a deadline from
// connect() on; a timeout mid-body -> Unreachable.

#include <stddef.h>
#include <stdint.h>

#include "config.h"
#include "core/device_config.h"
#include "core/json_parse.h"
#include "net/bambuddy_client.h"
#include "net/http.h"

namespace pocket {

/// A TCP connection that is also the ByteSource of what the peer sends.
/// read()/readBytes() block until data, end of stream or the deadline.
class ITcpConnection : public ByteSource {
 public:
  /// True if the network link (Wi-Fi) is up.
  virtual bool linkUp() = 0;
  /// Opens a connection; starts a deadline of `timeoutMs` for connect plus
  /// all following reads and writes until stop().
  virtual bool connect(const char* host, uint16_t port, uint32_t timeoutMs) = 0;
  virtual bool write(const char* data, size_t length) = 0;
  /// True once the deadline expired (reads then report end of stream).
  virtual bool timedOut() const = 0;
  virtual void stop() = 0;
};

/// Maximum body size accepted per endpoint (see include/config.h).
struct BodyCaps {
  size_t printers = config::kMaxPrintersBodyBytes;
  size_t status = config::kMaxStatusBodyBytes;
  size_t queue = config::kMaxQueueBodyBytes;
  size_t history = config::kMaxHistoryBodyBytes;
  size_t cameraToken = config::kMaxCameraTokenBodyBytes;
  size_t snapshot = config::kMaxSnapshotBodyBytes;
};

/// Longest API key accepted (Bambuddy keys are far shorter).
constexpr size_t kMaxApiKeyLen = 128;
static_assert(kMaxApiKeyLen == kApiKeyMax, "the device config must hold every valid key");

/// True if `token` is 1..kMaxCameraTokenLen (bambuddy_client.h) characters
/// of [A-Za-z0-9-_.~] (URL-safe without encoding).
bool isValidCameraToken(const char* token);

/// Parses the stream-token response `{"token": "…"}` into `token` (`size`
/// bytes incl. NUL; set to "" on failure). Missing, empty or invalid token
/// -> WrongShape, longer than kMaxCameraTokenLen or `size` -> TooLarge.
ParseResult parseCameraToken(ByteSource& in, char* token, size_t size);

/// Writes "/api/v1/printers/{id}/camera/snapshot[?token={token}]" (no query
/// for an empty `token`). Returns false if `size` is too small or a non-empty
/// `token` is not valid (isValidCameraToken()).
bool buildCameraSnapshotPath(int32_t printerId, const char* token, char* buf, size_t size);

constexpr const char* kCameraTokenPath = "/api/v1/printers/camera/stream-token";

class BambuddyHttpClient : public IBambuddyClient {
 public:
  /// `baseUrl` (e.g. "http://192.0.2.5:8000") is parsed and `apiKey`
  /// copied (setServer()). If the URL or key is invalid every request fails
  /// with FetchError::Unreachable / Unauthorized (see urlValid(), keyValid()).
  BambuddyHttpClient(ITcpConnection& tcp, const char* baseUrl, const char* apiKey,
                     uint32_t timeoutMs, const BodyCaps& caps = BodyCaps{});

  /// New server and key for the following requests (null counts as "").
  void setServer(const char* baseUrl, const char* apiKey) override;
  /// Default config::kTimeZoneName; a name that cannot be put into the
  /// query (buildHistoryPath()) fails the history request (Unreachable).
  void setTimeZoneName(const char* name) override;

  /// Budget of the snapshot request (default config::kCameraTimeoutMs).
  void setCameraTimeoutMs(uint32_t ms) { cameraTimeoutMs_ = ms; }

  /// False if the base URL could not be parsed (unsupported scheme, …).
  bool urlValid() const { return urlValid_; }
  /// False if the API key is empty, longer than kMaxApiKeyLen or contains
  /// characters unsafe in a header.
  bool keyValid() const { return keyValid_; }

  FetchResult fetchPrinters(PrinterList& out) override;
  FetchResult fetchStatus(int32_t printerId, PrinterStatus& out,
                          AmsInfo* ams = nullptr) override;
  FetchResult fetchPendingQueue(int32_t printerId, QueueSnapshot& out) override;
  FetchResult fetchHistory(const char* day, int64_t dayStartEpoch, int64_t dayEndEpoch,
                           HistorySnapshot& out) override;
  /// Token problems (missing, empty, too long, characters outside
  /// [A-Za-z0-9-_.~]) -> Parse (see parseCameraToken()).
  FetchResult fetchCameraToken(char* token, size_t size) override;
  /// A token that cannot be put into the path -> Unreachable (nothing sent).
  /// A sink result other than Ok -> Parse with that result.
  FetchResult fetchCameraSnapshot(int32_t printerId, const char* token,
                                  ISnapshotSink& sink) override;

 private:
  struct Request {
    HttpMethod method;
    const char* path;
    size_t cap;
    uint32_t timeoutMs;
    const char* accept;
  };

  template <typename Parse>
  FetchResult send(const Request& req, Parse&& parse);
  template <typename Parse>
  FetchResult get(const char* path, size_t cap, Parse&& parse);

  ITcpConnection& tcp_;
  UrlParts url_;
  char apiKey_[kMaxApiKeyLen + 1] = {};
  char timeZone_[kTimeZoneNameMax + 1] = {};
  uint32_t timeoutMs_;
  uint32_t cameraTimeoutMs_ = config::kCameraTimeoutMs;
  BodyCaps caps_;
  bool urlValid_;
  bool keyValid_;
};

}  // namespace pocket
