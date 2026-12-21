#pragma once
// Data model for Bambuddy printer, status and queue data.
//
// Everything here is plain-old-data with fixed-size buffers: no heap, no
// std::string, trivially copyable. That keeps RAM use predictable on the
// SAMD51 (192 KB) and lets the platform layer persist structs across sleep by
// copying bytes. Strings are always NUL-terminated and silently truncated to
// their buffer size (see copyString()).
//
// Field names follow the Bambuddy 1.4.0 REST API (see
// test/fixtures/bambuddy-1.4.0/). Units are noted per field.

#include <stddef.h>
#include <stdint.h>

#include <new>
#include <type_traits>

namespace pocket {

// --- Capacities ------------------------------------------------------------

constexpr size_t kMaxPrinters = 4;     ///< printers tracked at once
constexpr size_t kMaxHmsErrors = 4;    ///< HMS errors kept per printer
constexpr size_t kMaxQueueItems = 8;   ///< pending queue items kept (lowest positions)

constexpr size_t kNameLen = 32;        ///< printer names
constexpr size_t kModelLen = 16;       ///< printer model ("P2S", "X1C", …)
constexpr size_t kStateRawLen = 16;    ///< raw state string as sent by Bambuddy
constexpr size_t kFileNameLen = 64;    ///< subtask / queue item names
constexpr size_t kStageLen = 48;       ///< stg_cur_name ("Printing", "Paused by user", …)
constexpr size_t kHmsCodeLen = 20;     ///< "0x8004" / "050002000003000A"
constexpr size_t kHmsTextLen = 96;     ///< HMS description (English, truncated)
constexpr size_t kReasonLen = 64;      ///< queue waiting_reason

/// Copies a C string into a fixed buffer, truncating and always
/// NUL-terminating. A null `src` yields an empty string. Truncation never
/// splits a UTF-8 multi-byte sequence: the cut is moved back to the previous
/// codepoint boundary, so a partially fitting character is dropped whole.
void copyString(char* dst, size_t dstSize, const char* src);

template <size_t N>
inline void copyString(char (&dst)[N], const char* src) {
  copyString(dst, N, src);
}

/// Resets `v` to a default-constructed T in place. `v = T{}` builds the
/// temporary on the stack first and copies it: for the multi-KB snapshots
/// (PollSnapshot, AlertEventList, ...) that cost the main thread several KB
/// of stack per frame and overflowed its 16 KB (docs/zephyr.md, "Main
/// thread stack").
template <typename T>
inline void resetValue(T& v) {
  static_assert(std::is_trivially_destructible<T>::value, "reset in place skips the destructor");
  ::new (static_cast<void*>(&v)) T();
}

// --- Printers --------------------------------------------------------------

/// One entry of `GET /api/v1/printers/`.
struct Printer {
  int32_t id = 0;
  char name[kNameLen] = {};
  char model[kModelLen] = {};
  bool isActive = true;
};

struct PrinterList {
  Printer items[kMaxPrinters] = {};
  uint8_t count = 0;
  /// Printers present in the response beyond kMaxPrinters (not stored).
  uint8_t dropped = 0;
};

// --- Printer status --------------------------------------------------------

/// Print state as reported by Bambuddy (`state`). Unrecognised strings map to
/// Unknown; the raw string is kept in PrinterStatus::stateRaw for display.
enum class PrintState : uint8_t {
  Unknown = 0,
  Idle,      ///< "IDLE"
  Prepare,   ///< "PREPARE"
  Slicing,   ///< "SLICING"
  Running,   ///< "RUNNING"
  Pause,     ///< "PAUSE"
  Failed,    ///< "FAILED"
  Finish,    ///< "FINISH"
};

/// Maps a Bambuddy state string (case-sensitive, as sent) to PrintState.
PrintState parsePrintState(const char* s);
/// Canonical upper-case API string for a state ("UNKNOWN" for Unknown).
const char* printStateName(PrintState s);
/// True while a print job is in progress (Prepare, Slicing, Running, Pause).
bool isPrintActive(PrintState s);

/// One entry of `hms_errors`. Bambuddy fields: code ("0x8004"),
/// full_code ("03008004" or 16 hex digits), severity, module, description.
struct HmsError {
  char code[kHmsCodeLen] = {};
  char fullCode[kHmsCodeLen] = {};
  /// Bambu alert level: 1 error (stopped), 2 warning (paused),
  /// 3 notification, 0 invalid/unknown.
  uint8_t severity = 0;
  int16_t module = 0;
  /// English catalogue text; empty when Bambuddy has none (not "no fault").
  char description[kHmsTextLen] = {};
};

/// Stable 64-bit identity of an HMS error used for once-per-code alerting:
/// full_code parsed as hex, falling back to code; 0 if neither parses.
uint64_t hmsKey(const HmsError& e);

/// Temperatures in °C. Targets are 0 when the heater is off.
struct Temperatures {
  float nozzle = 0, nozzleTarget = 0;
  float bed = 0, bedTarget = 0;
  float chamber = 0, chamberTarget = 0;
  bool hasChamber = false;  ///< true when the response carried "chamber"
};

/// `GET /api/v1/printers/{id}/status`, reduced to what the device shows.
struct PrinterStatus {
  int32_t id = 0;
  char name[kNameLen] = {};
  /// false: status could not be fetched this poll; all other fields except
  /// id/name are meaningless.
  bool available = true;
  /// Printer connected to Bambuddy (MQTT). When false, the remaining fields
  /// are Bambuddy's last known values and must not be treated as current.
  bool connected = false;
  PrintState state = PrintState::Unknown;
  char stateRaw[kStateRawLen] = {};
  /// subtask_name, falling back to current_print.
  char jobName[kFileNameLen] = {};
  /// stg_cur_name — human readable stage, e.g. the pause reason.
  char stageName[kStageLen] = {};
  float progress = -1;           ///< percent 0..100; -1 = unknown
  int32_t remainingMin = -1;     ///< minutes; -1 = unknown
  int32_t layerNum = 0;
  int32_t totalLayers = 0;
  Temperatures temps;
  bool doorOpen = false;
  int16_t wifiSignal = 0;        ///< printer RSSI in dBm; 0 = unknown
  int16_t trayNow = -1;          ///< active AMS tray (255 = external); -1 unknown
  HmsError hms[kMaxHmsErrors] = {};
  uint8_t hmsCount = 0;
  /// HMS errors present beyond kMaxHmsErrors (not stored).
  uint8_t hmsDropped = 0;
};

// --- Queue -----------------------------------------------------------------

enum class QueueStatus : uint8_t {
  Unknown = 0,
  Pending,    ///< "pending"
  Printing,   ///< "printing"
  Completed,  ///< "completed"
  Cancelled,  ///< "cancelled"
  Failed,     ///< "failed"
};

QueueStatus parseQueueStatus(const char* s);

/// One entry of `GET /api/v1/queue/`.
struct QueueItem {
  int32_t id = 0;
  int32_t printerId = -1;          ///< -1 = any printer / unassigned
  char printerName[kNameLen] = {};
  /// archive_name, falling back to library_file_name.
  char name[kFileNameLen] = {};
  int32_t position = 0;
  QueueStatus status = QueueStatus::Unknown;
  uint32_t printTimeSec = 0;       ///< estimated print time (seconds)
  char waitingReason[kReasonLen] = {};
  bool manualStart = false;        ///< waits for a manual start
  int64_t scheduledEpoch = 0;      ///< scheduled_time as UTC epoch; 0 = none
};

/// Pending queue items (sorted by position, then id) plus counters over the
/// whole response, so the device never needs the full document in RAM.
struct QueueSnapshot {
  QueueItem items[kMaxQueueItems] = {};
  uint8_t count = 0;
  uint16_t pendingTotal = 0;   ///< pending items in the response (may exceed count)
  uint16_t printingTotal = 0;  ///< items with status "printing"
};

// --- AMS / filament --------------------------------------------------------

constexpr size_t kMaxAmsUnits = 4;     ///< AMS units kept per printer
constexpr size_t kAmsSlots = 4;        ///< trays per AMS unit (AMS HT: 1)
constexpr size_t kMaxExternalSpools = 2;  ///< `vt_tray` entries kept (H2D: 2)
constexpr size_t kMaterialLen = 16;    ///< tray_type ("PLA", "PETG-CF", …)

/// One filament slot (`ams[].tray[]` or `vt_tray[]`).
struct AmsTray {
  /// Bambu tray id: 0..3 inside an AMS unit, 254/255 for external spools.
  int16_t id = 0;
  /// A spool is loaded (non-empty tray_type). Empty slots keep the id only.
  bool loaded = false;
  char material[kMaterialLen] = {};
  /// tray_color "RRGGBBAA" as 0xRRGGBB; valid if hasColor.
  uint32_t colorRgb = 0;
  bool hasColor = false;
  int8_t remainPct = -1;  ///< 0..100; -1 = unknown (Bambuddy sends -1)
};

/// One AMS unit (`ams[]`).
struct AmsUnit {
  int16_t id = 0;            ///< 0..3 for AMS / AMS 2 Pro, 128.. for AMS HT
  int8_t humidityPct = -1;   ///< relative humidity %; -1 = unknown
  float tempC = 0;           ///< valid if hasTemp
  bool hasTemp = false;
  AmsTray trays[kAmsSlots] = {};
  uint8_t trayCount = 0;
};

/// AMS part of `GET /api/v1/printers/{id}/status`. Not persisted across
/// sleep (it is refetched with every status poll), so it lives outside
/// PrinterStatus.
struct AmsInfo {
  AmsUnit units[kMaxAmsUnits] = {};
  uint8_t unitCount = 0;
  uint8_t unitsDropped = 0;  ///< units beyond kMaxAmsUnits (not stored)
  AmsTray external[kMaxExternalSpools] = {};
  uint8_t externalCount = 0;
  int16_t trayNow = -1;      ///< copy of PrinterStatus::trayNow
};

/// Bambu's global tray number of slot `slot` of `unit` as used by
/// `tray_now`: unit id * 4 + slot for AMS units (ids < 128), the unit id
/// itself for single-slot AMS HT units (ids >= 128).
int16_t amsGlobalTray(const AmsUnit& unit, uint8_t slot);

/// AMS data of every printer of one poll, index-aligned with
/// PollSnapshot::printers.
struct AmsSnapshot {
  AmsInfo printers[kMaxPrinters] = {};
};

// --- Print history ("today") -----------------------------------------------

constexpr size_t kMaxHistoryItems = 10;  ///< newest prints kept

/// Outcome of a finished print (`status` of an archive print log entry).
enum class PrintResult : uint8_t {
  Unknown = 0,
  Completed,  ///< "completed"
  Failed,     ///< "failed"
  Cancelled,  ///< "cancelled" / "aborted"
};

PrintResult parsePrintResult(const char* s);

/// One entry of `GET /api/v1/archives/prints` (PrintLogEntrySchema).
struct HistoryItem {
  int32_t id = 0;
  int32_t printerId = -1;
  char printerName[kNameLen] = {};
  char name[kFileNameLen] = {};    ///< print_name
  PrintResult result = PrintResult::Unknown;
  int64_t startEpoch = 0;          ///< started_at (UTC); 0 = unknown
  int64_t endEpoch = 0;            ///< completed_at (UTC)
  uint32_t durationSec = 0;        ///< duration_seconds, else end - start; 0 = unknown
};

/// Prints that ended in a time window (today), newest first, plus counters
/// over every matching entry of the response.
struct HistorySnapshot {
  HistoryItem items[kMaxHistoryItems] = {};
  uint8_t count = 0;
  uint16_t total = 0;      ///< matching entries (may exceed count)
  /// Entries in the response, matching or not. Reaching the request's
  /// limit (config::kHistoryFetchLimit) means the server had more.
  uint16_t received = 0;
  uint16_t completed = 0;
  uint16_t failed = 0;
  uint16_t cancelled = 0;
};

// --- Poll result -----------------------------------------------------------

/// Outcome of one poll of the Bambuddy server, as seen by the core.
enum class PollOutcome : uint8_t {
  Ok = 0,
  Unreachable,   ///< Wi-Fi down, connect failure or timeout
  Unauthorized,  ///< HTTP 401 — API key rejected
  Error,         ///< other HTTP error or unparsable printer list
};

/// Everything one poll produced; input to the alert engine and scheduler.
/// With outcome Ok, a printer whose own status request failed (HTTP error,
/// unparsable body) is still listed, with PrinterStatus::available = false.
struct PollSnapshot {
  PollOutcome outcome = PollOutcome::Error;
  int64_t epoch = 0;  ///< UTC time of the poll (seconds)
  PrinterStatus printers[kMaxPrinters] = {};
  uint8_t printerCount = 0;
};

}  // namespace pocket
