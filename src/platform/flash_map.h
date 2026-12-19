#pragma once
// Flash map of the Wio Terminal (historical; the firmware is Zephyr-only now).
//
// Internal flash (ATSAMD51P19): UF2 bootloader in the first 16 KB, the
// application from 0x4000 to the end. Erase unit: 8 KB block.
// QSPI flash (W25Q32, 4 MB): the OTA staging region, the power log
// (platform/power_log.h) right after it and, at the very end, the
// settings / learned-values store (platform/flash_log.h). Erase unit:
// 4 KB sector.
//
// Plain constants, so the host tests check the same values the firmware
// uses; the static_asserts below fail the build on an overlapping or
// misaligned change.

#include <stdint.h>

namespace pocket {
namespace flash_map {

struct Range {
  uint32_t start;
  uint32_t size;
  constexpr uint32_t end() const { return start + size; }  ///< exclusive
};

/// True if the two ranges share at least one byte (empty ranges never do).
constexpr bool overlaps(Range a, Range b) {
  return a.size != 0 && b.size != 0 && a.start < b.end() && b.start < a.end();
}
/// True if `inner` lies completely inside `outer`.
constexpr bool contains(Range outer, Range inner) {
  return inner.start >= outer.start && inner.size <= outer.size &&
         inner.start - outer.start <= outer.size - inner.size;
}
constexpr bool aligned(Range r, uint32_t unit) {
  return unit != 0 && r.start % unit == 0 && r.size % unit == 0;
}

// --- Internal flash -------------------------------------------------------------

constexpr Range kInternal{0x00000000u, 512u * 1024u};
constexpr uint32_t kInternalBlock = 8u * 1024u;  ///< NVMCTRL erase block
constexpr uint32_t kInternalPage = 512u;         ///< NVMCTRL page
constexpr Range kBootloader{0x00000000u, 16u * 1024u};
constexpr Range kApp{0x00004000u, 512u * 1024u - 16u * 1024u};
/// Largest firmware image an update may carry (= the app region).
constexpr uint32_t kMaxImageSize = kApp.size;

// --- QSPI flash -----------------------------------------------------------------

constexpr Range kQspi{0x000000u, 4u * 1024u * 1024u};
constexpr uint32_t kQspiSector = 4u * 1024u;
/// Settings + learned values: the last 64 KB (unchanged since the settings
/// were introduced; moving it would lose the stored settings).
constexpr Range kSettings{0x3F0000u, 64u * 1024u};
/// OTA staging: the downloaded image starts at offset 0.
constexpr Range kOtaStage{0x300000u, 512u * 1024u};
/// Power log (wake / sleep records for battery diagnostics): the gap
/// between the OTA staging region and the settings store.
constexpr Range kPowerLog{0x380000u, 448u * 1024u};

// --- Invariants -------------------------------------------------------------------

static_assert(kApp.start == kBootloader.end(), "app must start right after the bootloader");
static_assert(contains(kInternal, kApp) && contains(kInternal, kBootloader), "outside the MCU flash");
static_assert(!overlaps(kApp, kBootloader), "the app region must never cover the bootloader");
static_assert(aligned(kApp, kInternalBlock), "app region must be whole erase blocks");
static_assert(contains(kQspi, kSettings) && contains(kQspi, kOtaStage), "outside the QSPI chip");
static_assert(!overlaps(kSettings, kOtaStage), "OTA staging overlaps the settings store");
static_assert(aligned(kSettings, kQspiSector) && aligned(kOtaStage, kQspiSector),
              "QSPI regions must be whole sectors");
static_assert(kSettings.end() == kQspi.end(), "settings store is the last 64 KB of the chip");
static_assert(contains(kQspi, kPowerLog), "power log outside the QSPI chip");
static_assert(!overlaps(kPowerLog, kOtaStage) && !overlaps(kPowerLog, kSettings),
              "the power log overlaps the OTA staging region or the settings store");
static_assert(aligned(kPowerLog, kQspiSector), "the power log must be whole sectors");
static_assert(kOtaStage.size >= kMaxImageSize, "staging region too small for the largest app");

}  // namespace flash_map
}  // namespace pocket
