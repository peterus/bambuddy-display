#pragma once
// TeeView — forwards every view call to a primary view (which owns
// navigation and the page) and a secondary one that only observes, e.g.
// LvglView + LogView for a serial log next to the screen
// (config::kSerialLogView).

#include "app/view.h"

namespace pocket {

class TeeView : public IView {
 public:
  TeeView(IView& primary, IView& secondary) : primary_(primary), secondary_(secondary) {}

  void setDisplayOn(bool on) override {
    primary_.setDisplayOn(on);
    secondary_.setDisplayOn(on);
  }
  void showConnection(const ViewModel& m) override {
    primary_.showConnection(m);
    secondary_.showConnection(m);
  }
  void showData(const ViewModel& m) override {
    primary_.showData(m);
    secondary_.showData(m);
  }
  void showAlerts(const ViewModel& m) override {
    primary_.showAlerts(m);
    secondary_.showAlerts(m);
  }
  /// Input and the GUI belong to the primary only.
  void touch(const TouchSample& t) override { primary_.touch(t); }
  ViewAction tick(const ViewModel& m) override { return primary_.tick(m); }
  uint8_t page() const override { return primary_.page(); }
  void restorePage(uint8_t page) override {
    primary_.restorePage(page);
    secondary_.restorePage(page);
  }
  /// The camera image is drawn by the primary only.
  ISnapshotSink* cameraSink(int32_t& printerId) override { return primary_.cameraSink(printerId); }
  void showCamera(const FetchResult& result, const ViewModel& m) override {
    primary_.showCamera(result, m);
    secondary_.showCamera(result, m);
  }
  SettingEdit settingEdit() const override { return primary_.settingEdit(); }
  TouchCalibration calibration() const override { return primary_.calibration(); }
  void applySettings(const Settings& s) override {
    primary_.applySettings(s);
    secondary_.applySettings(s);
  }
  void setBrightness(uint8_t percent) override {
    primary_.setBrightness(percent);
    secondary_.setBrightness(percent);
  }
  void showOta(const ViewModel& m) override {
    primary_.showOta(m);
    secondary_.showOta(m);
  }

 private:
  IView& primary_;
  IView& secondary_;
};

}  // namespace pocket
