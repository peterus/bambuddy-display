// Device configuration on the device: the first-run setup wizard, the
// Einstellungen pages Netzwerk, WLAN wählen and Bambuddy, the Wi-Fi scan
// list and the connection test card they share, and the text entry with
// the keyboard (ui/keyboard.h) that edits one value. Every value goes
// through the ConfigPort (validated there); a rejected one keeps the entry
// open with the German reason.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/device_config.h"
#include "ui/format.h"
#include "ui/gui.h"
#include "ui/gui_widgets.h"
#include "ui/icons.h"

namespace pocket {
namespace ui {

namespace {

void* toUd(intptr_t v) { return reinterpret_cast<void*>(v); }
intptr_t udInt(lv_event_t* e) { return reinterpret_cast<intptr_t>(lv_event_get_user_data(e)); }

Gui* gui() { return Gui::instance(); }

constexpr uint8_t kSetupSteps = static_cast<uint8_t>(Gui::SetupStep::Count);

const char* stepTitle(Gui::SetupStep s) {
  switch (s) {
    case Gui::SetupStep::Wifi: return "WLAN";
    case Gui::SetupStep::Server: return "Bambuddy-Server";
    case Gui::SetupStep::ApiKey: return "API-Schlüssel";
    case Gui::SetupStep::Test: return "Verbindung testen";
    case Gui::SetupStep::Count: break;
  }
  return "";
}

struct FieldInfo {
  ConfigKey key;
  const char* title;
  const char* hint;  ///< static
  size_t maxBytes;
  bool secret;
};

FieldInfo fieldInfo(Gui::Field f) {
  switch (f) {
    case Gui::Field::Ssid:
      return {ConfigKey::WifiSsid, "WLAN-Name", "Name des Netzwerks (2,4 GHz)", kWifiSsidMax, false};
    case Gui::Field::WifiPassword:
      return {ConfigKey::WifiPassword, "WLAN-Passwort", nullptr, kWifiPasswordMax, true};
    case Gui::Field::ServerUrl:
      return {ConfigKey::ServerUrl, "Bambuddy-Adresse", "z. B. http://192.168.1.10:8000",
              kServerUrlMax, false};
    case Gui::Field::ApiKey:
      return {ConfigKey::ApiKey, "API-Schlüssel",
              "In Bambuddy: Einstellungen → API-Schlüssel (Lesen genügt)", kApiKeyMax, true};
    case Gui::Field::NtpServer:
      return {ConfigKey::NtpServer, "Zeitserver (NTP)",
              "Name oder IP-Adresse; leer: nur der Ersatzserver", kNtpServerMax, false};
    case Gui::Field::TimeZone:
      return {ConfigKey::TimeZone, "Zeitzone", "IANA-Name, z. B. America/New_York",
              kTimeZoneNameMax, false};
    case Gui::Field::None: break;
  }
  return {ConfigKey::Count, "", nullptr, 0, false};
}

// --- Event callbacks ----------------------------------------------------------------------

void onEntryDone(void* ctx, bool ok, const char* text) {
  static_cast<Gui*>(ctx)->entryDone(ok, text);
}

void onField(lv_event_t* e) {
  if (gui() != nullptr) gui()->editField(static_cast<Gui::Field>(udInt(e)));
}

void onPassword(lv_event_t* /*e*/) {
  if (gui() != nullptr) gui()->editPassword();
}

void onNetwork(lv_event_t* e) {
  if (gui() != nullptr) gui()->pickNetwork(static_cast<uint8_t>(udInt(e)));
}

void onRescan(lv_event_t* /*e*/) {
  if (gui() != nullptr) gui()->rescan();
}

void onTest(lv_event_t* /*e*/) {
  if (gui() != nullptr) gui()->testConnection();
}

void onSetupStep(lv_event_t* e) {
  if (gui() != nullptr) gui()->openSetup(static_cast<Gui::SetupStep>(udInt(e)));
}

void onSetupDone(lv_event_t* /*e*/) {
  if (gui() != nullptr) gui()->closeSetup();
}

void onOpenWifiPick(lv_event_t* /*e*/) {
  if (gui() != nullptr) gui()->openSubPage(Gui::SubPage::WifiPick);
}

void onTimeZone(lv_event_t* e) {
  if (gui() == nullptr) return;
  gui()->selectTimeZone(lv_dropdown_get_selected(static_cast<lv_obj_t*>(lv_event_get_target(e))));
}

void onOffset(lv_event_t* e) {
  if (gui() != nullptr) gui()->stepUtcOffset(static_cast<int>(udInt(e)));
}

void onDst(lv_event_t* e) {
  if (gui() == nullptr) return;
  gui()->setEuDst(lv_obj_has_state(static_cast<lv_obj_t*>(lv_event_get_target(e)), LV_STATE_CHECKED));
}

// --- Rows -----------------------------------------------------------------------------------

/// Tappable row with the value on its second line (long URLs end in "…").
lv_obj_t* valueRow(lv_obj_t* parent, const Metrics& m, const char* ic, const char* title,
                   const char* value, lv_event_cb_t cb, void* ud) {
  lv_obj_t* slot = nullptr;
  lv_obj_t* row = settingRow(parent, m, ic, title, value, &slot);
  lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_remove_flag(row, LV_OBJ_FLAG_EVENT_BUBBLE);
  lv_obj_set_style_bg_color(row, col(palette::kSurfaceHigh), LV_STATE_PRESSED);
  lv_obj_set_style_bg_opa(row, LV_OPA_COVER, LV_STATE_PRESSED);
  lv_obj_set_style_radius(row, m.radius, 0);
  label(slot, m.fonts.body, palette::kTextFaint, icon::kRight);
  lv_obj_add_event_cb(row, cb, LV_EVENT_CLICKED, ud);
  return row;
}

lv_obj_t* hint(lv_obj_t* parent, const Metrics& m, const char* text, uint32_t hex = palette::kTextDim) {
  lv_obj_t* t = label(parent, m.fonts.small, hex, text);
  lv_obj_set_width(t, lv_pct(100));
  lv_label_set_long_mode(t, LV_LABEL_LONG_WRAP);
  return t;
}

/// Wi-Fi signal colour: green, amber, red.
uint32_t rssiHex(int8_t rssi) {
  if (rssi >= -60) return palette::kGreen;
  if (rssi >= -72) return palette::kAmber;
  return palette::kRed;
}

constexpr ConnStep kTestSteps[] = {ConnStep::Wifi, ConnStep::Server, ConnStep::ApiKey};

const char* testStepLabel(ConnStep s) {
  switch (s) {
    case ConnStep::Wifi: return "WLAN verbunden";
    case ConnStep::Server: return "Server erreichbar";
    case ConnStep::ApiKey: return "API-Schlüssel akzeptiert";
    default: break;
  }
  return "";
}

}  // namespace

// --- Config -----------------------------------------------------------------------------------

void Gui::setConfig(ConfigPort* config) {
  config_ = config;
  markStale(Tab::Settings);
  requestRefresh();
  if (config_ != nullptr && !config_->complete() && setupScreen_ == nullptr) {
    openSetup(SetupStep::Wifi);
  }
}

bool Gui::configShown() const {
  return setupScreen_ != nullptr || subPage_ == SubPage::Network ||
         subPage_ == SubPage::WifiPick || subPage_ == SubPage::Server;
}

void Gui::requestSubRebuild() {
  subRebuild_ = true;
  requestRefresh();
}

// --- Setup wizard ------------------------------------------------------------------------------

void Gui::openSetup(SetupStep s) {
  if (config_ == nullptr) return;
  if (s >= SetupStep::Count) s = SetupStep::Wifi;
  closeModal();
  setupStep_ = s;
  // A new screen per step; the old one may hold the button being handled.
  lv_obj_t* old = setupScreen_;
  netList_ = testCard_ = nullptr;
  setupScreen_ = lv_obj_create(nullptr);
  lv_obj_set_style_bg_color(setupScreen_, col(palette::kBackground), 0);
  lv_obj_remove_flag(setupScreen_, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_flex_flow(setupScreen_, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_all(setupScreen_, m_.pad, 0);
  lv_obj_set_style_pad_gap(setupScreen_, m_.gap, 0);

  lv_obj_t* head = hbox(setupScreen_, m_.gap);
  lv_obj_set_width(head, lv_pct(100));
  label(head, m_.fonts.title, palette::kAccent, icon::kSettings);
  lv_obj_t* t = labelDots(head, m_.fonts.title, palette::kText, "Einrichtung");
  lv_obj_set_flex_grow(t, 1);
  char buf[64];
  fmt(buf, sizeof buf, "Schritt %u von %u · %s", static_cast<unsigned>(s) + 1,
      static_cast<unsigned>(kSetupSteps), stepTitle(s));
  label(head, m_.fonts.small, palette::kTextDim, buf);

  lv_obj_t* body = vbox(setupScreen_, m_.gap);
  lv_obj_set_width(body, lv_pct(100));
  lv_obj_set_flex_grow(body, 1);
  lv_obj_add_flag(body, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_scroll_dir(body, LV_DIR_VER);
  // The same centred column as the sub pages.
  int16_t content = m_.dim(640) > 640 ? m_.dim(640) : 640;
  if (content > m_.width - 2 * m_.pad) content = static_cast<int16_t>(m_.width - 2 * m_.pad);
  lv_obj_set_style_pad_hor(body, (m_.width - 2 * m_.pad - content) / 2, 0);

  char value[kServerUrlMax + 1];
  bool canGoOn = false;
  switch (s) {
    case SetupStep::Wifi:
      config_->value(ConfigKey::WifiSsid, true, value, sizeof value);
      canGoOn = value[0] != '\0';
      hint(body, m_, "Wähle das WLAN, mit dem sich das Gerät verbindet (2,4 GHz; die Adresse "
                     "kommt per DHCP).");
      if (canGoOn) {
        lv_obj_t* c = card(body, m_);
        lv_obj_t* row = hbox(c, m_.gap);
        lv_obj_set_width(row, lv_pct(100));
        label(row, m_.fonts.body, palette::kGreen, icon::kOk);
        fmt(buf, sizeof buf, "Gewählt: %s", value);
        lv_obj_t* l = labelDots(row, m_.fonts.bold, palette::kText, buf);
        lv_obj_set_flex_grow(l, 1);
      }
      buildNetworkList(body);
      break;
    case SetupStep::Server: {
      config_->value(ConfigKey::ServerUrl, true, value, sizeof value);
      canGoOn = value[0] != '\0';
      hint(body, m_, "Adresse des Bambuddy-Servers im Heimnetz (nur http).");
      lv_obj_t* g = group(body, m_);
      valueRow(g, m_, icon::kServer, "Server-Adresse", canGoOn ? value : "antippen zum Eingeben",
               onField, toUd(static_cast<intptr_t>(Field::ServerUrl)));
      phoneButton(body, "Adresse und API-Schlüssel im Handy-Browser eingeben statt hier zu tippen.");
      break;
    }
    case SetupStep::ApiKey: {
      config_->value(ConfigKey::ApiKey, true, value, sizeof value);
      canGoOn = value[0] != '\0';
      hint(body, m_, "API-Schlüssel aus Bambuddy (Einstellungen → API-Schlüssel). Lesezugriff "
                     "genügt.");
      lv_obj_t* g = group(body, m_);
      valueRow(g, m_, icon::kKey, "API-Schlüssel", canGoOn ? value : "antippen zum Eingeben",
               onField, toUd(static_cast<intptr_t>(Field::ApiKey)));
      phoneButton(body, "Den langen Schlüssel im Handy-Browser einfügen statt hier zu tippen.");
      break;
    }
    case SetupStep::Test:
      buildTestCard(body, true);
      break;
    case SetupStep::Count: break;
  }

  lv_obj_t* foot = hbox(setupScreen_, m_.gap);
  lv_obj_set_width(foot, lv_pct(100));
  lv_obj_set_flex_align(foot, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  if (s != SetupStep::Wifi) {
    button(foot, m_, icon::kLeft, "Zurück", onSetupStep,
           toUd(static_cast<intptr_t>(s) - 1));
  } else {
    box(foot);  // keeps "Weiter" on the right
  }
  if (s != SetupStep::Test) {
    lv_obj_t* next = button(foot, m_, icon::kNext, "Weiter", onSetupStep,
                            toUd(static_cast<intptr_t>(s) + 1), palette::kAccent,
                            palette::kOnColor);
    if (!canGoOn) lv_obj_add_state(next, LV_STATE_DISABLED);
  }

  loadScreen(setupScreen_);
  if (old != nullptr) lv_obj_delete_async(old);
  if (s == SetupStep::Wifi) rescan();
  if (s == SetupStep::Test) testConnection();
}

void Gui::closeSetup() {
  if (setupScreen_ == nullptr) return;
  entry_.close();
  lv_obj_t* old = setupScreen_;
  setupScreen_ = nullptr;
  netList_ = testCard_ = nullptr;
  test_ = TestState::Idle;
  loadScreen(activeBaseScreen());
  lv_obj_delete_async(old);  // inside the event of its "Fertig" button
  catchUp();
}

// --- Wi-Fi scan list ---------------------------------------------------------------------------

void Gui::buildNetworkList(lv_obj_t* parent) {
  netList_ = group(parent, m_);
  scanShown_ = config_ != nullptr ? config_->scanSeq() : 0;
  fillNetworkList();
  lv_obj_t* b = button(parent, m_, icon::kRefresh, "Neu suchen", onRescan, nullptr);
  lv_obj_set_width(b, lv_pct(100));
}

void Gui::rescan() {
  if (config_ == nullptr) return;
  scanAsked_ = config_->scanSeq();
  scanPending_ = true;
  config_->requestScan();
  if (netList_ != nullptr) fillNetworkList();
}

void Gui::fillNetworkList() {
  if (netList_ == nullptr || config_ == nullptr) return;
  const uint32_t seq = config_->scanSeq();
  scanShown_ = seq;
  if (seq != scanAsked_) scanPending_ = false;
  lv_obj_clean(netList_);
  char current[kWifiSsidMax + 1];
  config_->value(ConfigKey::WifiSsid, true, current, sizeof current);

  auto messageRow = [this](const char* ic, uint32_t hex, const char* text, bool spin) {
    lv_obj_t* row = hbox(netList_, m_.gap * 2);
    lv_obj_set_width(row, lv_pct(100));
    lv_obj_set_style_min_height(row, m_.rowHeight, 0);
    lv_obj_set_style_pad_hor(row, m_.pad, 0);
    if (spin) {
      lv_obj_t* sp = lv_spinner_create(row);
      const int16_t size = m_.dim(30);
      lv_obj_set_size(sp, size, size);
      lv_obj_set_style_arc_width(sp, m_.dim(4), LV_PART_MAIN);
      lv_obj_set_style_arc_width(sp, m_.dim(4), LV_PART_INDICATOR);
    } else {
      label(row, m_.fonts.body, hex, ic);
    }
    lv_obj_t* l = label(row, m_.fonts.body, palette::kTextDim, text);
    lv_obj_set_flex_grow(l, 1);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
  };

  uint8_t shown = 0;
  if (scanPending_) {
    messageRow(nullptr, 0, "Suche WLAN-Netzwerke …", true);
  } else if (seq == 0) {
    messageRow(icon::kWifi, palette::kTextDim, "Noch keine Suche", false);
  } else if (!config_->scanOk()) {
    messageRow(icon::kWarning, palette::kAmber, "WLAN-Suche fehlgeschlagen", false);
  } else {
    WifiScanEntry e;
    for (uint8_t i = 0; config_->scanEntry(i, e); ++i) {
      if (shown > 0) divider(netList_);
      ++shown;
      lv_obj_t* slot = nullptr;
      const bool enterprise = e.security == WifiSecurity::Enterprise;
      char sub[48];
      fmt(sub, sizeof sub, "%d dBm%s", static_cast<int>(e.rssi),
          enterprise ? " · nicht unterstützt" : "");
      lv_obj_t* row = settingRow(netList_, m_, icon::kWifi, e.ssid, sub, &slot);
      lv_obj_set_style_text_color(lv_obj_get_child(row, 0), col(rssiHex(e.rssi)), 0);
      if (strcmp(e.ssid, current) == 0) label(slot, m_.fonts.body, palette::kGreen, icon::kCheck);
      if (e.security != WifiSecurity::Open) {
        label(slot, m_.fonts.body, palette::kTextDim, icon::kLock);
      }
      if (enterprise) continue;  // WPA-Enterprise needs a user name: not offered
      lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
      lv_obj_remove_flag(row, LV_OBJ_FLAG_EVENT_BUBBLE);
      lv_obj_set_style_bg_color(row, col(palette::kSurfaceHigh), LV_STATE_PRESSED);
      lv_obj_set_style_bg_opa(row, LV_OPA_COVER, LV_STATE_PRESSED);
      lv_obj_set_style_radius(row, m_.radius, 0);
      lv_obj_add_event_cb(row, onNetwork, LV_EVENT_CLICKED, toUd(i));
    }
    if (shown == 0) messageRow(icon::kWifi, palette::kTextDim, "Keine Netzwerke gefunden", false);
  }
  divider(netList_);
  valueRow(netList_, m_, icon::kMenu, "Anderes Netzwerk …", "Name selbst eingeben", onField,
           toUd(static_cast<intptr_t>(Field::Ssid)));
}

void Gui::pickNetwork(uint8_t index) {
  if (config_ == nullptr) return;
  WifiScanEntry e;
  if (!config_->scanEntry(index, e)) return;
  snprintf(pendingSsid_, sizeof pendingSsid_, "%s", e.ssid);
  if (e.security != WifiSecurity::Open) {
    editField(Field::WifiPassword);
    return;
  }
  ConfigKey failed = ConfigKey::WifiSsid;
  if (config_->setWifi(pendingSsid_, "", failed) == ConfigError::Ok) wifiStored();
}

void Gui::wifiStored() {
  if (setupScreen_ != nullptr) {
    openSetup(SetupStep::Server);
  } else if (subPage_ == SubPage::WifiPick) {
    openSubPage(SubPage::Network);
  } else {
    requestSubRebuild();
  }
}

// --- Text entry ----------------------------------------------------------------------------------

void Gui::editPassword() {
  if (config_ == nullptr) return;
  config_->value(ConfigKey::WifiSsid, true, pendingSsid_, sizeof pendingSsid_);
  if (pendingSsid_[0] == '\0') return;  // pick a network first
  editField(Field::WifiPassword);
}

void Gui::editField(Field f) {
  if (config_ == nullptr || f == Field::None) return;
  const FieldInfo fi = fieldInfo(f);
  char initial[kServerUrlMax + 1] = {};
  char title[kWifiSsidMax + 24];
  EntryOptions o;
  o.title = fi.title;
  o.hint = fi.hint;
  o.maxBytes = fi.maxBytes;
  o.secret = fi.secret;
  // A stored secret is never put back on screen (the eye would show it to
  // anyone at the device): its entry starts empty, "Abbrechen" keeps it.
  switch (f) {
    case Field::Ssid:
    case Field::ApiKey:
      break;
    case Field::WifiPassword:
      fmt(title, sizeof title, "Passwort für %s", pendingSsid_);
      o.title = title;
      o.hint = "Leer lassen bei einem offenen Netzwerk";
      break;
    case Field::ServerUrl:
      config_->value(fi.key, false, initial, sizeof initial);
      if (initial[0] == '\0') snprintf(initial, sizeof initial, "http://");
      break;
    default:
      config_->value(fi.key, true, initial, sizeof initial);
      break;
  }
  o.initial = initial;
  entryField_ = f;
  entry_.open(m_, o, onEntryDone, this);
}

void Gui::entryDone(bool ok, const char* text) {
  const Field f = entryField_;
  if (!ok || config_ == nullptr || f == Field::None) {
    entryField_ = Field::None;
    entry_.close();
    // "Andere …" of the time zone shows the stored zone again.
    if (setupScreen_ == nullptr) requestSubRebuild();
    return;
  }
  const FieldInfo fi = fieldInfo(f);
  ConfigKey key = fi.key;
  ConfigError e = ConfigError::Ok;
  switch (f) {
    case Field::Ssid:
      if (text[0] == '\0') {
        entry_.showError("Bitte den Namen des Netzwerks eingeben");
        return;
      }
      snprintf(pendingSsid_, sizeof pendingSsid_, "%s", text);
      editField(Field::WifiPassword);  // replaces this entry
      return;
    case Field::WifiPassword:
      e = config_->setWifi(pendingSsid_, text, key);
      break;
    case Field::ServerUrl:
    case Field::ApiKey:
      // Clearing them would make the device unconfigured: not from here.
      if (text[0] == '\0' || strcmp(text, "http://") == 0) {
        entry_.showError(f == Field::ApiKey ? "Bitte den Schlüssel eingeben"
                                            : "Bitte die Adresse eingeben");
        return;
      }
      e = config_->set(key, text);
      break;
    default:
      e = config_->set(key, text);
      break;
  }
  if (e != ConfigError::Ok) {
    char msg[96];
    if (f == Field::WifiPassword && key == ConfigKey::WifiSsid) {
      fmt(msg, sizeof msg, "WLAN-Name: %s", configErrorGerman(key, e));
    } else {
      fmt(msg, sizeof msg, "%s", configErrorGerman(key, e));
    }
    entry_.showError(msg);
    return;
  }
  entryField_ = Field::None;
  entry_.close();
  if (f == Field::WifiPassword) {
    wifiStored();
  } else if (setupScreen_ != nullptr) {
    // On to the next step: the value of this one is in.
    if (f == Field::ServerUrl && setupStep_ == SetupStep::Server) {
      openSetup(SetupStep::ApiKey);
    } else if (f == Field::ApiKey && setupStep_ == SetupStep::ApiKey) {
      openSetup(SetupStep::Test);
    } else {
      openSetup(setupStep_);
    }
  } else {
    requestSubRebuild();
  }
}

// --- Connection test -----------------------------------------------------------------------------

void Gui::testConnection() {
  test_ = TestState::Queued;
  push(Action::Retry);
  fillTestCard();
}

void Gui::buildTestCard(lv_obj_t* parent, bool setup) {
  testCard_ = card(parent, m_);
  testSetup_ = setup;
  lv_obj_set_style_pad_gap(testCard_, m_.gap, 0);
  fillTestCard();
}

void Gui::fillTestCard() {
  if (testCard_ == nullptr) return;
  lv_obj_clean(testCard_);
  const ConnectionInfo& c = data_.connection;
  const bool busy = test_ == TestState::Queued || test_ == TestState::Running;
  bool allOk = test_ == TestState::Done;
  ConnStep failedStep = ConnStep::Count;
  if (test_ != TestState::Idle) {
    for (ConnStep step : kTestSteps) {
      // Queued: the old result is no answer to this test.
      const StepState st = test_ == TestState::Queued ? StepState::Pending : c.step(step);
      if (st != StepState::Ok) allOk = false;
      if (st == StepState::Failed && failedStep == ConnStep::Count) failedStep = step;
      lv_obj_t* row = hbox(testCard_, m_.gap * 2);
      lv_obj_set_width(row, lv_pct(100));
      lv_obj_t* slot = box(row);
      const int16_t slotSize = m_.dim(36);
      lv_obj_set_size(slot, slotSize, slotSize);
      if (st == StepState::Active) {
        lv_obj_t* sp = lv_spinner_create(slot);
        lv_obj_set_size(sp, slotSize, slotSize);
        lv_obj_set_style_arc_width(sp, m_.dim(5), LV_PART_MAIN);
        lv_obj_set_style_arc_width(sp, m_.dim(5), LV_PART_INDICATOR);
        lv_obj_set_style_arc_color(sp, col(palette::kBlue), LV_PART_INDICATOR);
      } else if (st == StepState::Ok) {
        lv_obj_center(label(slot, m_.fonts.title, palette::kGreen, icon::kOk));
      } else if (st == StepState::Failed) {
        lv_obj_center(label(slot, m_.fonts.title, palette::kRed, icon::kFailed));
      } else {
        lv_obj_center(dot(slot, m_.dim(12), palette::kSurfaceHigh, 0, 0));
      }
      lv_obj_t* text = vbox(row, 0);
      lv_obj_set_flex_grow(text, 1);
      label(text, m_.fonts.bold, st == StepState::Pending ? palette::kTextFaint : palette::kText,
            testStepLabel(step));
      if (step == ConnStep::Server && c.server[0] != '\0' && test_ != TestState::Queued) {
        lv_obj_t* srv = labelDots(text, m_.fonts.small, palette::kTextDim, c.server);
        lv_obj_set_width(srv, lv_pct(100));
      }
    }
    if (test_ == TestState::Done && c.step(ConnStep::Data) == StepState::Failed &&
        failedStep == ConnStep::Count) {
      failedStep = ConnStep::Data;
    }
    if (failedStep != ConnStep::Count) {
      char buf[64];
      lv_obj_t* err = hbox(testCard_, m_.gap);
      lv_obj_set_width(err, lv_pct(100));
      label(err, m_.fonts.body, palette::kRed, icon::kWarning);
      lv_obj_t* l = label(err, m_.fonts.bold, palette::kRed,
                          connErrorText(c.error, c.httpStatus, buf, sizeof buf));
      lv_obj_set_flex_grow(l, 1);
      lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    } else if (busy) {
      label(testCard_, m_.fonts.small, palette::kTextDim, "Teste Verbindung …");
    } else if (allOk) {
      label(testCard_, m_.fonts.bold, palette::kGreen, "Alles bereit.");
    }
  }

  lv_obj_t* btns = hbox(testCard_, m_.gap);
  lv_obj_set_width(btns, lv_pct(100));
  lv_obj_set_flex_align(btns, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_flex_flow(btns, LV_FLEX_FLOW_ROW_WRAP);
  if (!testSetup_) {
    if (test_ == TestState::Idle) {
      lv_obj_set_flex_align(btns, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                            LV_FLEX_ALIGN_CENTER);
      lv_obj_t* l = label(btns, m_.fonts.small, palette::kTextDim, "WLAN, Server und Schlüssel prüfen");
      lv_obj_set_flex_grow(l, 1);
      lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    }
    lv_obj_t* b = button(btns, m_, icon::kRefresh, "Verbindung testen", onTest, nullptr);
    if (busy) lv_obj_add_state(b, LV_STATE_DISABLED);
    return;
  }
  if (busy) return;
  if (allOk) {
    button(btns, m_, icon::kCheck, "Fertig", onSetupDone, nullptr, palette::kAccent,
           palette::kOnColor);
    return;
  }
  // Back to the step that failed (a data error: the server).
  SetupStep fix = SetupStep::Server;
  if (failedStep == ConnStep::Wifi) fix = SetupStep::Wifi;
  if (failedStep == ConnStep::ApiKey) fix = SetupStep::ApiKey;
  button(btns, m_, nullptr, "Später", onSetupDone, nullptr);
  button(btns, m_, icon::kLeft, "Ändern", onSetupStep, toUd(static_cast<intptr_t>(fix)));
  button(btns, m_, icon::kRefresh, "Erneut testen", onTest, nullptr, palette::kAccent,
         palette::kOnColor);
}

// --- Netzwerk / Bambuddy pages ------------------------------------------------------------------

void Gui::selectTimeZone(uint32_t index) {
  if (config_ == nullptr) return;
  size_t n = 0;
  const TimeZonePreset* p = timeZonePresets(n);
  if (index < n) {
    config_->set(ConfigKey::TimeZone, p[index].name);
    requestSubRebuild();
  } else {
    editField(Field::TimeZone);  // another zone: its name, then offset and DST
  }
}

void Gui::stepUtcOffset(int dir) {
  if (config_ == nullptr) return;
  char buf[16];
  config_->value(ConfigKey::UtcOffset, true, buf, sizeof buf);
  const int32_t next = atoi(buf) + (dir < 0 ? -15 : 15);
  fmt(buf, sizeof buf, "%d", static_cast<int>(next));
  // Past the range the port says no: nothing changes.
  if (config_->set(ConfigKey::UtcOffset, buf) == ConfigError::Ok) requestSubRebuild();
}

void Gui::setEuDst(bool on) {
  if (config_ != nullptr) config_->set(ConfigKey::EuDst, on ? "on" : "off");
}

void Gui::buildConfigPage(lv_obj_t* parent) {
  if (config_ == nullptr) return;
  char value[kServerUrlMax + 1];
  char buf[48];
  switch (subPage_) {
    case SubPage::WifiPick:
      hint(parent, m_, "Das Gerät verbindet sich mit 2,4-GHz-Netzwerken; die Adresse kommt per "
                       "DHCP.");
      buildNetworkList(parent);
      return;
    case SubPage::Network: {
      lv_obj_t* g = group(parent, m_);
      config_->value(ConfigKey::WifiSsid, true, value, sizeof value);
      const bool haveSsid = value[0] != '\0';
      valueRow(g, m_, icon::kWifi, "WLAN", haveSsid ? value : "nicht eingerichtet", onOpenWifiPick,
               nullptr);
      divider(g);
      config_->value(ConfigKey::WifiPassword, true, value, sizeof value);
      lv_obj_t* pw = valueRow(g, m_, icon::kLock, "Passwort",
                              value[0] != '\0' ? value : "kein Passwort", onPassword, nullptr);
      if (!haveSsid) lv_obj_add_state(pw, LV_STATE_DISABLED);
      phoneButton(parent, "Ein anderes WLAN im Handy-Browser eingeben (das Gerät muss noch im "
                          "jetzigen WLAN sein).");
      break;
    }
    case SubPage::Server: {
      lv_obj_t* g = group(parent, m_);
      config_->value(ConfigKey::ServerUrl, true, value, sizeof value);
      valueRow(g, m_, icon::kServer, "Server-Adresse",
               value[0] != '\0' ? value : "nicht eingerichtet", onField,
               toUd(static_cast<intptr_t>(Field::ServerUrl)));
      divider(g);
      config_->value(ConfigKey::ApiKey, true, value, sizeof value);
      valueRow(g, m_, icon::kKey, "API-Schlüssel", value[0] != '\0' ? value : "nicht eingerichtet",
               onField, toUd(static_cast<intptr_t>(Field::ApiKey)));
      phoneButton(parent, "Adresse und API-Schlüssel im Handy-Browser eingeben statt hier zu tippen.");
      break;
    }
    default:
      return;
  }
  subSaveFailed_ = config_->saveFailed();
  subConfigSeq_ = config_->changeSeq();
  if (subSaveFailed_) {
    hint(parent, m_, "Nicht gespeichert (Flash-Fehler) – gilt bis zum Neustart.", palette::kRed);
  }
  buildTestCard(parent, false);
  if (subPage_ != SubPage::Network) return;

  // Time: zone (presets, or any IANA name with its offset and DST rule)
  // and the NTP server.
  caption(parent, m_, "ZEIT");
  lv_obj_t* g = group(parent, m_);
  config_->value(ConfigKey::TimeZone, true, value, sizeof value);
  size_t n = 0;
  const TimeZonePreset* presets = timeZonePresets(n);
  uint32_t selected = static_cast<uint32_t>(n);
  size_t bytes = sizeof "Andere …";
  for (size_t i = 0; i < n; ++i) {
    bytes += strlen(presets[i].name) + 1;
    if (strcmp(presets[i].name, value) == 0) selected = static_cast<uint32_t>(i);
  }
  lv_obj_t* slot = nullptr;
  settingRow(g, m_, icon::kClock, "Zeitzone", nullptr, &slot);
  lv_obj_t* dd = lv_dropdown_create(slot);
  // Built once on the heap: lv_dropdown_set_options() copies it.
  char* options = static_cast<char*>(lv_malloc(bytes));
  if (options != nullptr) {
    size_t off = 0;
    for (size_t i = 0; i < n; ++i) {
      off += static_cast<size_t>(snprintf(options + off, bytes - off, "%s\n", presets[i].name));
    }
    snprintf(options + off, bytes - off, "Andere …");
    lv_dropdown_set_options(dd, options);
    lv_free(options);
  }
  lv_dropdown_set_selected(dd, selected);
  lv_obj_set_width(dd, m_.dim(300));
  lv_obj_set_style_text_font(dd, m_.fonts.small, 0);
  lv_obj_set_style_min_height(dd, m_.touchMin - 6, 0);
  lv_obj_t* list = lv_dropdown_get_list(dd);
  lv_obj_set_style_text_font(list, m_.fonts.body, 0);
  lv_obj_set_style_max_height(list, m_.height - m_.touchMin, 0);
  lv_obj_add_event_cb(dd, onTimeZone, LV_EVENT_VALUE_CHANGED, nullptr);
  if (selected == n) {
    // Not a built-in zone: its name, offset and DST rule one by one.
    divider(g);
    valueRow(g, m_, nullptr, "Name", value, onField, toUd(static_cast<intptr_t>(Field::TimeZone)));
    divider(g);
    char off[16];
    config_->value(ConfigKey::UtcOffset, true, off, sizeof off);
    utcOffsetText(atoi(off), buf, sizeof buf);
    settingRow(g, m_, nullptr, "Versatz (Normalzeit)", nullptr, &slot);
    iconButton(slot, m_, icon::kLeft, onOffset, toUd(-1), palette::kAccent);
    label(slot, m_.fonts.bold, palette::kText, buf);
    iconButton(slot, m_, icon::kRight, onOffset, toUd(1), palette::kAccent);
    divider(g);
    settingRow(g, m_, nullptr, "Sommerzeit (EU-Regel)", nullptr, &slot);
    lv_obj_t* sw = lv_switch_create(slot);
    lv_obj_set_size(sw, m_.dim(84), m_.dim(44));
    config_->value(ConfigKey::EuDst, true, off, sizeof off);
    if (strcmp(off, "on") == 0) lv_obj_add_state(sw, LV_STATE_CHECKED);
    lv_obj_add_event_cb(sw, onDst, LV_EVENT_VALUE_CHANGED, nullptr);
  }
  divider(g);
  config_->value(ConfigKey::NtpServer, true, value, sizeof value);
  valueRow(g, m_, icon::kRefresh, "Zeitserver (NTP)", value[0] != '\0' ? value : "keiner",
           onField, toUd(static_cast<intptr_t>(Field::NtpServer)));
}

}  // namespace ui
}  // namespace pocket
