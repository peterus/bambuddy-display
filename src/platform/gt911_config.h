#pragma once
// GT911 touch controller: the INT trigger mode in its configuration block,
// for the touch wake from deep sleep (docs/zephyr.md, "Deep sleep").
//
// The configuration starts at register 0x8047: 184 bytes, then the checksum
// (two's complement of the byte sum) at 0x80FF and Config_Fresh at 0x8100.
// Writing the whole block with Config_Fresh = 1 makes the controller take
// it over at once; Zephyr's goodix,gt911 driver does the same on every boot
// (it sets the number of touch points), and it keeps the other fields,
// including the INT mode set here.
//
// Module_Switch1 (0x804D) bits 1:0 select how INT signals a touch:
// 0 rising edge, 1 falling edge, 2 low level, 3 high level. The board pulls
// INT down. The ESP32-S3 wakes from deep sleep on a high level of an RTC
// GPIO (ext1), so the controller is set to "high level": INT stays high
// while a finger is on the panel. With the edge modes it only sends short
// pulses, which a level wake may miss.

#include <stddef.h>
#include <stdint.h>

namespace pocket {

constexpr uint16_t kGt911ConfigReg = 0x8047;
/// Configuration bytes, checksum and Config_Fresh (0x8047..0x8100).
constexpr size_t kGt911ConfigBlock = 186;
constexpr size_t kGt911ModuleSwitch1 = 0x804D - kGt911ConfigReg;
constexpr uint8_t kGt911IntHighLevel = 3;

/// Checksum of the 184 configuration bytes of `block`.
uint8_t gt911ConfigChecksum(const uint8_t* block);

/// The block read from the controller is valid: a config version and a
/// matching checksum (the driver's check).
bool gt911ConfigValid(const uint8_t* block);

/// Sets the INT trigger of a valid `block` to `trigger` (0..3). Returns
/// true if the block changed: then the checksum is updated and Config_Fresh
/// set, ready to be written back. False if it already had that trigger, or
/// if the block is invalid (then it is left alone).
bool gt911SetIntTrigger(uint8_t* block, uint8_t trigger);

}  // namespace pocket
