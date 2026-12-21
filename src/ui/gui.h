#pragma once
// Gui — the touch GUI on LVGL 9.
//
// Screens:
//   main        navigation rail (left) + status bar + five pages in a tab
//               view whose content swipes left/right: Übersicht, Drucker,
//               Warteschlange, Heute, Einstellungen
//   sub page    a settings group (Anzeige, …), built when opened and deleted
//               on "zurück" (or a swipe to the right)
//   connection  step list Wi-Fi → Server → API key → data
//   setup       first-run wizard while the device config is incomplete
//               (setConfig()): WLAN → Bambuddy-Server → API-Schlüssel →
//               connection test, back / next, then the main screen
//   camera      the snapshot, streamed onto the panel by the view; tap closes
//   calibration four crosshairs
// Overlays on LVGL's top layer: the alert modal, confirmation dialogs, the
// time picker, the text entry with the on-screen keyboard (ui/keyboard.h),
// the "Am Handy eingeben" dialog.
//
// Device config (ui/config_port.h): the setup wizard and the Einstellungen
// pages Netzwerk (WLAN, password, time zone, NTP server) and Bambuddy
// (server URL, API key, poll interval) store every value through the port
// at once; a rejected one keeps the entry open with the reason. Their
// "Verbindung testen" queues Action::Retry; while one of these screens is
// up, the connection steps are shown on its test card (✔ / ✖ per step)
// instead of the connection screen.
//
// "Am Handy eingeben" (wizard steps Bambuddy-Server and API-Schlüssel, the
// Netzwerk and Bambuddy pages; gui_phone.cpp): a dialog queues
// Action::PhoneSetup (the app joins Wi-Fi and starts the server) and shows
// the address as text and QR code, the PIN and the time left. The server
// runs only while the dialog is up. Once the phone has stored values the
// dialog closes and the screen's connection test runs; its outcome goes
// back to the phone (ConfigPort::phoneFinish()).
//
// The Gui never talks to the app: user requests are queued as Actions that
// the view (app/lvgl_view.h) hands to the app. Data comes in as UiData;
// pages are refreshed when it changes (deferred while a finger is down, so a
// refresh never pulls a list from under the finger), keeping their scroll
// position: Übersicht and Drucker in place while their shape stays
// (ui/page_views.h), the others rebuilt. Only one Gui exists at a time (LVGL is a singleton).

#include <lvgl.h>
#include <stdint.h>

#include "core/settings.h"
#include "platform/touch.h"
#include "ui/config_port.h"
#include "ui/keyboard.h"
#include "ui/page_views.h"
#include "ui/panel.h"
#include "ui/theme.h"
#include "ui/ui_state.h"

namespace pocket {
namespace ui {

/// What the user asked for (mapped onto the app's ViewAction by the view).
enum class Action : uint8_t {
  None = 0,
  Refresh,         ///< poll now
  Retry,           ///< poll now, showing each connection step
  Camera,          ///< fetch the snapshot of cameraPrinterId()
  EditSetting,     ///< see settingEdit()
  FactoryReset,
  OtaCheck,
  OtaInstall,
  Acknowledge,     ///< all alerts
  SaveCalibration, ///< see calibration()
  TestTone,        ///< "Testton" on the chosen output
  PhoneSetup,      ///< start the phone setup server (ConfigPort::phoneStatus())
};

/// Hardware the settings pages offer controls for.
struct GuiCaps {
  bool lightSensor = false;       ///< "Automatisch" brightness
  bool touchCalibration = false;  ///< "Touch kalibrieren" (resistive panel)
  bool motion = false;            ///< motion wake (accelerometer)
  bool flip = true;               ///< "Display drehen" (the panel can rotate by 180°)
  bool speaker = false;           ///< "Ton" (buzzer or speaker), "Lautstärke", "Testton"
  /// The panel's own density (the setting's "Auto" of "Anzeigegröße").
  UiDensity density = kBoardDensity;
};

class Gui {
 public:
  Gui(lv_display_t* display, const Metrics& m, const GuiCaps& caps);
  ~Gui();
  Gui(const Gui&) = delete;
  Gui& operator=(const Gui&) = delete;

  /// New data: the pages follow (now, or once the finger lifts).
  void update(const UiData& d);
  /// Connection screen with the steps of `d.connection`. While a step has
  /// failed it stays up until the user leaves it ("Weiter") or a retry
  /// succeeds.
  void showConnection(const UiData& d);
  /// Back to the main screen (data arrived).
  void showMain();
  bool connectionShown() const;
  /// Alert modal for the newest unacknowledged alert (no-op without one).
  void showAlerts(const UiData& d);
  bool alertShown() const { return alertModal_ != nullptr; }
  /// Firmware update state changed.
  void showOta(const UiData& d);

