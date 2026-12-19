#pragma once
// CrowPanel: the GT911 capacitive touch controller as ITouch
// (platform/touch.h). Polled over I2C every loop pass; the decoding is
// platform/gt911.h (host-tested). No calibration: the GT911 reports pixels.

#include <stdint.h>

#include "platform/touch.h"

namespace pocket {
namespace crowpanel {

/// Board bring-up shared by the app and the bring-up firmware: starts the
/// I2C bus and makes sure the STC8 and the GT911 answer, running Elecrow's
/// recovery sequence (STC8 command 250, INT low for 120 ms) up to three
/// times. False if they still do not answer (the device then runs without
/// touch instead of hanging like the vendor examples).
bool beginBus();

class Gt911Touch : public ITouch {
 public:
  /// Finds the controller (beginBus() first) and reads its configuration.
  /// False if there is none; read() then reports "not pressed".
  bool begin();
  TouchSample read() override;
  void setFlipped(bool flipped) override { flipped_ = flipped; }

  /// The controller's I2C address (0 = not found) and output resolution.
  uint8_t address() const { return addr_; }
  uint16_t configWidth() const { return cfgW_; }
  uint16_t configHeight() const { return cfgH_; }
  /// INT level while a touch is reported (wake source for deep sleep);
  /// only valid if canWake(): the controller was found and its INT mode read.
  uint8_t wakeLevel() const { return wakeLevel_; }
  bool canWake() const { return addr_ != 0 && wakeKnown_; }

 private:
  /// One poll: true and the first point if a fresh report says touched.
  /// `fresh` is false when the controller had no new report.
  bool poll(bool& fresh, TouchSample& s);

  uint8_t addr_ = 0;
  uint16_t cfgW_ = 0;
  uint16_t cfgH_ = 0;
  uint8_t wakeLevel_ = 0;
  bool wakeKnown_ = false;
  bool flipped_ = false;
  TouchSample last_;            ///< last report (held until the next one)
  uint32_t lastReportMs_ = 0;   ///< time of the last report
  uint8_t failures_ = 0;        ///< I2C errors in a row
  TouchFilter filter_{0};       ///< no dropouts to bridge; ignores a finger from boot
};

}  // namespace crowpanel
}  // namespace pocket
