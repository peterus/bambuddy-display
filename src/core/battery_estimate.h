#pragma once
// Battery countdown ("time to empty").
//
// The BQ27441 reports the remaining capacity in mAh, but its own
// time-to-empty is based on the instantaneous current, which on this device
// swings between deep sleep (< 1 mA) and Wi-Fi bursts (100+ mA). Instead the
// average consumption is learned from the capacity drop over long windows
// spanning many sleep/wake cycles:
//   - a window starts at an anchor (epoch + remaining mAh);
//   - while on external power (charging or mains) there is no anchor:
//     charging is not consumption;
//   - a window is learned once it is at least `minWindowSec` long and the
//     capacity fell by at least `minDeltaMah` (the gauge resolution is
//     1 mAh). After `longWindowSec` any drop (even 0 mAh) is accepted so a
//     very low drain is still learned instead of waiting forever;
//   - until then the anchor stays put and the drop accumulates;
//   - the capacity rising (charging between wakes, a gauge re-learn), the
//     clock going backwards or a window longer than `maxWindowSec` (device
//     was off, battery swapped, stale state) restart the window without
//     learning;
//   - the learned rate is an EWMA over windows (`alpha` = weight of the new
//     window, the first window initialises it directly), floored at
//     `minRateMahPerHour` so the countdown stays finite.
// The state is persisted in a CRC-checked byte record: trivially copyable,
// integers only (rate in milli-mAh per hour).

#include <stdint.h>

namespace pocket {

/// Persisted learner state. All zero = nothing known.
struct BatteryEstimate {
  uint32_t anchorEpoch = 0;    ///< UTC s of the window start, 0 = no anchor
  uint16_t anchorMah = 0;      ///< remaining capacity at the window start
  uint16_t windows = 0;        ///< accepted windows (saturates at 0xFFFF)
  uint32_t rateMilliMahPerHour = 0;  ///< learned average drain, 0 = unknown
};

struct BatteryEstimateConfig {
  uint32_t minWindowSec = 3 * 3600;
  uint16_t minDeltaMah = 5;
  uint32_t longWindowSec = 12 * 3600;
  uint32_t maxWindowSec = 7 * 86400;
  float alpha = 0.3f;               ///< EWMA weight of a new window, (0, 1]
  float minRateMahPerHour = 0.05f;  ///< floor of the learned rate
};

/// Longest countdown reported (60 days).
constexpr int32_t kMaxMinutesToEmpty = 60 * 24 * 60;

/// Feeds one observation. `epoch` <= 0 or `remainingMah` == 0 mean unknown
/// and are ignored (an `external` observation still drops the anchor).
/// Returns true if a window was learned.
bool observe(BatteryEstimate& state, const BatteryEstimateConfig& cfg, int64_t epoch,
             uint16_t remainingMah, bool external);

/// The quantity the learner works on: the remaining capacity in mAh, or for
/// gauges without one (`mahKnown` false; MAX17048: state of charge only)
/// the charge in 0.01 % steps. The countdown is a ratio of remaining charge
/// and learned rate, so it does not depend on the unit; the unit follows
/// what the gauge supports, not single failed reads. 0 = unknown.
uint16_t chargeUnits(uint16_t remainingMah, uint8_t percent, bool mahKnown);

/// Learner settings for the unit of chargeUnits(). In percent units the
/// gauge reports whole percent (steps of 100): a window needs a drop of at
/// least 2 % and may run up to 48 h before a smaller drop counts, so one
/// step more or less (the anchor sits anywhere within a step) is at most
/// half the measured drop, and a slowly sleeping device still shows a drop
/// instead of the floor rate.
BatteryEstimateConfig estimateConfigFor(bool mahKnown);

/// Minutes until empty at the learned rate, capped at kMaxMinutesToEmpty;
/// -1 while unknown (no rate learned yet or `remainingMah` == 0).
int32_t minutesToEmpty(const BatteryEstimate& state, uint16_t remainingMah);

}  // namespace pocket