  /// Camera: the screen the snapshot is drawn into (call before the
  /// decode), the outcome, and close (tap, timeout).
  bool cameraShown() const { return cameraScreen_ != nullptr; }
  int32_t cameraPrinterId() const { return cameraPrinterId_; }
  /// Screen rectangle the image may fill.
  Rect cameraViewport() const;
  void showCameraResult(const CameraInfo& info);
  void closeCamera();

  /// Every loop pass: deferred rebuilds, the minute clock.
  void tick(const UiData& d);
  /// The finger is down (rebuilds wait).
  void setPointerDown(bool down) { pointerDown_ = down; }
  /// Raw touch samples, for the calibration page.
  void touchSample(const TouchSample& s);
  bool calibrating() const { return calibScreen_ != nullptr; }

  /// The device configuration the setup wizard and the Netzwerk /
  /// Bambuddy pages edit (null: none, e.g. the demo; the pages are left
  /// out). An incomplete configuration opens the setup wizard.
  void setConfig(ConfigPort* config);

  enum class SetupStep : uint8_t { Wifi = 0, Server, ApiKey, Test, Count };
  bool setupShown() const { return setupScreen_ != nullptr; }
  SetupStep setupStep() const { return setupStep_; }
  /// The text entry with the keyboard (open while a value is edited).
  TextEntry& entry() { return entry_; }

  /// Next queued request, or Action::None.
  Action takeAction();
  SettingEdit settingEdit() const { return edit_; }
  const TouchCalibration& calibration() const { return calibration_; }

  NavState nav() const { return nav_; }
  /// Shows `nav` (tab and printer) without animation.
  void setNav(const NavState& nav);
  /// Rotation changed: everything is redrawn.
  void invalidateAll();

  // --- Internals shared by the gui_*.cpp files ---------------------------------
  // (public for the LVGL event callbacks, not part of the API)

  struct SettingBinding {
    lv_obj_t* obj = nullptr;
    SettingId id = SettingId::Count;
  };
  enum class SubPage : uint8_t {
    None, Display, Alerts, Quiet, Refresh, Log, Update, Info,
    Network,   ///< WLAN, password, time zone, NTP server
    WifiPick,  ///< the scan list (back: Netzwerk)
    Server,    ///< Bambuddy: URL, API key, poll interval
  };
  /// A config value edited with the keyboard.
  enum class Field : uint8_t { None = 0, Ssid, WifiPassword, ServerUrl, ApiKey, NtpServer, TimeZone };

  static Gui* instance() { return instance_; }
  void push(Action a);
  void editSetting(SettingId id, int32_t value);
  void selectTab(Tab t, bool anim);
  void openPrinter(uint8_t index);
  void openSubPage(SubPage p);
  void closeSubPage();
  /// "zurück" of a sub page (WLAN wählen returns to Netzwerk).
  void subBack();
  void openSetup(SetupStep s);
  void closeSetup();
  /// Opens the keyboard for `f` (Wi-Fi password: for pendingSsid_).
  void editField(Field f);
  void entryDone(bool ok, const char* text);
  /// Entry `index` of the scan list: its password, or stored at once
  /// (open network).
  void pickNetwork(uint8_t index);
  void rescan();
  void testConnection();
  /// "Am Handy eingeben": the dialog, and the server with it.
  void openPhone();
  void closePhone();
  void selectTimeZone(uint32_t index);
  void stepUtcOffset(int dir);
  void setEuDst(bool on);
  /// The configured network, for its password.
  void editPassword();
  void openCamera();
  void openCalibration();
  void closeCalibration(bool saved);
  void openTimePicker(SettingId id);
  void pickerDone();
  void openConfirmReset();
  void closeModal();
  void acknowledge();
  void continueFromConnection();
  void onTabChanged(uint32_t index);

  const Metrics& m() const { return m_; }
  lv_obj_t* mainScreen() const { return main_; }
  const UiData& data() const { return data_; }
  const Settings& settings() const;
  const GuiCaps& caps() const { return caps_; }
  SubPage subPage() const { return subPage_; }

