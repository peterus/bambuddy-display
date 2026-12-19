#pragma once
// Board-control MCU of the Elecrow CrowPanel Advance (7" V1.3+, 5" V1.2+):
// an STC8H1K28 on I2C that drives the backlight, the buzzer, the speaker
// amplifier and the touch controller's reset. Every command is a single
// byte written without a register address (no I/O here, so the command
// sequences are host-tested).
//
// Sources: Elecrow wiki "CrowPanel Advance" (I2C command table) and the
// board's Arduino examples. 0 is the brightest backlight level, 244 the
// dimmest one that is still on.

#include <stddef.h>
#include <stdint.h>

namespace pocket {
namespace stc8 {

/// 7-bit I2C address.
constexpr uint8_t kAddress = 0x30;

constexpr uint8_t kBacklightBrightest = 0;
constexpr uint8_t kBacklightDimmest = 244;
constexpr uint8_t kBacklightOff = 245;
constexpr uint8_t kBuzzerOn = 246;
constexpr uint8_t kBuzzerOff = 247;
constexpr uint8_t kSpeakerOn = 248;
constexpr uint8_t kSpeakerOff = 249;
/// Pulses the touch controller's reset (GT911 recovery).
constexpr uint8_t kTouchRecover = 250;

/// Backlight command for `percent` brightness (clamped to 1..100):
/// 100 -> 0, 1 -> 244, linear (rounded) in between, strictly monotonic.
uint8_t backlightLevel(uint8_t percent);

/// Commands, in order, that take the backlight from `wasOn` to `on` at
/// `percent`; returns their number (1 or 2). Off -> {245}. On while on ->
/// {level}. On from off: the STC8 needs the full-on command first (quirk
/// documented by Elecrow), so {0, level} ({0} at full brightness).
size_t backlightCommands(bool wasOn, bool on, uint8_t percent, uint8_t (&out)[2]);

}  // namespace stc8
}  // namespace pocket
