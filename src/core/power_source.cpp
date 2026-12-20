#include "core/power_source.h"

namespace pocket {

bool looksLikeMains(const PowerSample& s, bool onMains, const PowerSourceConfig& cfg) {
  // A USB host is no evidence: with the Battery Chassis attached, the former
  // Wio Terminal's own USB-C port neither powered the device nor charged the
  // battery (only the chassis port did) — measured on the device.
  if (!s.batteryPresent || s.charging) return true;
  // Without current sense a missing current is no "resting on the cable".
  if (!s.currentKnown) return false;
  return onMains ? s.currentMa >= cfg.exitMa : s.currentMa >= cfg.enterMa;
}

bool PowerSourceFilter::update(const PowerSample& s, uint32_t nowMs) {
  const bool raw = looksLikeMains(s, mains_, cfg_);
  const uint32_t gapMs = nowMs - lastMs_;
  lastMs_ = nowMs;
  weak_ = !mains_ && s.batteryPresent && !s.charging;
  if (first_) {
    first_ = false;
    if (!s.batteryPresent) {
      // No fuel gauge in the first reading of a cold boot: the device runs
      // from a cable (a board without a battery would otherwise report
      // battery for the first debounceMs).
      mains_ = true;
      pending_ = false;
      return true;
    }
  }
  if (raw == mains_) {
    pending_ = false;
    return false;
  }
  if (!pending_ || gapMs > cfg_.debounceMs) {
    pending_ = true;
    sinceMs_ = nowMs;
  }
  if (nowMs - sinceMs_ < (weak_ ? cfg_.weakDebounceMs : cfg_.debounceMs)) return false;
  mains_ = raw;
  pending_ = false;
  return true;
}

}  // namespace pocket