 private:
  void buildMain();
  void buildRail(lv_obj_t* parent);
  void buildStatusBar(lv_obj_t* parent);
  void updateChrome();
  /// Rebuilds the stale pages that are visible or a swipe away, the active
  /// one first. Every page stays built (slow to build at 800x480); the far
  /// stale ones are left to tick(), one page per pass. With `all` false at
  /// most one page besides the active one is rebuilt.
  void refreshVisible(bool all = true);
  void rebuildPage(Tab t);
  void markStale(Tab t);
  bool visible(Tab t) const;
  /// refreshVisible() now: a hidden main screen comes back.
  void catchUp();
  /// refreshVisible() from LVGL's next timer pass (outside any event).
  void requestRefresh();
  static void asyncRefresh(void* self);
  /// Refreshes `t` from data_ in place if it was built for the same shape
  /// (Übersicht, Drucker) or from the same inputs (the others).
  bool fillInPlace(Tab t);
  /// Fingerprint of everything Warteschlange, Heute or Einstellungen show.
  uint64_t pageInputs(Tab t) const;
  PageShape overviewShape() const;
  PageShape printerShape() const;
  void buildOverview(lv_obj_t* head, lv_obj_t* page);
  void fillOverview();
  void buildPrinter(lv_obj_t* head, lv_obj_t* page);
  void fillPrinter();
  /// The printer chips in the head while they fit one row, else on top of
  /// the scrolling body.
  void placeChips();
  /// Shows the head of `t` if it has content, the body below it.
  void showHead(Tab t);
  void buildQueue(lv_obj_t* head, lv_obj_t* page);
  void buildToday(lv_obj_t* head, lv_obj_t* page);
  void buildSettings(lv_obj_t* page);
  void buildSubPageContent();
  void syncSettingWidgets();
  /// What a control of `id` shows (Anzeigegröße: Auto as the board's size).
  int32_t shownValue(SettingId id) const;
  void buildConnection(const UiData& d);
  /// The setup wizard or a config page is up (the connection steps go to
  /// its test card).
  bool configShown() const;
  void buildNetworkList(lv_obj_t* parent);
  void fillNetworkList();
  void buildTestCard(lv_obj_t* parent, bool setup);
  void fillTestCard();
  /// The open sub page is rebuilt from LVGL's next timer pass.
  void requestSubRebuild();
  /// A stored Wi-Fi network: on to the next step / back to Netzwerk.
  void wifiStored();
  /// Netzwerk / Bambuddy page content (gui_setup.cpp).
  void buildConfigPage(lv_obj_t* parent);
  /// "Am Handy eingeben" button / row (none without ConfigPort::phoneAvailable()).
  void phoneButton(lv_obj_t* parent, const char* hintText);
  /// Every tick: follows the server's state (gui_phone.cpp).
  void tickPhone();
  void fillPhone(const PhoneSetupStatus& s);
  void updatePhoneTime(const PhoneSetupStatus& s);
  /// The phone stored values: dialog closed, connection test.
  void phoneSubmitted(const PhoneSetupStatus& s);
  /// The connection test ended: its outcome to the phone.
  void phoneReport();
  void loadScreen(lv_obj_t* scr);
  lv_obj_t* activeBaseScreen() const;

  static Gui* instance_;

  lv_display_t* display_;
  Metrics m_;
  GuiCaps caps_;
  UiData data_;
  NavState nav_;

  lv_obj_t* main_ = nullptr;
  lv_obj_t* tabview_ = nullptr;
  /// Per tab: the scrolling body, and the head above it that stays put
  /// (alert banner, printer chips; hidden when empty).
  lv_obj_t* pages_[static_cast<size_t>(Tab::Count)] = {};
  lv_obj_t* heads_[static_cast<size_t>(Tab::Count)] = {};
  lv_obj_t* railButtons_[static_cast<size_t>(Tab::Count)] = {};
  OverviewView overview_;
  PrinterView printer_;
  uint64_t inputs_[static_cast<size_t>(Tab::Count)] = {};  ///< pageInputs() when built
  uint8_t inputsValid_ = 0;  ///< bit per Tab: inputs_ holds the build's
  lv_obj_t* railClock_ = nullptr;
  lv_obj_t* statusTitle_ = nullptr;
  lv_obj_t* statusFresh_ = nullptr;
  lv_obj_t* statusBell_ = nullptr;
  lv_obj_t* statusBellCount_ = nullptr;
  lv_obj_t* statusBattery_ = nullptr;  ///< level and charging; hidden without a battery

  lv_obj_t* subScreen_ = nullptr;
  lv_obj_t* subContent_ = nullptr;
  SubPage subPage_ = SubPage::None;
  SettingBinding bindings_[16];
  uint8_t bindingCount_ = 0;

