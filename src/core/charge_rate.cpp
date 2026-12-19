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

}  // namespace pocket
