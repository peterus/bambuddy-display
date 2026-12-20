#pragma once
// Non-blocking beep patterns, hardware independent.
//
// A pattern is a short list of (frequency, duration) steps; frequency 0 is a
// pause. ToneSequencer walks it by time; the buzzer driver starts/stops the tone
// whenever frequency() changes.

#include <stddef.h>
#include <stdint.h>

#include "platform/platform.h"

namespace pocket {

struct ToneStep {
  uint16_t freqHz;  ///< 0 = silence
  uint16_t durMs;
};

/// Steps of a pattern (static storage).
const ToneStep* patternSteps(BeepPattern p, size_t& count);
/// Total duration of a pattern in ms.
uint32_t patternDurationMs(BeepPattern p);

class ToneSequencer {
 public:
  void start(BeepPattern p, uint32_t nowMs);
  /// Advances to `nowMs`; returns the frequency to output (0 = silent).
  uint16_t update(uint32_t nowMs);
  /// Time from `nowMs` to the end of the current step (after update()), so a
  /// timer can fire at the next change; 0 when inactive.
  uint32_t msToStepEnd(uint32_t nowMs) const;
  bool active() const { return steps_ != nullptr; }
  void stop() { steps_ = nullptr; }

 private:
  const ToneStep* steps_ = nullptr;
  size_t count_ = 0;
  size_t index_ = 0;
  uint32_t stepStart_ = 0;
};

}  // namespace pocket
