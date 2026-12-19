#pragma once
// Alert rules engine (design §Goals 3 + 4).
//
// evaluateAlerts() compares one poll against the persisted AlertState and
// emits each distinct event exactly once. An event key is printer + kind
// (+ HMS code); it re-arms only after its condition cleared. Rules:
//
//   PrintFailed     state is FAILED                   re-arms when state != FAILED,
//                                                     on a job change, or when
//                                                     FAILED/FINISH -> FAILED with
//                                                     a different job name
//   PrintPaused     state is PAUSE (detail = stage)   re-arms when state != PAUSE
//                                                     or on a job change
//   HmsError        an HMS code not active last poll  re-arms when the code is gone
//                                                     (see HMS truncation below)
//   PrinterOffline  connected true -> false           (transition only)
//   PrintFinished   active print -> FINISH            (transition only), or a
//                   job change after RUNNING/PAUSE of a nearly done job
//                   (detail = previous job, see below), or FAILED/FINISH ->
//                   FINISH with a different job name (job ran between polls)
//   PreFinish       RUNNING and remaining <= lead + tolerance minutes;
//                   once per print, re-arms when no print is active or on a
//                   job change. Stores finishEta for the scheduler.
//   ServerUnreachable / AuthRejected
//                   N consecutive failed polls (kind = latest failure);
//                   re-arms after the next successful poll. If the failure
//                   kind changes within the streak, the new kind alerts once. An Ok poll whose
//                   printer list is non-empty but has no available printer
//                   (every /status failed) also counts as failed
//                   (ServerUnreachable); it neither resets the counter nor
//                   frees slots nor touches printer state.
//
// Job change (back-to-back prints without an observed FINISH): the printer is
// connected with a known state, the last and the current state are both
// active (isPrintActive) and either the state went from RUNNING/PAUSE back to
// PREPARE/SLICING, the job name hash differs from the stored non-zero one, or
// progress dropped by >= kJobRestartProgressDrop points (same file printed
// again). The previous job counts as finished when its
// last state was RUNNING or PAUSE (not FAILED/PREPARE/SLICING) and it was
// nearly done: its PreFinish had fired or its last progress was
// >= kJobFinishedMinProgress. Otherwise (e.g. cancelled at 30 %) the rules
// re-arm silently.
//
// Level-triggered rules (FAILED, PAUSE, HMS) also fire on the very first
// observation of a printer, so a problem that exists at power-on is reported
// once. Transition rules need a previous observation. While a printer is
// disconnected its state rules are not evaluated and its last state is kept,
// because Bambuddy only reports stale values for it. A connected printer with
// state Unknown (null / unrecognised) carries no state information: only HMS
// is evaluated; last state, fired flags and job tracking are kept. A printer
// whose status could not be fetched (PrinterStatus::available == false) is
// skipped entirely: no rules, no events, its slot and state are kept.
//
// HMS truncation: Bambuddy may report more codes than kMaxHmsErrors are kept
// (PrinterStatus::hmsDropped > 0). Then codes active before but missing from
// the stored list may only have been truncated away, so they stay armed while
// there is room (kMaxTrackedHms); with a complete list (hmsDropped == 0)
// vanished codes re-arm as usual.
//
// AlertState and AlertLog are trivially copyable so the platform layer can
// persist them across deep sleep / reset by copying bytes. The core clamps
// the counters it indexes with (AlertLog::head/count, activeHmsCount), so
// garbage cannot cause out-of-bounds access, but it cannot detect wrong
// values: the platform layer must validate restored state (magic, version,
// CRC) and fall back to a default-constructed one on mismatch.

#include <stddef.h>
#include <stdint.h>

#include "config.h"
#include "core/model.h"

