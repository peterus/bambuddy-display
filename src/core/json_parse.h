#pragma once
// Memory-conscious parsers for Bambuddy 1.4.0 JSON responses.
//
// All parsers use ArduinoJson v7 filters so only the fields the device needs
// are ever stored. The queue parser additionally walks the top-level array one
// element at a time, so peak RAM is bounded by a single (filtered) item no
// matter how long the queue history is (the full list is ~50 KB).
//
// Each parser exists in two flavours:
//   - from a memory buffer (tests, small responses), and
//   - from a ByteSource stream (the HTTP body on the device; the platform layer
//     adapts its Arduino Stream / WiFiClient to ByteSource).
//
// On any result other than Ok the output struct is left in a valid but
// unspecified (possibly partially filled) state; callers keep their previous
// data instead.
//
// Work per parse is bounded so a misbehaving server cannot keep the device
// busy: at most kMaxResponseBytes are read (whitespace included) and a
// top-level array may hold at most kMaxArrayElements elements; beyond either
// the result is TooLarge. These caps bound the bytes, not the time: a total
// wall-clock deadline (a server trickling bytes slowly) is the job of the
// ByteSource / stream adapter in the platform layer, which then reports end
// of stream (-1).

#include <stddef.h>

#include "core/model.h"

namespace pocket {

/// Minimal byte stream, compatible with ArduinoJson's custom-reader concept.
class ByteSource {
 public:
  virtual ~ByteSource() = default;
  /// Next byte (0..255) or -1 at end of stream / timeout.
  virtual int read() = 0;
  /// Reads up to `length` bytes; returns the number read (0 at end).
  virtual size_t readBytes(char* buffer, size_t length) = 0;
};

/// ByteSource over a memory buffer (does not copy; buffer must outlive it).
class MemorySource : public ByteSource {
 public:
  MemorySource(const char* data, size_t length) : data_(data), len_(length) {}
  int read() override;
  size_t readBytes(char* buffer, size_t length) override;

 private:
  const char* data_;
  size_t len_;
  size_t pos_ = 0;
};

enum class ParseResult : uint8_t {
  Ok = 0,
  InvalidJson,  ///< malformed or truncated JSON
  NoMemory,     ///< a (filtered) element did not fit into memory
  WrongShape,   ///< valid JSON but not the expected structure (e.g. not an array)
  TooLarge,     ///< more than kMaxResponseBytes or kMaxArrayElements
};

/// Maximum bytes read from the source per parse* call (whitespace counts).
constexpr size_t kMaxResponseBytes = 256 * 1024;
/// Maximum elements of a top-level array (printers, queue).
constexpr size_t kMaxArrayElements = 1024;

const char* parseResultName(ParseResult r);

/// `GET /api/v1/printers/` (JSON array). Keeps the first kMaxPrinters
/// entries, counting the rest in `out.dropped`.
ParseResult parsePrinters(ByteSource& in, PrinterList& out);
ParseResult parsePrinters(const char* json, size_t length, PrinterList& out);

/// `GET /api/v1/printers/{id}/status` (JSON object). Keeps the first
/// kMaxHmsErrors HMS errors, counting the rest in `out.hmsDropped`. With
/// `ams` set, also the AMS units (first kMaxAmsUnits), external spools
/// (`vt_tray`) and `tray_now`; `ams` is reset first.
ParseResult parsePrinterStatus(ByteSource& in, PrinterStatus& out, AmsInfo* ams = nullptr);
ParseResult parsePrinterStatus(const char* json, size_t length, PrinterStatus& out,
                               AmsInfo* ams = nullptr);

/// `GET /api/v1/queue/[?printer_id=N&status=pending]` (JSON array). Works on
/// both the filtered and the full list: stores pending items only (lowest
/// position first, ties by id, at most kMaxQueueItems) and counts pending and
/// printing items over the whole response.
ParseResult parseQueue(ByteSource& in, QueueSnapshot& out);
ParseResult parseQueue(const char* json, size_t length, QueueSnapshot& out);

/// `GET /api/v1/archives/prints` (JSON object `{"items": [...], "total": N,
/// ...}`), walked one item at a time like the queue. Keeps entries whose
/// end (`completed_at`) lies in [fromEpoch, toEpoch) — the server filters by
/// day already, this guards against a server ignoring the time zone — the
/// newest kMaxHistoryItems first, and counts all matching ones by result.
ParseResult parseHistory(ByteSource& in, int64_t fromEpoch, int64_t toEpoch, HistorySnapshot& out);
ParseResult parseHistory(const char* json, size_t length, int64_t fromEpoch, int64_t toEpoch,
                         HistorySnapshot& out);

/// Per-document heap budget of the parsers. A (filtered) document or queue
/// element needing more than this yields NoMemory instead of exhausting the
/// heap. Scales with pointer size because ArduinoJson's slot pools do.
constexpr size_t kParseBudgetBytes = 2 * 1024 * sizeof(void*);

/// Peak heap bytes held by the JSON document during the most recent parse*
/// call (for the queue: the largest single element). Diagnostics and tests.
size_t lastParsePeakBytes();

}  // namespace pocket
