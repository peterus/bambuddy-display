// ESP32: backlight PWM, beeper and light sensor on LEDC / ADC.

#include <Arduino.h>

#include "platform/esp32/esp32_board.h"

namespace pocket {
namespace esp32 {

namespace {

/// Backlight PWM: 8 bit at 20 kHz (inaudible, well within LEDC limits).
constexpr uint32_t kBacklightHz = 20000;
constexpr uint8_t kBacklightBits = 8;
constexpr uint32_t kBacklightMax = (1u << kBacklightBits) - 1;

}  // namespace

// --- LedcBacklight -------------------------------------------------------------------

void LedcBacklight::set(bool on) {
  on_ = on;
  apply();
}

void LedcBacklight::setLevel(uint8_t percent) {
  if (percent < 1) percent = 1;
  if (percent > 100) percent = 100;
  level_ = percent;
  if (on_) apply();
}

void LedcBacklight::apply() {
  if (on_ && level_ < 100) {
    if (!attached_) {
      ledcSetup(channel_, kBacklightHz, kBacklightBits);
      ledcAttachPin(pin_, channel_);
      attached_ = true;
    }
    ledcWrite(channel_, level_ * kBacklightMax / 100);
    return;
  }
  // Off and 100 %: a plain GPIO, as on the Wio (static level, no timer).
  if (attached_) {
    ledcDetachPin(pin_);
    attached_ = false;
  }
  pinMode(pin_, OUTPUT);
  digitalWrite(pin_, on_ ? HIGH : LOW);
}

// --- LedcBuzzer -------------------------------------------------------------------------

void LedcBuzzer::begin() {
  pinMode(pin_, OUTPUT);
  digitalWrite(pin_, LOW);
}

void LedcBuzzer::play(BeepPattern p) {
  seq_.start(p, ::millis());
  update();
}

void LedcBuzzer::update() {
  const uint16_t f = seq_.update(::millis());
  if (f == current_) return;
  if (f != 0) {
    if (current_ == 0) ledcAttachPin(pin_, channel_);
    ledcWriteTone(channel_, f);
  } else {
    stop();
    return;
  }
  current_ = f;
}

void LedcBuzzer::stop() {
  seq_.stop();
  if (current_ != 0) {
    ledcWriteTone(channel_, 0);
    ledcDetachPin(pin_);
    pinMode(pin_, OUTPUT);
    digitalWrite(pin_, LOW);  // no idle current through the amplifier input
  }
  current_ = 0;
}

// --- AnalogLight -------------------------------------------------------------------------

int16_t AnalogLight::read() {
  if (!configured_) {
    // 0 dB: the most sensitive range (0..~1 V), as in the CYD community
    // examples; the divider stays well below it except in the dark.
    analogSetPinAttenuation(pin_, ADC_0db);
    configured_ = true;
  }
  const uint32_t raw = analogRead(pin_);  // 12 bit
  if (raw > 4095) return -1;
  const int16_t scaled = static_cast<int16_t>(raw >> 2);
  return inverted_ ? static_cast<int16_t>(1023 - scaled) : scaled;
}

}  // namespace esp32
}  // namespace pocket
