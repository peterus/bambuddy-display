#pragma once
// The alarm tones on the output chosen in the settings ("Ton"): the buzzer
// (AppDeps::buzzer, always there) or the speaker (AppExtras::speaker, boards
// with an I2S speaker). Without a speaker everything plays on the buzzer.
//
// The app uses it wherever it beeps, so beepEnabled / quiet hours mute both.
// update() and stop() reach both outputs; switching the output stops a
// pattern still playing on the old one. The volume applies to the speaker
// only (the buzzer has a fixed level).

#include <stdint.h>

#include "core/settings.h"
#include "platform/platform.h"

namespace pocket {

class ToneRouter : public IBuzzer {
 public:
  ToneRouter(IBuzzer& buzzer, IBuzzer* speaker) : buzzer_(buzzer), speaker_(speaker) {}

  /// Output and speaker volume from the settings (on load and every change).
  void select(ToneOutput out, uint8_t volumePercent) {
    IBuzzer& old = active();
    speakerOn_ = out == ToneOutput::Speaker && speaker_ != nullptr;
    if (&old != &active()) old.stop();
    if (speaker_ != nullptr) speaker_->setVolume(volumePercent);
  }

  void play(BeepPattern p) override { active().play(p); }
  void update() override {
    buzzer_.update();
    if (speaker_ != nullptr) speaker_->update();
  }
  bool busy() override { return active().busy(); }
  void stop() override {
    buzzer_.stop();
    if (speaker_ != nullptr) speaker_->stop();
  }
  void setVolume(uint8_t percent) override {
    if (speaker_ != nullptr) speaker_->setVolume(percent);
  }

 private:
  IBuzzer& active() { return speakerOn_ ? *speaker_ : buzzer_; }

  IBuzzer& buzzer_;
  IBuzzer* speaker_;
  bool speakerOn_ = false;
};

}  // namespace pocket