namespace pocket {

enum class AlertKind : uint8_t {
  PrintFailed = 1,
  PrintPaused,
  HmsError,
  PrinterOffline,
  PrintFinished,
  PreFinish,
  ServerUnreachable,
  AuthRejected,
};

/// Beep pattern family. Problem = urgent, Done/PreFinish = friendlier tones.
enum class AlertTone : uint8_t { Problem, Done, PreFinish };

AlertTone alertTone(AlertKind kind);
/// Stable English identifier ("print_failed", …) for logs; the UI owns
/// the German display texts.
const char* alertKindName(AlertKind kind);

constexpr int32_t kServerPrinterId = -1;  ///< printerId of server-level events
constexpr size_t kAlertDetailLen = kHmsTextLen;

struct AlertEvent {
  AlertKind kind = AlertKind::PrintFailed;
  int32_t printerId = kServerPrinterId;
  char printerName[kNameLen] = {};
  /// Kind-specific text: stage name (FAILED/PAUSE), HMS description or code
  /// (HmsError), job name (PrintFinished/PreFinish), empty otherwise.
  char detail[kAlertDetailLen] = {};
  uint64_t hmsCode = 0;        ///< hmsKey() for HmsError, else 0
  int32_t remainingMin = -1;   ///< PreFinish: minutes left at detection
  int64_t epoch = 0;           ///< UTC time of the poll that raised it
};

/// Worst case for one poll, so no event is ever dropped: one server event,
/// plus per printer every HMS code (at most kMaxHmsErrors) + 2. The +2 covers
/// either one state event (FAILED/PAUSE/Offline) + one of Finished/PreFinish
/// (FAILED, Offline and FINISH exclude PreFinish; PAUSE excludes FINISH and
/// PreFinish), or, on a job change (current state active, so never FAILED or
/// Offline), Finished of the previous job + PreFinish or PAUSE of the new one.
constexpr size_t kMaxEventsPerPoll = 1 + kMaxPrinters * (kMaxHmsErrors + 2);

/// HMS keys remembered per printer; more than kMaxHmsErrors so codes that
/// rotate out of a truncated list stay armed (see HMS truncation above).
constexpr size_t kMaxTrackedHms = 2 * kMaxHmsErrors;

/// Progress drop (percentage points) between two polls of an active print
/// that counts as a new job even when the job name is unchanged.
constexpr float kJobRestartProgressDrop = 20.0f;

/// Minimum last progress (percent) for a job replaced by a job change to be
/// reported as finished when its PreFinish has not fired.
constexpr float kJobFinishedMinProgress = 90.0f;

struct AlertEventList {
  AlertEvent items[kMaxEventsPerPoll] = {};
  uint8_t count = 0;
  uint8_t dropped = 0;  ///< events beyond capacity (cannot happen; defensive)
};

struct AlertConfig {
  uint16_t preFinishLeadMin = config::kPreFinishLeadMin;
  uint16_t preFinishToleranceMin = config::kPreFinishToleranceMin;
  uint8_t serverFailureThreshold = config::kServerFailureThreshold;
};

/// Per-printer memory of the previous poll and of fired event keys.
struct PrinterAlertState {
  int32_t printerId = 0;
  bool inUse = false;
  bool lastConnected = false;
  PrintState lastState = PrintState::Unknown;
  bool failedFired = false;
  bool pausedFired = false;
  bool preFinishFired = false;
  uint64_t activeHms[kMaxTrackedHms] = {};
  uint8_t activeHmsCount = 0;
  /// FNV-1a hash of the last job name (0 = no name).
  uint32_t jobHash = 0;
  /// Job name of the last evaluated poll (detail of a job-change Finished).
  char lastJobName[kFileNameLen] = {};
  float lastProgress = -1;  ///< last known progress of the active job (percent); -1 = unknown
  /// ETA (UTC) stored when PreFinish fired: poll epoch + remaining minutes;
  /// 0 while pre-finish is armed. Basis of the scheduler's single Finish wake.
  int64_t finishEta = 0;
};

/// Persistent engine state. Zero-initialised (= default constructed) means
/// "nothing seen yet".
struct AlertState {
  PrinterAlertState printers[kMaxPrinters] = {};
  uint8_t consecutiveFailures = 0;
  bool serverAlertFired = false;
  /// AlertKind of the server alert that fired in this failure streak (0 =
  /// none). If the failure kind changes while the streak continues (e.g.
  /// unreachable, then the key is rejected), the new kind alerts once too.
  uint8_t firedServerKind = 0;

  /// Slot for `printerId`, or nullptr if the printer has not been seen.
  const PrinterAlertState* find(int32_t printerId) const;
};

/// Evaluates one poll, updates `state` and appends new events to `out`
/// (which is cleared first). Events are ordered: server events, then per
/// printer in poll order.
void evaluateAlerts(const PollSnapshot& poll, const AlertConfig& cfg,
                    AlertState& state, AlertEventList& out);

// --- Alert log -------------------------------------------------------------

constexpr size_t kAlertLogCapacity = 16;

struct AlertLogEntry {
  AlertEvent event;
  bool acknowledged = false;
};

/// Ring buffer of recent events for the Alerts screen. When full, the oldest
/// entry is overwritten.
struct AlertLog {
  AlertLogEntry entries[kAlertLogCapacity] = {};
  uint8_t head = 0;   ///< index of the next write
  uint8_t count = 0;

  void push(const AlertEvent& e);
  void pushAll(const AlertEventList& list);
  size_t size() const;
  /// i = 0 is the newest entry. Precondition: i < size().
  const AlertLogEntry& newest(size_t i) const;
  size_t unacknowledgedCount() const;
  /// Any button acknowledges all pending alerts.
  void acknowledgeAll();
  void clear();
};

}  // namespace pocket