  ConfigPort* config_ = nullptr;
  TextEntry entry_;
  Field entryField_ = Field::None;
  char pendingSsid_[kWifiSsidMax + 1] = {};  ///< network whose password is asked for
  lv_obj_t* setupScreen_ = nullptr;
  SetupStep setupStep_ = SetupStep::Wifi;
  lv_obj_t* netList_ = nullptr;   ///< scan list card (setup step / WLAN wählen)
  uint32_t scanShown_ = 0;        ///< ConfigPort::scanSeq() the list shows
  uint32_t scanAsked_ = 0;        ///< scanSeq() when the shown scan was requested
  bool scanPending_ = false;      ///< a scan was requested, no result yet
  lv_obj_t* testCard_ = nullptr;  ///< connection test card
  bool testSetup_ = false;        ///< testCard_ is the setup wizard's
  /// Connection test: Queued (Action::Retry not taken yet), Running (the
  /// steps arrive via showConnection()), Done (the result came with update()).
  enum class TestState : uint8_t { Idle = 0, Queued, Running, Done };
  TestState test_ = TestState::Idle;
  bool subRebuild_ = false;       ///< requestSubRebuild() pending
  bool subSaveFailed_ = false;    ///< ConfigPort::saveFailed() when the config page was built
  uint32_t subConfigSeq_ = 0;     ///< ConfigPort::changeSeq() then

  // "Am Handy eingeben" (the dialog is modal_).
  bool phoneShown_ = false;     ///< modal_ is the phone dialog
  bool phoneStarting_ = false;  ///< Action::PhoneSetup not answered yet
  bool phoneAwait_ = false;     ///< the phone waits for the connection test
  uint32_t phoneOpenSeq_ = 0;   ///< PhoneSetupStatus::seq when opened
  uint32_t phoneSeq_ = 0;       ///< seq the dialog shows
  uint32_t phoneSec_ = 0;       ///< remainingSec shown
  uint32_t phoneLock_ = 0;      ///< lockedSec shown
  lv_obj_t* phoneBody_ = nullptr;
  lv_obj_t* phoneTime_ = nullptr;  ///< "Noch m:ss"
  lv_obj_t* phoneLockLabel_ = nullptr;

  lv_obj_t* connScreen_ = nullptr;
  bool connStay_ = false;  ///< a step failed: stays until "Weiter" / success

  lv_obj_t* cameraScreen_ = nullptr;
  lv_obj_t* cameraLabel_ = nullptr;
  int32_t cameraPrinterId_ = 0;

  lv_obj_t* calibScreen_ = nullptr;
  lv_obj_t* calibCross_ = nullptr;
  lv_obj_t* calibLabel_ = nullptr;
  uint8_t calibIndex_ = 0;
  int16_t calibRawX_[4] = {};
  int16_t calibRawY_[4] = {};
  bool calibDown_ = false;
  TouchSample calibLast_;
  TouchCalibration calibration_;

  lv_obj_t* modal_ = nullptr;       ///< dialog on the top layer
  lv_obj_t* alertModal_ = nullptr;  ///< alert modal on the top layer
  int32_t alertPrinterId_ = -1;     ///< printer of the alert shown
  int64_t alertShownEpoch_ = 0;     ///< identity of the alert shown
  AlertKind alertShownKind_ = AlertKind::PrintFailed;
  size_t alertShownCount_ = 0;      ///< unacknowledged alerts when shown
  lv_obj_t* pickerRoller_ = nullptr;
  SettingId pickerId_ = SettingId::Count;

  static constexpr uint8_t kAllTabs = (1u << static_cast<uint8_t>(Tab::Count)) - 1;
  uint8_t stale_ = 0;           ///< bit per Tab: built from older data
  bool subStale_ = false;       ///< the open sub page has older data
  bool subCalibrated_ = false;  ///< touchCalibrated when the sub page was built
  ToneOutput subTone_ = ToneOutput::Buzzer;  ///< toneOutput when the sub page was built
  bool dirty_ = false;          ///< a refresh waits for the finger to lift
  bool asyncPending_ = false;   ///< requestRefresh() queued
  bool pointerDown_ = false;
  int64_t chromeMinute_ = -1;   ///< minute the clock / freshness were drawn
  uint16_t chromeBattery_ = 0xFFFF;  ///< batteryKey() of the drawn battery

  struct Pending {
    Action action = Action::None;
    SettingEdit edit;
  };
  Pending queue_[6] = {};
  uint8_t queued_ = 0;
  SettingEdit edit_;  ///< edit of the action taken last
};

}  // namespace ui
}  // namespace pocket
