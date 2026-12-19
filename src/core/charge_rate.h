#pragma once
// Charging state of a fuel gauge without current sense.
//
// The MAX17048 (battery variant of the CrowPanel Advance 5") measures only
// the cell voltage. Its ModelGauge algorithm turns the voltage into a state
// of charge and reports how fast that changes: CRATE, in 0.208 %/h per LSB,
// positive while charging. The TP4059 charger's CHRG/DONE lines reach only
// the board's helper MCU, so this rate is the only charging signal the
// firmware has. It lags (the gauge filters the voltage over minutes) and is
// noisy around 0, so charging is decided with hysteresis:
//   - charging starts at a rate of at least `enter`;
//   - it ends once the rate falls below `exit`.
// A full cell resting on the charger shows a rate of about 0: it counts as
// not charging (docs/zephyr.md, "Battery variant").

#include <stdint.h>

namespace pocket {

/// Rates in 0.1 %/h.
struct ChargeRateConfig {
  int16_t enterDeciPctPerHour = 20;  ///< +2.0 %/h
  int16_t exitDeciPctPerHour = 5;    ///< +0.5 %/h
};

/// MAX17048 CRATE register (signed, 0.208 %/h per LSB) in 0.1 %/h,
/// rounded towards zero and clamped to +-INT16_MAX.
int16_t max17048RateDeciPctPerHour(int16_t crate);

/// Charging decision for one rate sample; `wasCharging` is the previous
/// decision.
bool chargingFromRate(int16_t deciPctPerHour, bool wasCharging,
                      const ChargeRateConfig& cfg = ChargeRateConfig{});

}  // namespace pocket
