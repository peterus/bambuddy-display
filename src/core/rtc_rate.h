#pragma once
// Calibration of the real-time clock used for timed sleep.
//
// The sleep timer runs from the internal ultra-low-power oscillator, which
// may be 10-25 % off. At every SNTP sync the time since the previous sync is
// known twice: as counted by the RTC (ticks) and as true time. Their ratio
// (real seconds per RTC tick) is learned and used to program sleeps:
//   - windows shorter than `minWindowSec` are ignored (the 1 s resolution
//     of both clocks would dominate);
//   - ratios outside [0.5, 2.0] are ignored: a clock jump (manual set,
//     reset, missed sync bookkeeping), not oscillator drift;
//   - the first accepted window sets the ratio directly, later ones are
//     mixed in with an EWMA (`alpha` = weight of the new window), since the
//     oscillator drifts with temperature.
// The state is persisted in a CRC-checked byte record: trivially copyable,
// integers only (ratio in parts per million).

#include <stdint.h>

namespace pocket {

/// Persisted calibration. All zero = unknown (ratio 1.0).
struct RtcRate {
  uint32_t ppm = 0;       ///< real seconds per RTC tick * 1e6, 0 = unknown
  uint16_t samples = 0;   ///< accepted windows (saturates at 0xFFFF)
  uint16_t reserved = 0;  ///< explicit padding, keep 0
};

struct RtcRateConfig {
  int64_t minWindowSec = 600;
  float alpha = 0.5f;  ///< EWMA weight of a new window, (0, 1]
};

constexpr uint32_t kRtcRateOnePpm = 1000000;    ///< ratio 1.0
constexpr uint32_t kRtcRateMinPpm = 500000;     ///< ratio 0.5
constexpr uint32_t kRtcRateMaxPpm = 2000000;    ///< ratio 2.0

/// Feeds the time between two SNTP syncs as counted by the RTC and as true
/// time. Returns true if the window was accepted.
bool observeSync(RtcRate& rate, int64_t rtcElapsedSec, int64_t realElapsedSec,
                 const RtcRateConfig& cfg = RtcRateConfig{});

/// RTC ticks to program for a sleep of `realSeconds` (real / ratio, rounded,
/// at least 1 for realSeconds >= 1, saturating). The ratio is clamped to
/// [0.5, 2.0].
uint32_t rtcTicksFor(const RtcRate& rate, uint32_t realSeconds);

}  // namespace pocket
