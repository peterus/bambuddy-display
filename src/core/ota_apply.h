#pragma once
// Copies a verified, staged firmware image into the application flash
// (docs/ota.md, "Apply"). Header-only and hardware independent:
//
//   - on the device it is instantiated inside the RAM routine of
//     platform/wio/wio_ota.cpp with a port of inline register accessors, so
//     no instruction is fetched from the flash being rewritten; everything
//     here is therefore always_inline, calls no library function and uses
//     no tables;
//   - on the host it runs against a simulated NOR flash (test_ota).
//
// Port (all offsets relative to the start of the image / app region):
//   void eraseBlock(uint32_t off)               erase kBlock bytes
//   void writeQuad(uint32_t off, const uint32_t q[4])  program 16 bytes
//   uint32_t flashWord(uint32_t off)            read back the app flash
//   uint32_t sourceWord(uint32_t off)           read the staged image
//   void feed()                                 feed the watchdog
//
// Order (power-loss behaviour):
//   1. erase block 0: the vector table is gone, so a reset from here on
//      leaves the UF2 bootloader in charge (it starts no app whose reset
//      vector is 0xFFFFFFFF) instead of jumping into a half-written image;
//   2. blocks 1..n-1: erase, write, verify; up to `attempts` tries each;
//   3. block 0 last, its first quad word (stack pointer + reset vector)
//      last of all, then verify.
// A block that still differs after `attempts` tries ends the copy with
// block 0 erased (bootloader stays active: recovery over USB).

#include <stdint.h>

#if defined(__GNUC__)
#define POCKET_OTA_INLINE inline __attribute__((always_inline))
#else
#define POCKET_OTA_INLINE inline
#endif

namespace pocket {

enum class ApplyResult : uint8_t {
  Ok = 0,
  BadSize,      ///< 0 or larger than the app region: nothing touched
  BlockFailed,  ///< a block did not verify; block 0 left erased
};

namespace ota_apply_detail {

constexpr uint32_t kQuad = 16;

/// Image word at `off`, bytes past `size` read as erased (0xFF).
template <class Port>
POCKET_OTA_INLINE uint32_t imageWord(Port& port, uint32_t off, uint32_t size) {
  if (off >= size) return 0xFFFFFFFFu;
  uint32_t w = port.sourceWord(off);
  const uint32_t valid = size - off;
  if (valid < 4) w |= 0xFFFFFFFFu << (valid * 8);  // little endian: high bytes are past the end
  return w;
}

template <class Port>
POCKET_OTA_INLINE void writeQuadAt(Port& port, uint32_t off, uint32_t size) {
  uint32_t q[4];
  q[0] = imageWord(port, off, size);
  q[1] = imageWord(port, off + 4, size);
  q[2] = imageWord(port, off + 8, size);
  q[3] = imageWord(port, off + 12, size);
  port.writeQuad(off, q);
}

/// Erases, writes and verifies one block; `vectorLast`: the first quad word
/// is programmed after all others. True once a pass verifies.
template <uint32_t kBlock, class Port>
POCKET_OTA_INLINE bool writeBlock(Port& port, uint32_t start, uint32_t size, uint8_t attempts,
                                  bool vectorLast) {
  uint32_t end = start + kBlock;
  if (end > size) end = (size + kQuad - 1) & ~(kQuad - 1);  // whole quad words
  for (uint8_t attempt = 0; attempt < attempts; ++attempt) {
    port.eraseBlock(start);
    port.feed();
    for (uint32_t off = vectorLast ? start + kQuad : start; off < end; off += kQuad) {
      writeQuadAt(port, off, size);
    }
    if (vectorLast) writeQuadAt(port, start, size);
    port.feed();
    bool same = true;
    for (uint32_t off = start; off < end; off += 4) {
      if (port.flashWord(off) != imageWord(port, off, size)) {
        same = false;
        break;
      }
    }
    if (same) return true;
  }
  return false;
}

}  // namespace ota_apply_detail

/// Copies `size` bytes from the port's source to its flash (see above).
/// `maxSize`: size of the app region (a multiple of kBlock).
template <uint32_t kBlock, class Port>
POCKET_OTA_INLINE ApplyResult applyImage(Port& port, uint32_t size, uint32_t maxSize,
                                         uint8_t attempts) {
  static_assert(kBlock >= ota_apply_detail::kQuad && (kBlock & (kBlock - 1)) == 0,
                "block size must be a power of two");
  if (size == 0 || size > maxSize || attempts == 0) return ApplyResult::BadSize;
  port.eraseBlock(0);  // vector table first: from here a reset ends in the bootloader
  port.feed();
  for (uint32_t start = kBlock; start < size; start += kBlock) {
    if (!ota_apply_detail::writeBlock<kBlock>(port, start, size, attempts, false)) {
      port.eraseBlock(0);  // stays erased (it already is; keeps the rule explicit)
      return ApplyResult::BlockFailed;
    }
  }
  if (!ota_apply_detail::writeBlock<kBlock>(port, 0, size, attempts, true)) {
    port.eraseBlock(0);
    return ApplyResult::BlockFailed;
  }
  return ApplyResult::Ok;
}

}  // namespace pocket
