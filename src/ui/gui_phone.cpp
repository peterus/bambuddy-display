// "Am Handy eingeben": the dialog of the phone setup server (app/phone_setup.h,
// reached through the ConfigPort). It shows the address (text and QR code),
// the PIN and the time left, follows the server's state every tick and,
// once the phone has stored values, closes and lets the screen it was
// opened from run the connection test, whose outcome goes back to the
// phone.

#include <stdio.h>
#include <string.h>

#include "ui/format.h"
#include "ui/gui.h"
#include "ui/gui_widgets.h"
#include "ui/icons.h"

namespace pocket {
namespace ui {

namespace {

Gui* gui() { return Gui::instance(); }

void onPhone(lv_event_t* /*e*/) {
  if (gui() != nullptr) gui()->openPhone();
}

void onPhoneClose(lv_event_t* /*e*/) {
  if (gui() != nullptr) gui()->closePhone();
}

lv_obj_t* wrapLabel(lv_obj_t* parent, const lv_font_t* font, uint32_t hex, const char* text) {
  lv_obj_t* l = label(parent, font, hex, text);
  lv_obj_set_width(l, lv_pct(100));
  lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
  return l;
}

}  // namespace

void Gui::phoneButton(lv_obj_t* parent, const char* hintText) {
  if (config_ == nullptr || !config_->phoneAvailable()) return;
  lv_obj_t* b = button(parent, m_, icon::kWifi, "Am Handy eingeben", onPhone, nullptr);
  lv_obj_set_width(b, lv_pct(100));
  if (hintText != nullptr) {
    wrapLabel(parent, m_.fonts.small, palette::kTextDim, hintText);
  }
}

void Gui::openPhone() {
  if (config_ == nullptr || !config_->phoneAvailable()) return;
  closeModal();
  PhoneSetupStatus s;
  config_->phoneStatus(s);
  modal_ = dialog(m_, &phoneBody_);
  // Wider than the other dialogs: the QR code sits next to the text.
  const int16_t width = m_.dim(680) > 640 ? m_.dim(680) : 640;
  lv_obj_set_width(phoneBody_, width < m_.width - 2 * m_.pad ? width : m_.width - 2 * m_.pad);
  lv_obj_set_style_pad_all(phoneBody_, m_.pad, 0);
  phoneShown_ = true;
  phoneStarting_ = true;
  phoneAwait_ = false;  // a new session: an old held answer goes with it
  phoneOpenSeq_ = s.seq;
  phoneSeq_ = s.seq;
  fillPhone(s);
  push(Action::PhoneSetup);
}

void Gui::closePhone() { closeModal(); }

void Gui::fillPhone(const PhoneSetupStatus& s) {
  if (phoneBody_ == nullptr) return;
  lv_obj_clean(phoneBody_);
  phoneTime_ = phoneLockLabel_ = nullptr;
  phoneSec_ = s.remainingSec;
  phoneLock_ = s.lockedSec;

  lv_obj_t* head = hbox(phoneBody_, m_.gap);
  lv_obj_set_width(head, lv_pct(100));
  label(head, m_.fonts.title, palette::kAccent, icon::kWifi);
  label(head, m_.fonts.title, palette::kText, "Am Handy eingeben");

  const char* closeText = "Abbrechen";
  if (phoneStarting_) {
    lv_obj_t* row = hbox(phoneBody_, m_.gap * 2);
    lv_obj_set_width(row, lv_pct(100));
    lv_obj_t* sp = lv_spinner_create(row);
    const int16_t size = m_.dim(30);
    lv_obj_set_size(sp, size, size);
    lv_obj_set_style_arc_width(sp, m_.dim(4), LV_PART_MAIN);
    lv_obj_set_style_arc_width(sp, m_.dim(4), LV_PART_INDICATOR);
    lv_obj_t* l = label(row, m_.fonts.body, palette::kTextDim, "Verbinde mit dem WLAN …");
    lv_obj_set_flex_grow(l, 1);
  } else if (s.state == PhoneSetupState::Waiting) {
    lv_obj_t* row = hbox(phoneBody_, m_.pad);
    lv_obj_set_width(row, lv_pct(100));
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    // The QR code in a white frame (scanners want a quiet zone).
    const int16_t qrSize = m_.dim(168) > 160 ? m_.dim(168) : 160;
    lv_obj_t* qr = lv_qrcode_create(row);
    lv_qrcode_set_size(qr, qrSize);
    lv_qrcode_set_dark_color(qr, lv_color_black());
    lv_qrcode_set_light_color(qr, lv_color_white());
    lv_qrcode_update(qr, s.url, static_cast<uint32_t>(strlen(s.url)));
    lv_obj_set_style_border_color(qr, lv_color_white(), 0);
    lv_obj_set_style_border_width(qr, m_.dim(8), 0);

    lv_obj_t* text = vbox(row, m_.gap / 2);
    lv_obj_set_flex_grow(text, 1);
    wrapLabel(text, m_.fonts.small, palette::kTextDim,
              "1. Handy ins selbe WLAN, dann diese Adresse öffnen (oder den Code scannen):");
    lv_obj_t* url = label(text, m_.fonts.title, palette::kText, s.url);
    lv_obj_set_width(url, lv_pct(100));
    lv_label_set_long_mode(url, LV_LABEL_LONG_WRAP);
    wrapLabel(text, m_.fonts.small, palette::kTextDim, "2. Dort diese PIN eingeben:");
    char pin[kPhoneSetupPinDigits + 2];
    snprintf(pin, sizeof pin, "%.3s %.3s", s.pin, s.pin + 3);
    label(text, m_.fonts.hero, palette::kAccent, pin);
    phoneLockLabel_ = wrapLabel(text, m_.fonts.small, palette::kRed, "");
    phoneTime_ = wrapLabel(text, m_.fonts.small, palette::kTextFaint, "");
    updatePhoneTime(s);
  } else {
    // Not running: why.
    const char* title = "Beendet";
    const char* detail = "Zeit abgelaufen, zu viele falsche PINs oder das Gerät hat geschlafen.";
    closeText = "Schließen";
    if (s.state == PhoneSetupState::NoWifi) {
      char ssid[kWifiSsidMax + 1];
      config_->value(ConfigKey::WifiSsid, true, ssid, sizeof ssid);
      title = "Dafür muss das Gerät im WLAN sein";
      detail = ssid[0] == '\0' ? "Richte zuerst das WLAN ein; danach geht der Rest am Handy."
                               : "Keine Verbindung mit dem WLAN – bitte WLAN-Name und Passwort "
                                 "prüfen.";
    } else if (s.state == PhoneSetupState::Failed) {
      title = "Konnte nicht starten";
      detail = "Der Webserver des Geräts ließ sich nicht starten.";
    }
    lv_obj_t* row = hbox(phoneBody_, m_.gap);
    lv_obj_set_width(row, lv_pct(100));
    label(row, m_.fonts.body, palette::kAmber, icon::kWarning);
    lv_obj_t* t = label(row, m_.fonts.bold, palette::kText, title);
    lv_obj_set_flex_grow(t, 1);
    lv_label_set_long_mode(t, LV_LABEL_LONG_WRAP);
    wrapLabel(phoneBody_, m_.fonts.body, palette::kTextDim, detail);
  }

  lv_obj_t* btns = dialogButtons(phoneBody_, m_);
  button(btns, m_, nullptr, closeText, onPhoneClose, nullptr);
  if (!phoneStarting_ && (s.state == PhoneSetupState::Expired || s.state == PhoneSetupState::Failed ||
                          s.state == PhoneSetupState::Off)) {
    button(btns, m_, icon::kRefresh, "Neu starten", onPhone, nullptr, palette::kAccent,
           palette::kOnColor);
  }
}

void Gui::updatePhoneTime(const PhoneSetupStatus& s) {
  phoneSec_ = s.remainingSec;
  phoneLock_ = s.lockedSec;
  char buf[96];
  if (phoneTime_ != nullptr) {
    fmt(buf, sizeof buf, "Noch %u:%02u Min. · unverschlüsselt, nur im Heimnetz nutzen",
        static_cast<unsigned>(s.remainingSec / 60), static_cast<unsigned>(s.remainingSec % 60));
    setText(phoneTime_, buf);
  }
  if (phoneLockLabel_ != nullptr) {
    if (s.lockedSec > 0) {
      fmt(buf, sizeof buf, "Zu viele falsche PINs: neue PIN, gilt in %u s.",
          static_cast<unsigned>(s.lockedSec));
      setText(phoneLockLabel_, buf);
    }
    setHidden(phoneLockLabel_, s.lockedSec == 0);
  }
}

void Gui::tickPhone() {
  if (config_ == nullptr || !config_->phoneAvailable()) return;
  PhoneSetupStatus s;
  config_->phoneStatus(s);
  if (!phoneShown_) {
    // Its dialog went another way (a new Gui, a screen change): no server
    // without its screen.
    if (s.state == PhoneSetupState::Waiting) config_->phoneStop();
    return;
  }
  if (phoneStarting_) {
    if (s.seq == phoneOpenSeq_) return;  // the app has not started it yet
    phoneStarting_ = false;
  }
  if (s.state == PhoneSetupState::Testing || s.state == PhoneSetupState::Done) {
    phoneSubmitted(s);
    return;
  }
  if (s.seq != phoneSeq_ || s.state != PhoneSetupState::Waiting) {
    if (s.seq != phoneSeq_) {
      phoneSeq_ = s.seq;
      fillPhone(s);
    }
    return;
  }
  if (s.remainingSec != phoneSec_ || s.lockedSec != phoneLock_) updatePhoneTime(s);
}

void Gui::phoneSubmitted(const PhoneSetupStatus& s) {
  // The dialog goes, the server stays for the answer (Testing).
  phoneShown_ = false;
  phoneAwait_ = s.state == PhoneSetupState::Testing;
  closeModal();
  if (setupScreen_ != nullptr) {
    if (config_->complete()) {
      openSetup(SetupStep::Test);  // tests on its own
      return;
    }
    // Something is still missing: on to that step, nothing to test yet.
    char url[kServerUrlMax + 1];
    config_->value(ConfigKey::ServerUrl, true, url, sizeof url);
    char ssid[kWifiSsidMax + 1];
    config_->value(ConfigKey::WifiSsid, true, ssid, sizeof ssid);
    openSetup(ssid[0] == '\0'   ? SetupStep::Wifi
              : url[0] == '\0' ? SetupStep::Server
                               : SetupStep::ApiKey);
    if (phoneAwait_) {
      phoneAwait_ = false;
      config_->phoneFinish(true, "Gespeichert. Am Gerät geht es mit dem nächsten Schritt weiter.");
    }
    return;
  }
  requestSubRebuild();  // the page shows the new values
  testConnection();
}

void Gui::phoneReport() {
  phoneAwait_ = false;
  if (config_ == nullptr) return;
  const ConnectionInfo& c = data_.connection;
  bool ok = true;
  for (ConnStep step : {ConnStep::Wifi, ConnStep::Server, ConnStep::ApiKey, ConnStep::Data}) {
    if (step != ConnStep::Data && c.step(step) != StepState::Ok) ok = false;
    if (c.step(step) == StepState::Failed) ok = false;
  }
  char msg[200];
  if (ok) {
    fmt(msg, sizeof msg, "Verbindung erfolgreich – alles bereit.");
  } else {
    char reason[64];
    fmt(msg, sizeof msg,
        "Gespeichert, aber die Verbindung klappt nicht: %s. Zum Korrigieren am Gerät erneut "
        "„Am Handy eingeben“ wählen.",
        connErrorText(c.error, c.httpStatus, reason, sizeof reason));
  }
  config_->phoneFinish(ok, msg);
}

}  // namespace ui
}  // namespace pocket
