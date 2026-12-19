#pragma once
// Power-loss safe, wear-spreading record store on NOR flash (INorFlash).
//
// Used for what must survive a power loss and reflashing (settings, learned
// values); the per-wake state stays in backup RAM (platform/persist.h).
//
// Layout: the store owns `sectorCount` (>= 2) consecutive sectors starting at
// sector `firstSector` of the flash region. Each sector is a sequence of fixed-size slots; a save programs the
// next erased slot:
//
//   slot = [FlashSlotHeader: magic, version, size, seq, crc][payload][0xFF…]
//
// The record with the highest sequence number whose magic, version, size and
// CRC-32 (over header fields + payload) match is the current one. A save
// never touches the slot holding the current record: when the active sector
// is full, the next sector (in ring order) is erased and written instead, so
// a reset or power loss at any point leaves either the old or the new record
// readable. The ring of sectors spreads the erases evenly: a sector is
// erased once per (slots per sector) saves.
//
// A record with another version or size counts as absent (load() returns
// BadVersion / BadSize); the caller then uses defaults and the next save
// starts a new sequence on top.

#include <stddef.h>
#include <stdint.h>

#include <type_traits>

#include "platform/persist.h"
#include "platform/platform.h"

namespace pocket {

struct FlashSlotHeader {
  uint32_t magic = 0;
  uint16_t version = 0;
  uint16_t size = 0;
  uint32_t seq = 0;
  uint32_t crc = 0;  ///< CRC-32 of the fields above + payload
};

constexpr uint32_t kFlashSlotMagic = 0x464B5450;  // "PTKF"

class FlashLog {
 public:
  /// `slotSize` must hold header + the largest payload. An invalid geometry
  /// (or a flash of size 0) makes every call fail. The flash is not touched
  /// before the first load() / save() / erase().
  FlashLog(INorFlash& flash, uint8_t firstSector, uint8_t sectorCount, uint16_t slotSize)
      : flash_(flash), first_(firstSector), sectors_(sectorCount), slotSize_(slotSize) {}

  /// Finds the newest valid record. On anything but Ok `payload` is left
  /// untouched by the caller's template (see loadValue()).
  LoadResult load(uint16_t version, void* payload, size_t size);
  bool save(uint16_t version, const void* payload, size_t size);
  /// Erases all sectors of the store (factory reset).
  bool erase();

  template <typename T>
  LoadResult loadValue(uint16_t version, T& value) {
    static_assert(std::is_trivially_copyable<T>::value, "stored types must be trivially copyable");
    T tmp;
    const LoadResult r = load(version, &tmp, sizeof tmp);
    if (r == LoadResult::Ok) value = tmp;
    return r;
  }
  template <typename T>
  bool saveValue(uint16_t version, const T& value) {
    static_assert(std::is_trivially_copyable<T>::value, "stored types must be trivially copyable");
    return save(version, &value, sizeof value);
  }

  /// Sector erases done by this object (tests, diagnostics).
  uint32_t erases() const { return erases_; }

 private:
  bool geometryOk();
  uint32_t slotsPerSector();
  uint32_t slotAddr(uint32_t index);  ///< index over all slots of the store
  /// Scans every slot: the newest valid header (any version) and the first
  /// erased slot after it.
  void scan();
  bool slotErased(uint32_t addr);

  INorFlash& flash_;
  uint8_t first_;
  uint32_t base_ = 0;  ///< byte address of the first sector (set by geometryOk())
  uint8_t sectors_;
  uint16_t slotSize_;
  bool scanned_ = false;
  bool haveNewest_ = false;
  uint32_t newestIndex_ = 0;
  FlashSlotHeader newest_;
  uint32_t erases_ = 0;
};

/// INorFlash over RAM with NOR semantics (programming can only clear bits),
/// for host tests. Counts operations and can fail after N programs to
/// simulate a power loss in the middle of a save.
class MemoryNorFlash : public INorFlash {
 public:
  MemoryNorFlash(uint8_t* block, uint32_t size, uint32_t sector)
      : block_(block), size_(size), sector_(sector) {
    for (uint32_t i = 0; i < size; ++i) block_[i] = 0xFF;
  }
  uint32_t size() override { return size_; }
  uint32_t sectorSize() override { return sector_; }
  bool read(uint32_t addr, void* dst, size_t n) override;
  bool program(uint32_t addr, const void* src, size_t n) override;
  bool eraseSector(uint32_t addr) override;

  uint32_t programs = 0;
  uint32_t erases = 0;
  /// Every call, also failed ones (programs / erases count successful
  /// work only).
  uint32_t programCalls = 0;
  uint32_t eraseCalls = 0;
  /// > 0: the program call with this number (1-based) writes only half its
  /// bytes and fails, and every later program/erase fails ("power loss").
  uint32_t failAtProgram = 0;
  /// Ends a simulated failure ("power back").
  void revive() {
    dead_ = false;
    failAtProgram = 0;
  }

 private:
  bool dead_ = false;
  uint8_t* block_;
  uint32_t size_;
  uint32_t sector_;
};

}  // namespace pocket
