#pragma once
// External power ("mains mode") detection.
//
// The device cannot sense VBUS directly. The platform hands over raw readings
// (Battery Chassis fuel gauge + USB host activity, see IBattery / IPower);
// this decides whether the device runs from a cable. Signals, any of them
// means mains:
//   - no Battery Chassis / fuel gauge answers: the device can only be
//     running from USB;
//   - the gauge reports charging, or an average battery current of at least
//     `enterMa` (a full battery on the cable rests at ~0 mA, while the awake
//     device on battery draws 70+ mA). Once on mains the current must fall
//     below `exitMa` to count as battery again (hysteresis: a charger
//     topping off may let the cell supply a few mA). The current rule
//     needs a gauge with current sense; with the MAX17048 only its
//     charging flag (core/charge_rate.h) counts;
//   - a USB host is sending start-of-frame packets (a PC, not a charger).
// After a cold boot (armColdBoot()), a first sample without a fuel gauge
// decides mains at once: nothing to debounce against, and a gauge glitch
// costs nothing on that interactive boot. A background wake keeps the
// debounce (a failed read must not keep the device awake). Any other change of the decision needs the
// raw rule to agree for `debounceMs`
// (`weakDebounceMs` when the only sign of mains is the resting current, see
// config::kPowerWeakDebounceMs): a
// single contrary sample cancels it, and a gap between two samples longer
// than `debounceMs` restarts it (a long blocking step is no evidence). The
// gauge's average current lags a few seconds behind a wake or an unplug,
// and a false "mains" on battery would keep the device awake until the
// battery is empty.

#include <stdint.h>

#include "config.h"

namespace pocket {

/// One raw reading of the power inputs.
struct PowerSample {
  bool batteryPresent = false;  ///< fuel gauge answered
  bool charging = false;        ///< gauge reports charging
  int16_t currentMa = 0;        ///< average battery current, > 0 charging
  /// false: the gauge measures no current (MAX17048); only `charging` and
  /// the presence of the gauge count.
  bool currentKnown = true;
  bool usbHost = false;         ///< USB host sends SOF packets (diagnostic only: no mains evidence with a chassis)
};

struct PowerSourceConfig {
  int16_t enterMa = config::kMainsEnterCurrentMa;
  int16_t exitMa = config::kMainsExitCurrentMa;
  uint32_t debounceMs = config::kPowerDebounceMs;
  uint32_t weakDebounceMs = config::kPowerWeakDebounceMs;
};

/// Raw rule for one sample; `onMains` selects the current threshold.
bool looksLikeMains(const PowerSample& s, bool onMains, const PowerSourceConfig& cfg);

/// Debounced decision. Starts on battery: mains must be confirmed first,
/// except by a gauge-less first sample after armColdBoot().
class PowerSourceFilter {
 public:
  explicit PowerSourceFilter(const PowerSourceConfig& cfg = PowerSourceConfig{}) : cfg_(cfg) {}

  /// Feeds one sample taken at `nowMs` (monotonic, wraps). Returns true if
  /// the decision changed.
  bool update(const PowerSample& s, uint32_t nowMs);
  /// The next sample is the first of a cold boot (see above).
  void armColdBoot() { first_ = true; }
  bool mains() const { return mains_; }
  /// The raw rule disagrees with the decision, a change may follow.
  bool pending() const { return pending_; }
  /// Pending towards mains on the battery current alone (no chassis, USB
  /// host or charging seen in the latest sample).
  bool pendingWeak() const { return pending_ && weak_; }

 private:
  PowerSourceConfig cfg_;
  bool mains_ = false;
  bool pending_ = false;
  bool weak_ = false;
  bool first_ = false;  ///< next sample is the first of a cold boot
  uint32_t sinceMs_ = 0;
  uint32_t lastMs_ = 0;  ///< time of the previous sample
};

}  // namespace pocket
