#include "platform/flash_log.h"

#include <stddef.h>
#include <string.h>

namespace pocket {

namespace {

uint32_t headerCrc(const FlashSlotHeader& h) { return crc32(&h, offsetof(FlashSlotHeader, crc)); }

}  // namespace

bool FlashLog::geometryOk() {
  const uint32_t sector = flash_.sectorSize();
  if (sectors_ < 2 || sector == 0 || slotSize_ <= sizeof(FlashSlotHeader)) return false;
  if (slotSize_ > sector) return false;
  const uint32_t size = flash_.size();
  base_ = static_cast<uint32_t>(first_) * sector;
  return base_ <= size && static_cast<uint64_t>(sectors_) * sector <= size - base_;
}

uint32_t FlashLog::slotsPerSector() { return flash_.sectorSize() / slotSize_; }

uint32_t FlashLog::slotAddr(uint32_t index) {
  const uint32_t sps = slotsPerSector();
  return base_ + (index / sps) * flash_.sectorSize() + (index % sps) * slotSize_;
}

bool FlashLog::slotErased(uint32_t addr) {
  uint8_t buf[32];
  for (uint32_t off = 0; off < slotSize_; off += sizeof buf) {
    const uint32_t n = slotSize_ - off < sizeof buf ? slotSize_ - off : sizeof buf;
    if (!flash_.read(addr + off, buf, n)) return false;
    for (uint32_t i = 0; i < n; ++i) {
      if (buf[i] != 0xFF) return false;
    }
  }
  return true;
}

void FlashLog::scan() {
  scanned_ = true;
  haveNewest_ = false;
  const uint32_t total = sectors_ * slotsPerSector();
  for (uint32_t i = 0; i < total; ++i) {
    const uint32_t addr = slotAddr(i);
    FlashSlotHeader h;
    if (!flash_.read(addr, &h, sizeof h)) continue;
    if (h.magic != kFlashSlotMagic || h.size > slotSize_ - sizeof h) continue;
    uint32_t crc = headerCrc(h);
    uint8_t buf[32];
    bool ok = true;
    for (uint32_t off = 0; off < h.size && ok; off += sizeof buf) {
      const uint32_t n = h.size - off < sizeof buf ? h.size - off : sizeof buf;
      ok = flash_.read(addr + sizeof h + off, buf, n);
      crc = crc32(buf, n, crc);
    }
    if (!ok || crc != h.crc) continue;
    if (!haveNewest_ || h.seq > newest_.seq) {
      haveNewest_ = true;
      newest_ = h;
      newestIndex_ = i;
    }
  }
}

LoadResult FlashLog::load(uint16_t version, void* payload, size_t size) {
  if (!geometryOk()) return LoadResult::StoreError;
  if (!scanned_) scan();
  if (!haveNewest_) return LoadResult::Empty;
  if (newest_.version != version) return LoadResult::BadVersion;
  if (newest_.size != size) return LoadResult::BadSize;
  if (!flash_.read(slotAddr(newestIndex_) + sizeof(FlashSlotHeader), payload, size)) {
    return LoadResult::StoreError;
  }
  // Re-check: the flash may have changed since the scan.
  if (crc32(payload, size, headerCrc(newest_)) != newest_.crc) return LoadResult::BadCrc;
  return LoadResult::Ok;
}

bool FlashLog::save(uint16_t version, const void* payload, size_t size) {
  if (!geometryOk() || size > slotSize_ - sizeof(FlashSlotHeader)) return false;
  if (!scanned_) scan();
  const uint32_t sps = slotsPerSector();
  const uint32_t total = sectors_ * sps;
  uint32_t index = haveNewest_ ? (newestIndex_ + 1) % total : 0;
  bool needErase = index % sps == 0;
  if (!needErase && !slotErased(slotAddr(index))) {
    // A torn earlier save (or foreign data): continue in the next sector,
    // never in the one holding the current record.
    index = ((index / sps + 1) % sectors_) * sps;
    needErase = true;
  }
  if (needErase) {
    ++erases_;
    if (!flash_.eraseSector(slotAddr(index))) {
      scanned_ = false;
      return false;
    }
  }

  FlashSlotHeader h;
  h.magic = kFlashSlotMagic;
  h.version = version;
  h.size = static_cast<uint16_t>(size);
  h.seq = haveNewest_ ? newest_.seq + 1 : 1;
  h.crc = crc32(payload, size, headerCrc(h));
  const uint32_t addr = slotAddr(index);
  // Payload first, header last: a slot whose header is incomplete never
  // validates, whatever the payload bytes are.
  if (!flash_.program(addr + sizeof h, payload, size) || !flash_.program(addr, &h, sizeof h)) {
    scanned_ = false;  // rescan before the next save: the slot is not erased any more
    return false;
  }
  haveNewest_ = true;
  newest_ = h;
  newestIndex_ = index;
  return true;
}

bool FlashLog::erase() {
  if (!geometryOk()) return false;
  bool ok = true;
  for (uint8_t s = 0; s < sectors_; ++s) {
    ++erases_;
    ok = flash_.eraseSector(base_ + s * flash_.sectorSize()) && ok;
  }
  scanned_ = false;
  return ok;
}

// --- MemoryNorFlash -------------------------------------------------------------

bool MemoryNorFlash::read(uint32_t addr, void* dst, size_t n) {
  if (addr > size_ || n > size_ - addr) return false;
  memcpy(dst, block_ + addr, n);
  return true;
}

bool MemoryNorFlash::program(uint32_t addr, const void* src, size_t n) {
  ++programCalls;
  if (dead_ || addr > size_ || n > size_ - addr) return false;
  ++programs;
  const uint8_t* s = static_cast<const uint8_t*>(src);
  size_t count = n;
  const bool fail = failAtProgram != 0 && programs == failAtProgram;
  if (fail) count = n / 2;
  for (size_t i = 0; i < count; ++i) block_[addr + i] &= s[i];  // NOR: clear bits only
  if (fail) dead_ = true;
  return !fail;
}

bool MemoryNorFlash::eraseSector(uint32_t addr) {
  ++eraseCalls;
  if (dead_ || sector_ == 0 || addr % sector_ != 0 || addr >= size_) return false;
  ++erases;
  memset(block_ + addr, 0xFF, sector_);
  return true;
}

}  // namespace pocket
