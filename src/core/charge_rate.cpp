#include "core/charge_rate.h"

namespace pocket {

int16_t max17048RateDeciPctPerHour(int16_t crate) {
  // 0.208 %/h = 2.08 deci-%/h; beyond about +-3276 %/h (never a real
  // cell) the result is clamped.
  const int32_t v = static_cast<int32_t>(crate) * 208 / 100;
  return static_cast<int16_t>(v > INT16_MAX ? INT16_MAX : (v < -INT16_MAX ? -INT16_MAX : v));
}

bool chargingFromRate(int16_t deciPctPerHour, bool wasCharging, const ChargeRateConfig& cfg) {
  return wasCharging ? deciPctPerHour >= cfg.exitDeciPctPerHour
                     : deciPctPerHour >= cfg.enterDeciPctPerHour;
}

bool observeSoc(SocTrend& t, int64_t epoch, uint16_t socQ8, const SocTrendConfig& cfg) {
  if (epoch <= 0) return false;
  const int64_t dt = epoch - t.anchorEpoch;
  if (t.anchorEpoch <= 0 || dt < 0 || dt > static_cast<int64_t>(cfg.maxWindowSec)) {
    // After a clock jump back the charging decision stays until the next
    // window (on the charger it must not read as unplugged). A gap too long
    // to measure (device off, stale state) says nothing about now.
    const bool charging = t.anchorEpoch > 0 && dt < 0 && t.charging;
    t = SocTrend{};
    t.charging = charging;
    t.anchorEpoch = epoch;
    t.anchorSoc = socQ8;
    return false;
  }
  if (dt < static_cast<int64_t>(cfg.minWindowSec)) return false;
  // 1/256 % per s -> 0.1 %/h: * 10 * 3600 / 256.
  const int64_t v = (static_cast<int64_t>(socQ8) - t.anchorSoc) * 36000 / (256 * dt);
  t.rateDeciPctPerHour = static_cast<int16_t>(v > INT16_MAX ? INT16_MAX : (v < -INT16_MAX ? -INT16_MAX : v));
  t.rateKnown = true;
  t.charging = chargingFromRate(t.rateDeciPctPerHour, t.charging, cfg.charge);
  t.anchorEpoch = epoch;
  t.anchorSoc = socQ8;
  return true;
}

}  // namespace pocket
