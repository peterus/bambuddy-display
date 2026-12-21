#include "ui/gui.h"

#include <string.h>

#include "ui/format.h"
#include "ui/gui_widgets.h"
#include "ui/icons.h"

namespace pocket {
namespace ui {

Gui* Gui::instance_ = nullptr;

namespace {

/// What the status bar shows of the battery (redrawn when it changes).
uint16_t batteryKey(const BatteryInfo& b) {
  if (!b.present) return 0;
  return static_cast<uint16_t>(0x400u | (b.charging ? 0x200u : 0u) | (b.external ? 0x100u : 0u) |
                               b.percent);
}

struct TabInfo {
  const char* icon;
  const char* name;
};

constexpr TabInfo kTabs[] = {
    {icon::kOverview, "Übersicht"}, {icon::kPrinter, "Drucker"},
    {icon::kQueue, "Warteschlange"}, {icon::kToday, "Heute"},
    {icon::kSettings, "Einstellungen"},
};
static_assert(sizeof kTabs / sizeof kTabs[0] == static_cast<size_t>(Tab::Count), "rail items");

/// Inset of the calibration crosshairs from the screen edges.
int16_t calibInset(const Metrics& m) { return m.dim(40); }

intptr_t udInt(lv_event_t* e) { return reinterpret_cast<intptr_t>(lv_event_get_user_data(e)); }
void* toUd(intptr_t v) { return reinterpret_cast<void*>(v); }

void onRail(lv_event_t* e) {
  Gui* g = Gui::instance();
  // Switch at once: an animated slide redraws most of the 800x480 screen
  // for every frame of it.
  if (g != nullptr) g->selectTab(static_cast<Tab>(udInt(e)), false);
}

void onTabview(lv_event_t* e) {
  Gui* g = Gui::instance();
  if (g == nullptr) return;
  lv_obj_t* tv = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
  g->onTabChanged(lv_tabview_get_tab_active(tv));
}

void onRefresh(lv_event_t* /*e*/) {
  if (Gui::instance() != nullptr) Gui::instance()->push(Action::Refresh);
}

void onBell(lv_event_t* /*e*/) {
  if (Gui::instance() != nullptr) Gui::instance()->openSubPage(Gui::SubPage::Log);
}

void onAck(lv_event_t* /*e*/) {
  if (Gui::instance() != nullptr) Gui::instance()->acknowledge();
}

void onRetry(lv_event_t* /*e*/) {
  if (Gui::instance() != nullptr) Gui::instance()->push(Action::Retry);
}

void onContinue(lv_event_t* /*e*/) {
  if (Gui::instance() != nullptr) Gui::instance()->continueFromConnection();
}

void onCameraTap(lv_event_t* /*e*/) {
  if (Gui::instance() != nullptr) Gui::instance()->closeCamera();
}

void onCalibCancel(lv_event_t* /*e*/) {
  if (Gui::instance() != nullptr) Gui::instance()->closeCalibration(false);
}

/// Backdrop of a modal: dims the screen and swallows taps.
lv_obj_t* modalBackdrop() {
  lv_obj_t* bd = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(bd);
  lv_obj_set_size(bd, lv_pct(100), lv_pct(100));
  lv_obj_set_style_bg_color(bd, lv_color_black(), 0);
  lv_obj_set_style_bg_opa(bd, LV_OPA_60, 0);
  lv_obj_add_flag(bd, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_remove_flag(bd, LV_OBJ_FLAG_SCROLLABLE);
  return bd;
}

}  // namespace

// --- Construction -------------------------------------------------------------------

Gui::Gui(lv_display_t* display, const Metrics& m, const GuiCaps& caps)
    : display_(display), m_(m), caps_(caps) {
  instance_ = this;
  applyTheme(display_, m_);
  initStyles(m_);
  buildMain();
  loadScreen(main_);
  stale_ = kAllTabs;
  refreshVisible(false);
}

Gui::~Gui() {
  lv_async_call_cancel(asyncRefresh, this);
  entry_.discard();  // before the top layer goes: its closed overlay waits for a timer
  // Screens other than the active one are not deleted by LVGL itself.
  lv_obj_clean(lv_layer_top());
  lv_obj_t* screens[] = {subScreen_, setupScreen_, connScreen_, cameraScreen_, calibScreen_, main_};
  lv_obj_t* active = lv_display_get_screen_active(display_);
  for (lv_obj_t* s : screens) {
    if (s != nullptr && s != active) lv_obj_delete(s);
  }
  if (active != nullptr) lv_obj_clean(active);
  if (instance_ == this) instance_ = nullptr;
}

const Settings& Gui::settings() const {
  static const Settings kDefaults;
  return data_.settings != nullptr ? *data_.settings : kDefaults;
}

void Gui::loadScreen(lv_obj_t* scr) {
  if (lv_display_get_screen_active(display_) != scr) lv_screen_load(scr);
}

lv_obj_t* Gui::activeBaseScreen() const {
  if (setupScreen_ != nullptr) return setupScreen_;
  return subScreen_ != nullptr ? subScreen_ : main_;
}

void Gui::buildMain() {
  main_ = lv_obj_create(nullptr);
  lv_obj_set_style_bg_color(main_, col(palette::kBackground), 0);
  lv_obj_remove_flag(main_, LV_OBJ_FLAG_SCROLLABLE);

  buildRail(main_);

  lv_obj_t* column = box(main_);
  lv_obj_set_pos(column, m_.railWidth, 0);
  lv_obj_set_size(column, m_.width - m_.railWidth, m_.height);
  lv_obj_set_flex_flow(column, LV_FLEX_FLOW_COLUMN);
  lv_obj_remove_flag(column, LV_OBJ_FLAG_EVENT_BUBBLE);
  buildStatusBar(column);

  tabview_ = lv_tabview_create(column);
  lv_obj_set_width(tabview_, lv_pct(100));
  lv_obj_set_flex_grow(tabview_, 1);
  lv_obj_set_style_bg_opa(tabview_, LV_OPA_TRANSP, 0);
  lv_tabview_set_tab_bar_size(tabview_, 0);
  lv_obj_add_flag(lv_tabview_get_tab_bar(tabview_), LV_OBJ_FLAG_HIDDEN);
  for (size_t i = 0; i < static_cast<size_t>(Tab::Count); ++i) {
    // Only the body scrolls, below a head that stays put: a scroll step
    // redraws the body alone (docs/zephyr.md, "Scrolling").
    lv_obj_t* tab = lv_tabview_add_tab(tabview_, kTabs[i].name);
    lv_obj_set_style_pad_all(tab, 0, 0);
    lv_obj_set_style_pad_gap(tab, 0, 0);
    lv_obj_set_flex_flow(tab, LV_FLEX_FLOW_COLUMN);
    lv_obj_remove_flag(tab, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t* head = vbox(tab, m_.gap);
    lv_obj_set_width(head, lv_pct(100));
    lv_obj_set_style_pad_hor(head, m_.pad, 0);
    lv_obj_set_style_pad_top(head, m_.pad, 0);
    lv_obj_add_flag(head, LV_OBJ_FLAG_HIDDEN);
    lv_obj_t* page = lv_obj_create(tab);
    // Transparent, but with the theme's scrollbar.
    lv_obj_remove_style(page, nullptr, LV_PART_MAIN | LV_STATE_ANY);
    lv_obj_set_width(page, lv_pct(100));
    lv_obj_set_flex_grow(page, 1);
    pageLayout(page, m_);
    heads_[i] = head;
    pages_[i] = page;
  }
  lv_obj_add_event_cb(tabview_, onTabview, LV_EVENT_VALUE_CHANGED, nullptr);
  selectTab(Tab::Overview, false);
}

void Gui::buildRail(lv_obj_t* parent) {
  lv_obj_t* rail = box(parent);
  lv_obj_set_size(rail, m_.railWidth, m_.height);
  lv_obj_set_style_bg_color(rail, col(palette::kRail), 0);
  lv_obj_set_style_bg_opa(rail, LV_OPA_COVER, 0);
  lv_obj_set_flex_flow(rail, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(rail, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_ver(rail, m_.dim(10), 0);
  lv_obj_set_style_pad_gap(rail, m_.dim(6), 0);
  lv_obj_remove_flag(rail, LV_OBJ_FLAG_EVENT_BUBBLE);

  railClock_ = label(rail, m_.fonts.bold, palette::kText, "--:--");
  lv_obj_set_style_pad_bottom(railClock_, m_.dim(6), 0);

  for (size_t i = 0; i < static_cast<size_t>(Tab::Count); ++i) {
    lv_obj_t* b = lv_button_create(rail);
    lv_obj_set_width(b, m_.railWidth - m_.dim(16));
    lv_obj_set_flex_grow(b, 1);
    lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(b, col(palette::kSurfaceHigh), LV_STATE_CHECKED);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(b, col(palette::kSurface), LV_STATE_PRESSED);
    lv_obj_set_style_radius(b, m_.radius, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_pad_all(b, 0, 0);
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(b, 2, 0);
    lv_obj_t* ic = label(b, m_.fonts.title, palette::kTextDim, kTabs[i].icon);
    lv_obj_set_style_text_color(ic, col(palette::kAccent), LV_STATE_CHECKED);
    const char* name = i == static_cast<size_t>(Tab::Queue) ? "Warteliste" : kTabs[i].name;
    if (i == static_cast<size_t>(Tab::Settings)) name = "Optionen";
    lv_obj_t* tl = label(b, m_.fonts.small, palette::kTextDim, name);
    lv_obj_set_style_text_color(tl, col(palette::kText), LV_STATE_CHECKED);
    lv_obj_add_event_cb(b, onRail, LV_EVENT_CLICKED, toUd(static_cast<intptr_t>(i)));
    railButtons_[i] = b;
  }
}

void Gui::buildStatusBar(lv_obj_t* parent) {
  lv_obj_t* bar = box(parent);
  lv_obj_set_size(bar, lv_pct(100), m_.statusHeight);
  lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_left(bar, m_.pad + 2, 0);
  lv_obj_set_style_pad_right(bar, 2, 0);
  lv_obj_remove_flag(bar, LV_OBJ_FLAG_EVENT_BUBBLE);

  lv_obj_t* text = vbox(bar, 0);
  lv_obj_set_flex_grow(text, 1);
  statusTitle_ = labelDots(text, m_.fonts.title, palette::kText, "");
  lv_obj_set_width(statusTitle_, lv_pct(100));
  statusFresh_ = labelDots(text, m_.fonts.small, palette::kTextDim, "");
  lv_obj_set_width(statusFresh_, lv_pct(100));

  statusBattery_ = label(bar, m_.fonts.body, palette::kTextDim, "");
  lv_obj_set_style_pad_hor(statusBattery_, m_.dim(6), 0);
  lv_obj_add_flag(statusBattery_, LV_OBJ_FLAG_HIDDEN);

  statusBell_ = iconButton(bar, m_, icon::kBell, onBell, nullptr, palette::kAmber);
  statusBellCount_ = badge(statusBell_, m_, "0", palette::kRed);
  lv_obj_align(statusBellCount_, LV_ALIGN_TOP_RIGHT, 2, m_.dim(4));
  lv_obj_add_flag(statusBell_, LV_OBJ_FLAG_HIDDEN);
  iconButton(bar, m_, icon::kRefresh, onRefresh, nullptr, palette::kTextDim);
}

// --- Navigation ------------------------------------------------------------------------

void Gui::selectTab(Tab t, bool anim) {
  if (t >= Tab::Count) t = Tab::Overview;
  nav_.tab = t;
  if (subScreen_ != nullptr) closeSubPage();
  lv_tabview_set_active(tabview_, static_cast<uint32_t>(t), anim ? LV_ANIM_ON : LV_ANIM_OFF);
  for (size_t i = 0; i < static_cast<size_t>(Tab::Count); ++i) {
    if (i == static_cast<size_t>(t)) {
      lv_obj_add_state(railButtons_[i], LV_STATE_CHECKED);
    } else {
      lv_obj_remove_state(railButtons_[i], LV_STATE_CHECKED);
    }
  }
  updateChrome();
  // The new page and its neighbours may be waiting for data. Not right
  // here: this often runs inside an event of a widget a rebuild deletes.
  requestRefresh();
}

void Gui::onTabChanged(uint32_t index) {
  if (index < static_cast<uint32_t>(Tab::Count) && static_cast<Tab>(index) != nav_.tab) {
    selectTab(static_cast<Tab>(index), false);
  }
}

void Gui::setNav(const NavState& nav) {
  nav_.printer = nav.printer;
  if (data_.poll != nullptr && nav_.printer >= data_.printerCount()) nav_.printer = 0;
  markStale(Tab::Printer);
  selectTab(nav.tab, false);
}

void Gui::openPrinter(uint8_t index) {
  nav_.printer = index;
  // Rebuilt by the deferred refresh (a chip of this page may be the widget
  // whose click got us here), from the top.
  lv_obj_scroll_to_y(pages_[static_cast<size_t>(Tab::Printer)], 0, LV_ANIM_OFF);
  markStale(Tab::Printer);
  selectTab(Tab::Printer, true);
}

void Gui::markStale(Tab t) { stale_ = static_cast<uint8_t>(stale_ | (1u << static_cast<uint8_t>(t))); }

bool Gui::visible(Tab t) const {
  const int d = static_cast<int>(t) - static_cast<int>(nav_.tab);
  return d >= -1 && d <= 1;  // the page and the ones a swipe reveals
}

void Gui::catchUp() {
  // Before the caller renders: the pages skipped while another screen was
  // up must not show for a frame. Synchronous even with a finger down: that
  // finger is on the screen being closed (its tap may be what closes it),
  // never on a widget of the main screen rebuilt here.
  refreshVisible();
}

void Gui::requestRefresh() {
  if (asyncPending_) return;
  asyncPending_ = true;
  lv_async_call(asyncRefresh, this);
}

void Gui::asyncRefresh(void* self) {
  Gui* g = static_cast<Gui*>(self);
  g->asyncPending_ = false;
  if (g->pointerDown_) {
    g->dirty_ = true;  // tick() catches up once the finger lifts
  } else {
    g->refreshVisible(false);
  }
}

void Gui::invalidateAll() {
  lv_obj_invalidate(lv_display_get_screen_active(display_));
  lv_obj_invalidate(lv_layer_top());
}

// --- Actions -------------------------------------------------------------------------------

void Gui::push(Action a) {
  constexpr uint8_t kCap = sizeof queue_ / sizeof queue_[0];
  if (queued_ >= kCap) return;  // a burst of taps: the oldest requests win
  queue_[queued_].action = a;
  queue_[queued_].edit = SettingEdit{};
  ++queued_;
}

void Gui::editSetting(SettingId id, int32_t value) {
  // A newer value of the same setting replaces a queued one (slider drags).
  for (uint8_t i = 0; i < queued_; ++i) {
    if (queue_[i].action == Action::EditSetting && queue_[i].edit.id == id) {
      queue_[i].edit.value = value;
      return;
    }
  }
  push(Action::EditSetting);
  if (queued_ > 0 && queue_[queued_ - 1].action == Action::EditSetting &&
      queue_[queued_ - 1].edit.id == SettingId::Count) {
    queue_[queued_ - 1].edit = SettingEdit{id, value};
  }
}

Action Gui::takeAction() {
  if (queued_ == 0) return Action::None;
  const Pending p = queue_[0];
  for (uint8_t i = 1; i < queued_; ++i) queue_[i - 1] = queue_[i];
  --queued_;
  if (p.action == Action::EditSetting) edit_ = p.edit;
  // The app runs the test now: its steps and result follow.
  if (p.action == Action::Retry && test_ == TestState::Queued) test_ = TestState::Running;
  return p.action;
}

// --- Data ---------------------------------------------------------------------------------

void Gui::update(const UiData& d) {
  data_ = d;
  if (test_ == TestState::Running) {
    test_ = TestState::Done;  // the test's cycle ended with this data
    fillTestCard();
    if (phoneAwait_) phoneReport();
  }
  if (nav_.printer >= kMaxPrinters ||
      (data_.poll != nullptr && data_.printerCount() > 0 && nav_.printer >= data_.printerCount())) {
    nav_.printer = 0;
  }
  stale_ = kAllTabs;
  subStale_ = true;
  dirty_ = true;
  chromeMinute_ = -1;
  updateChrome();
  if (!pointerDown_) refreshVisible(false);
  if (alertModal_ != nullptr && data_.unacknowledgedAlerts() == 0) {
    lv_obj_delete(alertModal_);
    alertModal_ = nullptr;
  }
}

void Gui::tick(const UiData& d) {
  data_ = d;
  const int64_t minute = d.now / 60;
  if (minute != chromeMinute_ || batteryKey(d.battery) != chromeBattery_) updateChrome();
  if (dirty_ && !pointerDown_) refreshVisible(false);
  // A finished Wi-Fi scan: the list follows (not under a finger).
  if (netList_ != nullptr && config_ != nullptr && !pointerDown_ &&
      config_->scanSeq() != scanShown_) {
    fillNetworkList();
  }
  tickPhone();
}

void Gui::updateChrome() {
  chromeMinute_ = data_.now / 60;
  char buf[48];
  clockText(data_, data_.now, buf, sizeof buf);
  setText(railClock_, buf);

  const char* title = kTabs[static_cast<size_t>(nav_.tab)].name;
  if (nav_.tab == Tab::Printer && nav_.printer < data_.printerCount() &&
      data_.poll->printers[nav_.printer].name[0] != '\0') {
    title = data_.poll->printers[nav_.printer].name;
  }
  setText(statusTitle_, title);

  bool warn = false;
  freshnessText(data_, buf, sizeof buf, warn);
  if (data_.lastAttemptEpoch > 0 && data_.lastOutcome != PollOutcome::Ok && data_.poll != nullptr) {
    // The latest refresh failed: say so next to the age of the data.
    const size_t n = strlen(buf);
    fmt(buf + n, sizeof buf - n, " · %s",
        data_.lastOutcome == PollOutcome::Unreachable ? "offline" : "Fehler");
    warn = true;
  }
  setText(statusFresh_, buf);
  setTextColor(statusFresh_, warn ? palette::kAmber : palette::kTextDim);

  const BatteryInfo& b = data_.battery;
  chromeBattery_ = batteryKey(b);
  setHidden(statusBattery_, !b.present);
  if (b.present) {
    batteryStatusText(b, buf, sizeof buf);
    setText(statusBattery_, buf);
    const Tone t = batteryTone(b);
    setTextColor(statusBattery_, t == Tone::Neutral ? palette::kTextDim : toneHex(t));
  }

  const size_t unack = data_.unacknowledgedAlerts();
  setHidden(statusBell_, unack == 0);
  if (unack > 0) {
    fmt(buf, sizeof buf, "%u", static_cast<unsigned>(unack));
    setText(statusBellCount_, buf);
  }
}

void Gui::refreshVisible(bool all) {
  dirty_ = false;
  if (lv_display_get_screen_active(display_) == main_) {
    // Every page is kept: a page switch then builds nothing, and stale
    // pages are rebuilt ahead, one at a time (`all`: the visible ones now).
    const int active = static_cast<int>(nav_.tab);
    const int n = static_cast<int>(Tab::Count);
    bool rebuiltOther = false;
    // The active page, its neighbours, then the far ones.
    for (int k = 0; k < 2 * n; ++k) {
      const int i = k == 0 ? active : (k % 2 == 1 ? active - (k + 1) / 2 : active + k / 2);
      if (i < 0 || i >= n) continue;
      const Tab t = static_cast<Tab>(i);
      const bool stale = (stale_ & (1u << i)) != 0;
      if (!stale) continue;
      if (all && !visible(t)) {
        dirty_ = true;  // out of sight: tick() builds it later
        continue;
      }
      if (!all && rebuiltOther) {
        dirty_ = true;  // tick() goes on with the next page
        continue;
      }
      rebuildPage(t);
      if (i != active) rebuiltOther = true;
    }
  } else if ((stale_ & kAllTabs) != 0) {
    dirty_ = true;  // main screen hidden: catch up when it is back (tick())
  }
  if (subScreen_ != nullptr && (subStale_ || subRebuild_)) {
    subStale_ = false;
    // Display: the calibration row's text follows the stored calibration;
    // Alarme: the volume row is there for the speaker only. Netzwerk /
    // Bambuddy: only after a change (here or from the shell) or when the
    // save of one failed (their
    // test card follows showConnection() / the test's update()); not on
    // every poll, which would close an open dropdown.
    const bool configPage = subPage_ == SubPage::Network || subPage_ == SubPage::Server;
    if (subRebuild_ || subPage_ == SubPage::Log || subPage_ == SubPage::Info ||
        subPage_ == SubPage::Update ||
        (configPage && config_ != nullptr &&
         (config_->saveFailed() != subSaveFailed_ || config_->changeSeq() != subConfigSeq_)) ||
        (subPage_ == SubPage::Display && settings().touchCalibrated != subCalibrated_) ||
        (subPage_ == SubPage::Alerts && settings().toneOutput != subTone_)) {
      subRebuild_ = false;
      buildSubPageContent();
    } else {
      syncSettingWidgets();
    }
  }
}

void Gui::rebuildPage(Tab t) {
  stale_ = static_cast<uint8_t>(stale_ & ~(1u << static_cast<uint8_t>(t)));
  if (fillInPlace(t)) return;
  lv_obj_t* page = pages_[static_cast<size_t>(t)];
  lv_obj_t* head = heads_[static_cast<size_t>(t)];
  const int32_t y = lv_obj_get_scroll_y(page);
  lv_obj_scroll_to_y(page, 0, LV_ANIM_OFF);
  lv_obj_clean(head);
  lv_obj_clean(page);
  switch (t) {
    case Tab::Overview: buildOverview(head, page); break;
    case Tab::Printer: buildPrinter(head, page); break;
    case Tab::Queue: buildQueue(head, page); break;
    case Tab::Today: buildToday(head, page); break;
    case Tab::Settings: buildSettings(page); break;
    case Tab::Count: break;
  }
  showHead(t);
  if (y > 0) {
    lv_obj_update_layout(page);
    const int32_t bottom = lv_obj_get_scroll_bottom(page);
    lv_obj_scroll_to_y(page, y < bottom ? y : (bottom > 0 ? bottom : 0), LV_ANIM_OFF);
  }
}

void Gui::showHead(Tab t) {
  lv_obj_t* head = heads_[static_cast<size_t>(t)];
  // Below a head, the body starts a gap further down, as if both scrolled.
  const bool shown = lv_obj_get_child_count(head) > 0;
  setHidden(head, !shown);
  lv_obj_set_style_pad_top(pages_[static_cast<size_t>(t)], shown ? m_.gap : m_.pad, 0);
}

// --- Connection screen -------------------------------------------------------------------

bool Gui::connectionShown() const {
  return connScreen_ != nullptr && lv_display_get_screen_active(display_) == connScreen_;
}

void Gui::showConnection(const UiData& d) {
  data_ = d;
  if (configShown()) {
    // The steps of a test (asked for here, or after a change) go to the
    // test card of the page the user is on.
    test_ = TestState::Running;
    fillTestCard();
    return;
  }
  buildConnection(d);
  loadScreen(connScreen_);
}

void Gui::buildConnection(const UiData& d) {
  if (connScreen_ == nullptr) {
    connScreen_ = lv_obj_create(nullptr);
    lv_obj_set_style_bg_color(connScreen_, col(palette::kBackground), 0);
  }
  lv_obj_clean(connScreen_);
  lv_obj_t* body = vbox(connScreen_, m_.gap);
  lv_obj_set_size(body, lv_pct(100), lv_pct(100));
  lv_obj_set_style_pad_all(body, m_.pad * 2, 0);
  lv_obj_remove_flag(body, LV_OBJ_FLAG_EVENT_BUBBLE);
  lv_obj_add_flag(body, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t* head = hbox(body, m_.gap);
  label(head, m_.fonts.title, palette::kAccent, icon::kPrinter);
  label(head, m_.fonts.title, palette::kText, "Bambuddy Pocket");

  const ConnectionInfo& c = d.connection;
  bool failed = false;
  static const char* const kStepIcons[] = {icon::kWifi, icon::kServer, icon::kKey, icon::kData};
  lv_obj_t* steps = card(body, m_);
  lv_obj_set_style_pad_gap(steps, m_.gap, 0);
  for (size_t i = 0; i < static_cast<size_t>(ConnStep::Count); ++i) {
    const ConnStep step = static_cast<ConnStep>(i);
    const StepState st = c.step(step);
    lv_obj_t* row = hbox(steps, m_.gap * 2);
    lv_obj_set_width(row, lv_pct(100));
    lv_obj_t* slot = box(row);
    const int16_t slotSize = m_.dim(36);
    lv_obj_set_size(slot, slotSize, slotSize);
    switch (st) {
      case StepState::Active: {
        lv_obj_t* sp = lv_spinner_create(slot);
        lv_obj_set_size(sp, slotSize, slotSize);
        lv_obj_set_style_arc_width(sp, m_.dim(5), LV_PART_MAIN);
        lv_obj_set_style_arc_width(sp, m_.dim(5), LV_PART_INDICATOR);
        lv_obj_set_style_arc_color(sp, col(palette::kBlue), LV_PART_INDICATOR);
        break;
      }
      case StepState::Ok:
        lv_obj_center(label(slot, m_.fonts.title, palette::kGreen, icon::kOk));
        break;
      case StepState::Failed:
        failed = true;
        lv_obj_center(label(slot, m_.fonts.title, palette::kRed, icon::kFailed));
        break;
      case StepState::Pending:
        lv_obj_center(dot(slot, m_.dim(12), palette::kSurfaceHigh, 0, 0));
        break;
    }
    label(row, m_.fonts.body, palette::kTextDim, kStepIcons[i]);
    lv_obj_t* name = label(row, m_.fonts.bold,
                           st == StepState::Pending ? palette::kTextFaint : palette::kText,
                           connStepLabel(step));
    (void)name;
    if (step == ConnStep::Server && c.server[0] != '\0') {
      lv_obj_t* srv = labelDots(row, m_.fonts.small, palette::kTextDim, c.server);
      lv_obj_set_flex_grow(srv, 1);
    }
  }
  connStay_ = failed;
  if (failed) {
    char buf[64];
    lv_obj_t* err = hbox(body, m_.gap);
    label(err, m_.fonts.body, palette::kRed, icon::kWarning);
    label(err, m_.fonts.bold, palette::kRed, connErrorText(c.error, c.httpStatus, buf, sizeof buf));
    lv_obj_t* btns = hbox(body, m_.gap);
    lv_obj_set_width(btns, lv_pct(100));
    lv_obj_set_flex_align(btns, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_top(btns, m_.gap, 0);
    if (d.poll != nullptr) {
      button(btns, m_, nullptr, "Weiter", onContinue, nullptr);
    }
    button(btns, m_, icon::kRefresh, "Erneut", onRetry, nullptr, palette::kAccent,
           palette::kOnColor);
  } else {
    lv_obj_t* hint = label(body, m_.fonts.small, palette::kTextDim, "Verbinde …");
    (void)hint;
  }
}

void Gui::showMain() {
  connStay_ = false;
  if (connScreen_ == nullptr) return;
  loadScreen(activeBaseScreen());
  lv_obj_delete(connScreen_);
  connScreen_ = nullptr;
  catchUp();
}

void Gui::continueFromConnection() { showMain(); }

// --- Alerts --------------------------------------------------------------------------------

void Gui::showAlerts(const UiData& d) {
  data_ = d;
  if (cameraScreen_ != nullptr) closeCamera();
  // An alert ends a calibration in progress: its taps on the modal must not
  // count as crosshair taps (the user starts the calibration again).
  if (calibScreen_ != nullptr && d.unacknowledgedAlerts() > 0) closeCalibration(false);
  updateChrome();
  const AlertLog* log = d.alerts;
  const size_t unack = log != nullptr ? log->unacknowledgedCount() : 0;
  // The newest unacknowledged entry.
  const AlertLogEntry* entry = nullptr;
  for (size_t i = 0; log != nullptr && i < log->size(); ++i) {
    if (!log->newest(i).acknowledged) {
      entry = &log->newest(i);
      break;
    }
  }
  if (alertModal_ != nullptr) {
    // The refresh while alerting repeats showAlerts(): keep the modal (and
    // a finger on its button) when it already shows this alert.
    if (entry != nullptr && unack == alertShownCount_ && entry->event.epoch == alertShownEpoch_ &&
        entry->event.kind == alertShownKind_ && entry->event.printerId == alertPrinterId_) {
      return;
    }
    lv_obj_delete(alertModal_);
    alertModal_ = nullptr;
  }
  if (entry == nullptr) return;
  const AlertEvent& e = entry->event;
  alertPrinterId_ = e.printerId;
  alertShownEpoch_ = e.epoch;
  alertShownKind_ = e.kind;
  alertShownCount_ = unack;

  alertModal_ = modalBackdrop();
  lv_obj_t* c = card(alertModal_, m_, palette::kSurface);
  // As wide as the density's text needs, never past the screen.
  const int16_t width = m_.dim(560);
  lv_obj_set_width(c, width < m_.width - 2 * m_.pad ? width : m_.width - 2 * m_.pad);
  lv_obj_set_style_max_height(c, m_.height - 2 * m_.pad, 0);
  lv_obj_center(c);
  lv_obj_set_style_pad_all(c, m_.pad * 2, 0);
  lv_obj_set_style_pad_gap(c, m_.gap, 0);
  lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  const uint32_t tone = toneHex(alertToneOf(e.kind));
  lv_obj_set_style_border_color(c, col(tone), 0);
  lv_obj_set_style_border_width(c, 2, 0);

  const char* ic = icon::kWarning;
  if (e.kind == AlertKind::PrintFinished) ic = icon::kFinished;
  if (e.kind == AlertKind::PreFinish) ic = icon::kHourglass;
  if (e.kind == AlertKind::PrintFailed) ic = icon::kFailed;
  if (e.kind == AlertKind::PrintPaused) ic = icon::kPause;
  lv_obj_t* head = hbox(c, m_.gap * 2);
  label(head, m_.fonts.hero, tone, ic);
  lv_obj_t* titles = vbox(head, 0);
  label(titles, m_.fonts.title, palette::kText, alertTitle(e.kind));
  char buf[kAlertDetailLen + 48];
  char when[16];
  alertTime(d, e.epoch, when, sizeof when);
  if (e.printerName[0] != '\0') {
    fmt(buf, sizeof buf, "%s · %s", e.printerName, when);
  } else {
    fmt(buf, sizeof buf, "%s", when);
  }
  label(titles, m_.fonts.small, palette::kTextDim, buf);

  alertText(e, buf, sizeof buf);
  if (buf[0] != '\0') {
    lv_obj_t* t = label(c, m_.fonts.body, palette::kText, buf);
    lv_obj_set_width(t, lv_pct(100));
    lv_label_set_long_mode(t, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
  }
  const size_t more = log->unacknowledgedCount() - 1;
  if (more > 0) {
    fmt(buf, sizeof buf, "+ %u weitere Meldung%s", static_cast<unsigned>(more),
        more == 1 ? "" : "en");
    label(c, m_.fonts.small, palette::kAmber, buf);
  }
  lv_obj_t* ok = button(c, m_, icon::kCheck, more > 0 ? "Alle bestätigen" : "OK", onAck,
                        nullptr, palette::kAccent, palette::kOnColor);
  lv_obj_set_width(ok, lv_pct(100));
  lv_obj_set_height(ok, m_.touchMin + m_.dim(16));
}

void Gui::acknowledge() {
  push(Action::Acknowledge);
  if (alertModal_ != nullptr) {
    lv_obj_delete(alertModal_);
    alertModal_ = nullptr;
  }
  // Continue where the alert happened.
  if (alertPrinterId_ >= 0 && data_.poll != nullptr) {
    for (uint8_t i = 0; i < data_.printerCount(); ++i) {
      if (data_.poll->printers[i].id == alertPrinterId_) {
        if (subScreen_ != nullptr) closeSubPage();
        openPrinter(i);
        break;
      }
    }
  }
  alertPrinterId_ = -1;
}

// --- Modals --------------------------------------------------------------------------------

void Gui::closeModal() {
  if (phoneShown_) {
    // The dialog goes: the server with it.
    phoneShown_ = false;
    if (config_ != nullptr) config_->phoneStop();
  }
  phoneBody_ = phoneTime_ = phoneLockLabel_ = nullptr;
  if (modal_ != nullptr) lv_obj_delete(modal_);
  modal_ = nullptr;
  pickerRoller_ = nullptr;
}

// --- Camera ---------------------------------------------------------------------------------

void Gui::openCamera() {
  if (data_.poll == nullptr || nav_.printer >= data_.printerCount()) return;
  cameraPrinterId_ = data_.poll->printers[nav_.printer].id;
  if (cameraScreen_ == nullptr) {
    cameraScreen_ = lv_obj_create(nullptr);
    lv_obj_set_style_bg_color(cameraScreen_, lv_color_black(), 0);
    lv_obj_remove_flag(cameraScreen_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(cameraScreen_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(cameraScreen_, onCameraTap, LV_EVENT_CLICKED, nullptr);
    cameraLabel_ = label(cameraScreen_, m_.fonts.body, palette::kTextDim, "");
    lv_obj_set_width(cameraLabel_, lv_pct(90));
    lv_obj_set_style_text_align(cameraLabel_, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(cameraLabel_, LV_LABEL_LONG_WRAP);
    lv_obj_center(cameraLabel_);
  }
  // Static text only (no spinner): the snapshot is drawn over this screen
  // and nothing on it may be redrawn afterwards.
  char buf[96];
  fmt(buf, sizeof buf, "%s\nLade Kamerabild …\n\nTippen zum Schließen", icon::kCamera);
  lv_label_set_text(cameraLabel_, buf);
  loadScreen(cameraScreen_);
  push(Action::Camera);
}

Rect Gui::cameraViewport() const { return Rect{0, 0, m_.width, m_.height}; }

void Gui::showCameraResult(const CameraInfo& info) {
  if (cameraScreen_ == nullptr) return;
  const char* text = nullptr;
  switch (info.state) {
    case CameraState::Shown:
    case CameraState::Loading:
      return;  // the image is on the panel: do not touch the screen
    case CameraState::NoCamera: text = "Keine Kamera verfügbar"; break;
    case CameraState::Unauthorized: text = "Kamera nicht erlaubt (API-Schlüssel)"; break;
    case CameraState::Unreachable: text = "Server nicht erreichbar"; break;
    case CameraState::Failed: text = "Bild konnte nicht geladen werden"; break;
  }
  char buf[128];
  fmt(buf, sizeof buf, "%s\n%s%s%s\n\nTippen zum Schließen", icon::kWarning, text,
      info.detail[0] != '\0' ? "\n" : "", info.detail);
  lv_label_set_text(cameraLabel_, buf);
  lv_obj_set_style_text_color(cameraLabel_, col(palette::kAmber), 0);
  // The failed decode may have left part of an image: clear it all.
  lv_obj_invalidate(cameraScreen_);
}

void Gui::closeCamera() {
  if (cameraScreen_ == nullptr) return;
  loadScreen(connScreen_ != nullptr && connStay_ ? connScreen_ : activeBaseScreen());
  lv_obj_delete(cameraScreen_);
  cameraScreen_ = nullptr;
  cameraLabel_ = nullptr;
  catchUp();
}

// --- Touch calibration ----------------------------------------------------------------------

void Gui::openCalibration() {
  if (calibScreen_ != nullptr) return;
  calibScreen_ = lv_obj_create(nullptr);
  lv_obj_set_style_bg_color(calibScreen_, lv_color_black(), 0);
  lv_obj_remove_flag(calibScreen_, LV_OBJ_FLAG_SCROLLABLE);
  calibLabel_ = label(calibScreen_, m_.fonts.body, palette::kText, "");
  lv_obj_set_width(calibLabel_, lv_pct(70));
  lv_obj_set_style_text_align(calibLabel_, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_long_mode(calibLabel_, LV_LABEL_LONG_WRAP);
  lv_obj_align(calibLabel_, LV_ALIGN_CENTER, 0, -m_.touchMin / 2);
  lv_obj_t* cancel = button(calibScreen_, m_, nullptr, "Abbrechen", onCalibCancel, nullptr);
  lv_obj_align(cancel, LV_ALIGN_CENTER, 0, m_.touchMin);
  // Crosshair: two bars and a ring, centred on the target.
  const int16_t size = m_.dim(48);
  calibCross_ = box(calibScreen_);
  lv_obj_set_size(calibCross_, size, size);
  lv_obj_t* h = box(calibCross_);
  lv_obj_set_size(h, size, 2);
  lv_obj_set_style_bg_color(h, col(palette::kRed), 0);
  lv_obj_set_style_bg_opa(h, LV_OPA_COVER, 0);
  lv_obj_center(h);
  lv_obj_t* v = box(calibCross_);
  lv_obj_set_size(v, 2, size);
  lv_obj_set_style_bg_color(v, col(palette::kRed), 0);
  lv_obj_set_style_bg_opa(v, LV_OPA_COVER, 0);
  lv_obj_center(v);
  lv_obj_t* r = dot(calibCross_, size / 2, palette::kRed, palette::kRed, 2);
  lv_obj_set_style_bg_opa(r, LV_OPA_TRANSP, 0);
  lv_obj_center(r);
  calibIndex_ = 0;
  calibDown_ = false;
  loadScreen(calibScreen_);
  touchSample(TouchSample{});  // positions the first crosshair
}

void Gui::touchSample(const TouchSample& s) {
  if (calibScreen_ == nullptr || alertModal_ != nullptr || modal_ != nullptr) return;
  if (s.pressed) {
    calibDown_ = true;
    calibLast_ = s;
    return;
  }
  if (calibDown_) {
    calibDown_ = false;
    // Taps near the "Abbrechen" button belong to LVGL.
    const int16_t cx = m_.width / 2, cy = m_.height / 2;
    const bool nearCentre = calibLast_.point.x > cx - m_.width / 4 &&
                            calibLast_.point.x < cx + m_.width / 4 &&
                            calibLast_.point.y > cy - m_.height / 4 &&
                            calibLast_.point.y < cy + m_.height / 4;
    if (!nearCentre && calibIndex_ < 4) {
      calibRawX_[calibIndex_] = calibLast_.rawX;
      calibRawY_[calibIndex_] = calibLast_.rawY;
      ++calibIndex_;
    }
  }
  const char* note = nullptr;
  if (calibIndex_ == 4) {
    TouchCalibration c;
    if (calibrationFromTaps(calibRawX_, calibRawY_, m_.width, m_.height, calibInset(m_), c)) {
      calibration_ = c;
      push(Action::SaveCalibration);
      closeCalibration(true);
      return;
    }
    calibIndex_ = 0;
    note = "Ungenau – bitte noch einmal.";
  }
  const TouchPoint t = calibrationTarget(calibIndex_, m_.width, m_.height, calibInset(m_));
  const bool flipped = settings().flipped;
  const int16_t x = flipped ? static_cast<int16_t>(m_.width - 1 - t.x) : t.x;
  const int16_t y = flipped ? static_cast<int16_t>(m_.height - 1 - t.y) : t.y;
  const int16_t half = static_cast<int16_t>(lv_obj_get_width(calibCross_) / 2);
  lv_obj_set_pos(calibCross_, x - half, y - half);
  char buf[96];
  fmt(buf, sizeof buf, "%s%sTippe genau auf die Mitte des Kreuzes (%u/4).", note ? note : "",
      note ? "\n" : "", static_cast<unsigned>(calibIndex_ + 1));
  lv_label_set_text(calibLabel_, buf);
}

void Gui::closeCalibration(bool /*saved*/) {
  if (calibScreen_ == nullptr) return;
  loadScreen(activeBaseScreen());
  lv_obj_delete(calibScreen_);
  calibScreen_ = nullptr;
  calibCross_ = nullptr;
  calibLabel_ = nullptr;
  catchUp();
}

}  // namespace ui
}  // namespace pocket
