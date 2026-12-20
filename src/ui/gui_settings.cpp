// Einstellungen: the grouped list on the settings tab and its sub pages
// (built when opened, deleted on "zurück"), the time picker and the factory
// reset dialog.

#include <stdio.h>
#include <string.h>

#include "core/settings.h"
#include "ui/format.h"
#include "ui/gui.h"
#include "ui/gui_widgets.h"
#include "ui/icons.h"

namespace pocket {
namespace ui {

namespace {

void* toUd(intptr_t v) { return reinterpret_cast<void*>(v); }
intptr_t udInt(lv_event_t* e) { return reinterpret_cast<intptr_t>(lv_event_get_user_data(e)); }

// --- Option lists of the dropdowns (values in setSetting() units) ---------------------

struct Choice {
  SettingId id;
  const char* options;  ///< LVGL dropdown options, '\n' separated
  const int32_t* values;
  uint8_t count;
};

constexpr int32_t kPollValues[] = {5, 10, 15, 30, 60};
constexpr int32_t kLeadValues[] = {2, 5, 10, 15, 30};
constexpr int32_t kIdleValues[] = {15, 30, 60, 120, 300};
constexpr int32_t kMainsValues[] = {15, 30, 60, 120, 300};
constexpr int32_t kStartValues[] = {0, 1, 2, 3, 4};
constexpr int32_t kMotionValues[] = {1, 2, 3};
constexpr int32_t kDensityValues[] = {1, 2, 3};
constexpr int32_t kToneValues[] = {0, 1};

const Choice kChoices[] = {
    {SettingId::PollInterval, "alle 5 min\nalle 10 min\nalle 15 min\nalle 30 min\nalle 60 min",
     kPollValues, 5},
    {SettingId::PreFinishLead, "2 min vorher\n5 min vorher\n10 min vorher\n15 min vorher\n30 min vorher",
     kLeadValues, 5},
    {SettingId::IdleTimeout, "nach 15 s\nnach 30 s\nnach 1 min\nnach 2 min\nnach 5 min", kIdleValues,
     5},
    {SettingId::MainsRefresh, "alle 15 s\nalle 30 s\nalle 1 min\nalle 2 min\nalle 5 min",
     kMainsValues, 5},
    {SettingId::StartPageId, "Zuletzt gezeigt\nÜbersicht\nDrucker\nWarteschlange\nHeute",
     kStartValues, 5},
    {SettingId::MotionSensitivityId, "niedrig\nmittel\nhoch", kMotionValues, 3},
    {SettingId::UiDensityId, "Kompakt\nNormal\nGroß", kDensityValues, 3},
    {SettingId::ToneOutputId, "Summer\nLautsprecher", kToneValues, 2},
};

const char* densityName(UiDensity d) {
  switch (d) {
    case UiDensity::Compact: return "Kompakt";
    case UiDensity::Large: return "Groß";
    default: break;
  }
  return "Normal";
}

const Choice* choiceOf(SettingId id) {
  for (const Choice& c : kChoices) {
    if (c.id == id) return &c;
  }
  return nullptr;
}

int32_t choiceIndex(const Choice& c, int32_t value) {
  for (uint8_t i = 0; i < c.count; ++i) {
    if (c.values[i] == value) return i;
  }
  return 0;
}

// --- Event callbacks ----------------------------------------------------------------------

void onSwitch(lv_event_t* e) {
  Gui* g = Gui::instance();
  if (g == nullptr) return;
  lv_obj_t* sw = static_cast<lv_obj_t*>(lv_event_get_target(e));
  g->editSetting(static_cast<SettingId>(udInt(e)), lv_obj_has_state(sw, LV_STATE_CHECKED) ? 1 : 0);
}

void onDropdown(lv_event_t* e) {
  Gui* g = Gui::instance();
  if (g == nullptr) return;
  const SettingId id = static_cast<SettingId>(udInt(e));
  const Choice* c = choiceOf(id);
  if (c == nullptr) return;
  const uint32_t sel = lv_dropdown_get_selected(static_cast<lv_obj_t*>(lv_event_get_target(e)));
  if (sel >= c->count) return;
  int32_t v = c->values[sel];
  // The board's own size is Auto: a later board default still applies.
  if (id == SettingId::UiDensityId && v == static_cast<int32_t>(g->caps().density)) {
    v = static_cast<int32_t>(UiDensity::Auto);
  }
  g->editSetting(id, v);
}

/// Percent sliders (Helligkeit, Lautstärke): 1..10 for 10..100 %.
void onSlider(lv_event_t* e) {
  Gui* g = Gui::instance();
  if (g == nullptr) return;
  const int32_t v = lv_slider_get_value(static_cast<lv_obj_t*>(lv_event_get_target(e)));
  g->editSetting(static_cast<SettingId>(udInt(e)), v * 10);
}

void onTimeRow(lv_event_t* e) {
  if (Gui::instance() != nullptr) Gui::instance()->openTimePicker(static_cast<SettingId>(udInt(e)));
}

void onOpenSub(lv_event_t* e) {
  if (Gui::instance() != nullptr) Gui::instance()->openSubPage(static_cast<Gui::SubPage>(udInt(e)));
}

void onBack(lv_event_t* /*e*/) {
  if (Gui::instance() != nullptr) Gui::instance()->closeSubPage();
}

void onSubGesture(lv_event_t* /*e*/) {
  lv_indev_t* in = lv_indev_active();
  if (in != nullptr && lv_indev_get_gesture_dir(in) == LV_DIR_RIGHT && Gui::instance() != nullptr) {
    Gui::instance()->closeSubPage();
  }
}

void onReset(lv_event_t* /*e*/) {
  if (Gui::instance() != nullptr) Gui::instance()->openConfirmReset();
}

void onResetConfirmed(lv_event_t* /*e*/) {
  Gui* g = Gui::instance();
  if (g == nullptr) return;
  g->closeModal();
  g->push(Action::FactoryReset);
}

void onModalCancel(lv_event_t* /*e*/) {
  if (Gui::instance() != nullptr) Gui::instance()->closeModal();
}

void onCalibrate(lv_event_t* /*e*/) {
  if (Gui::instance() != nullptr) Gui::instance()->openCalibration();
}

void onOta(lv_event_t* e) {
  if (Gui::instance() != nullptr) Gui::instance()->push(static_cast<Action>(udInt(e)));
}

void onTestTone(lv_event_t* /*e*/) {
  if (Gui::instance() != nullptr) Gui::instance()->push(Action::TestTone);
}

void onAckAll(lv_event_t* /*e*/) {
  if (Gui::instance() != nullptr) Gui::instance()->acknowledge();
}

// --- Rows -----------------------------------------------------------------------------------

/// A row of a settings group: icon, title (+ value line), right-side slot.
/// Returns the row; `slot` receives the container for the control.
lv_obj_t* settingRow(lv_obj_t* parent, const Metrics& m, const char* ic, const char* title,
                     const char* sub, lv_obj_t** slot) {
  lv_obj_t* row = box(parent);
  lv_obj_set_width(row, lv_pct(100));
  lv_obj_set_style_min_height(row, m.rowHeight, 0);
  lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_hor(row, m.pad, 0);
  lv_obj_set_style_pad_gap(row, m.gap * 2, 0);
  if (ic != nullptr) {
    lv_obj_t* i = label(row, m.fonts.body, palette::kAccent, ic);
    lv_obj_set_width(i, m.dim(30));
  }
  lv_obj_t* text = vbox(row, 0);
  lv_obj_set_flex_grow(text, 1);
  lv_obj_t* t = label(text, m.fonts.body, palette::kText, title);
  lv_obj_set_width(t, lv_pct(100));
  lv_label_set_long_mode(t, LV_LABEL_LONG_WRAP);
  if (sub != nullptr && sub[0] != '\0') {
    lv_obj_t* s = labelDots(text, m.fonts.small, palette::kTextDim, sub);
    lv_obj_set_width(s, lv_pct(100));
  }
  if (slot != nullptr) *slot = hbox(row, m.gap);
  return row;
}

/// Group card without padding; rows are separated by hairlines.
lv_obj_t* group(lv_obj_t* parent, const Metrics& m) {
  lv_obj_t* g = card(parent, m);
  lv_obj_set_style_pad_all(g, 0, 0);
  lv_obj_set_style_pad_gap(g, 0, 0);
  return g;
}

void divider(lv_obj_t* parent) {
  lv_obj_t* d = box(parent);
  lv_obj_set_size(d, lv_pct(100), 1);
  lv_obj_set_style_bg_color(d, col(palette::kBorder), 0);
  lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
}

/// Tappable navigation row with a chevron.
lv_obj_t* navRow(lv_obj_t* parent, const Metrics& m, const char* ic, const char* title,
                 const char* value, lv_event_cb_t cb, void* ud, uint32_t titleHex = palette::kText) {
  lv_obj_t* slot = nullptr;
  lv_obj_t* row = settingRow(parent, m, ic, title, nullptr, &slot);
  lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_remove_flag(row, LV_OBJ_FLAG_EVENT_BUBBLE);
  lv_obj_set_style_bg_color(row, col(palette::kSurfaceHigh), LV_STATE_PRESSED);
  lv_obj_set_style_bg_opa(row, LV_OPA_COVER, LV_STATE_PRESSED);
  lv_obj_set_style_radius(row, m.radius, 0);
  if (titleHex != palette::kText) {
    lv_obj_t* text = lv_obj_get_child(row, 1);
    lv_obj_set_style_text_color(lv_obj_get_child(text, 0), col(titleHex), 0);
  }
  if (value != nullptr && value[0] != '\0') {
    label(slot, m.fonts.small, palette::kTextDim, value);
  }
  label(slot, m.fonts.body, palette::kTextFaint, icon::kRight);
  lv_obj_add_event_cb(row, cb, LV_EVENT_CLICKED, ud);
  return row;
}

void keyValue(lv_obj_t* parent, const Metrics& m, const char* key, const char* value,
              uint32_t valueHex = palette::kText) {
  lv_obj_t* row = hbox(parent, m.gap);
  lv_obj_set_width(row, lv_pct(100));
  lv_obj_t* k = label(row, m.fonts.small, palette::kTextDim, key);
  lv_obj_set_width(k, lv_pct(45));
  lv_obj_t* v = label(row, m.fonts.body, valueHex, value);
  lv_obj_set_flex_grow(v, 1);
  lv_label_set_long_mode(v, LV_LABEL_LONG_WRAP);
}

}  // namespace

// --- Settings tab ------------------------------------------------------------------------------

void Gui::buildSettings(lv_obj_t* page) {
  const Settings& s = settings();
  char buf[48];

  lv_obj_t* g = group(page, m_);
  fmt(buf, sizeof buf, "%s%u %%", s.autoBrightness && caps_.lightSensor ? "auto · " : "",
      static_cast<unsigned>(s.brightness));
  const size_t n = strlen(buf);
  fmt(buf + n, sizeof buf - n, " · %s", densityName(m_.density));
  navRow(g, m_, icon::kSun, "Anzeige", buf, onOpenSub, toUd(static_cast<intptr_t>(SubPage::Display)));
  divider(g);
  navRow(g, m_, icon::kSound, "Alarme", s.beepEnabled ? "Töne an" : "Töne aus",
         onOpenSub, toUd(static_cast<intptr_t>(SubPage::Alerts)));
  divider(g);
  if (s.quietEnabled) {
    char a[8], b[8];
    minuteText(s.quietStartMin, a, sizeof a);
    minuteText(s.quietEndMin, b, sizeof b);
    fmt(buf, sizeof buf, "%s–%s", a, b);
  } else {
    fmt(buf, sizeof buf, "aus");
  }
  navRow(g, m_, icon::kMoon, "Ruhezeiten", buf, onOpenSub,
         toUd(static_cast<intptr_t>(SubPage::Quiet)));
  divider(g);
  fmt(buf, sizeof buf, "alle %u min", static_cast<unsigned>(s.pollIntervalMin));
  navRow(g, m_, icon::kRefresh, "Aktualisierung", buf, onOpenSub,
         toUd(static_cast<intptr_t>(SubPage::Refresh)));

  g = group(page, m_);
  const size_t unack = data_.unacknowledgedAlerts();
  if (unack > 0) {
    fmt(buf, sizeof buf, "%u neu", static_cast<unsigned>(unack));
  } else {
    fmt(buf, sizeof buf, "%u", static_cast<unsigned>(data_.alertCount()));
  }
  navRow(g, m_, icon::kBell, "Meldungen", buf, onOpenSub, toUd(static_cast<intptr_t>(SubPage::Log)));
  divider(g);
  navRow(g, m_, icon::kDownload, "Firmware-Update",
         data_.ota.announced[0] != '\0' ? data_.ota.announced : "", onOpenSub,
         toUd(static_cast<intptr_t>(SubPage::Update)));
  divider(g);
  navRow(g, m_, icon::kInfo, "Info", data_.info.firmware, onOpenSub,
         toUd(static_cast<intptr_t>(SubPage::Info)));

  g = group(page, m_);
  navRow(g, m_, icon::kReset, "Werkseinstellungen", nullptr, onReset, nullptr, palette::kRed);
}

// --- Sub pages ------------------------------------------------------------------------------------

namespace {

const char* subTitle(Gui::SubPage p) {
  switch (p) {
    case Gui::SubPage::Display: return "Anzeige";
    case Gui::SubPage::Alerts: return "Alarme";
    case Gui::SubPage::Quiet: return "Ruhezeiten";
    case Gui::SubPage::Refresh: return "Aktualisierung";
    case Gui::SubPage::Log: return "Meldungen";
    case Gui::SubPage::Update: return "Firmware-Update";
    case Gui::SubPage::Info: return "Info";
    case Gui::SubPage::None: break;
  }
  return "";
}

}  // namespace

void Gui::openSubPage(SubPage p) {
  if (subScreen_ != nullptr) closeSubPage();
  closeModal();
  subPage_ = p;
  subScreen_ = lv_obj_create(nullptr);
  lv_obj_set_style_bg_color(subScreen_, col(palette::kBackground), 0);
  lv_obj_remove_flag(subScreen_, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_flex_flow(subScreen_, LV_FLEX_FLOW_COLUMN);
  lv_obj_add_event_cb(subScreen_, onSubGesture, LV_EVENT_GESTURE, nullptr);

  lv_obj_t* head = hbox(subScreen_, m_.gap);
  lv_obj_set_size(head, lv_pct(100), m_.statusHeight);
  lv_obj_set_style_pad_hor(head, m_.pad / 2, 0);
  lv_obj_remove_flag(head, LV_OBJ_FLAG_EVENT_BUBBLE);
  iconButton(head, m_, icon::kLeft, onBack, nullptr);
  label(head, m_.fonts.title, palette::kText, subTitle(p));

  subContent_ = lv_obj_create(subScreen_);
  lv_obj_remove_style_all(subContent_);
  lv_obj_set_width(subContent_, lv_pct(100));
  lv_obj_set_flex_grow(subContent_, 1);
  lv_obj_add_flag(subContent_, LV_OBJ_FLAG_SCROLLABLE);
  pageLayout(subContent_, m_);
  // A centred column: 640 px, wider for Groß.
  int16_t content = m_.dim(640) > 640 ? m_.dim(640) : 640;
  if (content > m_.width - 2 * m_.pad) content = static_cast<int16_t>(m_.width - 2 * m_.pad);
  lv_obj_set_style_pad_hor(subContent_, (m_.width - content) / 2, 0);
  buildSubPageContent();
  loadScreen(subScreen_);
  if (p == SubPage::Update) push(Action::OtaCheck);
}

void Gui::closeSubPage() {
  if (subScreen_ == nullptr) return;
  closeModal();
  lv_obj_t* old = subScreen_;
  subScreen_ = nullptr;
  subContent_ = nullptr;
  subPage_ = SubPage::None;
  bindingCount_ = 0;
  if (lv_display_get_screen_active(display_) == old) loadScreen(main_);
  lv_obj_delete(old);
  requestRefresh();
}

void Gui::buildSubPageContent() {
  if (subContent_ == nullptr) return;
  const int32_t y = lv_obj_get_scroll_y(subContent_);
  lv_obj_scroll_to_y(subContent_, 0, LV_ANIM_OFF);
  lv_obj_clean(subContent_);
  bindingCount_ = 0;
  lv_obj_t* parent = subContent_;
  const Settings& s = settings();
  subCalibrated_ = s.touchCalibrated;
  subTone_ = s.toneOutput;
  char buf[96];

  auto bind = [this](lv_obj_t* obj, SettingId id) {
    if (bindingCount_ < sizeof bindings_ / sizeof bindings_[0]) {
      bindings_[bindingCount_++] = SettingBinding{obj, id};
    }
  };
  auto switchRow = [&](lv_obj_t* g, const char* ic, const char* title, const char* sub,
                       SettingId id) {
    lv_obj_t* slot = nullptr;
    settingRow(g, m_, ic, title, sub, &slot);
    lv_obj_t* sw = lv_switch_create(slot);
    const int16_t h = m_.dim(44);
    lv_obj_set_size(sw, m_.dim(84), h);
    // A small switch still takes a finger-sized tap.
    if (h < m_.touchMin) lv_obj_set_ext_click_area(sw, (m_.touchMin - h) / 2);
    if (settingValue(s, id) != 0) lv_obj_add_state(sw, LV_STATE_CHECKED);
    lv_obj_add_event_cb(sw, onSwitch, LV_EVENT_VALUE_CHANGED, toUd(static_cast<intptr_t>(id)));
    bind(sw, id);
  };
  auto dropdownRow = [&](lv_obj_t* g, const char* ic, const char* title, SettingId id) {
    lv_obj_t* slot = nullptr;
    settingRow(g, m_, ic, title, nullptr, &slot);
    const Choice* c = choiceOf(id);
    lv_obj_t* dd = lv_dropdown_create(slot);
    lv_dropdown_set_options_static(dd, c->options);
    lv_dropdown_set_selected(dd, static_cast<uint32_t>(choiceIndex(*c, shownValue(id))));
    lv_obj_set_width(dd, m_.dim(240));
    lv_obj_set_style_text_font(dd, m_.fonts.small, 0);
    lv_obj_set_style_min_height(dd, m_.touchMin - 6, 0);
    lv_obj_t* list = lv_dropdown_get_list(dd);
    lv_obj_set_style_text_font(list, m_.fonts.body, 0);
    lv_obj_set_style_max_height(list, m_.height - m_.touchMin, 0);
    lv_obj_add_event_cb(dd, onDropdown, LV_EVENT_VALUE_CHANGED, toUd(static_cast<intptr_t>(id)));
    bind(dd, id);
  };
  auto sliderRow = [&](lv_obj_t* g, const char* ic, const char* title, SettingId id) {
    lv_obj_t* slot = nullptr;
    settingRow(g, m_, ic, title, nullptr, &slot);
    // The slot is as tall as a finger: the bar alone is a few pixels high,
    // and the slot clips both the knob and the touch area of the slider.
    lv_obj_set_height(slot, m_.touchMin);
    lv_obj_t* sl = lv_slider_create(slot);
    lv_slider_set_range(sl, 1, 10);
    lv_slider_set_value(sl, settingValue(s, id) / 10, LV_ANIM_OFF);
    lv_obj_set_width(sl, m_.dim(300));
    lv_obj_set_style_pad_all(sl, m_.dim(6), LV_PART_KNOB);
    lv_obj_update_layout(sl);
    const int32_t h = lv_obj_get_height(sl);
    if (h < m_.touchMin) lv_obj_set_ext_click_area(sl, (m_.touchMin - h) / 2);
    // A drag to the right is the slider's, not the page's "back" swipe.
    lv_obj_remove_flag(sl, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(sl, onSlider, LV_EVENT_RELEASED, toUd(static_cast<intptr_t>(id)));
    bind(sl, id);
  };
  auto timeRow = [&](lv_obj_t* g, const char* title, SettingId id) {
    char t[8];
    minuteText(static_cast<uint16_t>(settingValue(s, id)), t, sizeof t);
    lv_obj_t* slot = nullptr;
    lv_obj_t* row = settingRow(g, m_, icon::kClock, title, nullptr, &slot);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_style_bg_color(row, col(palette::kSurfaceHigh), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_t* v = label(slot, m_.fonts.bold, palette::kAccent, t);
    label(slot, m_.fonts.body, palette::kTextFaint, icon::kRight);
    lv_obj_add_event_cb(row, onTimeRow, LV_EVENT_CLICKED, toUd(static_cast<intptr_t>(id)));
    bind(v, id);
  };

  switch (subPage_) {
    case SubPage::Display: {
      lv_obj_t* g = group(parent, m_);
      sliderRow(g, icon::kSun, "Helligkeit", SettingId::Brightness);
      if (caps_.lightSensor) {
        divider(g);
        switchRow(g, nullptr, "Automatisch", "nach Umgebungslicht", SettingId::AutoBrightness);
      }
      if (caps_.flip) {
        divider(g);
        switchRow(g, nullptr, "Display drehen", "um 180°", SettingId::Flip);
      }
      divider(g);
      dropdownRow(g, nullptr, "Anzeigegröße", SettingId::UiDensityId);
      divider(g);
      dropdownRow(g, nullptr, "Startseite", SettingId::StartPageId);
      divider(g);
      dropdownRow(g, nullptr, "Display aus", SettingId::IdleTimeout);
      if (caps_.touchCalibration) {
        g = group(parent, m_);
        navRow(g, m_, icon::kTarget, "Touch kalibrieren",
               s.touchCalibrated ? "kalibriert" : "Standard", onCalibrate, nullptr);
      }
      break;
    }
    case SubPage::Alerts: {
      lv_obj_t* g = group(parent, m_);
      switchRow(g, icon::kSound, "Töne", nullptr, SettingId::Beep);
      divider(g);
      switchRow(g, nullptr, "Wiederholen", "bis zur Bestätigung", SettingId::BeepRepeat);
      divider(g);
      switchRow(g, nullptr, "Sanfte Töne", "ein kurzer Ton für alles", SettingId::BeepStyleId);
      if (caps_.speaker) {
        g = group(parent, m_);
        dropdownRow(g, icon::kSound, "Ton", SettingId::ToneOutputId);
        if (s.toneOutput == ToneOutput::Speaker) {
          divider(g);
          sliderRow(g, nullptr, "Lautstärke", SettingId::Volume);
        }
        lv_obj_t* b = button(parent, m_, icon::kPlay, "Testton", onTestTone, nullptr);
        lv_obj_set_width(b, lv_pct(100));
      }
      caption(parent, m_, "MELDEN BEI");
      g = group(parent, m_);
      switchRow(g, icon::kHourglass, "Gleich fertig", nullptr, SettingId::AlertPreFinish);
      divider(g);
      dropdownRow(g, nullptr, "Vorwarnung", SettingId::PreFinishLead);
      divider(g);
      switchRow(g, icon::kFinished, "Druck fertig", nullptr, SettingId::AlertFinished);
      divider(g);
      switchRow(g, icon::kFailed, "Fehlgeschlagen", nullptr, SettingId::AlertFailed);
      divider(g);
      switchRow(g, icon::kPause, "Pausiert", nullptr, SettingId::AlertPaused);
      divider(g);
      switchRow(g, icon::kWarning, "Druckerfehler (HMS)", nullptr, SettingId::AlertHms);
      divider(g);
      switchRow(g, icon::kPrinter, "Drucker offline", nullptr, SettingId::AlertOffline);
      divider(g);
      switchRow(g, icon::kServer, "Server nicht erreichbar", nullptr, SettingId::AlertServer);
      break;
    }
    case SubPage::Quiet: {
      lv_obj_t* g = group(parent, m_);
      switchRow(g, icon::kMoon, "Ruhezeiten", "Display aus, keine Töne", SettingId::QuietEnabled);
      divider(g);
      timeRow(g, "Beginn", SettingId::QuietStart);
      divider(g);
      timeRow(g, "Ende", SettingId::QuietEnd);
      lv_obj_t* hint = label(parent, m_.fonts.small, palette::kTextDim,
                             "Meldungen schalten das Display auch in den Ruhezeiten ein.");
      lv_obj_set_width(hint, lv_pct(100));
      lv_label_set_long_mode(hint, LV_LABEL_LONG_WRAP);
      break;
    }
    case SubPage::Refresh: {
      lv_obj_t* g = group(parent, m_);
      dropdownRow(g, icon::kRefresh, "Abfrage", SettingId::PollInterval);
      divider(g);
      switchRow(g, icon::kPlug, "Netzbetrieb", "immer an, wenn Strom da ist", SettingId::MainsMode);
      divider(g);
      dropdownRow(g, nullptr, "Am Netz", SettingId::MainsRefresh);
      if (caps_.motion) {
        g = group(parent, m_);
        switchRow(g, nullptr, "Aufwecken durch Bewegung", nullptr, SettingId::MotionWakeId);
        divider(g);
        dropdownRow(g, nullptr, "Empfindlichkeit", SettingId::MotionSensitivityId);
      }
      break;
    }
    case SubPage::Log: {
      const AlertLog* log = data_.alerts;
      if (log == nullptr || log->size() == 0) {
        emptyState(parent, m_, icon::kBell, "Keine Meldungen", nullptr);
        break;
      }
      if (log->unacknowledgedCount() > 0) {
        lv_obj_t* b = button(parent, m_, icon::kCheck, "Alle bestätigen", onAckAll, nullptr,
                             palette::kAccent, palette::kOnColor);
        lv_obj_set_width(b, lv_pct(100));
      }
      for (size_t i = 0; i < log->size(); ++i) {
        const AlertLogEntry& en = log->newest(i);
        const uint32_t tone = toneHex(alertToneOf(en.event.kind));
        lv_obj_t* c = card(parent, m_);
        lv_obj_set_style_border_side(c, LV_BORDER_SIDE_LEFT, 0);
        lv_obj_set_style_border_width(c, en.acknowledged ? 0 : m_.dim(5), 0);
        lv_obj_set_style_border_color(c, col(tone), 0);
        lv_obj_t* head = hbox(c, m_.gap);
        lv_obj_set_width(head, lv_pct(100));
        lv_obj_t* t = label(head, m_.fonts.bold, en.acknowledged ? palette::kTextDim : tone,
                            alertTitle(en.event.kind));
        lv_obj_set_flex_grow(t, 1);
        char when[16];
        alertTime(data_, en.event.epoch, when, sizeof when);
        label(head, m_.fonts.small, palette::kTextFaint, when);
        if (en.event.printerName[0] != '\0') {
          label(c, m_.fonts.small, palette::kTextDim, en.event.printerName);
        }
        alertText(en.event, buf, sizeof buf);
        if (buf[0] != '\0') {
          lv_obj_t* d = label(c, m_.fonts.small, en.acknowledged ? palette::kTextDim : palette::kText,
                              buf);
          lv_obj_set_width(d, lv_pct(100));
          lv_label_set_long_mode(d, LV_LABEL_LONG_WRAP);
        }
      }
      break;
    }
    case SubPage::Update: {
      const OtaInfo& o = data_.ota;
      lv_obj_t* c = card(parent, m_);
      fmt(buf, sizeof buf, "Installiert: %s", data_.info.firmware);
      label(c, m_.fonts.body, palette::kText, buf);
      if (!o.configured) {
        lv_obj_t* t = label(c, m_.fonts.small, palette::kTextDim,
                            "Kein Update-Server eingerichtet (POCKET_OTA_URL in secrets.h, "
                            "siehe docs/ota.md).");
        lv_obj_set_width(t, lv_pct(100));
        lv_label_set_long_mode(t, LV_LABEL_LONG_WRAP);
        break;
      }
      const char* status = "";
      uint32_t statusHex = palette::kTextDim;
      char err[48];
      switch (o.phase) {
        case OtaPhase::Idle:
        case OtaPhase::Checking: status = "Suche nach Updates …"; break;
        case OtaPhase::UpToDate: status = "Die Firmware ist aktuell."; statusHex = palette::kGreen; break;
        case OtaPhase::Available:
          fmt(buf, sizeof buf, "Version %s verfügbar (%lu KB)", o.version,
              static_cast<unsigned long>(o.size / 1024));
          status = buf;
          statusHex = palette::kAccent;
          break;
        case OtaPhase::Downloading:
          fmt(buf, sizeof buf, "Lade Version %s … %u %%", o.version, static_cast<unsigned>(o.percent));
          status = buf;
          break;
        case OtaPhase::Installing: status = "Wird installiert – das Gerät startet neu."; break;
        case OtaPhase::Failed:
          status = otaErrorText(o, err, sizeof err);
          statusHex = palette::kRed;
          break;
      }
      lv_obj_t* st = label(c, m_.fonts.bold, statusHex, status);
      lv_obj_set_width(st, lv_pct(100));
      lv_label_set_long_mode(st, LV_LABEL_LONG_WRAP);
      if (o.phase == OtaPhase::Downloading) bar(c, m_.dim(14), o.percent, palette::kBlue);
      if (o.phase == OtaPhase::Available) {
        lv_obj_t* b = button(parent, m_, icon::kDownload, "Installieren", onOta,
                             toUd(static_cast<intptr_t>(Action::OtaInstall)), palette::kAccent,
                             palette::kOnColor);
        lv_obj_set_width(b, lv_pct(100));
      } else if (o.phase == OtaPhase::UpToDate || o.phase == OtaPhase::Failed) {
        lv_obj_t* b = button(parent, m_, icon::kRefresh, "Erneut suchen", onOta,
                             toUd(static_cast<intptr_t>(Action::OtaCheck)));
        lv_obj_set_width(b, lv_pct(100));
      }
      break;
    }
    case SubPage::Info: {
      const DeviceInfo& in = data_.info;
      lv_obj_t* c = card(parent, m_);
      keyValue(c, m_, "Firmware", in.firmware);
      keyValue(c, m_, "IP-Adresse", in.ip[0] != '\0' ? in.ip : "–");
      if (data_.wifi.connected) {
        fmt(buf, sizeof buf, "%s (%d dBm)", data_.wifi.ssid, static_cast<int>(data_.wifi.rssi));
      } else {
        fmt(buf, sizeof buf, "nicht verbunden");
      }
      keyValue(c, m_, "WLAN", buf);
      keyValue(c, m_, "Server", data_.connection.server[0] != '\0' ? data_.connection.server : "–");
      uptimeText(in.awakeMs, buf, sizeof buf);
      keyValue(c, m_, "Laufzeit", buf);
      if (in.freeHeap > 0) {
        // Free / largest block (fragmentation) / lowest since boot.
        fmt(buf, sizeof buf, "%lu KB (Block %lu, min. %lu)",
            static_cast<unsigned long>(in.freeHeap / 1024),
            static_cast<unsigned long>(in.largestFreeBlock / 1024),
            static_cast<unsigned long>(in.minFreeHeap / 1024));
        keyValue(c, m_, "Freier Speicher", buf);
      }
      const BatteryInfo& b = data_.battery;
      if (b.present) {
        c = card(parent, m_);
        fmt(buf, sizeof buf, "%u %%", static_cast<unsigned>(b.percent));
        const Tone t = batteryTone(b);
        keyValue(c, m_, "Akku", buf, t == Tone::Neutral ? palette::kText : toneHex(t));
        if (b.millivolts > 0) {
          fmt(buf, sizeof buf, "%u,%02u V", static_cast<unsigned>(b.millivolts / 1000),
              static_cast<unsigned>(b.millivolts % 1000 / 10));
          keyValue(c, m_, "Spannung", buf);
        }
        keyValue(c, m_, "Status", batteryStateLabel(b));
        if (b.rateKnown) {
          batteryRateText(b.rateDeciPctPerHour, buf, sizeof buf);
          keyValue(c, m_, "Laderate", buf);
        }
        batteryLeftText(b, buf, sizeof buf);
        keyValue(c, m_, "Restlaufzeit", buf);
      }
      c = card(parent, m_);
      const DeviceStats& st = data_.stats;
      fmt(buf, sizeof buf, "%lu (%lu fehlgeschlagen)", static_cast<unsigned long>(st.polls),
          static_cast<unsigned long>(st.pollFailures));
      keyValue(c, m_, "Abfragen", buf);
      fmt(buf, sizeof buf, "%lu", static_cast<unsigned long>(st.wifiFailures));
      keyValue(c, m_, "WLAN-Fehler", buf);
      fmt(buf, sizeof buf, "%lu", static_cast<unsigned long>(st.ntpFailures));
      keyValue(c, m_, "Zeit-Sync-Fehler", buf);
      fmt(buf, sizeof buf, "%lu", static_cast<unsigned long>(st.wakes));
      keyValue(c, m_, "Starts", buf);
      fmt(buf, sizeof buf, "%lu", static_cast<unsigned long>(st.watchdogResets));
      keyValue(c, m_, "Watchdog", buf);
      keyValue(c, m_, "Einstellungen", in.flashOk ? "gespeichert" : "Flash-Fehler",
               in.flashOk ? palette::kText : palette::kRed);
      if (in.powerLog) {
        fmt(buf, sizeof buf, "%lu Einträge", static_cast<unsigned long>(in.powerLogCount));
        keyValue(c, m_, "Power-Log", buf);
      }
      break;
    }
    case SubPage::None: break;
  }
  syncSettingWidgets();  // dependent states (slider off while "Automatisch")
  if (y > 0) {
    lv_obj_update_layout(subContent_);
    const int32_t bottom = lv_obj_get_scroll_bottom(subContent_);
    lv_obj_scroll_to_y(subContent_, y < bottom ? y : (bottom > 0 ? bottom : 0), LV_ANIM_OFF);
  }
}

int32_t Gui::shownValue(SettingId id) const {
  if (id == SettingId::UiDensityId) {
    return static_cast<int32_t>(effectiveDensity(settings().uiDensity, caps_.density));
  }
  return settingValue(settings(), id);
}

void Gui::syncSettingWidgets() {
  const Settings& s = settings();
  for (uint8_t i = 0; i < bindingCount_; ++i) {
    lv_obj_t* o = bindings_[i].obj;
    const SettingId id = bindings_[i].id;
    const int32_t v = shownValue(id);
    if (lv_obj_check_type(o, &lv_switch_class)) {
      if (v != 0) {
        lv_obj_add_state(o, LV_STATE_CHECKED);
      } else {
        lv_obj_remove_state(o, LV_STATE_CHECKED);
      }
    } else if (lv_obj_check_type(o, &lv_dropdown_class)) {
      const Choice* c = choiceOf(id);
      if (c != nullptr) lv_dropdown_set_selected(o, static_cast<uint32_t>(choiceIndex(*c, v)));
    } else if (lv_obj_check_type(o, &lv_slider_class)) {
      if (!lv_obj_has_state(o, LV_STATE_PRESSED)) lv_slider_set_value(o, v / 10, LV_ANIM_OFF);
      if (id == SettingId::Brightness && caps_.lightSensor && s.autoBrightness) {
        lv_obj_add_state(o, LV_STATE_DISABLED);
      } else {
        lv_obj_remove_state(o, LV_STATE_DISABLED);
      }
    } else if (lv_obj_check_type(o, &lv_label_class)) {
      char t[8];
      minuteText(static_cast<uint16_t>(v), t, sizeof t);
      lv_label_set_text(o, t);
    }
  }
}

// --- Dialogs --------------------------------------------------------------------------------------

namespace {

lv_obj_t* dialog(const Metrics& m, lv_obj_t** body) {
  lv_obj_t* bd = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(bd);
  lv_obj_set_size(bd, lv_pct(100), lv_pct(100));
  lv_obj_set_style_bg_color(bd, lv_color_black(), 0);
  lv_obj_set_style_bg_opa(bd, LV_OPA_60, 0);
  lv_obj_add_flag(bd, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_remove_flag(bd, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_t* c = card(bd, m);
  const int16_t width = m.dim(480);
  lv_obj_set_width(c, width < m.width - 2 * m.pad ? width : m.width - 2 * m.pad);
  lv_obj_center(c);
  lv_obj_set_style_pad_all(c, m.pad * 2, 0);
  lv_obj_set_style_pad_gap(c, m.gap, 0);
  lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  *body = c;
  return bd;
}

lv_obj_t* dialogButtons(lv_obj_t* body, const Metrics& m) {
  lv_obj_t* row = hbox(body, m.gap);
  lv_obj_set_width(row, lv_pct(100));
  lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  return row;
}

void onPickerOk(lv_event_t* /*e*/);

}  // namespace

void Gui::openTimePicker(SettingId id) {
  closeModal();
  lv_obj_t* body = nullptr;
  modal_ = dialog(m_, &body);
  label(body, m_.fonts.title, palette::kText, id == SettingId::QuietStart ? "Beginn" : "Ende");
  static char options[48 * 6 + 1];
  if (options[0] == '\0') {
    size_t off = 0;
    for (int i = 0; i < 48; ++i) {
      off += static_cast<size_t>(snprintf(options + off, sizeof options - off, "%02d:%02d%s", i / 2,
                                          (i % 2) * 30, i < 47 ? "\n" : ""));
    }
  }
  pickerRoller_ = lv_roller_create(body);
  lv_roller_set_options(pickerRoller_, options, LV_ROLLER_MODE_NORMAL);
  lv_roller_set_visible_row_count(pickerRoller_, 3);
  lv_obj_set_style_text_font(pickerRoller_, m_.fonts.title, 0);
  lv_obj_set_width(pickerRoller_, lv_pct(60));
  lv_roller_set_selected(pickerRoller_,
                         static_cast<uint32_t>(settingValue(settings(), id) / kQuietStepMin),
                         LV_ANIM_OFF);
  pickerId_ = id;
  lv_obj_t* row = dialogButtons(body, m_);
  button(row, m_, nullptr, "Abbrechen", onModalCancel, nullptr);
  button(row, m_, icon::kCheck, "OK", onPickerOk, nullptr, palette::kAccent, palette::kOnColor);
}

namespace {

void onPickerOk(lv_event_t* /*e*/) {
  Gui* g = Gui::instance();
  if (g == nullptr) return;
  g->pickerDone();
}

}  // namespace

void Gui::pickerDone() {
  if (pickerRoller_ != nullptr && pickerId_ != SettingId::Count) {
    const int32_t v = static_cast<int32_t>(lv_roller_get_selected(pickerRoller_)) * kQuietStepMin;
    editSetting(pickerId_, v);
  }
  pickerId_ = SettingId::Count;
  closeModal();
}

void Gui::openConfirmReset() {
  closeModal();
  lv_obj_t* body = nullptr;
  modal_ = dialog(m_, &body);
  lv_obj_t* head = hbox(body, m_.gap);
  label(head, m_.fonts.title, palette::kRed, icon::kReset);
  label(head, m_.fonts.title, palette::kText, "Zurücksetzen?");
  lv_obj_t* t = label(body, m_.fonts.body, palette::kTextDim,
                      "Alle Einstellungen gehen verloren, auch die Touch-Kalibrierung.");
  lv_obj_set_width(t, lv_pct(100));
  lv_label_set_long_mode(t, LV_LABEL_LONG_WRAP);
  lv_obj_t* row = dialogButtons(body, m_);
  button(row, m_, nullptr, "Abbrechen", onModalCancel, nullptr);
  button(row, m_, nullptr, "Zurücksetzen", onResetConfirmed, nullptr, palette::kRed,
         palette::kOnColor);
}

void Gui::showOta(const UiData& d) {
  data_ = d;
  if (subPage_ == SubPage::Update) buildSubPageContent();
}

}  // namespace ui
}  // namespace pocket
