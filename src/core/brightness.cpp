#include "core/brightness.h"

#include <math.h>

namespace pocket {

namespace {

struct Point {
  int16_t raw;
  int16_t permille;
};

// See the table in brightness.h.
constexpr Point kTable[] = {{0, 0},     {20, 0},    {60, 200},   {150, 400},
                            {300, 550}, {500, 780}, {750, 1000}, {1023, 1000}};
constexpr int kPoints = sizeof(kTable) / sizeof(kTable[0]);
constexpr int16_t kRawMax = 1023;

uint8_t lowLevel(const BrightnessConfig& cfg) { return cfg.minPercent > 100 ? 100 : cfg.minPercent; }

uint8_t highLevel(const BrightnessConfig& cfg) {
  const uint8_t hi = cfg.maxPercent > 100 ? 100 : cfg.maxPercent;
  const uint8_t lo = lowLevel(cfg);
  return hi < lo ? lo : hi;
}

}  // namespace

uint8_t lightToBrightness(int16_t raw, const BrightnessConfig& cfg) {
  if (raw < 0) raw = 0;
  if (raw > kRawMax) raw = kRawMax;
  int32_t permille = 1000;
  for (int i = 1; i < kPoints; ++i) {
    if (raw <= kTable[i].raw) {
      const Point& a = kTable[i - 1];
      const Point& b = kTable[i];
      permille = a.permille + (static_cast<int32_t>(b.permille - a.permille) * (raw - a.raw) +
                               (b.raw - a.raw) / 2) /
                                  (b.raw - a.raw);
      break;
    }
  }
  const int32_t lo = lowLevel(cfg);
  const int32_t hi = highLevel(cfg);
  return static_cast<uint8_t>(lo + ((hi - lo) * permille + 500) / 1000);
}

uint8_t BrightnessFilter::output() const { return valid_ ? output_ : highLevel(cfg_); }

uint8_t BrightnessFilter::update(int16_t raw, uint32_t nowMs) {
  if (raw < 0) return output();
  if (raw > kRawMax) raw = kRawMax;
  if (!valid_) {
    valid_ = true;
    filtered_ = raw;
    lastMs_ = nowMs;
    output_ = lightToBrightness(raw, cfg_);
    return output_;
  }
  const uint32_t dtMs = nowMs - lastMs_;
  lastMs_ = nowMs;
  const float k = cfg_.timeConstantMs == 0
                      ? 1.0f
                      : 1.0f - expf(-static_cast<float>(dtMs) / static_cast<float>(cfg_.timeConstantMs));
  filtered_ += k * (static_cast<float>(raw) - filtered_);
  const uint8_t target = lightToBrightness(static_cast<int16_t>(lroundf(filtered_)), cfg_);
  const int diff = target > output_ ? target - output_ : output_ - target;
  if (diff != 0 && (diff >= cfg_.hysteresisPercent || target == lowLevel(cfg_) ||
                    target == highLevel(cfg_))) {
    output_ = target;
  }
  return output_;
}

}  // namespace pocket
