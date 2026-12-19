// CrowPanel: GT911 touch over I2C, and the bus start-up with Elecrow's
// touch recovery sequence (hardware driver guides, "Recommended
// initialization sequence").

#include "platform/esp32/crowpanel/gt911_touch.h"

#include <Arduino.h>

#include "platform/esp32/crowpanel/crowpanel_i2c.h"
#include "platform/esp32/crowpanel/crowpanel_pins.h"
#include "platform/gt911.h"
#include "platform/stc8.h"

namespace pocket {
namespace crowpanel {

namespace {

/// A finger held still produces no new reports for a while; without any
/// report for this long a touch counts as lifted (a lost release report).
constexpr uint32_t kStaleTouchMs = 250;
/// I2C errors in a row before the touch is dropped as released.
constexpr uint8_t kMaxFailures = 3;

bool touchAnswers() { return i2cProbe(gt911::kAddress) || i2cProbe(gt911::kAltAddress); }

}  // namespace

bool beginBus() {
  i2cBegin();
  delay(50);  // the STC8 and the GT911 come up with the 3.3 V rail
  for (int attempt = 0; attempt < 3; ++attempt) {
    if (i2cProbe(stc8::kAddress) && touchAnswers()) return true;
    Serial.printf("[board] STC8 %s, GT911 %s: touch recovery %d\n",
                  i2cProbe(stc8::kAddress) ? "ok" : "missing", touchAnswers() ? "ok" : "missing",
                  attempt + 1);
    // The STC8 resets the GT911; INT held low during the reset selects
    // address 0x5D. Driven low only briefly, then released (the GT911
    // drives INT itself).
    boardMcu().send(stc8::kTouchRecover);
    pinMode(kTouchInt, OUTPUT);
    digitalWrite(kTouchInt, LOW);
    delay(120);
    pinMode(kTouchInt, INPUT);
    delay(100);
  }
  return i2cProbe(stc8::kAddress) && touchAnswers();
}

bool Gt911Touch::begin() {
  addr_ = 0;
  for (uint8_t a : {gt911::kAddress, gt911::kAltAddress}) {
    if (i2cProbe(a)) {
      addr_ = a;
      break;
    }
  }
  if (addr_ == 0) {
    Serial.println("[touch] GT911 not found");
    return false;
  }
  uint8_t id[4] = {};
  uint8_t res[4] = {};
  uint8_t sw1 = 0;
  i2cRead16(addr_, gt911::kRegProductId, id, sizeof id);
  if (i2cRead16(addr_, gt911::kRegXMax, res, sizeof res)) {
    cfgW_ = static_cast<uint16_t>(res[0] | (res[1] << 8));
    cfgH_ = static_cast<uint16_t>(res[2] | (res[3] << 8));
  }
  if (i2cRead16(addr_, gt911::kRegModuleSwitch1, &sw1, 1)) {
    wakeLevel_ = gt911::wakeLevel(sw1);
    wakeKnown_ = true;
  }
  Serial.printf("[touch] GT911 at 0x%02X id \"%.4s\" %ux%u int-trigger %u\n", addr_,
                reinterpret_cast<const char*>(id), cfgW_, cfgH_, sw1 & 0x03);
  // Clear a pending report, then start with the current contact state: a
  // finger already on the panel (the touch that woke the device) is ignored
  // until it lifts.
  bool fresh = false;
  TouchSample s;
  const bool touched = poll(fresh, s);
  filter_.begin(touched, ::millis());
  return true;
}

bool Gt911Touch::poll(bool& fresh, TouchSample& s) {
  fresh = false;
  uint8_t status = 0;
  if (!i2cRead16(addr_, gt911::kRegStatus, &status, 1)) {
    if (failures_ < 255) ++failures_;
    return false;
  }
  failures_ = 0;
  const gt911::Report report = gt911::classify(status);
  if (report == gt911::Report::None) return false;  // no new report yet
  bool touched = false;
  if (report == gt911::Report::Released) {
    fresh = true;
  } else if (report == gt911::Report::Touched) {
    uint8_t rec[gt911::kPointSize];
    if (i2cRead16(addr_, gt911::kRegPoint1, rec, sizeof rec)) {
      s.rawX = static_cast<int16_t>(rec[1] | (rec[2] << 8));
      s.rawY = static_cast<int16_t>(rec[3] | (rec[4] << 8));
      s.point = gt911::mapPoint(rec, cfgW_, cfgH_, kWidth, kHeight, flipped_);
      touched = fresh = true;
    }
  }
  // A bad status or a failed point read is no report: the last state holds
  // (a glitch in a drag must not release it). Acknowledge in every case,
  // else the GT911 sends no further reports.
  const uint8_t zero = 0;
  i2cWrite16(addr_, gt911::kRegStatus, &zero, 1);
  s.pressed = touched;
  return touched;
}

TouchSample Gt911Touch::read() {
  if (addr_ == 0) return TouchSample{};
  const uint32_t now = ::millis();
  bool fresh = false;
  TouchSample s;
  poll(fresh, s);
  if (fresh) {
    last_ = s;
    lastReportMs_ = now;
  } else if (failures_ >= kMaxFailures ||
             (last_.pressed && now - lastReportMs_ >= kStaleTouchMs)) {
    last_ = TouchSample{};
  }
#ifdef POCKET_TOUCH_DEBUG
  static uint32_t lastLogMs = 0;
  if (fresh && last_.pressed && now - lastLogMs >= 100) {
    lastLogMs = now;
    Serial.printf("[touch] raw %d,%d -> %d,%d%s\n", last_.rawX, last_.rawY, last_.point.x,
                  last_.point.y, flipped_ ? " (flipped)" : "");
  }
#endif
  return filter_.update(last_, now);
}

}  // namespace crowpanel
}  // namespace pocket
