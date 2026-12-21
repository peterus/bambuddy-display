#pragma once
// LvglView — the IView of the device: the LVGL GUI (src/ui/gui.h) on a
// ui::Panel (the Zephyr display on the device, a framebuffer in host tests).
//
// Rendering: LVGL draws in partial mode into one band buffer of
// width x height/8 pixels (800 x 60 x 2 bytes = 94 KB; fewer rows if
// the heap has no such block; the push is synchronous, so a second
// buffer would not overlap anything) and flushes each band to the panel.
// A panel with frame buffers (ui::Panel::frameBuffers(), the CrowPanel's RGB
// panel: two 750 KB buffers in PSRAM) gets direct mode instead: LVGL draws
// into the hidden buffer and Panel::present() shows it once the frame is
// complete. show*() calls render synchronously (the
// app may block right after them: Wi-Fi join, HTTP); tick() runs LVGL's
// timers (input, animations, refresh) every loop pass.
//
// Input: touch() latches the samples the app passes on. A sample that
// differs from the last one (press, move, release) is read by LVGL in the
// next tick() and drawn in that same tick, not at the next turn of LVGL's
// read and refresh timers (LV_DEF_REFR_PERIOD each: up to two periods of
// touch latency); a move at most every kMinMoveReadMs (the scroll throw's
// speed history must span its window). LVGL's pointer device still reads on its own period as
// well (long press, scroll throw), so a tap shorter than one loop pass is
// still seen as pressed once.
//
// Page flow:
//   showConnection()  connection screen; showData() returns to the page
//                     the user was on — unless a step failed: then the
//                     connection screen (with the reason) stays until the
//                     user leaves it ("Weiter") or a retry succeeds. Never
//                     shows old data as current (ui/format.h dataStale()).
//   Setup             an incomplete device config (UiContext::config)
//                     opens the setup wizard instead; while it (or a
//                     Netzwerk / Bambuddy page) is up, showConnection()
//                     shows the steps on its test card.
//   showAlerts()      alert modal for the newest unacknowledged alert; its
//                     button returns ViewAction::Acknowledge.
//   Camera            the printer page's camera button shows the camera
//                     screen and returns ViewAction::Camera; cameraSink()
//                     hands out the JPEG decoder drawing straight onto the
//                     panel (no image buffer in RAM). The image stays until a
//                     tap or UiContext::cameraHoldSec without a touch.
//   Settings          edits return ViewAction::EditSetting (settingEdit()),
//                     SaveCalibration (calibration()), FactoryReset or
//                     TestTone ("Testton", boards with a speaker).
//                     A new "Anzeigegröße" (applySettings()) rebuilds the
//                     Gui in the new metrics, on the page and sub page the
//                     user was on.
//
// Display power: setDisplayOn(true) wakes the panel but keeps the
// backlight off until the next frame is drawn, so the panel memory of the
// last wake is never visible. Nothing is drawn while the display is off.

#include <lvgl.h>
#include <stdint.h>

#include "app/ui_adapter.h"
#include "app/view.h"
#include "ui/camera_image.h"
#include "ui/gui.h"
#include "ui/panel.h"
#include "ui/ui_state.h"

namespace pocket {

class LvglView : public IView {
 public:
  /// Starts LVGL (one LvglView at a time) for `panel`. `clock` drives
  /// LVGL's tick and must outlive the view.
  LvglView(ui::Panel& panel, IClock& clock, const UiContext& ctx, const ui::GuiCaps& caps);
  ~LvglView() override;
  LvglView(const LvglView&) = delete;
  LvglView& operator=(const LvglView&) = delete;

  void setDisplayOn(bool on) override;
  void showConnection(const ViewModel& m) override;
  void showData(const ViewModel& m) override;
  void showAlerts(const ViewModel& m) override;
  void touch(const TouchSample& s) override;
  ViewAction tick(const ViewModel& m) override;
  uint8_t page() const override;
  void restorePage(uint8_t page) override;
  ISnapshotSink* cameraSink(int32_t& printerId) override;
  void showCamera(const FetchResult& result, const ViewModel& m) override;
  SettingEdit settingEdit() const override {
    return gui_ != nullptr ? gui_->settingEdit() : SettingEdit{};
  }
  TouchCalibration calibration() const override {
    return gui_ != nullptr ? gui_->calibration() : TouchCalibration{};
  }
  void applySettings(const Settings& s) override;
  void setBrightness(uint8_t percent) override;
  void showOta(const ViewModel& m) override;

  /// The Gui, built on first use (for tests and the screenshot renderer).
  ui::Gui& gui();
  bool displayOn() const { return on_; }
  /// Draws everything that is pending now (even with the display off).
  void renderNow();
  /// Feeds the latched touch to LVGL right away (tests).
  void readInputNow();

 private:
  static void flushCb(lv_display_t* disp, const lv_area_t* area, uint8_t* px);
  static void readCb(lv_indev_t* indev, lv_indev_data_t* data);
  static uint32_t tickCb();
  void render();
  /// A new Gui in `m` that continues where the old one was.
  void rebuildGui(const ui::Metrics& m);
  /// toUiData() into data_; `sampleHeap`: query the heap figures (only with
  /// new data, not every loop pass), else the last sample.
  void convert(const ViewModel& m, bool sampleHeap = false);

  ui::Panel& panel_;
  IClock& clock_;
  UiContext ctx_;
  ui::GuiCaps caps_;
  lv_display_t* display_ = nullptr;
  lv_indev_t* indev_ = nullptr;
  uint8_t* buffer_ = nullptr;     ///< band buffer (partial mode only)
  bool direct_ = false;           ///< rendering into the panel's frame buffers
  ui::Gui* gui_ = nullptr;
  ui::Metrics metrics_;           ///< of gui_ (or of the Gui to build)
  ui::CameraImage cameraImage_;
  ui::UiData data_;

  bool on_ = false;
  bool backlightPending_ = false;
  bool flipped_ = false;
  uint8_t brightness_ = 0;  ///< 0 = never set
  StartPage startPage_ = StartPage::Last;

  // Touch latch (see the header comment).
  bool down_ = false;
  bool pressSeen_ = false;
  TouchPoint point_;
  bool touchChanged_ = false;  ///< a sample LVGL has not read yet
  bool touchEdge_ = false;     ///< ... and it is a press or a release
  uint32_t touchReadMs_ = 0;   ///< when tick() last read a sample

  uint32_t heapFree_ = 0;          ///< last heap sample (info page)
  uint32_t heapLargest_ = 0;
  uint32_t heapMin_ = 0;

  bool cameraResult_ = false;      ///< the snapshot (or its error) is up
  uint32_t cameraSinceMs_ = 0;     ///< since then, or the last touch
};

}  // namespace pocket
