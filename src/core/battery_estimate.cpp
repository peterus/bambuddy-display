#include "core/battery_estimate.h"

#include <type_traits>

namespace pocket {

static_assert(std::is_trivially_copyable<BatteryEstimate>::value, "persisted");
static_assert(sizeof(BatteryEstimate) == 12, "persisted layout without padding");

namespace {

void anchor(BatteryEstimate& s, int64_t epoch, uint16_t mah) {
  s.anchorEpoch = static_cast<uint32_t>(epoch);
  s.anchorMah = mah;
}

uint32_t floorRate(const BatteryEstimateConfig& cfg) {
  const float f = cfg.minRateMahPerHour * 1000.0f;
  return f >= 1.0f ? static_cast<uint32_t>(f + 0.5f) : 1u;
}

}  // namespace

bool observe(BatteryEstimate& s, const BatteryEstimateConfig& cfg, int64_t epoch,
             uint16_t remainingMah, bool external) {
  if (external) {
    anchor(s, 0, 0);
    return false;
  }
  if (epoch <= 0 || epoch > static_cast<int64_t>(UINT32_MAX) || remainingMah == 0) return false;
  if (s.anchorEpoch == 0 || s.anchorMah == 0 || epoch < static_cast<int64_t>(s.anchorEpoch) ||
      remainingMah > s.anchorMah) {
    anchor(s, epoch, remainingMah);
    return false;
  }
  const uint32_t elapsed = static_cast<uint32_t>(epoch) - s.anchorEpoch;
  const uint16_t delta = static_cast<uint16_t>(s.anchorMah - remainingMah);
  if (elapsed > cfg.maxWindowSec) {
    anchor(s, epoch, remainingMah);
    return false;
  }
  if (elapsed == 0 || elapsed < cfg.minWindowSec) return false;
  if (elapsed < cfg.longWindowSec && delta < cfg.minDeltaMah) return false;

  // delta <= 65535 mAh, so the product fits easily in 64 bits.
  uint64_t sample = (static_cast<uint64_t>(delta) * 3600000u + elapsed / 2) / elapsed;
  if (sample > UINT32_MAX) sample = UINT32_MAX;
  uint32_t rate = static_cast<uint32_t>(sample);
  if (s.rateMilliMahPerHour != 0) {
    float a = cfg.alpha;
    if (!(a > 0.0f)) a = 0.0f;
    if (a > 1.0f) a = 1.0f;
    const float mixed = static_cast<float>(s.rateMilliMahPerHour) +
                        a * (static_cast<float>(rate) - static_cast<float>(s.rateMilliMahPerHour));
    rate = mixed >= 4294967040.0f ? UINT32_MAX : static_cast<uint32_t>(mixed + 0.5f);
  }
  const uint32_t lo = floorRate(cfg);
  s.rateMilliMahPerHour = rate < lo ? lo : rate;
  if (s.windows < UINT16_MAX) ++s.windows;
  anchor(s, epoch, remainingMah);
  return true;
}

uint16_t chargeUnits(uint16_t remainingMah, uint8_t percent, bool mahKnown) {
  if (mahKnown) return remainingMah;
  return static_cast<uint16_t>((percent > 100 ? 100 : percent) * 100u);
}

BatteryEstimateConfig estimateConfigFor(bool mahKnown) {
  BatteryEstimateConfig c;
  if (!mahKnown) {
    c.minDeltaMah = 200;
    c.longWindowSec = 48 * 3600;
  }
  return c;
}

int32_t minutesToEmpty(const BatteryEstimate& s, uint16_t remainingMah) {
  if (s.rateMilliMahPerHour == 0 || remainingMah == 0) return -1;
  // remaining [mAh] * 60 min/h * 1000 / rate [milli-mAh/h]
  const uint64_t minutes = static_cast<uint64_t>(remainingMah) * 60000u / s.rateMilliMahPerHour;
  return minutes > static_cast<uint64_t>(kMaxMinutesToEmpty) ? kMaxMinutesToEmpty
                                                              : static_cast<int32_t>(minutes);
}

}  // namespace pocket
