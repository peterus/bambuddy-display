#include "core/rtc_rate.h"

#include <type_traits>

namespace pocket {

static_assert(std::is_trivially_copyable<RtcRate>::value, "persisted");
static_assert(sizeof(RtcRate) == 8, "persisted layout without padding");

bool observeSync(RtcRate& r, int64_t rtcElapsedSec, int64_t realElapsedSec,
                 const RtcRateConfig& cfg) {
  if (rtcElapsedSec <= 0 || realElapsedSec <= 0) return false;
  if (realElapsedSec < cfg.minWindowSec || rtcElapsedSec < cfg.minWindowSec) return false;
  // Ratio check without overflow: 0.5 <= real / rtc <= 2.0.
  if (realElapsedSec > 2 * rtcElapsedSec || rtcElapsedSec > 2 * realElapsedSec) return false;
  // real <= 2 * rtc, so the quotient is at most 2e6; scale with doubles to
  // stay safe for any window length.
  const double sample = static_cast<double>(realElapsedSec) * 1e6 / static_cast<double>(rtcElapsedSec);
  double mixed = sample;
  if (r.ppm != 0) {
    double a = cfg.alpha;
    if (!(a > 0.0)) a = 0.0;
    if (a > 1.0) a = 1.0;
    mixed = r.ppm + a * (sample - r.ppm);
  }
  uint32_t ppm = static_cast<uint32_t>(mixed + 0.5);
  if (ppm < kRtcRateMinPpm) ppm = kRtcRateMinPpm;
  if (ppm > kRtcRateMaxPpm) ppm = kRtcRateMaxPpm;
  r.ppm = ppm;
  if (r.samples < UINT16_MAX) ++r.samples;
  return true;
}

uint32_t rtcTicksFor(const RtcRate& r, uint32_t realSeconds) {
  if (realSeconds == 0) return 0;
  uint32_t ppm = r.ppm == 0 ? kRtcRateOnePpm : r.ppm;
  if (ppm < kRtcRateMinPpm) ppm = kRtcRateMinPpm;
  if (ppm > kRtcRateMaxPpm) ppm = kRtcRateMaxPpm;
  const uint64_t ticks = (static_cast<uint64_t>(realSeconds) * 1000000u + ppm / 2) / ppm;
  if (ticks == 0) return 1;
  return ticks > UINT32_MAX ? UINT32_MAX : static_cast<uint32_t>(ticks);
}

}  // namespace pocket
