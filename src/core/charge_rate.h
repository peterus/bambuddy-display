#pragma once
// Charging state of a fuel gauge without current sense.
//
// The MAX17048 (the battery variant's default gauge) measures only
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
//
// The older MAX17043 (max17043.overlay) has no CRATE either. For it the rate is measured from
// its state of charge (SOC register, 1/256 %) over time: SocTrend keeps an
// anchor (epoch + charge) in the persistent state, so a window may span
// deep sleeps. A window counts once it is at least `minWindowSec` long; the
// anchor then moves to the new sample. The charge moves with the load
// (Wi-Fi bursts let the voltage, and with it the model, dip and recover),
// so this rate is noisier than CRATE and charging needs a higher rate.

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

/// Charge rate from the state of charge over time (persisted, trivially
/// copyable). All zero = nothing known.
struct SocTrend {
  int64_t anchorEpoch = 0;          ///< UTC s of the window start, 0 = no anchor
  uint16_t anchorSoc = 0;           ///< charge at the window start, 1/256 %
  int16_t rateDeciPctPerHour = 0;   ///< rate of the last window, valid when rateKnown
  bool rateKnown = false;
  bool charging = false;            ///< decision of the last window (hysteresis)
};

struct SocTrendConfig {
  uint32_t minWindowSec = 120;
  /// Longer windows (device off, a clock jump, stale state) restart without
  /// a rate. A long one across deep sleeps is still an average rate.
  uint32_t maxWindowSec = 12 * 3600;
  ChargeRateConfig charge{50, 10};  ///< enter +5.0 %/h, leave below +1.0 %/h
};

/// Feeds one sample (`socQ8`: state of charge in 1/256 %). `epoch` <= 0
/// (no clock yet) is ignored. A restarted window clears the rate; it keeps
/// the charging decision until the next window only after the clock went
/// backwards. Returns true if a window was measured.
bool observeSoc(SocTrend& t, int64_t epoch, uint16_t socQ8,
                const SocTrendConfig& cfg = SocTrendConfig{});

}  // namespace pocket
