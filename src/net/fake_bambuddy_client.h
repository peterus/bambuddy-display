#pragma once
// FakeBambuddyClient — in-memory IBambuddyClient for host tests.
//
// Header-only and free of I/O so app/scheduler tests of later PRs can drive
// pollAll() and the app state machine without a server. Usage:
//
//   FakeBambuddyClient fake;
//   fake.addPrinter(printer);                 // canned GET /printers/ entries
//   fake.setStatus(status);                   // canned status, keyed by status.id
//   fake.queue = snapshot;                    // canned pending queue
//   fake.printersError = {FetchError::Unauthorized, 401};   // force a failure
//   fake.setStatusError(2, {FetchError::Unreachable});      // fail one printer
//
// Behaviour:
//   - fetchPrinters() returns `printersError` if set (not ok), else copies
//     `printers`.
//   - fetchStatus(id) returns `statusError` if set (applies to every printer),
//     else the per-printer forced error for `id` if any, else the canned
//     status for `id`; an id without canned status yields
//     FetchError::HttpStatus with httpStatus 404 (as Bambuddy would).
//   - fetchPendingQueue() returns `queueError` if set, else copies `queue`
//     (regardless of printerId; the id is recorded in lastQueuePrinterId).
//   - fetchStatus() with an AmsInfo* copies the canned AMS of the printer
//     (setAms(); default: empty).
//   - fetchHistory() returns `historyError` if set, else copies `history`
//     (the arguments are recorded in lastHistoryDay/From/To).
//   - fetchCameraToken() returns `tokenError` if set, else copies
//     `cameraToken`. fetchCameraSnapshot() records the token and returns
//     `snapshotError` if set, else feeds `snapshot` (snapshotLength bytes;
//     null = empty body) to the sink; a sink result other than Ok becomes
//     FetchError::Parse with that result.
//   - Every call increments its counter, even when it fails. The ids passed to
//     fetchStatus() are recorded in order (first kMaxRequestLog of them).
//   - On failure the output struct is left untouched.

#include <stddef.h>
#include <stdint.h>

#include "core/model.h"
#include "net/bambuddy_client.h"

namespace pocket {

class FakeBambuddyClient : public IBambuddyClient {
 public:
  static constexpr size_t kMaxRequestLog = 16;

  // --- Canned data -----------------------------------------------------------
  PrinterList printers;
  QueueSnapshot queue;
  HistorySnapshot history;
  const char* cameraToken = "tok";
  const char* snapshot = nullptr;  ///< camera JPEG bytes (not copied)
  size_t snapshotLength = 0;

  // --- Forced errors (FetchError::None = no forced error) ---------------------
  FetchResult printersError;
  FetchResult statusError;  ///< applies to every fetchStatus() call
  FetchResult queueError;
  FetchResult historyError;
  FetchResult tokenError;
  FetchResult snapshotError;

  // --- Call log --------------------------------------------------------------
  unsigned printersCalls = 0;
  unsigned statusCalls = 0;
  unsigned queueCalls = 0;
  unsigned historyCalls = 0;
  unsigned tokenCalls = 0;
  unsigned snapshotCalls = 0;
  char lastHistoryDay[16] = {};
  int64_t lastHistoryFrom = 0;
  int64_t lastHistoryTo = 0;
  int32_t lastSnapshotPrinterId = -1;
  /// setServer() / setTimeZoneName(): the last values (copied) and calls.
  char serverUrl[128] = {};
  char apiKey[129] = {};
  char timeZone[48] = {};
  unsigned setServerCalls = 0;
  char lastSnapshotToken[64] = {};
  int32_t requestedStatusIds[kMaxRequestLog] = {};
  uint8_t requestedStatusCount = 0;  ///< entries used in requestedStatusIds
  int32_t lastQueuePrinterId = -1;

  /// Appends a printer to `printers` (ignored once kMaxPrinters are stored;
  /// set `printers.dropped` directly to simulate a longer list).
  void addPrinter(const Printer& p) {
    if (printers.count < kMaxPrinters) printers.items[printers.count++] = p;
  }

  /// Sets (or replaces) the canned status for `s.id`. Returns false when all
  /// kMaxPrinters slots are in use by other ids.
  bool setStatus(const PrinterStatus& s) {
    Slot* slot = slotFor(s.id, true);
    if (slot == nullptr) return false;
    slot->status = s;
    slot->hasStatus = true;
    return true;
  }

