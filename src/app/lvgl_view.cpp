#include "app/lvgl_view.h"

#include <stdlib.h>

namespace pocket {

namespace {

IClock* g_tickClock = nullptr;
LvglView* g_view = nullptr;

ViewAction toViewAction(ui::Action a) {
  switch (a) {
    case ui::Action::Refresh: return ViewAction::RefreshNow;
    case ui::Action::Retry: return ViewAction::RetryConnection;
    case ui::Action::Camera: return ViewAction::Camera;
    case ui::Action::EditSetting: return ViewAction::EditSetting;
    case ui::Action::FactoryReset: return ViewAction::FactoryReset;
    case ui::Action::OtaCheck: return ViewAction::OtaCheck;
    case ui::Action::OtaInstall: return ViewAction::OtaInstall;
    case ui::Action::Acknowledge: return ViewAction::Acknowledge;
    case ui::Action::SaveCalibration: return ViewAction::SaveCalibration;
    case ui::Action::TestTone: return ViewAction::TestTone;
    case ui::Action::PhoneSetup: return ViewAction::PhoneSetup;
    case ui::Action::None: break;
  }
  return ViewAction::None;
}

ui::Tab startTab(StartPage p) {
  switch (p) {
    case StartPage::Printer: return ui::Tab::Printer;
    case StartPage::Queue: return ui::Tab::Queue;
    case StartPage::Today: return ui::Tab::Today;
    case StartPage::Overview:
    case StartPage::Last:
    case StartPage::Count: break;
  }
  return ui::Tab::Overview;
}

}  // namespace

uint32_t LvglView::tickCb() { return g_tickClock != nullptr ? g_tickClock->millis() : 0; }

void LvglView::flushCb(lv_display_t* disp, const lv_area_t* area, uint8_t* px) {
  if (g_view != nullptr) {
    if (g_view->direct_) {
      // Direct mode: `px` points into the whole frame buffer, finished after
      // the last area of the frame.
      if (lv_display_flush_is_last(disp)) {
        g_view->panel_.present(lv_display_get_buf_active(disp)->data);
      }
    } else {
      g_view->panel_.push(area->x1, area->y1, area->x2 - area->x1 + 1, area->y2 - area->y1 + 1,
                          reinterpret_cast<ui::Color*>(px));
    }
  }
  lv_display_flush_ready(disp);
}

void LvglView::readCb(lv_indev_t* /*indev*/, lv_indev_data_t* data) {
  LvglView* v = g_view;
  if (v == nullptr) {
    data->state = LV_INDEV_STATE_RELEASED;
    return;
  }
  data->point.x = v->point_.x;
  data->point.y = v->point_.y;
  data->state = v->down_ || v->pressSeen_ ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
  v->pressSeen_ = false;
}

namespace {
// LVGL's scroll throw sums the last 8 moves read, weighted over 99 ms
// (indev_scroll_throw_decay(), LV_INDEV_VECT_HIST_SIZE): moves read closer
// together than 99 / 8 ms span less of that window and throw weaker. A
// press or a release is read at once.
constexpr uint32_t kMinMoveReadMs = 13;
}  // namespace

LvglView::LvglView(ui::Panel& panel, IClock& clock, const UiContext& ctx, const ui::GuiCaps& caps)
    : panel_(panel), clock_(clock), ctx_(ctx), caps_(caps),
      cameraImage_(panel, ui::Rect{0, 0, panel.width(), panel.height()}) {
  g_view = this;
  g_tickClock = &clock_;
  if (!lv_is_initialized()) lv_init();
  lv_tick_set_cb(tickCb);
  const int w = panel_.width(), h = panel_.height();
  display_ = lv_display_create(w, h);
  void* fb1 = nullptr;
  void* fb2 = nullptr;
  if (panel_.frameBuffers(fb1, fb2) && fb1 != nullptr && fb2 != nullptr) {
    // The panel's frame buffers: LVGL renders into the hidden one and
    // copies the areas changed in the last frame over first (double
    // buffering without tearing, no band buffer in internal RAM).
    direct_ = true;
    lv_display_set_buffers(display_, fb1, fb2,
                           static_cast<uint32_t>(static_cast<size_t>(w) * h * sizeof(ui::Color)),
                           LV_DISPLAY_RENDER_MODE_DIRECT);
    // Before LVGL copies the last frame's changes into the hidden buffer and
    // draws there: the panel must have left that buffer.
    lv_display_add_event_cb(
        display_,
        [](lv_event_t* /*e*/) {
          if (g_view != nullptr) g_view->panel_.prepareFrame();
        },
        LV_EVENT_REFR_START, nullptr);
#if LVGL_VERSION_MAJOR > 9 || (LVGL_VERSION_MAJOR == 9 && LVGL_VERSION_MINOR >= 6)
    // The copy of the last frame's changes: by the panel where it can
    // (ZephyrPanel: by DMA), done before LVGL draws (sync_cb, LVGL 9.6).
    if (panel_.syncsAreas()) {
      lv_display_set_sync_cb(display_, [](lv_display_t* disp, const lv_area_t* a) {
        if (g_view != nullptr) {
          g_view->panel_.syncArea(lv_display_get_buf_active(disp)->data, a->x1, a->y1,
                                  a->x2 - a->x1 + 1, a->y2 - a->y1 + 1);
        }
        lv_display_sync_ready(disp);
      });
    }
#endif
  } else {
    // Band buffer: h/8 rows; on a fragmented heap fall back to fewer rows
    // (slower, still correct) instead of failing the boot. A build may cap
    // the band (POCKET_LVGL_MAX_BAND_BYTES) where the heap is small.
    size_t bytes = 0;
    int lines = h / 8;
#ifdef POCKET_LVGL_MAX_BAND_BYTES
    // Never below the 4-row minimum of the fallback below.
    const int capLines = static_cast<int>(POCKET_LVGL_MAX_BAND_BYTES / (w * sizeof(ui::Color)));
    if (capLines < lines) lines = capLines < 4 ? 4 : capLines;
#endif
    for (; lines >= 4 && buffer_ == nullptr; lines /= 2) {
      bytes = static_cast<size_t>(w) * lines * sizeof(ui::Color);
      buffer_ = static_cast<uint8_t*>(malloc(bytes));
    }
    LV_ASSERT_MALLOC(buffer_);
    lv_display_set_buffers(display_, buffer_, nullptr, static_cast<uint32_t>(bytes),
                           LV_DISPLAY_RENDER_MODE_PARTIAL);
  }
  lv_display_set_flush_cb(display_, flushCb);
  indev_ = lv_indev_create();
  lv_indev_set_type(indev_, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(indev_, readCb);
  lv_indev_set_display(indev_, display_);
  // Resistive panels jitter: a little more slop before a press scrolls.
  lv_indev_set_scroll_limit(indev_, 8);
  // The Gui is built on first use: by then App::begin() has applied the
  // stored settings, so a stored "Anzeigegröße" costs no second build.
  metrics_ = ui::metricsFor(static_cast<int16_t>(w), static_cast<int16_t>(h), caps_.density);
}

ui::Gui& LvglView::gui() {
  if (gui_ == nullptr) {
    gui_ = new ui::Gui(display_, metrics_, caps_);
    gui_->setConfig(ctx_.config);  // an incomplete config opens the setup wizard
  }
  return *gui_;
}

LvglView::~LvglView() {
  delete gui_;
  gui_ = nullptr;
  // A scroll throw still running animates through the pointer device
  // (LVGL 9.2): ended while the device still exists.
  lv_anim_delete_all();
  lv_indev_delete(indev_);
  lv_display_delete(display_);
  free(buffer_);
  lv_deinit();
  if (g_view == this) g_view = nullptr;
  if (g_tickClock == &clock_) g_tickClock = nullptr;
}

void LvglView::convert(const ViewModel& m, bool sampleHeap) {
  toUiData(m, ctx_, data_);
  if (sampleHeap && ctx_.heap != nullptr) ctx_.heap(heapFree_, heapLargest_, heapMin_);
  data_.info.freeHeap = heapFree_;
  data_.info.largestFreeBlock = heapLargest_;
  data_.info.minFreeHeap = heapMin_;
}

void LvglView::render() {
  if (!on_) return;
  renderNow();
  if (backlightPending_) {
    backlightPending_ = false;
    panel_.setBacklight(true);
  }
}

void LvglView::renderNow() { lv_refr_now(display_); }

void LvglView::readInputNow() { lv_indev_read(indev_); }

void LvglView::setDisplayOn(bool on) {
  if (on == on_) return;
  on_ = on;
  if (on) {
    panel_.wake();
    if (brightness_ > 0) panel_.setBrightness(brightness_);
    backlightPending_ = true;
    // A gesture interrupted by the display going off must not continue.
    down_ = pressSeen_ = touchChanged_ = touchEdge_ = false;
    gui().setPointerDown(false);
    gui().invalidateAll();
  } else {
    backlightPending_ = false;
    // The snapshot lives only in the panel's memory: after a wake LVGL
    // would redraw its screen over it. Back to the printer page instead.
    gui().closeCamera();
    cameraResult_ = false;
    panel_.sleep();
  }
}

void LvglView::showConnection(const ViewModel& m) {
  convert(m);
  gui().showConnection(data_);
  render();
}

void LvglView::showData(const ViewModel& m) {
  convert(m, true);
  gui().update(data_);
  if (gui().connectionShown()) {
    if (connectionFailed(m.connection)) {
      gui().showConnection(data_);  // the reason stays up
    } else {
      gui().showMain();
    }
  }
  render();
}

void LvglView::showAlerts(const ViewModel& m) {
  convert(m);
  gui().update(data_);
  if (gui().connectionShown()) gui().showMain();
  gui().showAlerts(data_);
  cameraResult_ = false;
  render();
}

void LvglView::touch(const TouchSample& s) {
  const bool changed = s.pressed != down_ ||
                       (s.pressed && (s.point.x != point_.x || s.point.y != point_.y));
  if (changed) touchChanged_ = true;
  if (s.pressed != down_) touchEdge_ = true;
  if (s.pressed) {
    point_ = s.point;
    // Only a new sample latches: a held finger's repeats would otherwise
    // keep the latch set past the read, and the release would reach LVGL
    // one read late.
    if (changed) pressSeen_ = true;
    cameraSinceMs_ = clock_.millis();
  }
  down_ = s.pressed;
  gui().touchSample(s);
}

ViewAction LvglView::tick(const ViewModel& m) {
  convert(m);
  bool inputRead = false;
  if (on_) {
    const uint32_t now = clock_.millis();
    if (touchChanged_ && (touchEdge_ || now - touchReadMs_ >= kMinMoveReadMs)) {
      // A new sample now, not at the read timer's next turn; the timer
      // starts its period over (a second read of the same sample would
      // only dilute the scroll throw's speed history).
      // A release after a pressed sample LVGL has not read yet (a move held
      // back): the latch reports that one first, the release needs a second
      // read (else it waits for the read timer).
      const bool pressUnread = !down_ && pressSeen_;
      touchChanged_ = touchEdge_ = false;
      touchReadMs_ = now;
      lv_indev_read(indev_);
      if (pressUnread) lv_indev_read(indev_);
      lv_timer_reset(lv_indev_get_read_timer(indev_));
      inputRead = true;
    }
    // Input first: a tap released since the last pass must reach the
    // widget before a rebuild could delete it.
    lv_timer_handler();
  }
  // The finger counts as down until LVGL has seen the release (the latch
  // may still hold a short tap), so a rebuild never pulls the pressed
  // widget away.
  gui().setPointerDown(down_ || pressSeen_ ||
                       lv_indev_get_state(indev_) == LV_INDEV_STATE_PRESSED);
  gui().tick(data_);
  if (cameraResult_ && gui().cameraShown() &&
      clock_.millis() - cameraSinceMs_ >= ctx_.cameraHoldSec * 1000u) {
    gui().closeCamera();
  }
  if (!gui().cameraShown()) cameraResult_ = false;
  if (on_) {
    // What the input changed is drawn now, not at the refresh timer's next
    // turn. The timer only runs when something was invalidated (LVGL
    // pauses it otherwise): an input that changed nothing draws nothing.
    if (inputRead) lv_timer_ready(lv_display_get_refr_timer(display_));
    lv_timer_handler();  // draws what the tick changed
    if (backlightPending_) render();
  }
  return toViewAction(gui().takeAction());
}

uint8_t LvglView::page() const { return encodePage(gui_ != nullptr ? gui_->nav() : ui::NavState{}); }

void LvglView::restorePage(uint8_t page) {
  ui::NavState nav = decodePage(page);
  if (startPage_ != StartPage::Last) {
    nav.tab = startTab(startPage_);
  }
  gui().setNav(nav);
}

ISnapshotSink* LvglView::cameraSink(int32_t& printerId) {
  if (!on_ || !gui().cameraShown()) return nullptr;
  printerId = gui().cameraPrinterId();
  render();  // "Lade Kamerabild …" before the request blocks
  const ui::Rect v = gui().cameraViewport();
  cameraImage_.setViewport(v);
  return &cameraImage_;
}

void LvglView::showCamera(const FetchResult& result, const ViewModel& m) {
  convert(m);
  gui().showCameraResult(toCameraInfo(result));
  cameraResult_ = true;
  cameraSinceMs_ = clock_.millis();
  render();
}

void LvglView::applySettings(const Settings& s) {
  startPage_ = s.startPage;
  if (s.flipped != flipped_) {
    flipped_ = s.flipped;
    panel_.setFlipped(flipped_);
    if (gui_ != nullptr) gui_->invalidateAll();
  }
  const ui::Metrics m =
      ui::metricsFor(static_cast<int16_t>(panel_.width()), static_cast<int16_t>(panel_.height()),
                     ui::effectiveDensity(s.uiDensity, caps_.density));
  if (m.density == metrics_.density) return;
  if (gui_ == nullptr) {
    metrics_ = m;  // not built yet: built in this size
  } else {
    rebuildGui(m);
  }
}

void LvglView::rebuildGui(const ui::Metrics& m) {
  const ui::NavState nav = gui_->nav();
  const ui::Gui::SubPage sub = gui_->subPage();
  const bool connection = gui_->connectionShown();
  const bool alert = gui_->alertShown();
  // The snapshot lives only in the panel's memory and the calibration's
  // taps are in screen coordinates: both end here.
  gui_->closeCamera();
  cameraResult_ = false;
  // The Gui deletes its screens unless one is shown: a blank one is, while
  // the old Gui goes and the new one is built.
  lv_obj_t* blank = lv_obj_create(nullptr);
  lv_screen_load(blank);
  delete gui_;
  metrics_ = m;
  gui_ = new ui::Gui(display_, metrics_, caps_);
  gui_->setConfig(ctx_.config);
  gui_->update(data_);
  gui_->setNav(nav);
  if (sub != ui::Gui::SubPage::None) gui_->openSubPage(sub);
  if (connection) gui_->showConnection(data_);
  if (alert) gui_->showAlerts(data_);
  lv_obj_delete(blank);
  render();
}

void LvglView::setBrightness(uint8_t percent) {
  if (percent == brightness_) return;
  brightness_ = percent;
  panel_.setBrightness(percent);
}

void LvglView::showOta(const ViewModel& m) {
  convert(m);
  gui().showOta(data_);
  render();
}

}  // namespace pocket
