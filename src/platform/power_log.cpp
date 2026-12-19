#include "platform/power_log.h"

#include <stdio.h>
#include <string.h>

#include "core/model.h"
#include "core/scheduler.h"
#include "platform/persist.h"
#include "platform/wifi_join.h"

namespace pocket {

namespace {

uint32_t slotCrc(const PowerLogSlot& s) { return crc32(&s, offsetof(PowerLogSlot, crc)); }

const char* outcomeName(uint8_t o) {
  switch (static_cast<PollOutcome>(o)) {
    case PollOutcome::Ok:
      return "ok";
    case PollOutcome::Unreachable:
      return "unreachable";
    case PollOutcome::Unauthorized:
      return "unauthorized";
    case PollOutcome::Error:
      return "error";
  }
  return "?";
}

}  // namespace

const char* powerEventTypeName(PowerEventType t) {
  switch (t) {
    case PowerEventType::Wake:
      return "wake";
    case PowerEventType::Sleep:
      return "sleep";
  }
  return "?";
}

bool PowerLog::usable() {
  if (errors_ >= kPowerLogMaxErrors) return false;
  const uint32_t sector = flash_.sectorSize();
  sectors_ = sector >= kPowerLogSlot && sector % kPowerLogSlot == 0 ? flash_.size() / sector : 0;
  if (sectors_ >= 2) return true;
  // No flash (chip did not initialise) or no ring: one error, so it shows
  // as a failure and not as an empty log.
  if (!unusableCounted_) {
    unusableCounted_ = true;
    ++errors_;
  }
  return false;
}

uint32_t PowerLog::slotsPerSector() const { return flash_.sectorSize() / kPowerLogSlot; }

uint32_t PowerLog::slotAddr(uint32_t index) const { return index * kPowerLogSlot; }

bool PowerLog::readSlot(uint32_t index, PowerLogSlot& out) {
  return flash_.read(slotAddr(index), &out, sizeof out) && out.magic == kPowerLogMagic &&
         out.crc == slotCrc(out);
}

bool PowerLog::slotErased(uint32_t index) {
  uint8_t buf[kPowerLogSlot];
  if (!flash_.read(slotAddr(index), buf, sizeof buf)) return false;
  for (uint8_t b : buf) {
    if (b != 0xFF) return false;
  }
  return true;
}

bool PowerLog::fail() {
  ++errors_;
  scanned_ = false;  // the flash may not be what we think any more
  return false;
}

bool PowerLog::open() {
  if (!usable()) return false;
  if (scanned_) return true;
  const uint32_t sps = slotsPerSector();
  // Newest sector: the highest sequence number in a first slot.
  bool found = false;
  uint32_t head = 0;
  PowerLogSlot slot;
  for (uint32_t s = 0; s < sectors_; ++s) {
    if (readSlot(s * sps, slot) && (!found || slot.seq > newestSeq_)) {
      found = true;
      head = s;
      newestSeq_ = slot.seq;
    }
  }
  empty_ = !found;
  if (empty_) {
    newestSeq_ = 0;
    next_ = 0;
    oldestSeq_ = 0;
    oldestEpoch_ = 0;
    scanned_ = true;
    return true;
  }
  // Inside it: the newest record; the next append goes after it.
  newestIndex_ = head * sps;
  for (uint32_t i = 1; i < sps; ++i) {
    const uint32_t index = head * sps + i;
    if (readSlot(index, slot)) {
      if (slot.seq > newestSeq_) {
        newestSeq_ = slot.seq;
        newestIndex_ = index;
      }
    } else if (slotErased(index)) {
      break;  // slots fill in order: the rest is erased too
    }
  }
  // The sector after it may be the real newest one with a corrupt first
  // slot: then its second slot carries a higher sequence number. Continue
  // there instead of erasing it (and reusing sequence numbers).
  const uint32_t after = ((head + 1) % sectors_) * sps;
  if (readSlot(after + 1, slot) && slot.seq > newestSeq_) {
    newestSeq_ = slot.seq;
    newestIndex_ = after + 1;
    for (uint32_t i = 2; i < sps; ++i) {
      const uint32_t index = after + i;
      if (readSlot(index, slot)) {
        if (slot.seq > newestSeq_) {
          newestSeq_ = slot.seq;
          newestIndex_ = index;
        }
      } else if (slotErased(index)) {
        break;
      }
    }
  }
  next_ = (newestIndex_ + 1) % (sectors_ * sps);
  findOldest();
  scanned_ = true;
  return true;
}

void PowerLog::findOldest() {
  const uint32_t sps = slotsPerSector();
  const uint32_t head = newestIndex_ / sps;
  PowerLogSlot slot;
  for (uint32_t k = 1; k <= sectors_; ++k) {
    const uint32_t s = (head + k) % sectors_;
    if (readSlot(s * sps, slot)) {
      oldestSeq_ = slot.seq;
      oldestEpoch_ = slot.event.epoch;
      return;
    }
  }
  oldestSeq_ = newestSeq_;
  oldestEpoch_ = 0;
}

bool PowerLog::append(const PowerEvent& e) {
  if (!open()) return false;
  const uint32_t sps = slotsPerSector();
  const uint32_t total = sectors_ * sps;
  uint32_t index = next_;
  // A slot left behind by a torn write (or foreign data): use the next
  // erased one of the sector, else start the next sector.
  while (index % sps != 0 && !slotErased(index)) index = (index + 1) % total;
  const bool erased = index % sps == 0;
  if (erased && !flash_.eraseSector(slotAddr(index))) return fail();

  PowerLogSlot slot;
  slot.magic = kPowerLogMagic;
  slot.seq = newestSeq_ + 1;
  slot.event = e;
  slot.crc = slotCrc(slot);
  if (!flash_.program(slotAddr(index), &slot, sizeof slot)) return fail();
  newestSeq_ = slot.seq;
  newestIndex_ = index;
  next_ = (index + 1) % total;
  if (empty_) {
    empty_ = false;
    oldestSeq_ = slot.seq;
    oldestEpoch_ = e.epoch;
  } else if (erased) {
    findOldest();  // the erase dropped the oldest sector
  }
  return true;
}

bool PowerLog::newest(PowerEvent& out) {
  if (!open() || empty_) return false;
  PowerLogSlot slot;
  if (!readSlot(newestIndex_, slot)) return false;
  out = slot.event;
  return true;
}

PowerLogSummary PowerLog::summary() {
  PowerLogSummary s;
  if (!open() || empty_) return s;
  s.count = newestSeq_ - oldestSeq_ + 1;
  s.oldestEpoch = oldestEpoch_;
  s.newestSeq = newestSeq_;
  return s;
}

bool PowerLog::clear() {
  if (!usable()) return false;
  for (uint32_t s = 0; s < sectors_; ++s) {
    if (!flash_.eraseSector(s * flash_.sectorSize())) return fail();
  }
  scanned_ = false;
  return true;
}

PowerLog::Cursor PowerLog::begin() {
  Cursor c;
  if (!open() || empty_) return c;
  const uint32_t sps = slotsPerSector();
  c.total = sectors_ * sps;
  c.sector = (newestIndex_ / sps + 1) % sectors_;
  return c;
}

bool PowerLog::next(Cursor& c, uint32_t maxSlots, uint32_t& seq, PowerEvent& out) {
  if (!usable()) {
    c.index = c.total;
    return false;
  }
  const uint32_t sps = slotsPerSector();
  for (uint32_t n = 0; n < maxSlots && !c.done(); ++n) {
    const uint32_t s = (c.sector + c.index / sps) % sectors_;
    const uint32_t index = s * sps + c.index % sps;
    PowerLogSlot slot;
    const bool ok = flash_.read(slotAddr(index), &slot, sizeof slot);
    ++c.index;
    if (ok && slot.magic == kPowerLogMagic && slot.crc == slotCrc(slot)) {
      if (slot.seq <= c.lastSeq) continue;  // written again during the walk
      c.lastSeq = slot.seq;
      seq = slot.seq;
      out = slot.event;
      return true;
    }
    // An erased slot ends its sector (slots fill in order).
    if (ok && slot.magic == 0xFFFFFFFFu && slot.seq == 0xFFFFFFFFu && c.index % sps != 0) {
      c.index += sps - c.index % sps;
    }
  }
  return false;
}

const char* powerLogCsvHeader() {
  return "seq,type,epoch,cause,battery,bat_pct,bat_mv,bat_mah,avg_ma,stby_ma,charging,mains,"
         "interactive,motion_armed,motion_streak,awake_ms,wifi_ms,wifi_path,wifi_tries,"
         "wifi_result,outcome,sleep_s,wakes,motion_wakes,watchdog,log_err";
}

int formatPowerLogCsv(uint32_t seq, const PowerEvent& e, char* buf, size_t size) {
  const bool sleep = e.type == static_cast<uint8_t>(PowerEventType::Sleep);
  const char* cause = sleep ? wakeReasonName(static_cast<WakeReason>(e.cause))
                            : wakeCauseName(static_cast<WakeCause>(e.cause));
  // Sleep-only columns stay empty on wake rows.
  char sleepCols[96] = ",,,,,,";
  if (sleep) {
    snprintf(sleepCols, sizeof sleepCols, "%lu,%lu,%s,%u,%s,%s,%lu",
             static_cast<unsigned long>(e.awakeMs), static_cast<unsigned long>(e.wifiJoinMs),
             wifiJoinPathName(static_cast<WifiJoinPath>(e.wifiPath)),
             static_cast<unsigned>(e.wifiAttempts),
             wifiResultName(static_cast<WifiResult>(e.wifiResult)), outcomeName(e.outcome),
             static_cast<unsigned long>(e.sleepSec));
  }
  const auto flag = [&e](uint8_t f) { return (e.flags & f) != 0 ? 1 : 0; };
  const int n =
      snprintf(buf, size, "%lu,%s,%lu,%s,%d,%u,%u,%u,%d,%d,%d,%d,%d,%d,%u,%s,%lu,%lu,%lu,%lu",
               static_cast<unsigned long>(seq),
               powerEventTypeName(static_cast<PowerEventType>(e.type)),
               static_cast<unsigned long>(e.epoch), cause, flag(kPowerFlagBattery),
               static_cast<unsigned>(e.batPercent), static_cast<unsigned>(e.batMv),
               static_cast<unsigned>(e.batMah), static_cast<int>(e.avgMa),
               static_cast<int>(e.standbyMa), flag(kPowerFlagCharging), flag(kPowerFlagMains),
               flag(kPowerFlagInteractive), flag(kPowerFlagMotionArmed),
               static_cast<unsigned>(e.motionStreak), sleepCols,
               static_cast<unsigned long>(e.wakes), static_cast<unsigned long>(e.motionWakes),
               static_cast<unsigned long>(e.watchdogResets),
               static_cast<unsigned long>(e.logErrors));
  return n;
}

int32_t sleepDrainMilliMahPerHour(const PowerEvent& sleep, const PowerEvent& wake) {
  if (sleep.type != static_cast<uint8_t>(PowerEventType::Sleep) ||
      wake.type != static_cast<uint8_t>(PowerEventType::Wake)) {
    return -1;
  }
  // On the cable (mains mode, or current flowing in) the gauge's charge
  // says nothing about the sleep's consumption.
  const uint8_t external = kPowerFlagCharging | kPowerFlagMains;
  if ((sleep.flags & external) != 0 || (wake.flags & external) != 0) return -1;
  if (sleep.epoch == 0 || wake.epoch <= sleep.epoch || sleep.batMah == 0 || wake.batMah == 0 ||
      wake.batMah > sleep.batMah) {
    return -1;
  }
  const int64_t mah = sleep.batMah - wake.batMah;
  const int64_t sec = wake.epoch - sleep.epoch;
  return static_cast<int32_t>(mah * 3600 * 1000 / sec);
}

}  // namespace pocket
