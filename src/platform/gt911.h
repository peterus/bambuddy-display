#pragma once
// Goodix GT911 capacitive touch controller: register map and decoding of
// the point records (no I/O here, so the decoding is host-tested).
//
// Registers have 16-bit big-endian addresses (sent high byte first);
// multi-byte values inside the register file are little-endian. Section
// numbers refer to the GT911 Programming Guide (rev. 09).

#include <stdint.h>

#include "platform/touch.h"

namespace pocket {
namespace gt911 {

/// 7-bit I2C addresses; which one answers depends on the INT level during
/// reset.
constexpr uint8_t kAddress = 0x5D;
constexpr uint8_t kAltAddress = 0x14;

/// 4 ASCII bytes, "911\0".
constexpr uint16_t kRegProductId = 0x8140;
/// Config version (first byte of the config block).
constexpr uint16_t kRegConfig = 0x8047;
/// X / Y output resolution, little-endian uint16 each.
constexpr uint16_t kRegXMax = 0x8048;
constexpr uint16_t kRegYMax = 0x804A;
/// Module_Switch1: bits 1:0 = INT trigger (see wakeLevel()).
constexpr uint16_t kRegModuleSwitch1 = 0x804D;
/// Bit 7 = buffer ready, bits 3:0 = touch count. The host must write 0
/// after reading the points, else no new coordinates are reported.
constexpr uint16_t kRegStatus = 0x814E;
/// First point record (its track id; X low is 0x8150, as in Elecrow's
/// LovyanGFX Touch_GT911, which reads from 0x814E); records are kPointSize
/// bytes, back to back.
constexpr uint16_t kRegPoint1 = 0x814F;
/// Record: trackId, xL, xH, yL, yH, sizeL, sizeH, reserved.
constexpr uint8_t kPointSize = 8;
constexpr uint8_t kMaxPoints = 5;

constexpr uint8_t kStatusReady = 0x80;
constexpr uint8_t kStatusCountMask = 0x0F;


/// What a status register value reports.
enum class Report : uint8_t {
  None,      ///< no new report (buffer not ready)
  Released,  ///< ready, no touch point
  Touched,   ///< ready, 1..kMaxPoints points (the first one is used)
  Invalid,   ///< ready with an impossible count: a bad read, keep the last state
};

/// Decodes the status register (kRegStatus).
Report classify(uint8_t status);

/// One point record -> view coordinates: the controller's resolution
/// (cfgW x cfgH from kRegXMax/kRegYMax; 0 = same as the screen) is scaled
/// to width x height, clamped to the screen, then rotated by 180 degrees
/// if `flipped`.
TouchPoint mapPoint(const uint8_t rec[8], uint16_t cfgW, uint16_t cfgH, int16_t width,
                    int16_t height, bool flipped);

/// Level of the INT pin while a touch is being reported, for a level
/// wake-up from deep sleep. INT trigger (Module_Switch1 bits 1:0): 0 rising
/// edge -> 1, 1 falling edge -> 0, 2 low level -> 0, 3 high level -> 1.
uint8_t wakeLevel(uint8_t moduleSwitch1);

}  // namespace gt911
}  // namespace pocket
