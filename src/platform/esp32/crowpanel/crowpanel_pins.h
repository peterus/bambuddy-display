#pragma once
// Elecrow CrowPanel Advance 7.0" (DIS02170A, hardware V1.3-V1.5) and 5.0"
// (DIS02050A, V1.2/V1.3): pins and panel timings. docs/crowpanel.md has the
// sources: Elecrow's esp_lcd example for these versions
// (example/V1.3_and_V1.4_and_V1.5/PlatformIO/src/main.cpp of the 7" repo,
// identical in the 5" repo's V1.2_and_V1.3 folder) and the hardware driver
// guides next to the Eagle schematics (7" version1.5, 5" Version 1.3).

#include <stdint.h>

namespace pocket {
namespace crowpanel {

constexpr int kWidth = 800;
constexpr int kHeight = 480;

// --- Shared I2C bus: GT911 (0x5D), STC8H1K28 (0x30), BM8563 RTC (0x51),
// the I2C-OUT port (fuel gauge at 0x36). 4.7 kOhm pull-ups on the board.
constexpr uint8_t kI2cSda = 15;
constexpr uint8_t kI2cScl = 16;
constexpr uint32_t kI2cHz = 400000;  ///< GT911 baseline of the examples

/// GT911 INT (IO1_TP_INT): polled, not an interrupt; pulled low for 120 ms
/// in the touch recovery sequence; RTC GPIO, so it can wake from deep
/// sleep. The GT911's reset line belongs to the STC8.
constexpr uint8_t kTouchInt = 1;

// --- 16-bit RGB565 panel. Data lines in esp_lcd order D0..D15 = B0..B4,
// G0..G5, R0..R4 (the panel's B3..B7, G2..G7, R3..R7; the low colour bits
// are grounded on the FPC).
constexpr int8_t kRgbData[16] = {21, 47, 48, 45, 38,       // B
                                 9,  10, 11, 12, 13, 14,   // G
                                 7,  17, 18, 3,  46};      // R
constexpr int8_t kRgbPclk = 39;
constexpr int8_t kRgbHsync = 40;
constexpr int8_t kRgbVsync = 41;
constexpr int8_t kRgbDe = 42;

/// Pixel clock: 18 MHz on both sizes (Elecrow's esp_lcd example, identical
/// in the 7" and 5" repositories). -D POCKET_RGB_PCLK_HZ=... overrides it
/// for experiments.
#if defined(POCKET_RGB_PCLK_HZ)
constexpr uint32_t kRgbPclkHz = POCKET_RGB_PCLK_HZ;
#else
constexpr uint32_t kRgbPclkHz = 18000000;
#endif

// Porches and sync widths (PCLK periods / lines), the same on both panels;
// HSYNC and VSYNC active low, data clocked out on the falling PCLK edge,
// PCLK idles high.
constexpr uint16_t kHsyncPulse = 4;
constexpr uint16_t kHsyncBackPorch = 8;
constexpr uint16_t kHsyncFrontPorch = 8;
constexpr uint16_t kVsyncPulse = 4;
constexpr uint16_t kVsyncBackPorch = 8;
constexpr uint16_t kVsyncFrontPorch = 8;
#ifdef POCKET_RGB_PCLK_ACTIVE_NEG
constexpr bool kPclkActiveNeg = POCKET_RGB_PCLK_ACTIVE_NEG;
#else
constexpr bool kPclkActiveNeg = true;
#endif
constexpr bool kPclkIdleHigh = true;

/// Bounce buffer height in lines (two buffers in internal RAM, 2 x 32 KB):
/// the LCD DMA reads them instead of PSRAM, so PSRAM traffic from Wi-Fi,
/// LVGL or the CPU cannot starve the scan-out (the image drift these boards
/// are known for). Must divide kHeight.
constexpr int kBounceLines = 20;
static_assert(kHeight % kBounceLines == 0, "bounce buffers must tile the frame");

/// Name for logs and the info page.
#ifdef POCKET_CROWPANEL_5
constexpr const char* kBoardName = "CrowPanel Advance 5.0";
#else
constexpr const char* kBoardName = "CrowPanel Advance 7.0";
#endif

}  // namespace crowpanel
}  // namespace pocket
