#include "platform/tone.h"

namespace pocket {

namespace {

// The original buzzer was a small magnetic transducer, loudest around 2.7 kHz.
constexpr ToneStep kShort[] = {{2700, 120}};
constexpr ToneStep kDone[] = {{1800, 150}, {0, 60}, {2400, 150}, {0, 60}, {3000, 250}};
constexpr ToneStep kProblem[] = {{2700, 150}, {0, 100}, {2700, 150}, {0, 100}, {2700, 150}};

template <size_t N>
const ToneStep* steps(const ToneStep (&arr)[N], size_t& count) {
  count = N;
  return arr;
}

}  // namespace

const ToneStep* patternSteps(BeepPattern p, size_t& count) {
  switch (p) {
    case BeepPattern::Short:
      return steps(kShort, count);
    case BeepPattern::Done:
      return steps(kDone, count);
    case BeepPattern::Problem:
      break;
  }
  return steps(kProblem, count);
}

uint32_t patternDurationMs(BeepPattern p) {
  size_t n = 0;
  const ToneStep* s = patternSteps(p, n);
  uint32_t total = 0;
  for (size_t i = 0; i < n; ++i) total += s[i].durMs;
  return total;
}

void ToneSequencer::start(BeepPattern p, uint32_t nowMs) {
  steps_ = patternSteps(p, count_);
  index_ = 0;
  stepStart_ = nowMs;
}

uint16_t ToneSequencer::update(uint32_t nowMs) {
  while (steps_ != nullptr) {
    if (index_ >= count_) {
      steps_ = nullptr;
      break;
    }
    const ToneStep& s = steps_[index_];
    if (nowMs - stepStart_ < s.durMs) return s.freqHz;
    stepStart_ += s.durMs;
    ++index_;
  }
  return 0;
}

uint32_t ToneSequencer::msToStepEnd(uint32_t nowMs) const {
  if (steps_ == nullptr || index_ >= count_) return 0;
  const uint32_t elapsed = nowMs - stepStart_;
  const uint32_t dur = steps_[index_].durMs;
  return elapsed < dur ? dur - elapsed : 0;
}

}  // namespace pocket
