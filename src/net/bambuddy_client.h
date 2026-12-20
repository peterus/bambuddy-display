#pragma once
// Bambuddy REST client interface.
//
// The app talks to Bambuddy only through IBambuddyClient so it can be tested
// on the host with FakeBambuddyClient. The HTTP implementation
// (BambuddyHttpClient) sends `X-API-Key`, applies timeouts and streams the
// body through the filtered parsers in core/json_parse.h.
//
// v1 is read-only. Write commands (pause/resume/stop, start queue item) can be
// added later as further methods behind a confirm dialog; none exist yet.

#include <stddef.h>
#include <stdint.h>

#include "core/json_parse.h"
#include "core/model.h"

namespace pocket {

enum class FetchError : uint8_t {
  None = 0,
  WifiDown,      ///< no network link
  Unreachable,   ///< DNS/connect failure or timeout
  Unauthorized,  ///< HTTP 401 (API key rejected)
  HttpStatus,    ///< any other non-2xx status (see FetchResult::httpStatus)
  Parse,         ///< body was not the expected JSON (see FetchResult::parse)
};

const char* fetchErrorName(FetchError e);

struct FetchResult {
  FetchError error = FetchError::None;
  int16_t httpStatus = 0;  ///< 0 if no response was received
  ParseResult parse = ParseResult::Ok;

  bool ok() const { return error == FetchError::None; }
};

/// Maps a fetch failure to the coarser outcome used by the alert engine.
PollOutcome toPollOutcome(FetchError e);

/// Consumer of a camera snapshot body (a JPEG). The result is reported in
/// FetchResult::parse: Ok, InvalidJson = not a decodable (baseline) JPEG,
/// NoMemory, TooLarge (image dimensions or bytes beyond the caps).
class ISnapshotSink {
 public:
  virtual ~ISnapshotSink() = default;
  virtual ParseResult consume(ByteSource& body) = 0;
};

/// Longest camera stream token accepted (Bambuddy's are ~43 characters).
constexpr size_t kMaxCameraTokenLen = 96;

class IBambuddyClient {
 public:
  virtual ~IBambuddyClient() = default;

  /// Server and API key to use from now on (copied; see the
  /// implementation for invalid values). Called by the app when the device
  /// configuration changes (core/device_config.h).
  virtual void setServer(const char* /*baseUrl*/, const char* /*apiKey*/) {}
  /// IANA time zone sent with the history request ("Heute" page).
  virtual void setTimeZoneName(const char* /*name*/) {}

  /// GET /api/v1/printers/
  virtual FetchResult fetchPrinters(PrinterList& out) = 0;
  /// GET /api/v1/printers/{id}/status. With `ams` set, its AMS / external
  /// spool / camera fields are parsed too (same request).
  virtual FetchResult fetchStatus(int32_t printerId, PrinterStatus& out,
                                  AmsInfo* ams = nullptr) = 0;
  /// GET /api/v1/queue/?status=pending[&printer_id={id}]
  /// printerId < 0 queries all printers.
  virtual FetchResult fetchPendingQueue(int32_t printerId, QueueSnapshot& out) = 0;
  /// GET /api/v1/archives/prints?date_from={day}&date_to={day}&tz=…&limit=…
  /// Prints that ended on the local calendar day `day` ("YYYY-MM-DD"); only
  /// entries whose end lies in [dayStartEpoch, dayEndEpoch) are kept (see
  /// parseHistory()).
  virtual FetchResult fetchHistory(const char* day, int64_t dayStartEpoch, int64_t dayEndEpoch,
                                   HistorySnapshot& out) = 0;
  /// POST /api/v1/printers/camera/stream-token — a token (valid 60 min) for
  /// the camera routes, which do not accept the API key when Bambuddy's
  /// auth is enabled. Writes the NUL-terminated token into `token` (at most
  /// kMaxCameraTokenLen characters; longer or non-URL-safe tokens are a
  /// Parse error).
  virtual FetchResult fetchCameraToken(char* token, size_t size) = 0;
  /// GET /api/v1/printers/{id}/camera/snapshot[?token=…] — streams the JPEG
  /// body into `sink` (an empty `token` sends none).
  virtual FetchResult fetchCameraSnapshot(int32_t printerId, const char* token,
                                          ISnapshotSink& sink) = 0;
};

// --- Request paths (relative to the base URL, no host) ---------------------

constexpr const char* kPrintersPath = "/api/v1/printers/";

/// Writes "/api/v1/printers/{id}/status". Returns false if `size` is too small.
bool buildStatusPath(int32_t printerId, char* buf, size_t size);
/// Writes "/api/v1/queue/?status=pending" or
/// "/api/v1/queue/?printer_id={id}&status=pending" (printerId >= 0).
bool buildPendingQueuePath(int32_t printerId, char* buf, size_t size);

/// Writes the history path for local day `day` ("YYYY-MM-DD"), the IANA
/// zone `tz` and at most `limit` entries. Returns false if `size` is too
/// small or `day` / `tz` contain characters that are not URL safe ('/'
/// and '+' in `tz` are percent-encoded).
bool buildHistoryPath(const char* day, const char* tz, int limit, char* buf, size_t size);

/// Polls printers + their status into `snap` (outcome/epoch set). A failed
/// printer list, or a status request failing with WifiDown / Unreachable /
/// Unauthorized, fails the whole poll (stops there and reports it). A status
/// request failing with HttpStatus or Parse affects only that printer: it is
/// kept in the snapshot with available = false (id and name from the printer
/// list) and the poll stays Ok. The queue is not part of the alert input.
/// With `ams` set, the AMS data of each status is stored index-aligned in
/// `ams->printers` (reset first; unavailable printers keep an empty entry).
PollSnapshot& pollAll(IBambuddyClient& client, int64_t nowEpoch, PollSnapshot& snap,
                      AmsSnapshot* ams = nullptr);

}  // namespace pocket
