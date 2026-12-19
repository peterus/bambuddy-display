// CrowPanel: shared I2C bus and the STC8 board-control MCU.

#include "platform/esp32/crowpanel/crowpanel_i2c.h"

#include <Arduino.h>
#include <Wire.h>

#include "platform/esp32/crowpanel/crowpanel_pins.h"
#include "platform/stc8.h"

namespace pocket {
namespace crowpanel {

namespace {

bool g_i2cUp = false;
Stc8 g_stc8;

/// Sends the register address; the caller adds data or reads.
bool readAfter(uint8_t addr, const uint8_t* regBytes, size_t regLen, uint8_t* dst, size_t n) {
  Wire.beginTransmission(addr);
  Wire.write(regBytes, regLen);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(addr, static_cast<size_t>(n)) != n) return false;
  for (size_t i = 0; i < n; ++i) dst[i] = static_cast<uint8_t>(Wire.read());
  return true;
}

bool writeAfter(uint8_t addr, const uint8_t* regBytes, size_t regLen, const uint8_t* src,
                size_t n) {
  Wire.beginTransmission(addr);
  Wire.write(regBytes, regLen);
  if (n > 0) Wire.write(src, n);
  return Wire.endTransmission() == 0;
}

}  // namespace

void i2cBegin() {
  if (g_i2cUp) return;
  Wire.begin(kI2cSda, kI2cScl, kI2cHz);
  // Short transfers only: a missing device fails fast instead of stalling
  // the loop (the default is 50 ms).
  Wire.setTimeOut(20);
  g_i2cUp = true;
}

bool i2cProbe(uint8_t addr) {
  i2cBegin();
  Wire.beginTransmission(addr);
  return Wire.endTransmission() == 0;
}

bool i2cWrite(uint8_t addr, const uint8_t* data, size_t n) {
  i2cBegin();
  Wire.beginTransmission(addr);
  if (n > 0) Wire.write(data, n);
  return Wire.endTransmission() == 0;
}

bool i2cRead8(uint8_t addr, uint8_t reg, uint8_t* dst, size_t n) {
  i2cBegin();
  return readAfter(addr, &reg, 1, dst, n);
}

bool i2cWrite8(uint8_t addr, uint8_t reg, const uint8_t* src, size_t n) {
  i2cBegin();
  return writeAfter(addr, &reg, 1, src, n);
}

bool i2cRead16(uint8_t addr, uint16_t reg, uint8_t* dst, size_t n) {
  i2cBegin();
  const uint8_t r[2] = {static_cast<uint8_t>(reg >> 8), static_cast<uint8_t>(reg & 0xFF)};
  return readAfter(addr, r, 2, dst, n);
}

bool i2cWrite16(uint8_t addr, uint16_t reg, const uint8_t* src, size_t n) {
  i2cBegin();
  const uint8_t r[2] = {static_cast<uint8_t>(reg >> 8), static_cast<uint8_t>(reg & 0xFF)};
  return writeAfter(addr, r, 2, src, n);
}

// --- Stc8 ------------------------------------------------------------------------------

Stc8& boardMcu() { return g_stc8; }

bool Stc8::send(uint8_t command) { return i2cWrite(stc8::kAddress, &command, 1); }

void Stc8::setBacklight(bool on) {
  if (known_ && on == on_) return;
  apply(on);
}

void Stc8::setBrightness(uint8_t percent) {
  if (percent < 1) percent = 1;
  if (percent > 100) percent = 100;
  if (percent == percent_) return;
  percent_ = percent;
  if (on_) apply(true);
}

void Stc8::apply(bool on) {
  uint8_t cmds[2];
  // Unknown state (boot): treat the backlight as off, so switching on
  // sends the full-on command first.
  const size_t n = stc8::backlightCommands(known_ && on_, on, percent_, cmds);
  bool ok = true;
  for (size_t i = 0; i < n; ++i) ok = send(cmds[i]) && ok;
  on_ = on;
  known_ = ok;  // a lost command: send the whole sequence again next time
}

// --- Stc8Buzzer ----------------------------------------------------------------------

void Stc8Buzzer::begin() {
  on_ = true;  // force the off command: a reset may have cut a beep short
  set(false);
}

void Stc8Buzzer::play(BeepPattern p) {
  seq_.start(p, ::millis());
  update();
}

void Stc8Buzzer::update() {
  if (!seq_.active()) return;
  const uint16_t f = seq_.update(::millis());
  set(f != 0);
  if (!seq_.active()) set(false);
}

void Stc8Buzzer::stop() {
  seq_.stop();
  set(false);
}

void Stc8Buzzer::set(bool on) {
  if (on == on_) return;
  // On a failed command the state stays, so the next update retries.
  if (g_stc8.send(on ? stc8::kBuzzerOn : stc8::kBuzzerOff)) on_ = on;
}

}  // namespace crowpanel
}  // namespace pocket
