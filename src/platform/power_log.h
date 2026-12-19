#pragma once
// Power log: an append-only ring of small fixed-size records on NOR flash
// (QSPI region flash_map::kPowerLog), so the battery drain of a device in
// the field can be read out afterwards (docs/power.md, "Power log").
//
// The app writes one record when a wake starts (Wake) and one right before
// it sleeps (Sleep); `powerlog` on the USB serial port dumps them as CSV
// (app/power_log_dump.h) and tools/powerlog_analyze.py summarises a dump.
//
// Layout: the region is a ring of 4 KB sectors, each a sequence of 64-byte
// slots: [magic][seq][PowerEvent][crc]. A sector is erased right before its
// first slot is written ("erase ahead"), so the ring always holds the
// newest records and every slot of the sector being written is erased or
// holds a record. A record is written with a single page program; a torn
// one fails its CRC and is skipped (the next append moves on to an erased
// slot). Sectors fill in order, so reading from the sector after the newest
// one onwards yields the records oldest first.
//
// Failures never propagate beyond a `false`: the caller (the wake) goes on.
// After kPowerLogMaxErrors failed operations the log stops touching the
// flash until the next boot.

#include <stddef.h>
#include <stdint.h>

#include "platform/platform.h"

namespace pocket {

enum class PowerEventType : uint8_t { Wake = 1, Sleep = 2 };

const char* powerEventTypeName(PowerEventType t);

/// PowerEvent::flags
constexpr uint8_t kPowerFlagBattery = 0x01;      ///< fuel gauge answered
constexpr uint8_t kPowerFlagCharging = 0x02;     ///< current flowing in
constexpr uint8_t kPowerFlagMains = 0x04;        ///< mains mode active
constexpr uint8_t kPowerFlagInteractive = 0x08;  ///< display-on wake
constexpr uint8_t kPowerFlagMotionArmed = 0x10;  ///< Sleep: wake by motion armed

/// One logged event. Plain little-endian layout (MCU and host alike); the
/// fields a type does not use are 0.
struct PowerEvent {
  uint8_t type = 0;          ///< PowerEventType
  uint8_t cause = 0;         ///< Wake: WakeCause; Sleep: WakeReason of the planned wake
  uint8_t batPercent = 0;
  uint8_t motionStreak = 0;
  uint8_t flags = 0;         ///< kPowerFlag*
  uint8_t wifiPath = 0;      ///< Sleep: WifiJoinPath of the last join
  uint8_t wifiAttempts = 0;  ///< Sleep
  uint8_t wifiResult = 0;    ///< Sleep: WifiResult
  uint8_t outcome = 0;       ///< Sleep: PollOutcome of the last poll
  uint8_t reserved[3] = {};
  uint16_t batMv = 0;
  uint16_t batMah = 0;       ///< fuel gauge RemainingCapacity (0 = unknown)
  int16_t avgMa = 0;         ///< fuel gauge AverageCurrent (< 0 discharging)
  int16_t standbyMa = 0;     ///< fuel gauge StandbyCurrent
  uint32_t epoch = 0;        ///< UTC seconds, 0 = clock unknown
  uint32_t awakeMs = 0;      ///< Sleep: time awake in this wake
  uint32_t wifiJoinMs = 0;   ///< Sleep: duration of the last join
  uint32_t sleepSec = 0;     ///< Sleep: planned sleep (real seconds)
  uint32_t wakes = 0;        ///< DeviceCounters at the time of the event
  uint32_t motionWakes = 0;
  uint32_t watchdogResets = 0;
  uint32_t logErrors = 0;    ///< failed power log operations since boot
};

static_assert(sizeof(PowerEvent) == 52, "PowerEvent layout changed: bump kPowerLogMagic");

/// Bump when the PowerEvent layout changes: old records then read as absent.
constexpr uint32_t kPowerLogMagic = 0x31474C50;  // "PLG1"
constexpr uint32_t kPowerLogSlot = 64;
constexpr uint32_t kPowerLogMaxErrors = 4;

/// A record as stored in one slot.
struct PowerLogSlot {
  uint32_t magic = 0;
  uint32_t seq = 0;
  PowerEvent event;
  uint32_t crc = 0;  ///< CRC-32 of the fields above
};

static_assert(sizeof(PowerLogSlot) == kPowerLogSlot, "a power log record is one 64-byte slot");

struct PowerLogSummary {
  uint32_t count = 0;        ///< records from the oldest to the newest (incl. torn ones)
  uint32_t oldestEpoch = 0;  ///< 0 = none / clock was unknown
  uint32_t newestSeq = 0;    ///< 0 = empty
};

class PowerLog {
 public:
  /// The log owns all of `flash` (whole sectors, >= 2, sector a multiple of
  /// kPowerLogSlot). The flash is not touched before the first call.
  explicit PowerLog(INorFlash& flash) : flash_(flash) {}

  /// Appends one record. False (and errors() + 1) if the flash failed.
  bool append(const PowerEvent& e);
  /// The newest record; false if the log is empty or unreadable.
  bool newest(PowerEvent& out);
  PowerLogSummary summary();
  /// Erases the whole log.
  bool clear();
  /// Failed flash operations since construction (= since boot).
  uint32_t errors() const { return errors_; }

  /// Oldest-first iteration in bounded steps (serial dump).
  struct Cursor {
    uint32_t index = 0;    ///< slots visited so far
    uint32_t total = 0;    ///< slots in the ring (0 = nothing to read)
    uint32_t sector = 0;   ///< first sector of the walk
    uint32_t lastSeq = 0;  ///< newest seq returned (later ones only)
    bool done() const { return index >= total; }
  };
  Cursor begin();
  /// Visits slots from `c` until a valid record is found (true, `seq` and
  /// `out` set) or `maxSlots` slots were visited or the walk ended (false).
  bool next(Cursor& c, uint32_t maxSlots, uint32_t& seq, PowerEvent& out);

 private:
  bool usable();
  bool open();
  uint32_t slotsPerSector() const;
  uint32_t slotAddr(uint32_t index) const;
  /// Reads and validates the slot; false if erased, torn or unreadable.
  bool readSlot(uint32_t index, PowerLogSlot& out);
  bool slotErased(uint32_t index);
  /// The oldest record: slot 0 of the first sector after the newest one
  /// (in ring order) that holds a valid one.
  void findOldest();
  bool fail();

  INorFlash& flash_;
  bool scanned_ = false;
  bool empty_ = true;
  uint32_t sectors_ = 0;
  uint32_t next_ = 0;      ///< slot index of the next append
  uint32_t newestSeq_ = 0;
  uint32_t newestIndex_ = 0;
  uint32_t oldestSeq_ = 0;
  uint32_t oldestEpoch_ = 0;
  uint32_t errors_ = 0;
  bool unusableCounted_ = false;
};

/// CSV of the dump: header and one row (no line end). Returns the length
/// written (truncated to `size` - 1), like snprintf.
const char* powerLogCsvHeader();
int formatPowerLogCsv(uint32_t seq, const PowerEvent& e, char* buf, size_t size);

/// Battery drain of a sleep from its Sleep record to the following Wake
/// record, in milli-mAh per hour; -1 if not computable (unknown clock or
/// charge, charge rose, either record charging or on mains).
int32_t sleepDrainMilliMahPerHour(const PowerEvent& sleep, const PowerEvent& wake);

}  // namespace pocket
