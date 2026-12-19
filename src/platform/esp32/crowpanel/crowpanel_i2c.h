#pragma once
// CrowPanel: the shared I2C bus (Wire on GPIO15/16) and the STC8H1K28
// board-control MCU on it (backlight, buzzer). Device builds only; the
// command values are platform/stc8.h (host-tested).

#include <stddef.h>
#include <stdint.h>

#include "platform/platform.h"
#include "platform/tone.h"

namespace pocket {
namespace crowpanel {

/// Starts the bus once (later calls do nothing).
void i2cBegin();
/// True if a device acknowledges `addr`.
bool i2cProbe(uint8_t addr);
/// Writes `data` (may be empty) to a device without a register address.
bool i2cWrite(uint8_t addr, const uint8_t* data, size_t n);
/// Register read with an 8-bit register address (repeated start).
bool i2cRead8(uint8_t addr, uint8_t reg, uint8_t* dst, size_t n);
/// Register write with an 8-bit register address.
bool i2cWrite8(uint8_t addr, uint8_t reg, const uint8_t* src, size_t n);
/// Register read with a 16-bit big-endian register address (GT911).
bool i2cRead16(uint8_t addr, uint16_t reg, uint8_t* dst, size_t n);
/// Register write with a 16-bit big-endian register address (GT911).
bool i2cWrite16(uint8_t addr, uint16_t reg, const uint8_t* src, size_t n);

/// The STC8H1K28. Backlight state is remembered here, so on/off and the
/// level can be set independently (the STC8 only knows "level" and "off").
class Stc8 {
 public:
  /// One command byte; false if the STC8 did not acknowledge it.
  bool send(uint8_t command);
  void setBacklight(bool on);
  /// Percent, clamped to 1..100; applied at once if on.
  void setBrightness(uint8_t percent);
  bool backlightOn() const { return on_; }

 private:
  void apply(bool on);
  bool on_ = false;
  bool known_ = false;  ///< the STC8's state is unknown until the first command
  uint8_t percent_ = 100;
};

/// The board-wide STC8 instance (board-control MCU).
Stc8& boardMcu();

/// The passive buzzer behind the STC8: it only switches a fixed tone on
/// and off (commands 246 / 247), so the beep patterns keep their rhythm
/// but not their pitch.
class Stc8Buzzer : public IBuzzer {
 public:
  void begin();
  void play(BeepPattern p) override;
  void update() override;
  bool busy() override { return seq_.active(); }
  void stop() override;

 private:
  void set(bool on);
  ToneSequencer seq_;
  bool on_ = false;
};

}  // namespace crowpanel
}  // namespace pocket