  /// Sets the canned AMS data returned with `printerId`'s status.
  bool setAms(int32_t printerId, const AmsInfo& a) {
    Slot* slot = slotFor(printerId, true);
    if (slot == nullptr) return false;
    slot->ams = a;
    return true;
  }

  /// Forces fetchStatus(printerId) to fail with `r` (pass a FetchResult with
  /// FetchError::None to clear). Returns false when no slot is free.
  bool setStatusError(int32_t printerId, const FetchResult& r) {
    Slot* slot = slotFor(printerId, true);
    if (slot == nullptr) return false;
    slot->error = r;
    return true;
  }

  /// Clears counters and the request log (canned data and errors stay).
  void resetCounters() {
    printersCalls = statusCalls = queueCalls = historyCalls = tokenCalls = snapshotCalls = 0;
    requestedStatusCount = 0;
    lastQueuePrinterId = -1;
  }

  // --- IBambuddyClient -------------------------------------------------------

  void setServer(const char* baseUrl, const char* key) override {
    copyString(serverUrl, baseUrl);
    copyString(apiKey, key);
    ++setServerCalls;
  }
  void setTimeZoneName(const char* name) override { copyString(timeZone, name); }

  FetchResult fetchPrinters(PrinterList& out) override {
    ++printersCalls;
    if (!printersError.ok()) return printersError;
    out = printers;
    return FetchResult{};
  }

  FetchResult fetchStatus(int32_t printerId, PrinterStatus& out, AmsInfo* ams = nullptr) override {
    ++statusCalls;
    if (requestedStatusCount < kMaxRequestLog) {
      requestedStatusIds[requestedStatusCount++] = printerId;
    }
    if (!statusError.ok()) return statusError;
    Slot* slot = slotFor(printerId, false);
    if (slot != nullptr && !slot->error.ok()) return slot->error;
    if (slot == nullptr || !slot->hasStatus) {
      return FetchResult{FetchError::HttpStatus, 404, ParseResult::Ok};
    }
    out = slot->status;
    if (ams != nullptr) *ams = slot->ams;
    return FetchResult{};
  }

  FetchResult fetchPendingQueue(int32_t printerId, QueueSnapshot& out) override {
    ++queueCalls;
    lastQueuePrinterId = printerId;
    if (!queueError.ok()) return queueError;
    out = queue;
    return FetchResult{};
  }

  FetchResult fetchHistory(const char* day, int64_t dayStartEpoch, int64_t dayEndEpoch,
                           HistorySnapshot& out) override {
    ++historyCalls;
    copyString(lastHistoryDay, day);
    lastHistoryFrom = dayStartEpoch;
    lastHistoryTo = dayEndEpoch;
    if (!historyError.ok()) return historyError;
    out = history;
    return FetchResult{};
  }

  FetchResult fetchCameraToken(char* token, size_t size) override {
    ++tokenCalls;
    if (!tokenError.ok()) return tokenError;
    copyString(token, size, cameraToken);
    return FetchResult{};
  }

  FetchResult fetchCameraSnapshot(int32_t printerId, const char* token,
                                  ISnapshotSink& sink) override {
    ++snapshotCalls;
    lastSnapshotPrinterId = printerId;
    copyString(lastSnapshotToken, token);
    if (!snapshotError.ok()) return snapshotError;
    MemorySource body(snapshot != nullptr ? snapshot : "", snapshot != nullptr ? snapshotLength : 0);
    const ParseResult r = sink.consume(body);
    if (r != ParseResult::Ok) return FetchResult{FetchError::Parse, 200, r};
    return FetchResult{};
  }

 private:
  struct Slot {
    bool used = false;
    int32_t id = 0;
    bool hasStatus = false;
    PrinterStatus status;
    AmsInfo ams;
    FetchResult error;
  };

  Slot* slotFor(int32_t id, bool create) {
    for (Slot& s : slots_) {
      if (s.used && s.id == id) return &s;
    }
    if (!create) return nullptr;
    for (Slot& s : slots_) {
      if (!s.used) {
        s = Slot{};
        s.used = true;
        s.id = id;
        return &s;
      }
    }
    return nullptr;
  }

  Slot slots_[kMaxPrinters];
};

}  // namespace pocket
