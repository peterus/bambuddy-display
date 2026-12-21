// Tests of the touch GUI (src/ui/): German formatting, interaction on the
// real LVGL widgets with a simulated finger (at 800x480), the
// LvglView glue, and the screenshot renderer that writes every screen to
// docs/screens/<w>x<h>/ for review without hardware.

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unity.h>

#include <chrono>
#include <functional>
#include <string>
#include <vector>

#include "app/config_port.h"
#include "app/config_service.h"
#include "app/lvgl_view.h"
#include "core/json_parse.h"
#include "core/time_util.h"
#include "fake_phone.h"
#include "fixtures.h"
#include "gui_rig.h"
#include "ui/camera_image.h"
#include "ui/format.h"
#include "ui/icons.h"
#include "ui/keyboard.h"
#include "src/widgets/buttonmatrix/lv_buttonmatrix_private.h"

using namespace pocket;
using namespace pocket::ui;
using guitest::FramebufferPanel;
using guitest::GuiRig;

// ASan's allocator statistics (sanitizer/allocator_interface.h is not
// shipped with every toolchain).
extern "C" size_t __sanitizer_get_current_allocated_bytes();

void setUp() {}
void tearDown() {}

namespace {

constexpr int64_t kNow = 1797342454 + 120;  // 2026-12-15 14:49 CET
constexpr int64_t kPollAt = kNow - 90;

struct Size {
  int w, h;
  UiDensity density;
  const char* suffix;  ///< of the screenshot directory
};
/// The screenshot layouts: 800x480 in each density (plain "800x480" is
/// Normal, the layout before densities existed).
constexpr Size kSizes[] = {{800, 480, UiDensity::Normal, ""},
                           {800, 480, UiDensity::Compact, "-compact"},
                           {800, 480, UiDensity::Large, "-large"}};

GuiCaps capsFor(const Size& sz) {
  GuiCaps c = GuiRig::defaultCaps();
  c.density = sz.density;
  c.speaker = true;  // the CrowPanel boards
  return c;
}

PrinterStatus statusFrom(const char* fixture, int32_t id, const char* name) {
  std::string json = loadFixture(fixture);
  PrinterStatus s;
  TEST_ASSERT_EQUAL(ParseResult::Ok, parsePrinterStatus(json.data(), json.size(), s));
  s.id = id;
  copyString(s.name, name);
  return s;
}

AmsInfo amsFrom(const char* fixture) {
  std::string json = loadFixture(fixture);
  PrinterStatus s;
  AmsInfo a;
  TEST_ASSERT_EQUAL(ParseResult::Ok, parsePrinterStatus(json.data(), json.size(), s, &a));
  return a;
}

HistorySnapshot historyFrom(const char* fixture) {
  std::string json = loadFixture(fixture);
  HistorySnapshot h;
  TimeZone tz;
  int64_t noon = 0;
  parseIso8601("2026-12-15T11:00:00Z", noon);
  const LocalDay day = localDay(noon, tz);
  TEST_ASSERT_EQUAL(ParseResult::Ok,
                    parseHistory(json.data(), json.size(), day.start, day.end, h));
  return h;
}

QueueSnapshot queueFrom(const char* fixture) {
  std::string json = loadFixture(fixture);
  QueueSnapshot q;
  TEST_ASSERT_EQUAL(ParseResult::Ok, parseQueue(json.data(), json.size(), q));
  return q;
}

AlertEvent event(AlertKind k, int32_t printerId, const char* printer, const char* detail,
                 int64_t epoch, int32_t remaining = -1) {
  AlertEvent e;
  e.kind = k;
  e.printerId = printerId;
  copyString(e.printerName, printer);
  copyString(e.detail, detail);
  e.epoch = epoch;
  e.remainingMin = remaining;
  return e;
}

constexpr const char* kRunning = "bambuddy-1.4.0/printer_1_status_running.json";
constexpr const char* kNearFinish = "bambuddy-1.4.0/derived/status_near_finish.json";
constexpr const char* kFinish = "bambuddy-1.4.0/derived/status_finish.json";
constexpr const char* kPause = "bambuddy-1.4.0/derived/status_pause.json";
constexpr const char* kFailed = "bambuddy-1.4.0/derived/status_failed.json";
constexpr const char* kOffline = "bambuddy-1.4.0/derived/status_offline.json";
constexpr const char* kHms = "bambuddy-1.4.0/derived/status_hms.json";
constexpr const char* kManyHms = "bambuddy-1.4.0/derived/status_many_hms.json";
constexpr const char* kQueuePending = "bambuddy-1.4.0/queue_printer_1_pending.json";
constexpr const char* kTwoAms = "bambuddy-1.4.0/derived/status_two_ams.json";
constexpr const char* kHistory = "bambuddy-1.4.0/derived/archives_prints_2026-12-15.json";

/// Everything a screen may show; UiData points into the members.
struct Data {
  PollSnapshot poll;
  QueueSnapshot queue;
  AlertLog alerts;
  AmsSnapshot ams;
  HistorySnapshot history;
  Settings settings;
  UiData d;
  bool hasPoll = true, hasQueue = true, hasAms = true, hasHistory = true;

  UiData& bind() {
    d.settings = &settings;
    d.poll = hasPoll ? &poll : nullptr;
    d.queue = hasQueue ? &queue : nullptr;
    d.alerts = &alerts;
    d.ams = hasAms ? &ams : nullptr;
    d.history = hasHistory ? &history : nullptr;
    return d;
  }
};

/// Online, one fresh poll with two printers.
Data base() {
  Data s;
  UiData& d = s.d;
  d.now = kNow;
  d.wifi.connected = true;
  d.wifi.rssi = -58;
  copyString(d.wifi.ssid, "Werkstatt");
  d.lastSuccessEpoch = kPollAt;
  d.lastAttemptEpoch = kPollAt;
  d.lastOutcome = PollOutcome::Ok;
  d.stats.wakes = 3;
  d.stats.polls = 1290;
  d.stats.pollFailures = 2;
  d.stats.wifiFailures = 1;
  d.info.firmware = "0.3.0";
  copyString(d.info.ip, "192.168.1.42");
  d.info.flashOk = true;
  d.info.awakeMs = (3 * 60 + 12) * 60 * 1000u;
  d.info.freeHeap = 92 * 1024;
  d.info.largestFreeBlock = 60 * 1024;
  d.info.minFreeHeap = 71 * 1024;
  copyString(d.connection.server, "192.168.1.10:8000");
  for (auto& st : d.connection.steps) st = ui::StepState::Ok;
  s.poll.outcome = PollOutcome::Ok;
  s.poll.epoch = kPollAt;
  s.poll.printers[0] = statusFrom(kRunning, 1, "Plastik-Pepi");
  s.poll.printers[1] = statusFrom(kPause, 2, "Bambi");
  s.poll.printerCount = 2;
  s.queue = queueFrom(kQueuePending);
  s.queue.printingTotal = 1;
  s.ams.printers[0] = amsFrom(kTwoAms);
  s.ams.printers[0].trayNow = s.poll.printers[0].trayNow;
  s.ams.printers[1] = amsFrom(kPause);
  s.history = historyFrom(kHistory);
  return s;
}

void sampleAlerts(Data& s, bool acknowledged) {
  s.alerts.push(event(AlertKind::PrintFinished, 2, "Bambi", "Kabelclip_x20", kNow - 26 * 3600));
  s.alerts.push(event(AlertKind::ServerUnreachable, kServerPrinterId, "", "", kNow - 5 * 3600));
  s.alerts.push(event(AlertKind::PreFinish, 1, "Plastik-Pepi", "P2S_AMS_Riser_BS", kNow - 9 * 60, 4));
  if (acknowledged) s.alerts.acknowledgeAll();
}

}  // namespace

namespace {

/// The device config in RAM, as the app hands it to the GUI.
struct ConfigFixture {
  ConfigService service{nullptr};
  // "Am Handy eingeben": the real server on fakes; the app's part
  // (Action::PhoneSetup -> start()) is done by the test.
  FakeListener net;
  LanWifi wifi;
  FakeClock clock;
  FakeRandom random;
  char phoneBuf[kPhoneSetupBufferBytes];
  PhoneSetup phone{net, wifi, clock, random, service, phoneBuf, sizeof phoneBuf};
  ServiceConfigPort port{service, &phone};
  ConfigFixture() {
    service.begin();
    wifi.connected = true;
    random.values = {482913};
  }
  /// What the phone's page sends.
  void post(const std::string& body) {
    net.push("POST /setup HTTP/1.1\r\nHost: 192.168.1.50\r\nContent-Type: "
             "application/x-www-form-urlencoded\r\nX-Pocket-Setup: 1\r\nContent-Length: " +
             std::to_string(body.size()) + "\r\n\r\n" + body);
    for (int i = 0; i < 4; ++i) phone.poll();
  }
  std::string answer() const { return net.closed.empty() ? "" : net.closed.back(); }
  void fill() {
    const ConfigAssignment all[] = {{"wifi.ssid", "Werkstatt"},
                                    {"wifi.password", "geheim-123"},
                                    {"bambuddy.url", "http://192.168.1.10:8000"},
                                    {"bambuddy.api_key", "bb_abcdefghijklmnop9876"}};
    TEST_ASSERT_EQUAL(ConfigError::Ok, service.set(all, 4));
  }
  void scan() {
    WifiScanList l;
    WifiScanEntry e;
    copyString(e.ssid, "Werkstatt");
    e.rssi = -52;
    e.security = WifiSecurity::WpaPsk;
    l.add(e);
    copyString(e.ssid, "Küche");
    e.rssi = -67;
    l.add(e);
    copyString(e.ssid, "Gast");
    e.rssi = -80;
    e.security = WifiSecurity::Open;
    l.add(e);
    copyString(e.ssid, "Firma");
    e.rssi = -75;
    e.security = WifiSecurity::Enterprise;
    l.add(e);
    service.takeScanRequest();
    service.publishScan(l, true);
  }
  std::string get(const char* key, bool masked = false) {
    char buf[200];
    service.get(key, masked, buf, sizeof buf);
    return buf;
  }
};

/// Types `text` (UTF-8) on the entry's keyboard, switching layers as a
/// finger would.
void typeText(TextEntry& t, const char* text) {
  for (const char* p = text; *p != '\0';) {
    size_t n = 1;
    const auto c = static_cast<unsigned char>(*p);
    if (c >= 0xC0) n = c >= 0xE0 ? 3 : 2;
    const std::string ch(p, n);
    p += n;
    bool typed = false;
    for (int attempt = 0; attempt < 4 && !typed; ++attempt) {
      const KeyboardModel& k = t.model();
      for (uint16_t i = 0; i < k.buttonCount(); ++i) {
        if (ch == k.label(i)) {
          t.onKey(i);
          typed = true;
          break;
        }
      }
      if (typed) break;
      const char* next = k.layer() == KeyLayer::Lower    ? icon::kShift
                         : k.layer() == KeyLayer::Upper  ? "?123"
                                                         : "ABC";
      for (uint16_t i = 0; i < k.buttonCount(); ++i) {
        if (strcmp(k.label(i), next) == 0) {
          t.onKey(i);
          break;
        }
      }
    }
    std::string msg = "cannot type " + ch;
    TEST_ASSERT_TRUE_MESSAGE(typed, msg.c_str());
  }
}

/// Taps the key `label` of the keyboard with the finger.
void tapKey(GuiRig& r, const char* label) {
  r.advance(40);  // a pending layer switch
  lv_obj_t* kb = r.gui->entry().keyboard();
  TEST_ASSERT_NOT_NULL(kb);
  lv_obj_update_layout(kb);
  const KeyboardModel& k = r.gui->entry().model();
  for (uint16_t i = 0; i < k.buttonCount(); ++i) {
    if (strcmp(k.label(i), label) != 0) continue;
    const lv_area_t a = reinterpret_cast<lv_buttonmatrix_t*>(kb)->button_areas[i];
    lv_area_t o;
    lv_obj_get_coords(kb, &o);
    r.tap(o.x1 + (a.x1 + a.x2) / 2, o.y1 + (a.y1 + a.y2) / 2);
    return;
  }
  std::string msg = std::string("no key ") + label;
  TEST_FAIL_MESSAGE(msg.c_str());
}

lv_obj_t* screen(GuiRig& r) { return lv_display_get_screen_active(r.disp); }

/// The screenshots' device config: complete, or empty (setup wizard).
ConfigFixture& shotConfig(bool complete) {
  static ConfigFixture fx;
  fx.phone.stop();
  fx.service.reset();
  if (complete) fx.fill();
  return fx;
}

/// Scrolls the object showing `text` into view and taps it.
void tapShown(GuiRig& r, const char* text) {
  lv_obj_t* o = r.find(text);
  std::string msg = std::string("not on screen: ") + text;
  TEST_ASSERT_NOT_NULL_MESSAGE(o, msg.c_str());
  lv_obj_scroll_to_view_recursive(o, LV_ANIM_OFF);
  lv_obj_update_layout(screen(r));
  r.tapText(text);
}

}  // namespace

namespace {

// --- Screenshot scenarios ---------------------------------------------------------------

/// A battery board (MAX17048: charge rate, no current) on battery.
ui::BatteryInfo onBattery(uint8_t percent) {
  ui::BatteryInfo b;
  b.present = true;
  b.percent = percent;
  b.millivolts = static_cast<uint16_t>(3300 + percent * 9);
  b.rateKnown = true;
  b.rateDeciPctPerHour = -31;
  return b;
}

struct Shot {
  std::string name;
  std::function<Data()> data;
  /// Runs after Gui::update() (navigation, dialogs, …).
  std::function<void(GuiRig&, Data&)> act;
};

void tab(GuiRig& r, Tab t) { r.gui->selectTab(t, false); }

/// The scrollable page currently shown: the deepest vertically scrolling
/// object under the content area.
lv_obj_t* scrolledPage(GuiRig& r) {
  lv_obj_t* scr = lv_display_get_screen_active(r.disp);
  lv_point_t p{static_cast<int32_t>(r.panel.w_ * 2 / 3), static_cast<int32_t>(r.panel.h_ / 2)};
  lv_obj_t* hit = lv_indev_search_obj(scr, &p);
  while (hit != nullptr && !(lv_obj_has_flag(hit, LV_OBJ_FLAG_SCROLLABLE) &&
                             lv_obj_get_scroll_dir(hit) == LV_DIR_VER)) {
    hit = lv_obj_get_parent(hit);
  }
  return hit;
}

void scrollPage(GuiRig& r, int32_t dy) {
  lv_obj_t* page = scrolledPage(r);
  if (page != nullptr) lv_obj_scroll_by(page, 0, -dy, LV_ANIM_OFF);
}

std::vector<Shot> shots() {
  std::vector<Shot> v;
  auto add = [&v](const char* name, std::function<Data()> data,
                  std::function<void(GuiRig&, Data&)> act = nullptr) {
    v.push_back(Shot{name, std::move(data), std::move(act)});
  };

  add("01_connect_progress", [] {
    Data s = base();
    for (auto& st : s.d.connection.steps) st = ui::StepState::Pending;
    s.d.connection.step(ConnStep::Wifi) = ui::StepState::Ok;
    s.d.connection.step(ConnStep::Server) = ui::StepState::Active;
    return s;
  }, [](GuiRig& r, Data& s) { r.gui->showConnection(s.bind()); });
  add("02_connect_key_rejected", [] {
    Data s = base();
    s.d.connection.step(ConnStep::ApiKey) = ui::StepState::Failed;
    s.d.connection.step(ConnStep::Data) = ui::StepState::Pending;
    s.d.connection.error = ConnError::KeyRejected;
    return s;
  }, [](GuiRig& r, Data& s) { r.gui->showConnection(s.bind()); });
  add("03_overview", [] { return base(); });
  add("03b_overview_battery", [] {
    Data s = base();
    s.d.battery = onBattery(76);
    return s;
  });
  add("03c_overview_battery_charging", [] {
    Data s = base();
    s.d.battery = onBattery(43);
    s.d.battery.charging = true;
    s.d.battery.external = true;
    s.d.battery.rateDeciPctPerHour = 182;
    return s;
  });
  add("03d_overview_battery_low", [] {
    Data s = base();
    s.d.battery = onBattery(8);
    return s;
  });
  add("04_overview_four_alert", [] {
    Data s = base();
    s.poll.printers[2] = statusFrom(kFailed, 3, "X1C Keller");
    s.poll.printers[3] = statusFrom(kOffline, 4, "A1 mini");
    s.poll.printerCount = 4;
    sampleAlerts(s, false);
    return s;
  });
  add("05_overview_stale", [] {
    Data s = base();
    s.poll.printers[0] = statusFrom(kNearFinish, 1, "Plastik-Pepi");
    s.poll.printers[1] = statusFrom(kFinish, 2, "Bambi");
    s.d.lastSuccessEpoch = kNow - 47 * 60;
    s.poll.epoch = s.d.lastSuccessEpoch;
    s.d.lastAttemptEpoch = kNow - 60;
    s.d.lastOutcome = PollOutcome::Unreachable;
    return s;
  });
  add("06_overview_no_data", [] {
    Data s = base();
    s.hasPoll = s.hasQueue = s.hasHistory = s.hasAms = false;
    s.d.lastSuccessEpoch = 0;
    return s;
  });
  add("07_printer_running", [] { return base(); },
      [](GuiRig& r, Data&) { r.gui->openPrinter(0); });
  add("07b_printer_running_scrolled", [] { return base(); }, [](GuiRig& r, Data&) {
    r.gui->openPrinter(0);
    r.advance(400);
    scrollPage(r, r.panel.h_ / 2 + 40);
  });
  add("08_printer_pause", [] { return base(); }, [](GuiRig& r, Data&) { r.gui->openPrinter(1); });
  add("09_printer_hms", [] {
    Data s = base();
    s.poll.printers[0] = statusFrom(kManyHms, 1, "Plastik-Pepi");
    s.hasAms = false;
    return s;
  }, [](GuiRig& r, Data&) {
    r.gui->openPrinter(0);
    r.advance(400);
    scrollPage(r, r.panel.h_ / 2);
  });
  add("10_printer_finish", [] {
    Data s = base();
    s.poll.printers[0] = statusFrom(kFinish, 1, "Plastik-Pepi");
    s.poll.printers[0].doorOpen = true;
    return s;
  }, [](GuiRig& r, Data&) { r.gui->openPrinter(0); });
  add("11_printer_offline", [] {
    Data s = base();
    s.poll.printers[0] = statusFrom(kOffline, 1, "Plastik-Pepi");
    return s;
  }, [](GuiRig& r, Data&) { r.gui->openPrinter(0); });
  add("12_queue", [] { return base(); }, [](GuiRig& r, Data&) { tab(r, Tab::Queue); });
  add("13_queue_empty", [] {
    Data s = base();
    s.queue = QueueSnapshot{};
    return s;
  }, [](GuiRig& r, Data&) { tab(r, Tab::Queue); });
  add("14_today", [] {
    Data s = base();
    int64_t evening = 0;
    parseIso8601("2026-12-15T21:00:00Z", evening);
    s.d.now = evening;
    s.d.lastSuccessEpoch = s.d.lastAttemptEpoch = s.poll.epoch = evening - 90;
    return s;
  }, [](GuiRig& r, Data&) { tab(r, Tab::Today); });
  add("15_today_empty", [] {
    Data s = base();
    s.history = HistorySnapshot{};
    return s;
  }, [](GuiRig& r, Data&) { tab(r, Tab::Today); });
  add("16_alert_failed", [] {
    Data s = base();
    s.alerts.push(event(AlertKind::PrintFailed, 1, "Plastik-Pepi", "Print was cancelled by HMS",
                        kNow - 60));
    return s;
  }, [](GuiRig& r, Data& s) { r.gui->showAlerts(s.bind()); });
  add("17_alert_finished_more", [] {
    Data s = base();
    sampleAlerts(s, false);
    s.alerts.push(event(AlertKind::PrintFinished, 2, "Bambi", "Kabelclip_x20", kNow - 30));
    return s;
  }, [](GuiRig& r, Data& s) { r.gui->showAlerts(s.bind()); });
  add("18_settings", [] {
    Data s = base();
    sampleAlerts(s, false);
    return s;
  }, [](GuiRig& r, Data&) {
    r.gui->setConfig(&shotConfig(true).port);
    tab(r, Tab::Settings);
  });
  add("19_settings_display", [] { return base(); },
      [](GuiRig& r, Data&) { r.gui->openSubPage(Gui::SubPage::Display); });
  add("20_settings_startpage_dropdown", [] { return base(); }, [](GuiRig& r, Data&) {
    r.gui->openSubPage(Gui::SubPage::Display);
    lv_obj_t* dd = r.controlOf("Startseite", &lv_dropdown_class);
    TEST_ASSERT_NOT_NULL(dd);
    lv_dropdown_open(dd);
  });
  add("21_settings_alerts", [] { return base(); },
      [](GuiRig& r, Data&) { r.gui->openSubPage(Gui::SubPage::Alerts); });
  add("21b_settings_alerts_speaker", [] {
    Data s = base();
    s.settings.toneOutput = ToneOutput::Speaker;
    return s;
  }, [](GuiRig& r, Data&) { r.gui->openSubPage(Gui::SubPage::Alerts); });
  add("22_settings_quiet_picker", [] { return base(); }, [](GuiRig& r, Data&) {
    r.gui->openSubPage(Gui::SubPage::Quiet);
    r.gui->openTimePicker(SettingId::QuietStart);
  });
  add("23_settings_refresh", [] { return base(); },
      [](GuiRig& r, Data&) { r.gui->openSubPage(Gui::SubPage::Refresh); });
  add("24_settings_alert_log", [] {
    Data s = base();
    sampleAlerts(s, true);
    s.alerts.push(event(AlertKind::HmsError, 1, "Plastik-Pepi",
                        "Filament ran out. Please load new filament.", kNow - 120));
    return s;
  }, [](GuiRig& r, Data&) { r.gui->openSubPage(Gui::SubPage::Log); });
  add("25_update_available", [] {
    Data s = base();
    s.d.ota.configured = true;
    s.d.ota.phase = ui::OtaPhase::Available;
    copyString(s.d.ota.version, "0.4.0");
    s.d.ota.size = 1210 * 1024;
    return s;
  }, [](GuiRig& r, Data&) { r.gui->openSubPage(Gui::SubPage::Update); });
  add("26_update_downloading", [] {
    Data s = base();
    s.d.ota.configured = true;
    s.d.ota.phase = ui::OtaPhase::Downloading;
    copyString(s.d.ota.version, "0.4.0");
    s.d.ota.percent = 42;
    return s;
  }, [](GuiRig& r, Data&) { r.gui->openSubPage(Gui::SubPage::Update); });
  add("27_info", [] { return base(); },
      [](GuiRig& r, Data&) { r.gui->openSubPage(Gui::SubPage::Info); });
  add("27b_info_battery", [] {
    Data s = base();
    s.d.battery = onBattery(76);
    s.d.battery.minutesLeft = 2 * 24 * 60 + 5 * 60;
    return s;
  }, [](GuiRig& r, Data&) { r.gui->openSubPage(Gui::SubPage::Info); });
  add("28_factory_reset", [] { return base(); }, [](GuiRig& r, Data&) {
    tab(r, Tab::Settings);
    r.gui->openConfirmReset();
  });
  add("29_touch_calibration", [] { return base(); },
      [](GuiRig& r, Data&) { r.gui->openCalibration(); });
  add("30_camera_loading", [] { return base(); }, [](GuiRig& r, Data&) {
    r.gui->openPrinter(0);
    r.gui->openCamera();
  });
  add("31_camera_snapshot", [] { return base(); }, [](GuiRig& r, Data&) {
    r.gui->openPrinter(0);
    r.gui->openCamera();
    r.render();
    std::string jpeg = loadFixture("camera/grid_1280x720.jpg");
    CameraImage img(r.panel, r.gui->cameraViewport());
    MemorySource src(jpeg.data(), jpeg.size());
    TEST_ASSERT_EQUAL(ParseResult::Ok, img.consume(src));
    CameraInfo shown;
    shown.state = CameraState::Shown;
    r.gui->showCameraResult(shown);
  });
  add("32_camera_error", [] { return base(); }, [](GuiRig& r, Data&) {
    r.gui->openPrinter(0);
    r.gui->openCamera();
    CameraInfo c;
    c.state = CameraState::NoCamera;
    r.gui->showCameraResult(c);
  });
  // --- Device config: setup wizard, keyboard, settings pages ---
  add("40_setup_wifi_scan", [] { return base(); }, [](GuiRig& r, Data&) {
    ConfigFixture& fx = shotConfig(false);
    r.gui->setConfig(&fx.port);
    fx.scan();
    r.gui->tick(r.gui->data());
  });
  add("41_setup_password_hidden", [] { return base(); }, [](GuiRig& r, Data&) {
    ConfigFixture& fx = shotConfig(false);
    r.gui->setConfig(&fx.port);
    fx.scan();
    r.gui->tick(r.gui->data());
    r.gui->pickNetwork(0);
    typeText(r.gui->entry(), "Geheim-123");
  });
  add("42_setup_password_shown", [] { return base(); }, [](GuiRig& r, Data&) {
    ConfigFixture& fx = shotConfig(false);
    r.gui->setConfig(&fx.port);
    fx.scan();
    r.gui->tick(r.gui->data());
    r.gui->pickNetwork(0);
    typeText(r.gui->entry(), "Geheim-123");
    r.gui->entry().setRevealed(true);
  });
  add("43_setup_server", [] { return base(); }, [](GuiRig& r, Data&) {
    ConfigFixture& fx = shotConfig(false);
    fx.service.set("wifi.ssid", "Werkstatt");
    fx.service.set("bambuddy.url", "http://192.168.1.10:8000");
    r.gui->setConfig(&fx.port);
    r.gui->openSetup(Gui::SetupStep::Server);
  });
  add("44_setup_api_key", [] { return base(); }, [](GuiRig& r, Data&) {
    ConfigFixture& fx = shotConfig(false);
    fx.service.set("wifi.ssid", "Werkstatt");
    fx.service.set("bambuddy.url", "http://192.168.1.10:8000");
    fx.service.set("bambuddy.api_key", "bb_abcdefghijklmnop9876");
    r.gui->setConfig(&fx.port);
    r.gui->openSetup(Gui::SetupStep::ApiKey);
  });
  add("45_setup_test_running", [] { return base(); }, [](GuiRig& r, Data& s) {
    ConfigFixture& fx = shotConfig(false);
    fx.service.set("wifi.ssid", "Werkstatt");
    r.gui->setConfig(&fx.port);
    r.gui->openSetup(Gui::SetupStep::Test);
    r.gui->takeAction();
    for (auto& st : s.d.connection.steps) st = ui::StepState::Pending;
    s.d.connection.step(ConnStep::Wifi) = ui::StepState::Ok;
    s.d.connection.step(ConnStep::Server) = ui::StepState::Active;
    r.gui->showConnection(s.bind());
  });
  add("46_setup_test_ok", [] { return base(); }, [](GuiRig& r, Data& s) {
    ConfigFixture& fx = shotConfig(false);
    fx.service.set("wifi.ssid", "Werkstatt");
    r.gui->setConfig(&fx.port);
    r.gui->openSetup(Gui::SetupStep::Test);
    r.gui->takeAction();
    r.gui->update(s.bind());
  });
  add("47_setup_test_key_rejected", [] { return base(); }, [](GuiRig& r, Data& s) {
    ConfigFixture& fx = shotConfig(false);
    fx.service.set("wifi.ssid", "Werkstatt");
    r.gui->setConfig(&fx.port);
    r.gui->openSetup(Gui::SetupStep::Test);
    r.gui->takeAction();
    s.d.connection.step(ConnStep::ApiKey) = ui::StepState::Failed;
    s.d.connection.step(ConnStep::Data) = ui::StepState::Pending;
    s.d.connection.error = ConnError::KeyRejected;
    s.d.connection.httpStatus = 401;
    r.gui->update(s.bind());
  });
  add("48_keyboard_letters", [] { return base(); }, [](GuiRig& r, Data&) {
    r.gui->setConfig(&shotConfig(true).port);
    r.gui->openSubPage(Gui::SubPage::Server);
    r.gui->editField(Gui::Field::ServerUrl);
    lv_textarea_set_text(r.gui->entry().field(), "http://bambuddy.local");
  });
  add("49_keyboard_shift", [] { return base(); }, [](GuiRig& r, Data&) {
    r.gui->setConfig(&shotConfig(true).port);
    r.gui->openSubPage(Gui::SubPage::Network);
    r.gui->editField(Gui::Field::Ssid);
    typeText(r.gui->entry(), "Wohnzimmer");
    const KeyboardModel& k = r.gui->entry().model();
    for (uint16_t i = 0; i < k.buttonCount(); ++i) {
      if (strcmp(k.label(i), icon::kShift) == 0) r.gui->entry().onKey(i);
    }
  });
  add("50_keyboard_symbols", [] { return base(); }, [](GuiRig& r, Data&) {
    r.gui->setConfig(&shotConfig(true).port);
    r.gui->openSubPage(Gui::SubPage::Network);
    r.gui->editPassword();
    r.gui->entry().setRevealed(true);
    lv_textarea_set_text(r.gui->entry().field(), "");
    typeText(r.gui->entry(), "S3cret#");
  });
  add("51_keyboard_error", [] { return base(); }, [](GuiRig& r, Data&) {
    r.gui->setConfig(&shotConfig(true).port);
    r.gui->openSubPage(Gui::SubPage::Network);
    r.gui->editPassword();
    lv_textarea_set_text(r.gui->entry().field(), "kurz");
    r.gui->entryDone(true, "kurz");
  });
  add("52_settings_network", [] { return base(); }, [](GuiRig& r, Data&) {
    r.gui->setConfig(&shotConfig(true).port);
    r.gui->openSubPage(Gui::SubPage::Network);
  });
  add("52b_settings_network_scrolled", [] { return base(); }, [](GuiRig& r, Data&) {
    ConfigFixture& fx = shotConfig(true);
    fx.service.set("time.zone", "America/New_York");
    fx.service.set("time.utc_offset", "-300");
    fx.service.set("time.eu_dst", "off");
    r.gui->setConfig(&fx.port);
    r.gui->openSubPage(Gui::SubPage::Network);
    r.advance(400);
    lv_obj_scroll_to_view_recursive(r.find("Zeitserver (NTP)"), LV_ANIM_OFF);
  });
  add("53_settings_wifi_pick", [] { return base(); }, [](GuiRig& r, Data&) {
    ConfigFixture& fx = shotConfig(true);
    r.gui->setConfig(&fx.port);
    r.gui->openSubPage(Gui::SubPage::WifiPick);
    fx.scan();
    r.gui->tick(r.gui->data());
  });
  add("54_settings_bambuddy_test", [] { return base(); }, [](GuiRig& r, Data& s) {
    r.gui->setConfig(&shotConfig(true).port);
    r.gui->openSubPage(Gui::SubPage::Server);
    r.gui->testConnection();
    r.gui->takeAction();
    s.d.connection.step(ConnStep::Server) = ui::StepState::Failed;
    s.d.connection.step(ConnStep::ApiKey) = ui::StepState::Pending;
    s.d.connection.step(ConnStep::Data) = ui::StepState::Pending;
    s.d.connection.error = ConnError::ServerUnreachable;
    r.gui->update(s.bind());
  });
  add("55_phone_setup", [] { return base(); }, [](GuiRig& r, Data&) {
    ConfigFixture& fx = shotConfig(false);
    fx.service.set("wifi.ssid", "Werkstatt");
    fx.random.values = {482913};
    r.gui->setConfig(&fx.port);
    r.gui->openSetup(Gui::SetupStep::ApiKey);
    r.gui->openPhone();
    r.gui->takeAction();
    fx.phone.start();
    r.gui->tick(r.gui->data());
  });
  add("56_phone_setup_no_wifi", [] { return base(); }, [](GuiRig& r, Data&) {
    ConfigFixture& fx = shotConfig(false);
    fx.service.set("wifi.ssid", "Werkstatt");
    fx.wifi.connected = false;
    r.gui->setConfig(&fx.port);
    r.gui->openSetup(Gui::SetupStep::Server);
    r.gui->openPhone();
    r.gui->takeAction();
    fx.phone.start();
    r.gui->tick(r.gui->data());
    fx.wifi.connected = true;
  });
  return v;
}

void makeDir(const std::string& p) { mkdir(p.c_str(), 0755); }

}  // namespace

// --- Formatting -----------------------------------------------------------------------------

void test_fmt_never_cuts_utf8() {
  char buf[6];
  fmt(buf, sizeof buf, "%s", "abcdä");  // 'ä' needs 2 bytes, only 1 left
  TEST_ASSERT_EQUAL_STRING("abcd", buf);
  fmt(buf, sizeof buf, "%s", "abä");
  TEST_ASSERT_EQUAL_STRING("abä", buf);
}

void test_freshness_text() {
  Data s = base();
  UiData& d = s.bind();
  char buf[48];
  bool warn = true;
  freshnessText(d, buf, sizeof buf, warn);
  TEST_ASSERT_EQUAL_STRING("aktualisiert 14:48", buf);
  TEST_ASSERT_FALSE(warn);
  d.lastSuccessEpoch = kNow - 47 * 60;
  freshnessText(d, buf, sizeof buf, warn);
  TEST_ASSERT_EQUAL_STRING("veraltet · Stand 14:02", buf);
  TEST_ASSERT_TRUE(warn);
  d.now = 0;
  freshnessText(d, buf, sizeof buf, warn);
  TEST_ASSERT_EQUAL_STRING("Uhrzeit unbekannt", buf);
  TEST_ASSERT_TRUE(warn);
  d.poll = nullptr;
  freshnessText(d, buf, sizeof buf, warn);
  TEST_ASSERT_EQUAL_STRING("Noch keine Daten", buf);
}

void test_battery_texts() {
  ui::BatteryInfo b;
  b.present = true;
  b.percent = 76;
  char buf[48];
  batteryStatusText(b, buf, sizeof buf);
  TEST_ASSERT_EQUAL_STRING("\xEF\x89\x80 76 %", buf);  // battery-full
  TEST_ASSERT_EQUAL(Tone::Neutral, batteryTone(b));
  TEST_ASSERT_EQUAL_STRING("Akkubetrieb", batteryStateLabel(b));
  b.percent = 20;
  TEST_ASSERT_EQUAL(Tone::Warn, batteryTone(b));
  TEST_ASSERT_EQUAL_STRING(icon::kBatteryLow, batteryIcon(b.percent));
  b.percent = 10;
  TEST_ASSERT_EQUAL(Tone::Error, batteryTone(b));
  TEST_ASSERT_EQUAL_STRING(icon::kBatteryEmpty, batteryIcon(b.percent));
  TEST_ASSERT_EQUAL_STRING(icon::kBatteryHalf, batteryIcon(40));
  TEST_ASSERT_EQUAL_STRING(icon::kBatteryFull, batteryIcon(75));

  b.minutesLeft = -1;
  batteryLeftText(b, buf, sizeof buf);
  TEST_ASSERT_EQUAL_STRING("–", buf);
  b.minutesLeft = 3 * 60 + 20;
  batteryLeftText(b, buf, sizeof buf);
  TEST_ASSERT_EQUAL_STRING("ca. 3 h 20 min", buf);
  b.minutesLeft = 2 * 24 * 60 + 5 * 60;
  batteryLeftText(b, buf, sizeof buf);
  TEST_ASSERT_EQUAL_STRING("ca. 2 T 5 h", buf);
  b.minutesLeft = 60 * 24 * 60;  // beyond 49.7 days in ms
  batteryLeftText(b, buf, sizeof buf);
  TEST_ASSERT_EQUAL_STRING("ca. 60 T 0 h", buf);

  b.charging = true;
  b.external = true;
  batteryStatusText(b, buf, sizeof buf);
  TEST_ASSERT_EQUAL_STRING("\xEF\x83\xA7 \xEF\x89\x84 10 %", buf);  // bolt, empty
  TEST_ASSERT_EQUAL(Tone::Ok, batteryTone(b));
  TEST_ASSERT_EQUAL_STRING("lädt", batteryStateLabel(b));
  batteryLeftText(b, buf, sizeof buf);
  TEST_ASSERT_EQUAL_STRING("– (lädt)", buf);
  b.charging = false;
  batteryStatusText(b, buf, sizeof buf);
  TEST_ASSERT_EQUAL_STRING("\xEF\x87\xA6 \xEF\x89\x84 10 %", buf);  // plug
  TEST_ASSERT_EQUAL(Tone::Neutral, batteryTone(b));
  TEST_ASSERT_EQUAL_STRING("Netzbetrieb", batteryStateLabel(b));
  batteryLeftText(b, buf, sizeof buf);
  TEST_ASSERT_EQUAL_STRING("– (Netz)", buf);

  batteryRateText(125, buf, sizeof buf);
  TEST_ASSERT_EQUAL_STRING("+12,5 %/h", buf);
  batteryRateText(-31, buf, sizeof buf);
  TEST_ASSERT_EQUAL_STRING("-3,1 %/h", buf);
  batteryRateText(0, buf, sizeof buf);
  TEST_ASSERT_EQUAL_STRING("0,0 %/h", buf);
}

void test_status_bar_battery_follows_data() {
  GuiRig r(800, 480);
  Data s = base();
  r.gui->update(s.bind());
  r.advance(100);
  TEST_ASSERT_NULL(r.find("76 %"));
  s.d.battery = onBattery(76);
  r.gui->tick(s.bind());  // no update(): the bar follows within the minute
  r.advance(100);
  TEST_ASSERT_NOT_NULL(r.find("\xEF\x89\x80 76 %"));
  s.d.battery.charging = true;
  r.gui->tick(s.bind());
  r.advance(100);
  TEST_ASSERT_NOT_NULL(r.find("\xEF\x83\xA7 \xEF\x89\x80 76 %"));
}

void test_times_and_temperatures() {
  Data s = base();
  UiData& d = s.bind();
  PrinterStatus p = s.poll.printers[0];
  p.state = PrintState::Running;
  p.remainingMin = 83;
  char buf[48];
  remainingText(p, buf, sizeof buf);
  TEST_ASSERT_EQUAL_STRING("noch 1 h 23 min", buf);
  etaText(d, p, kPollAt, buf, sizeof buf);
  TEST_ASSERT_EQUAL_STRING("fertig 16:11", buf);
  p.state = PrintState::Pause;
  etaText(d, p, kPollAt, buf, sizeof buf);
  TEST_ASSERT_EQUAL_STRING("pausiert", buf);
  p.state = PrintState::Idle;
  remainingText(p, buf, sizeof buf);
  TEST_ASSERT_EQUAL_STRING("", buf);
  formatTemp(214.6f, 220, buf, sizeof buf);
  TEST_ASSERT_EQUAL_STRING("215 / 220°", buf);
  formatTemp(23.2f, 0, buf, sizeof buf);
  TEST_ASSERT_EQUAL_STRING("23°", buf);
  formatPercent(-1, buf, sizeof buf);
  TEST_ASSERT_EQUAL_STRING("– %", buf);
  formatPercent(99.6f, buf, sizeof buf);
  TEST_ASSERT_EQUAL_STRING("100 %", buf);
  uptimeText(3 * 3600 * 1000u + 7 * 60000u, buf, sizeof buf);
  TEST_ASSERT_EQUAL_STRING("3 h 07 min", buf);
  minuteText(22 * 60 + 30, buf, sizeof buf);
  TEST_ASSERT_EQUAL_STRING("22:30", buf);
}

// --- Interaction --------------------------------------------------------------------------------

void test_rail_switches_tabs() {
  for (const Size& sz : kSizes) {
    GuiRig r(sz.w, sz.h, capsFor(sz));
    Data s = base();
    r.gui->update(s.bind());
    r.render();
    TEST_ASSERT_EQUAL(Tab::Overview, r.gui->nav().tab);
    lv_obj_t* settingsIcon = r.find(icon::kSettings);
    r.tapObj(settingsIcon);
    TEST_ASSERT_EQUAL(Tab::Settings, r.gui->nav().tab);
    r.tapObj(r.find(icon::kQueue));
    TEST_ASSERT_EQUAL(Tab::Queue, r.gui->nav().tab);
  }
}

void test_swipe_changes_tab() {
  for (const Size& sz : kSizes) {
    GuiRig r(sz.w, sz.h, capsFor(sz));
    Data s = base();
    r.gui->update(s.bind());
    r.render();
    const int y = sz.h / 2;
    const int left = r.gui->m().railWidth + 30;  // inside the page, not on the rail
    r.drag(sz.w - 30, y, left, y);  // swipe left: next page
    TEST_ASSERT_EQUAL(Tab::Printer, r.gui->nav().tab);
    r.drag(left, y, sz.w - 30, y);  // swipe right: back
    TEST_ASSERT_EQUAL(Tab::Overview, r.gui->nav().tab);
    TEST_ASSERT_EQUAL(Action::None, r.gui->takeAction());
  }
}

void test_card_opens_printer_page() {
  for (const Size& sz : kSizes) {
    GuiRig r(sz.w, sz.h, capsFor(sz));
    Data s = base();
    r.gui->update(s.bind());
    r.render();
    r.tapText("Bambi");
    TEST_ASSERT_EQUAL(Tab::Printer, r.gui->nav().tab);
    TEST_ASSERT_EQUAL_UINT8(1, r.gui->nav().printer);
    r.advance(500);
    r.render();
    TEST_ASSERT_NOT_NULL(r.find("Kamerabild"));
  }
}

void test_refresh_button_and_camera() {
  GuiRig r(800, 480);
  Data s = base();
  r.gui->update(s.bind());
  r.render();
  r.tapObj(r.find(icon::kRefresh));
  TEST_ASSERT_EQUAL(Action::Refresh, r.gui->takeAction());
  r.gui->openPrinter(0);
  r.advance(500);
  r.gui->openCamera();
  TEST_ASSERT_TRUE(r.gui->cameraShown());
  TEST_ASSERT_EQUAL(Action::Camera, r.gui->takeAction());
  TEST_ASSERT_EQUAL_INT32(1, r.gui->cameraPrinterId());
  r.render();
  r.tap(160, 120);  // any tap closes the image
  TEST_ASSERT_FALSE(r.gui->cameraShown());
}

void test_switch_edits_setting() {
  for (const Size& sz : kSizes) {
    GuiRig r(sz.w, sz.h, capsFor(sz));
    Data s = base();
    r.gui->update(s.bind());
    r.gui->selectTab(Tab::Settings, false);
    r.advance(40);  // the page is built by the deferred refresh
    r.render();
    r.tapText("Anzeige");
    r.render();
    lv_obj_t* sw = r.controlOf("Display drehen", &lv_switch_class);
    TEST_ASSERT_NOT_NULL(sw);
    r.tapObj(sw);
    TEST_ASSERT_EQUAL(Action::EditSetting, r.gui->takeAction());
    TEST_ASSERT_EQUAL(SettingId::Flip, r.gui->settingEdit().id);
    TEST_ASSERT_EQUAL_INT32(1, r.gui->settingEdit().value);
    // The app applies it and redraws: the switch follows the settings.
    s.settings.flipped = true;
    r.gui->update(s.bind());
    TEST_ASSERT_TRUE(lv_obj_has_state(sw, LV_STATE_CHECKED));
    // Back with the arrow.
    r.tapObj(r.find(icon::kLeft));
    TEST_ASSERT_NOT_NULL(r.find("Werkseinstellungen"));
  }
}

void test_dropdown_and_time_picker_edit_values() {
  GuiRig r(800, 480);
  Data s = base();
  r.gui->update(s.bind());
  r.gui->openSubPage(Gui::SubPage::Refresh);
  r.render();
  lv_obj_t* dd = r.controlOf("Abfrage", &lv_dropdown_class);
  TEST_ASSERT_NOT_NULL(dd);
  lv_dropdown_set_selected(dd, 3);
  lv_obj_send_event(dd, LV_EVENT_VALUE_CHANGED, nullptr);
  TEST_ASSERT_EQUAL(Action::EditSetting, r.gui->takeAction());
  TEST_ASSERT_EQUAL(SettingId::PollInterval, r.gui->settingEdit().id);
  TEST_ASSERT_EQUAL_INT32(30, r.gui->settingEdit().value);

  r.gui->openSubPage(Gui::SubPage::Quiet);
  r.render();
  r.tapText("Beginn");
  lv_obj_t* roller = GuiRig::findType(lv_layer_top(), &lv_roller_class);
  TEST_ASSERT_NOT_NULL(roller);
  lv_roller_set_selected(roller, 45, LV_ANIM_OFF);  // 22:30
  r.tapText("OK");
  TEST_ASSERT_EQUAL(Action::EditSetting, r.gui->takeAction());
  TEST_ASSERT_EQUAL(SettingId::QuietStart, r.gui->settingEdit().id);
  TEST_ASSERT_EQUAL_INT32(22 * 60 + 30, r.gui->settingEdit().value);
  TEST_ASSERT_NULL(GuiRig::findType(lv_layer_top(), &lv_roller_class));
}

void test_alert_modal_acknowledges_and_opens_printer() {
  for (const Size& sz : kSizes) {
    GuiRig r(sz.w, sz.h, capsFor(sz));
    Data s = base();
    s.alerts.push(event(AlertKind::PrintPaused, 2, "Bambi", "Filament runout", kNow - 60));
    r.gui->update(s.bind());
    r.gui->showAlerts(s.bind());
    r.render();
    TEST_ASSERT_TRUE(r.gui->alertShown());
    // Taps next to the card do nothing (the backdrop swallows them).
    r.tap(3, 3);
    TEST_ASSERT_EQUAL(Action::None, r.gui->takeAction());
    TEST_ASSERT_TRUE(r.gui->alertShown());
    r.tapText("OK");
    TEST_ASSERT_EQUAL(Action::Acknowledge, r.gui->takeAction());
    TEST_ASSERT_FALSE(r.gui->alertShown());
    TEST_ASSERT_EQUAL(Tab::Printer, r.gui->nav().tab);
    TEST_ASSERT_EQUAL_UINT8(1, r.gui->nav().printer);
  }
}

void test_connection_retry_and_continue() {
  GuiRig r(800, 480);
  Data s = base();
  s.d.connection.step(ConnStep::Server) = ui::StepState::Failed;
  s.d.connection.error = ConnError::ServerUnreachable;
  r.gui->showConnection(s.bind());
  r.render();
  TEST_ASSERT_TRUE(r.gui->connectionShown());
  TEST_ASSERT_NOT_NULL(r.find("Server nicht erreichbar"));
  r.tapText("Erneut");
  TEST_ASSERT_EQUAL(Action::Retry, r.gui->takeAction());
  r.tapText("Weiter");
  TEST_ASSERT_FALSE(r.gui->connectionShown());
}

void test_calibration_from_four_taps() {
  GuiRig r(800, 480);
  Data s = base();
  r.gui->update(s.bind());
  r.gui->openCalibration();
  TEST_ASSERT_TRUE(r.gui->calibrating());
  // A panel whose raw axes are inverted: raw = 4000 - 4 (x) / 6 (y) * pixel.
  for (uint8_t i = 0; i < 4; ++i) {
    const TouchPoint t = calibrationTarget(i, 800, 480, 40);
    TouchSample down;
    down.pressed = true;
    down.point = t;
    down.rawX = static_cast<int16_t>(4000 - 4 * t.x);
    down.rawY = static_cast<int16_t>(4000 - 6 * t.y);
    r.gui->touchSample(down);
    r.gui->touchSample(TouchSample{});
  }
  TEST_ASSERT_FALSE(r.gui->calibrating());
  TEST_ASSERT_EQUAL(Action::SaveCalibration, r.gui->takeAction());
  const TouchCalibration& c = r.gui->calibration();
  TEST_ASSERT_FALSE(c.swapXY);
  TEST_ASSERT_INT16_WITHIN(3, 4000, c.rawXLeft);
  TEST_ASSERT_INT16_WITHIN(3, 4000 - 4 * 799, c.rawXRight);
  TEST_ASSERT_INT16_WITHIN(3, 4000 - 6 * 479, c.rawYBottom);
}

void test_calibration_flipped_retry_and_cancel() {
  GuiRig r(800, 480);
  Data s = base();
  s.settings.flipped = true;
  r.gui->update(s.bind());
  r.gui->openCalibration();
  // Flipped: target i is drawn mirrored; the raw readings are physical and
  // belong to the unflipped target. A panel with raw = 200 + 4 * pixel.
  auto tapTarget = [&](uint8_t i, int16_t offRawX) {
    const TouchPoint t = calibrationTarget(i, 800, 480, 40);
    TouchSample down;
    down.pressed = true;
    down.point = TouchPoint{static_cast<int16_t>(799 - t.x), static_cast<int16_t>(479 - t.y)};
    down.rawX = static_cast<int16_t>(200 + 4 * t.x + offRawX);
    down.rawY = static_cast<int16_t>(300 + 6 * t.y);
    r.gui->touchSample(down);
    r.gui->touchSample(TouchSample{});
  };
  // A sloppy set (last tap far off): rejected, starts over.
  for (uint8_t i = 0; i < 4; ++i) tapTarget(i, i == 3 ? 2000 : 0);
  TEST_ASSERT_TRUE(r.gui->calibrating());
  TEST_ASSERT_EQUAL(Action::None, r.gui->takeAction());
  TEST_ASSERT_NOT_NULL(GuiRig::findText(lv_screen_active(),
      "Ungenau – bitte noch einmal.\nTippe genau auf die Mitte des Kreuzes (1/4)."));
  for (uint8_t i = 0; i < 4; ++i) tapTarget(i, 0);
  TEST_ASSERT_FALSE(r.gui->calibrating());
  TEST_ASSERT_EQUAL(Action::SaveCalibration, r.gui->takeAction());
  TEST_ASSERT_INT16_WITHIN(3, 200, r.gui->calibration().rawXLeft);
  TEST_ASSERT_INT16_WITHIN(3, 200 + 4 * 799, r.gui->calibration().rawXRight);
  // Cancel leaves without saving.
  r.gui->openCalibration();
  r.render();
  r.tapText("Abbrechen");
  TEST_ASSERT_FALSE(r.gui->calibrating());
  TEST_ASSERT_EQUAL(Action::None, r.gui->takeAction());
}

void test_alert_ends_calibration() {
  GuiRig r(800, 480);
  Data s = base();
  r.gui->update(s.bind());
  r.gui->openCalibration();
  TouchSample down;
  down.pressed = true;
  down.rawX = 300;
  down.rawY = 300;
  r.gui->touchSample(down);
  r.gui->touchSample(TouchSample{});  // one crosshair done
  s.alerts.push(event(AlertKind::PrintFailed, 1, "Plastik-Pepi", "x", kNow - 5));
  r.gui->update(s.bind());
  r.gui->showAlerts(s.bind());
  TEST_ASSERT_FALSE(r.gui->calibrating());
  TEST_ASSERT_TRUE(r.gui->alertShown());
  // Taps on the modal are no crosshair taps.
  for (int i = 0; i < 4; ++i) {
    r.gui->touchSample(down);
    r.gui->touchSample(TouchSample{});
  }
  TEST_ASSERT_EQUAL(Action::None, r.gui->takeAction());
}

void test_edit_queue_coalesces_and_is_bounded() {
  GuiRig r(800, 480);
  Data s = base();
  r.gui->update(s.bind());
  r.gui->editSetting(SettingId::Brightness, 40);
  r.gui->editSetting(SettingId::Flip, 1);
  r.gui->editSetting(SettingId::Brightness, 70);  // replaces the queued 40
  TEST_ASSERT_EQUAL(Action::EditSetting, r.gui->takeAction());
  TEST_ASSERT_EQUAL(SettingId::Brightness, r.gui->settingEdit().id);
  TEST_ASSERT_EQUAL_INT32(70, r.gui->settingEdit().value);
  TEST_ASSERT_EQUAL(Action::EditSetting, r.gui->takeAction());
  TEST_ASSERT_EQUAL(SettingId::Flip, r.gui->settingEdit().id);
  TEST_ASSERT_EQUAL(Action::None, r.gui->takeAction());
  // A burst beyond the queue keeps the oldest requests.
  for (int i = 0; i < 10; ++i) r.gui->push(Action::Refresh);
  r.gui->editSetting(SettingId::Beep, 0);
  int n = 0;
  for (Action a = r.gui->takeAction(); a != Action::None; a = r.gui->takeAction()) {
    TEST_ASSERT_EQUAL(Action::Refresh, a);
    ++n;
  }
  TEST_ASSERT_TRUE(n >= 4 && n <= 8);
}

void test_rebuild_waits_for_the_finger() {
  GuiRig r(800, 480);
  Data s = base();
  r.gui->update(s.bind());
  r.render();
  TEST_ASSERT_NOT_NULL(r.find("Bambi"));
  r.gui->setPointerDown(true);
  copyString(s.poll.printers[1].name, "Bambino");
  r.gui->update(s.bind());
  TEST_ASSERT_NOT_NULL(r.find("Bambi"));  // not pulled from under the finger
  TEST_ASSERT_NULL(r.find("Bambino"));
  r.gui->setPointerDown(false);
  r.gui->tick(s.bind());
  TEST_ASSERT_NOT_NULL(r.find("Bambino"));
}

void test_hidden_pages_follow_when_shown() {
  GuiRig r(800, 480);
  Data s = base();
  r.gui->update(s.bind());
  r.render();
  // Heute is two pages away from Übersicht: rebuilt only when it comes close.
  s.history.count = 0;
  s.history.total = 0;
  r.gui->update(s.bind());
  r.gui->selectTab(Tab::Today, false);
  r.advance(100);
  TEST_ASSERT_NOT_NULL(r.find("Heute noch nichts gedruckt"));
}

void test_hidden_main_caught_up() {
  GuiRig r(800, 480);
  Data s = base();
  r.gui->update(s.bind());
  r.advance(40);
  // New data while the connection screen is up: the main pages are not
  // rebuilt under it, but are current in the very frame it closes.
  ui::ConnectionInfo& c = s.d.connection;
  c.step(ConnStep::Server) = ui::StepState::Failed;
  r.gui->showConnection(s.bind());
  copyString(s.poll.printers[1].name, "Bambino");
  r.gui->update(s.bind());
  TEST_ASSERT_NULL(GuiRig::findText(r.gui->mainScreen(), "Bambino"));
  r.gui->showMain();  // no timer pass in between
  TEST_ASSERT_NOT_NULL(GuiRig::findText(r.gui->mainScreen(), "Bambino"));
}

/// Tab `t`: its head (banner, chips) and below it its scrolling body.
lv_obj_t* tabRoot(Tab t) {
  lv_obj_t* tv = GuiRig::findType(lv_screen_active(), &lv_tabview_class);
  TEST_ASSERT_NOT_NULL(tv);
  return lv_obj_get_child(lv_tabview_get_content(tv), static_cast<int32_t>(t));
}

/// The scrolling body of tab `t` (where the page is built).
lv_obj_t* tabPage(Tab t) { return lv_obj_get_child(tabRoot(t), 1); }

size_t builtPages() {
  size_t n = 0;
  for (size_t i = 0; i < static_cast<size_t>(Tab::Count); ++i) {
    if (lv_obj_get_child_count(tabPage(static_cast<Tab>(i))) > 0) ++n;
  }
  return n;
}

void test_pages_kept_and_rebuilt_one_at_a_time() {
  // 800x480 builds slowly: new data rebuilds the active page and at most
  // one more at once, the rest one per tick; a page switch builds nothing.
  GuiRig r(800, 480);
  Data s = base();
  r.gui->update(s.bind());
  TEST_ASSERT_TRUE(lv_obj_get_child_count(tabPage(Tab::Overview)) > 0);
  TEST_ASSERT_TRUE(builtPages() <= 2);
  for (int i = 0; i < 4; ++i) r.gui->tick(s.bind());
  TEST_ASSERT_EQUAL_size_t(static_cast<size_t>(Tab::Count), builtPages());

  lv_obj_t* todayFirst = lv_obj_get_child(tabPage(Tab::Today), 0);
  r.gui->selectTab(Tab::Today, false);
  r.advance(40);
  TEST_ASSERT_EQUAL_PTR(todayFirst, lv_obj_get_child(tabPage(Tab::Today), 0));  // not rebuilt
  r.gui->selectTab(Tab::Overview, false);
  r.advance(40);
  TEST_ASSERT_EQUAL_size_t(static_cast<size_t>(Tab::Count), builtPages());  // nothing emptied

  // New data: the active page now, the others follow; never with a finger down.
  copyString(s.poll.printers[1].name, "Bambino");
  s.alerts.push(event(AlertKind::PrintPaused, 2, "Bambino", "", kNow - 60));  // Einstellungen
  r.gui->update(s.bind());
  TEST_ASSERT_NOT_NULL(GuiRig::findText(tabPage(Tab::Overview), "Bambino"));
  r.gui->setPointerDown(true);
  lv_obj_t* settingsFirst = lv_obj_get_child(tabPage(Tab::Settings), 0);
  for (int i = 0; i < 4; ++i) r.gui->tick(s.bind());
  TEST_ASSERT_EQUAL_PTR(settingsFirst, lv_obj_get_child(tabPage(Tab::Settings), 0));
  r.gui->setPointerDown(false);
  for (int i = 0; i < 4; ++i) r.gui->tick(s.bind());
  TEST_ASSERT_TRUE(settingsFirst != lv_obj_get_child(tabPage(Tab::Settings), 0));
}

void test_catch_up_builds_only_what_can_be_seen() {
  // Closing a screen after new data: the visible pages at once, the far
  // ones later (each costs hundreds of ms on the device).
  GuiRig r(800, 480);
  Data s = base();
  r.gui->update(s.bind());
  for (int i = 0; i < 4; ++i) r.gui->tick(s.bind());
  lv_obj_t* todayFirst = lv_obj_get_child(tabPage(Tab::Today), 0);
  ui::ConnectionInfo& c = s.d.connection;
  c.step(ConnStep::Server) = ui::StepState::Failed;
  r.gui->showConnection(s.bind());
  copyString(s.poll.printers[1].name, "Bambino");
  s.history.items[0].durationSec += 60;  // Heute
  r.gui->update(s.bind());
  r.gui->showMain();
  TEST_ASSERT_NOT_NULL(GuiRig::findText(tabPage(Tab::Overview), "Bambino"));
  TEST_ASSERT_EQUAL_PTR(todayFirst, lv_obj_get_child(tabPage(Tab::Today), 0));  // not yet
  for (int i = 0; i < 4; ++i) r.gui->tick(s.bind());
  TEST_ASSERT_TRUE(todayFirst != lv_obj_get_child(tabPage(Tab::Today), 0));
}

void test_rail_switches_without_animation() {
  GuiRig r(800, 480);
  Data s = base();
  r.gui->update(s.bind());
  r.render();
  lv_obj_t* tv = GuiRig::findType(lv_screen_active(), &lv_tabview_class);
  lv_obj_t* content = lv_tabview_get_content(tv);
  r.tapObj(r.find(icon::kQueue));
  // Right after the tap, before any animation time passed.
  lv_obj_update_layout(content);
  TEST_ASSERT_EQUAL_INT32(static_cast<int32_t>(Tab::Queue) * lv_obj_get_width(content),
                          lv_obj_get_scroll_x(content));
}

void test_tap_closing_camera_shows_current_pages() {
  GuiRig r(800, 480);
  Data s = base();
  r.gui->update(s.bind());
  r.gui->openPrinter(0);
  r.advance(40);
  r.gui->openCamera();
  (void)r.gui->takeAction();
  copyString(s.poll.printers[0].name, "Pepi neu");
  r.gui->update(s.bind());  // skipped: the camera screen is up
  // The closing tap, as LvglView feeds it: the finger still counts as down
  // while LVGL processes the release.
  r.pt.x = 160;
  r.pt.y = 120;
  r.down = true;
  r.gui->setPointerDown(true);
  r.read();
  r.down = false;
  r.read();  // CLICKED -> closeCamera()
  TEST_ASSERT_FALSE(r.gui->cameraShown());
  TEST_ASSERT_NOT_NULL(GuiRig::findText(r.gui->mainScreen(), "Pepi neu"));  // same frame
  r.gui->setPointerDown(false);
}

void test_display_page_follows_calibration() {
  GuiRig r(800, 480);
  Data s = base();
  r.gui->update(s.bind());
  r.gui->openSubPage(Gui::SubPage::Display);
  TEST_ASSERT_NOT_NULL(r.find("Standard"));
  s.settings.touchCalibrated = true;
  r.gui->update(s.bind());
  TEST_ASSERT_NOT_NULL(r.find("kalibriert"));
}

void test_flip_row_follows_caps() {
  Data s = base();
  {
    GuiRig r(800, 480);
    r.gui->update(s.bind());
    r.gui->openSubPage(Gui::SubPage::Display);
    TEST_ASSERT_NOT_NULL(r.find("Display drehen"));
  }
  // A panel that cannot rotate (the Zephyr RGB panel in direct mode).
  GuiCaps caps = GuiRig::defaultCaps();
  caps.flip = false;
  GuiRig r(800, 480, caps);
  r.gui->update(s.bind());
  r.gui->openSubPage(Gui::SubPage::Display);
  TEST_ASSERT_NULL(r.find("Display drehen"));
  TEST_ASSERT_NOT_NULL(r.find("Startseite"));
}

void test_speaker_rows_follow_caps_and_output() {
  Data s = base();
  {
    GuiRig r(800, 480);  // no speaker
    r.gui->update(s.bind());
    r.gui->openSubPage(Gui::SubPage::Alerts);
    TEST_ASSERT_NOT_NULL(r.find("Wiederholen"));
    TEST_ASSERT_NULL(r.find("Ton"));
    TEST_ASSERT_NULL(r.find("Lautstärke"));
    TEST_ASSERT_NULL(r.find("Testton"));
  }
  GuiCaps caps = GuiRig::defaultCaps();
  caps.speaker = true;
  GuiRig r(800, 480, caps);
  r.gui->update(s.bind());
  r.gui->openSubPage(Gui::SubPage::Alerts);
  r.render();
  // On the buzzer: no volume.
  TEST_ASSERT_NULL(r.find("Lautstärke"));
  lv_obj_t* dd = r.controlOf("Ton", &lv_dropdown_class);
  TEST_ASSERT_NOT_NULL(dd);
  TEST_ASSERT_EQUAL_UINT32(0, lv_dropdown_get_selected(dd));
  lv_dropdown_set_selected(dd, 1);
  lv_obj_send_event(dd, LV_EVENT_VALUE_CHANGED, nullptr);
  TEST_ASSERT_EQUAL(Action::EditSetting, r.gui->takeAction());
  TEST_ASSERT_EQUAL(SettingId::ToneOutputId, r.gui->settingEdit().id);
  TEST_ASSERT_EQUAL_INT32(static_cast<int32_t>(ToneOutput::Speaker), r.gui->settingEdit().value);
  // The app applies it: the volume row appears.
  s.settings.toneOutput = ToneOutput::Speaker;
  s.settings.volume = 40;
  r.gui->update(s.bind());
  r.render();
  lv_obj_t* sl = r.controlOf("Lautstärke", &lv_slider_class);
  TEST_ASSERT_NOT_NULL(sl);
  TEST_ASSERT_EQUAL_INT32(4, lv_slider_get_value(sl));
  TEST_ASSERT_FALSE(lv_obj_has_state(sl, LV_STATE_DISABLED));
  lv_slider_set_value(sl, 7, LV_ANIM_OFF);
  lv_obj_send_event(sl, LV_EVENT_RELEASED, nullptr);
  TEST_ASSERT_EQUAL(Action::EditSetting, r.gui->takeAction());
  TEST_ASSERT_EQUAL(SettingId::Volume, r.gui->settingEdit().id);
  TEST_ASSERT_EQUAL_INT32(70, r.gui->settingEdit().value);
  lv_obj_t* test = r.find("Testton");
  TEST_ASSERT_NOT_NULL(test);
  lv_obj_scroll_to_view_recursive(test, LV_ANIM_OFF);
  r.render();
  r.tapText("Testton");
  TEST_ASSERT_EQUAL(Action::TestTone, r.gui->takeAction());
  // Back on the buzzer: the volume row goes again.
  s.settings.toneOutput = ToneOutput::Buzzer;
  r.gui->update(s.bind());
  TEST_ASSERT_NULL(r.find("Lautstärke"));
  TEST_ASSERT_NOT_NULL(r.find("Testton"));
}

void test_metrics_per_density() {
  // Auto is the board's (Normal in the host build).
  TEST_ASSERT_EQUAL(UiDensity::Normal, kBoardDensity);
  TEST_ASSERT_EQUAL(UiDensity::Compact, effectiveDensity(UiDensity::Auto, UiDensity::Compact));
  TEST_ASSERT_EQUAL(UiDensity::Large, effectiveDensity(UiDensity::Large, UiDensity::Compact));
  TEST_ASSERT_EQUAL(UiDensity::Normal, effectiveDensity(UiDensity::Count, UiDensity::Auto));
  const Metrics c = metricsFor(800, 480, UiDensity::Compact);
  const Metrics n = metricsFor(800, 480, UiDensity::Normal);
  const Metrics l = metricsFor(800, 480, UiDensity::Large);
  const Metrics a = metricsFor(800, 480);
  TEST_ASSERT_EQUAL(UiDensity::Normal, a.density);
  TEST_ASSERT_EQUAL_PTR(n.fonts.body, a.fonts.body);
  const Metrics* all[] = {&c, &n, &l};
  for (const Metrics* m : all) {
    TEST_ASSERT_NOT_NULL(m->fonts.small);
    TEST_ASSERT_NOT_NULL(m->fonts.hero);
    // 9 mm on the 7" (133 dpi) is 47 px.
    TEST_ASSERT_TRUE(m->touchMin >= 48);
    TEST_ASSERT_TRUE(m->rowHeight >= m->touchMin);
    // The status bar holds the title and the freshness line.
    TEST_ASSERT_TRUE(m->statusHeight >= lv_font_get_line_height(m->fonts.title) +
                                            lv_font_get_line_height(m->fonts.small));
  }
  // Kompakt: body ~16-18 px, titles ~22-24 px, everything smaller than Normal.
  TEST_ASSERT_TRUE(c.fonts.body->line_height < n.fonts.body->line_height);
  TEST_ASSERT_INT_WITHIN(3, 23, lv_font_get_line_height(c.fonts.body));  // 17 px Noto
  TEST_ASSERT_INT_WITHIN(4, 31, lv_font_get_line_height(c.fonts.title)); // 23 px Noto
  TEST_ASSERT_TRUE(c.pad < n.pad && c.railWidth < n.railWidth && c.progressBar < n.progressBar);
  TEST_ASSERT_TRUE(c.statusHeight < n.statusHeight && c.rowHeight < n.rowHeight);
  // Groß: everything bigger than Normal.
  TEST_ASSERT_TRUE(l.fonts.body->line_height > n.fonts.body->line_height);
  TEST_ASSERT_TRUE(l.touchMin > n.touchMin && l.railWidth > n.railWidth && l.heroRing > n.heroRing);
  // dim() scales the Normal sizes.
  TEST_ASSERT_EQUAL_INT16(40, n.dim(40));
  TEST_ASSERT_TRUE(c.dim(40) < 40 && l.dim(40) > 40);
}

/// Only the body of a tab scrolls, with the theme's scrollbar; the printer
/// chips are pinned in the head while they fit one row (four at Groß do not:
/// they scroll with the page).
void test_tab_heads_and_scrollbar() {
  for (UiDensity d : {UiDensity::Compact, UiDensity::Normal, UiDensity::Large}) {
    GuiCaps caps = GuiRig::defaultCaps();
    caps.density = d;
    GuiRig r(800, 480, caps);
    Data s = base();
    s.poll.printers[2] = statusFrom(kFailed, 3, "X1C Keller");
    s.poll.printers[3] = statusFrom(kOffline, 4, "A1 mini");
    s.poll.printerCount = 4;
    r.gui->update(s.bind());
    r.gui->openPrinter(0);
    r.advance(600);
    for (size_t i = 0; i < static_cast<size_t>(Tab::Count); ++i) {
      lv_obj_t* page = tabPage(static_cast<Tab>(i));
      TEST_ASSERT_TRUE(lv_obj_has_flag(page, LV_OBJ_FLAG_SCROLLABLE));
      TEST_ASSERT_FALSE(lv_obj_has_flag(tabRoot(static_cast<Tab>(i)), LV_OBJ_FLAG_SCROLLABLE));
      TEST_ASSERT_TRUE(lv_obj_get_style_width(page, LV_PART_SCROLLBAR) > 0);
      TEST_ASSERT_TRUE(lv_obj_get_style_bg_opa(page, LV_PART_SCROLLBAR) > LV_OPA_TRANSP);
    }
    // The chips (first child of head or body) wrap only at Groß: there
    // they scroll with the page.
    lv_obj_t* head = lv_obj_get_child(tabRoot(Tab::Printer), 0);
    const bool pinned = !lv_obj_has_flag(head, LV_OBJ_FLAG_HIDDEN);
    TEST_ASSERT_EQUAL(d != UiDensity::Large, pinned);
    lv_obj_t* chips = lv_obj_get_child(pinned ? head : tabPage(Tab::Printer), 0);
    TEST_ASSERT_NOT_NULL(GuiRig::findText(chips, "A1 mini"));
    lv_obj_update_layout(chips);
    TEST_ASSERT_EQUAL(pinned, lv_obj_get_height(chips) <= metricsFor(800, 480, d).touchMin);
  }
}

/// Kompakt on the 7": four printers and the alert banner on one screen,
/// the printer page's temperatures and two AMS units without scrolling.
void test_compact_fits_more() {
  for (UiDensity d : {UiDensity::Compact, UiDensity::Normal}) {
    GuiCaps caps = GuiRig::defaultCaps();
    caps.density = d;
    GuiRig r(800, 480, caps);
    Data s = base();
    s.poll.printers[2] = statusFrom(kFailed, 3, "X1C Keller");
    s.poll.printers[3] = statusFrom(kOffline, 4, "A1 mini");
    s.poll.printerCount = 4;
    sampleAlerts(s, false);
    r.gui->update(s.bind());
    r.advance(100);
    // name -> head -> card -> grid -> page
    lv_obj_t* page = r.find("A1 mini");
    for (int i = 0; i < 4; ++i) page = lv_obj_get_parent(page);
    lv_obj_update_layout(page);
    const bool fits = lv_obj_get_scroll_bottom(page) <= 0;
    TEST_ASSERT_EQUAL_MESSAGE(d == UiDensity::Compact, fits, "overview fits only in Kompakt");
  }
  GuiCaps caps = GuiRig::defaultCaps();
  caps.density = UiDensity::Compact;
  GuiRig r(800, 480, caps);
  Data s = base();
  s.ams.printers[0] = amsFrom(kTwoAms);
  r.gui->update(s.bind());
  r.gui->openPrinter(0);
  r.advance(600);
  lv_obj_t* last = r.find("AMS 2");
  TEST_ASSERT_NOT_NULL(last);
  // The second AMS card ends on the screen.
  lv_obj_t* amsCard = lv_obj_get_parent(lv_obj_get_parent(last));
  lv_area_t a;
  lv_obj_get_coords(amsCard, &a);
  TEST_ASSERT_TRUE_MESSAGE(a.y2 < 480, "AMS 2 below the screen");
}

void test_density_row() {
  Data s = base();
  GuiCaps caps = GuiRig::defaultCaps();
  caps.density = UiDensity::Compact;
  GuiRig r(800, 480, caps);
  r.gui->update(s.bind());
  r.gui->openSubPage(Gui::SubPage::Display);
  lv_obj_t* dd = r.controlOf("Anzeigegröße", &lv_dropdown_class);
  TEST_ASSERT_NOT_NULL(dd);
  // Auto shows the board's size.
  TEST_ASSERT_EQUAL_UINT32(0, lv_dropdown_get_selected(dd));  // Kompakt
  s.settings.uiDensity = UiDensity::Large;
  r.gui->update(s.bind());
  TEST_ASSERT_EQUAL_UINT32(2, lv_dropdown_get_selected(dd));  // Groß
  // Picking one edits the setting.
  lv_dropdown_set_selected(dd, 1);
  lv_obj_send_event(dd, LV_EVENT_VALUE_CHANGED, nullptr);
  TEST_ASSERT_EQUAL(Action::EditSetting, r.gui->takeAction());
  TEST_ASSERT_EQUAL(SettingId::UiDensityId, r.gui->settingEdit().id);
  TEST_ASSERT_EQUAL_INT32(static_cast<int32_t>(UiDensity::Normal), r.gui->settingEdit().value);
  // The board's own size goes back to Auto (later board defaults apply).
  lv_dropdown_set_selected(dd, 0);
  lv_obj_send_event(dd, LV_EVENT_VALUE_CHANGED, nullptr);
  TEST_ASSERT_EQUAL(Action::EditSetting, r.gui->takeAction());
  TEST_ASSERT_EQUAL_INT32(static_cast<int32_t>(UiDensity::Auto), r.gui->settingEdit().value);
}

void test_slider_drag_is_not_a_back_swipe() {
  GuiRig r(800, 480);
  Data s = base();
  s.settings.brightness = 30;
  r.gui->update(s.bind());
  r.gui->openSubPage(Gui::SubPage::Display);
  r.render();
  lv_obj_t* sl = r.controlOf("Helligkeit", &lv_slider_class);
  TEST_ASSERT_NOT_NULL(sl);
  lv_area_t a;
  lv_obj_get_coords(sl, &a);
  const int y = (a.y1 + a.y2) / 2;
  r.drag(a.x1 + (a.x2 - a.x1) * 3 / 10, y, a.x2 - 2, y, 20);
  TEST_ASSERT_NOT_NULL(r.find("Helligkeit"));  // still on the sub page
  TEST_ASSERT_EQUAL(Action::EditSetting, r.gui->takeAction());
  TEST_ASSERT_EQUAL(SettingId::Brightness, r.gui->settingEdit().id);
  TEST_ASSERT_EQUAL_INT32(100, r.gui->settingEdit().value);
}

void test_volume_slider_drag_and_tap() {
  GuiCaps caps = GuiRig::defaultCaps();
  caps.speaker = true;
  GuiRig r(800, 480, caps);
  Data s = base();
  s.settings.toneOutput = ToneOutput::Speaker;
  s.settings.volume = 40;
  r.gui->update(s.bind());
  r.gui->openSubPage(Gui::SubPage::Alerts);
  r.render();
  lv_obj_t* sl = r.controlOf("Lautstärke", &lv_slider_class);
  TEST_ASSERT_NOT_NULL(sl);
  lv_obj_scroll_to_view_recursive(sl, LV_ANIM_OFF);
  r.render();
  lv_area_t a;
  lv_obj_get_coords(sl, &a);
  const int y = (a.y1 + a.y2) / 2;
  // A drag to the right end: 100 %.
  r.drag(a.x1 + (a.x2 - a.x1) * 4 / 10, y, a.x2 - 2, y, 20);
  TEST_ASSERT_NOT_NULL(r.find("Lautstärke"));  // still on the sub page
  TEST_ASSERT_EQUAL(Action::EditSetting, r.gui->takeAction());
  TEST_ASSERT_EQUAL(SettingId::Volume, r.gui->settingEdit().id);
  TEST_ASSERT_EQUAL_INT32(100, r.gui->settingEdit().value);
  // The app stores it; the page keeps the new value.
  s.settings.volume = 100;
  r.gui->update(s.bind());
  r.render();
  sl = r.controlOf("Lautstärke", &lv_slider_class);
  TEST_ASSERT_NOT_NULL(sl);
  TEST_ASSERT_EQUAL_INT32(10, lv_slider_get_value(sl));
  // A tap near the left end, a finger's half-width below the thin bar: 10 %.
  lv_obj_get_coords(sl, &a);
  const int16_t touchMin = metricsFor(800, 480).touchMin;
  r.tap(a.x1 + 2, (a.y1 + a.y2) / 2 + touchMin / 2 - 4);
  TEST_ASSERT_EQUAL(Action::EditSetting, r.gui->takeAction());
  TEST_ASSERT_EQUAL(SettingId::Volume, r.gui->settingEdit().id);
  TEST_ASSERT_EQUAL_INT32(10, r.gui->settingEdit().value);
}

void test_slider_disabled_while_auto_brightness() {
  GuiRig r(800, 480);
  Data s = base();
  s.settings.autoBrightness = true;
  r.gui->update(s.bind());
  r.gui->openSubPage(Gui::SubPage::Display);
  lv_obj_t* sl = r.controlOf("Helligkeit", &lv_slider_class);
  TEST_ASSERT_NOT_NULL(sl);
  TEST_ASSERT_TRUE(lv_obj_has_state(sl, LV_STATE_DISABLED));
}

void test_alert_modal_kept_across_refresh() {
  GuiRig r(800, 480);
  Data s = base();
  s.alerts.push(event(AlertKind::PrintFailed, 1, "Plastik-Pepi", "x", kNow - 60));
  r.gui->update(s.bind());
  r.gui->showAlerts(s.bind());
  lv_obj_t* ok = r.find("OK");
  TEST_ASSERT_NOT_NULL(ok);
  r.gui->update(s.bind());
  r.gui->showAlerts(s.bind());  // the refresh while alerting
  TEST_ASSERT_EQUAL_PTR(ok, r.find("OK"));
  // A new alert replaces it.
  s.alerts.push(event(AlertKind::PrintPaused, 2, "Bambi", "y", kNow - 10));
  r.gui->showAlerts(s.bind());
  TEST_ASSERT_NOT_NULL(r.find("Alle bestätigen"));
}

// --- LvglView -------------------------------------------------------------------------------------

namespace {

class TestClock : public IClock {
 public:
  uint32_t ms = 0;
  int64_t epoch = kNow;
  uint32_t millis() override { return ms; }
  int64_t nowEpoch() override { return epoch; }
  void setEpoch(int64_t e) override { epoch = e; }
};

}  // namespace

/// A new Anzeigegröße rebuilds the GUI in the new metrics, on the page and
/// sub page the user was on, without leaking LVGL objects.
void test_density_change_rebuilds_gui() {
  FramebufferPanel panel(800, 480);
  TestClock clock;
  Data s = base();
  ViewModel m;
  m.nowEpoch = kNow;
  m.poll = &s.poll;
  m.hasData = true;
  m.lastSuccessEpoch = kPollAt;
  m.queue = &s.queue;
  m.queueValid = true;
  m.alerts = &s.alerts;
  m.settings = &s.settings;
  m.connection.wifi = m.connection.server = m.connection.apiKey = m.connection.data =
      pocket::StepState::Ok;
  GuiCaps caps;
  caps.density = UiDensity::Compact;  // the 7"
  LvglView view(panel, clock, UiContext{}, caps);
  TEST_ASSERT_EQUAL(UiDensity::Compact, view.gui().m().density);
  view.setDisplayOn(true);
  view.showData(m);
  view.restorePage(encodePage(NavState{Tab::Printer, 1}));
  view.gui().openSubPage(Gui::SubPage::Display);
  view.renderNow();

  // Auto keeps the board's size: no rebuild.
  view.applySettings(s.settings);
  TEST_ASSERT_EQUAL(UiDensity::Compact, view.gui().m().density);

  s.settings.uiDensity = UiDensity::Large;
  view.applySettings(s.settings);
  TEST_ASSERT_EQUAL(UiDensity::Large, view.gui().m().density);
  TEST_ASSERT_EQUAL_INT16(76, view.gui().m().touchMin);
  TEST_ASSERT_EQUAL(Gui::SubPage::Display, view.gui().subPage());
  TEST_ASSERT_EQUAL(Tab::Printer, view.gui().nav().tab);
  TEST_ASSERT_EQUAL_UINT8(1, view.gui().nav().printer);
  lv_obj_t* dd = GuiRig::findType(lv_screen_active(), &lv_dropdown_class);
  TEST_ASSERT_NOT_NULL(dd);
  TEST_ASSERT_NOT_NULL(GuiRig::findText(lv_screen_active(), "Anzeigegröße"));
  view.gui().closeSubPage();
  clock.ms += 40;
  view.tick(m);
  // The printer page in the new size, on the second printer.
  TEST_ASSERT_NOT_NULL(GuiRig::findText(lv_screen_active(), "Bambi"));

  // Round trips: the heap at Large stays where it was (old screens, styles
  // and the theme are given back).
  view.gui().openSubPage(Gui::SubPage::Display);
  clock.ms += 40;
  view.tick(m);
  view.renderNow();
  const size_t heapLarge = __sanitizer_get_current_allocated_bytes();
  for (int i = 0; i < 4; ++i) {
    s.settings.uiDensity = UiDensity::Compact;
    view.applySettings(s.settings);
    clock.ms += 40;
    view.tick(m);
    s.settings.uiDensity = UiDensity::Large;
    view.applySettings(s.settings);
    clock.ms += 40;
    view.tick(m);
  }
  view.renderNow();
  TEST_ASSERT_EQUAL(UiDensity::Large, view.gui().m().density);
  const size_t heapAfter = __sanitizer_get_current_allocated_bytes();
  printf("heap at Large before / after 4 round trips: %zu / %zu\n", heapLarge, heapAfter);
  TEST_ASSERT_TRUE_MESSAGE(heapAfter < heapLarge + 1024, "rebuild leaks");
}

/// A stored size is applied before the first Gui exists: one build only.
void test_stored_density_builds_gui_once() {
  FramebufferPanel panel(800, 480);
  TestClock clock;
  GuiCaps caps;
  caps.density = UiDensity::Compact;
  LvglView view(panel, clock, UiContext{}, caps);
  TEST_ASSERT_NULL(Gui::instance());  // not built yet
  Settings st;
  st.uiDensity = UiDensity::Large;
  view.applySettings(st);  // App::begin()
  TEST_ASSERT_NULL(Gui::instance());
  view.restorePage(0);
  TEST_ASSERT_NOT_NULL(Gui::instance());
  TEST_ASSERT_EQUAL(UiDensity::Large, view.gui().m().density);
}

void test_lvgl_view_backlight_after_first_frame_and_page() {
  FramebufferPanel panel(800, 480);
  TestClock clock;
  Data s = base();
  ViewModel m;
  m.nowEpoch = kNow;
  m.poll = &s.poll;
  m.hasData = true;
  m.stale = false;
  m.lastSuccessEpoch = kPollAt;
  m.queue = &s.queue;
  m.queueValid = true;
  m.alerts = &s.alerts;
  m.settings = &s.settings;
  m.connection.wifi = m.connection.server = m.connection.apiKey = m.connection.data =
      pocket::StepState::Ok;
  {
    LvglView view(panel, clock, UiContext{}, GuiCaps{});
    view.restorePage(encodePage(NavState{Tab::Printer, 1}));
    TEST_ASSERT_EQUAL(Tab::Printer, view.gui().nav().tab);
    view.setDisplayOn(true);
    TEST_ASSERT_EQUAL(1u, panel.wakes);
    TEST_ASSERT_FALSE(panel.backlight);  // nothing drawn yet
    view.showData(m);
    TEST_ASSERT_TRUE(panel.backlight);
    TEST_ASSERT_TRUE(panel.pushes > 0);
    TEST_ASSERT_EQUAL_UINT8(encodePage(NavState{Tab::Printer, 1}), view.page());
    // A tap through the view's latch reaches LVGL: the rail's Heute icon.
    lv_obj_t* todayIcon = GuiRig::findText(lv_screen_active(), icon::kToday);
    TEST_ASSERT_NOT_NULL(todayIcon);
    lv_area_t a;
    lv_obj_get_coords(todayIcon, &a);
    TouchSample t;
    t.pressed = true;
    t.point = TouchPoint{static_cast<int16_t>((a.x1 + a.x2) / 2),
                         static_cast<int16_t>((a.y1 + a.y2) / 2)};
    view.touch(t);
    clock.ms += 40;
    view.tick(m);
    view.touch(TouchSample{});  // released before LVGL read again
    clock.ms += 40;
    view.tick(m);
    TEST_ASSERT_EQUAL(Tab::Today, view.gui().nav().tab);
    // Start page setting wins over the stored page.
    Settings st;
    st.startPage = StartPage::Queue;
    view.applySettings(st);
    view.restorePage(0);
    TEST_ASSERT_EQUAL(Tab::Queue, view.gui().nav().tab);
    view.setDisplayOn(false);
    TEST_ASSERT_EQUAL(1u, panel.sleeps);
    TEST_ASSERT_FALSE(panel.backlight);
  }
  // A tap whose release meets a data refresh before LVGL read it: the
  // refresh must not delete the card under the finger.
  {
    LvglView view(panel, clock, UiContext{}, GuiCaps{});
    view.setDisplayOn(true);
    view.showData(m);
    lv_obj_t* name = GuiRig::findText(lv_screen_active(), "Bambi");
    TEST_ASSERT_NOT_NULL(name);
    lv_area_t a;
    lv_obj_get_coords(name, &a);
    TouchSample t;
    t.pressed = true;
    t.point = TouchPoint{static_cast<int16_t>((a.x1 + a.x2) / 2),
                         static_cast<int16_t>((a.y1 + a.y2) / 2)};
    view.touch(t);
    clock.ms += 40;
    view.tick(m);
    view.touch(TouchSample{});
    view.showData(m);  // a poll finished right then
    clock.ms += 40;
    view.tick(m);
    clock.ms += 40;
    view.tick(m);
    TEST_ASSERT_EQUAL(Tab::Printer, view.gui().nav().tab);
    TEST_ASSERT_EQUAL_UINT8(1, view.gui().nav().printer);
  }
  // Display off while a snapshot is up: back to the printer page, so a
  // wake does not redraw the camera screen over a stale image.
  {
    LvglView view(panel, clock, UiContext{}, GuiCaps{});
    view.setDisplayOn(true);
    view.showData(m);
    view.gui().openPrinter(0);
    view.gui().openCamera();
    TEST_ASSERT_EQUAL(ViewAction::Camera, view.tick(m));
    FetchResult ok;
    view.showCamera(ok, m);
    TEST_ASSERT_TRUE(view.gui().cameraShown());
    view.setDisplayOn(false);
    TEST_ASSERT_FALSE(view.gui().cameraShown());
  }
  // Heap figures are sampled with new data, not on every loop pass.
  {
    static unsigned samples = 0;
    samples = 0;
    UiContext ctx;
    ctx.heap = [](uint32_t& f, uint32_t& l, uint32_t& mn) {
      ++samples;
      f = 90000;
      l = 50000;
      mn = 70000;
    };
    LvglView view(panel, clock, ctx, GuiCaps{});
    view.setDisplayOn(true);
    view.showData(m);
    for (int i = 0; i < 20; ++i) {
      clock.ms += 10;
      view.tick(m);
    }
    TEST_ASSERT_EQUAL_UINT(1, samples);
    view.showData(m);
    TEST_ASSERT_EQUAL_UINT(2, samples);
  }
  // A second view (after a reset of LVGL) works the same.
  LvglView again(panel, clock, UiContext{}, GuiCaps{});
  again.setDisplayOn(true);
  again.showData(m);
  TEST_ASSERT_TRUE(panel.backlight);
}

/// Panel scanned out of two memory frame buffers (the CrowPanel's RGB panel):
/// direct mode. present() records which buffer was shown.
class DoubleBufferPanel : public FramebufferPanel {
 public:
  DoubleBufferPanel(int w, int h)
      : FramebufferPanel(w, h), a(static_cast<size_t>(w * h), 0), b(static_cast<size_t>(w * h), 0) {}
  bool frameBuffers(void*& first, void*& second) override {
    first = a.data();
    second = b.data();
    return true;
  }
  void present(void* frameBuffer) override {
    TEST_ASSERT_TRUE(frameBuffer == a.data() || frameBuffer == b.data());
    // Each frame is prepared (the hidden buffer released) before it is drawn.
    TEST_ASSERT_EQUAL_size_t(shown.size() + 1, prepared);
    shown.push_back(frameBuffer);
  }
  void prepareFrame() override {
    if (prepared == shown.size()) ++prepared;
  }
  std::vector<Color> a, b;
  std::vector<void*> shown;
  size_t prepared = 0;  ///< frames prepared (counted once per frame)
};

void test_lvgl_view_direct_mode_double_buffers() {
  DoubleBufferPanel panel(800, 480);
  TestClock clock;
  Data s = base();
  ViewModel m;
  m.nowEpoch = kNow;
  m.poll = &s.poll;
  m.hasData = true;
  m.stale = false;
  m.lastSuccessEpoch = kPollAt;
  m.queue = &s.queue;
  m.queueValid = true;
  m.alerts = &s.alerts;
  m.settings = &s.settings;
  m.connection.wifi = m.connection.server = m.connection.apiKey = m.connection.data =
      pocket::StepState::Ok;
  LvglView view(panel, clock, UiContext{}, GuiCaps{});
  view.setDisplayOn(true);
  view.showData(m);
  // LVGL rendered into the panel's first buffer and showed it once per frame,
  // without band pushes; the backlight follows the first frame as before.
  TEST_ASSERT_EQUAL_UINT(0, panel.pushes);
  TEST_ASSERT_TRUE(panel.backlight);
  TEST_ASSERT_EQUAL_size_t(1, panel.shown.size());
  TEST_ASSERT_EQUAL_PTR(panel.a.data(), panel.shown[0]);
  bool drawn = false;
  for (Color c : panel.a) drawn = drawn || c != 0;
  TEST_ASSERT_TRUE(drawn);

  // The next frame goes into the other buffer, which then holds the whole
  // picture: LVGL copies the areas it does not redraw from the last frame.
  view.gui().openPrinter(0);
  view.showData(m);
  TEST_ASSERT_EQUAL_size_t(2, panel.shown.size());
  TEST_ASSERT_EQUAL_PTR(panel.b.data(), panel.shown[1]);
  view.gui().openPrinter(1);
  view.showData(m);
  TEST_ASSERT_EQUAL_size_t(3, panel.shown.size());
  TEST_ASSERT_EQUAL_PTR(panel.a.data(), panel.shown[2]);
  // Nothing changes: one more full refresh of the same screen renders both
  // buffers to the same picture.
  lv_obj_invalidate(lv_screen_active());
  view.renderNow();
  TEST_ASSERT_EQUAL_size_t(4, panel.shown.size());
  TEST_ASSERT_TRUE(panel.a == panel.b);
}

/// Touch latency: a new touch sample reaches LVGL and is drawn in the same
/// tick, not at the next turn of LVGL's read and refresh timers
/// (LV_DEF_REFR_PERIOD = 30 ms each), here never due: the clock moves less.
/// Moves are read at most every 13 ms (the scroll throw's speed history).
void test_lvgl_view_touch_drawn_in_same_tick() {
  FramebufferPanel panel(800, 480);
  TestClock clock;
  Data s = base();
  ViewModel m;
  m.nowEpoch = kNow;
  m.poll = &s.poll;
  m.hasData = true;
  m.stale = false;
  m.lastSuccessEpoch = kPollAt;
  m.queue = &s.queue;
  m.queueValid = true;
  m.alerts = &s.alerts;
  m.settings = &s.settings;
  m.connection.wifi = m.connection.server = m.connection.apiKey = m.connection.data =
      pocket::StepState::Ok;
  LvglView view(panel, clock, UiContext{}, GuiCaps{});
  view.restorePage(encodePage(NavState{Tab::Settings, 0}));
  view.setDisplayOn(true);
  view.showData(m);
  for (int i = 0; i < 20; ++i) {  // settle every timer and animation
    clock.ms += 50;
    view.tick(m);
  }
  lv_point_t p{560, 400};
  lv_obj_t* page = lv_indev_search_obj(lv_screen_active(), &p);
  while (page != nullptr && !(lv_obj_has_flag(page, LV_OBJ_FLAG_SCROLLABLE) &&
                              lv_obj_get_scroll_dir(page) == LV_DIR_VER)) {
    page = lv_obj_get_parent(page);
  }
  TEST_ASSERT_NOT_NULL(page);
  TEST_ASSERT_EQUAL_INT32(0, lv_obj_get_scroll_y(page));
  lv_indev_t* indev = lv_indev_get_next(nullptr);
  TEST_ASSERT_NOT_NULL(indev);

  TouchSample t;
  t.pressed = true;
  t.point = TouchPoint{static_cast<int16_t>(p.x), static_cast<int16_t>(p.y)};
  view.touch(t);
  view.tick(m);
  TEST_ASSERT_EQUAL(LV_INDEV_STATE_PRESSED, lv_indev_get_state(indev));
  // The finger moves up: past the scroll limit, each sample scrolls the page
  // and is on the panel before the tick returns.
  int32_t scrolled = 0;
  for (int i = 0; i < 6; ++i) {
    clock.ms += 20;
    t.point.y = static_cast<int16_t>(t.point.y - 20);
    view.touch(t);
    const unsigned pushes = panel.pushes;
    view.tick(m);
    if (i >= 1) {
      TEST_ASSERT_GREATER_THAN_INT32(scrolled, lv_obj_get_scroll_y(page));
      TEST_ASSERT_GREATER_THAN_UINT(pushes, panel.pushes);
    }
    scrolled = lv_obj_get_scroll_y(page);
  }
  // A move 5 ms after the last read waits for a later pass.
  clock.ms += 5;
  t.point.y = static_cast<int16_t>(t.point.y - 20);
  view.touch(t);
  view.tick(m);
  TEST_ASSERT_EQUAL_INT32(scrolled, lv_obj_get_scroll_y(page));
  clock.ms += 10;
  view.touch(t);  // the finger held still: the move is still pending
  view.tick(m);
  TEST_ASSERT_GREATER_THAN_INT32(scrolled, lv_obj_get_scroll_y(page));
  scrolled = lv_obj_get_scroll_y(page);
  // An unchanged sample (finger held still) is not read again: LVGL's own
  // read timer keeps its pace.
  view.touch(t);
  const unsigned pushes = panel.pushes;
  view.tick(m);
  TEST_ASSERT_EQUAL_UINT(pushes, panel.pushes);
  // The release reaches LVGL at once as well, even right after a read.
  clock.ms += 1;
  view.touch(TouchSample{});
  view.tick(m);
  TEST_ASSERT_EQUAL(LV_INDEV_STATE_RELEASED, lv_indev_get_state(indev));
  // The flick goes on after the release (scroll throw).
  scrolled = lv_obj_get_scroll_y(page);
  for (int i = 0; i < 10; ++i) {
    clock.ms += 30;
    view.tick(m);
  }
  TEST_ASSERT_GREATER_THAN_INT32(scrolled, lv_obj_get_scroll_y(page));
  // A release right after a move held back: both reach LVGL in that tick.
  clock.ms += 1000;
  view.tick(m);
  t.point.y = 400;
  view.touch(t);
  view.tick(m);
  TEST_ASSERT_EQUAL(LV_INDEV_STATE_PRESSED, lv_indev_get_state(indev));
  clock.ms += 5;
  t.point.y = 380;
  view.touch(t);
  view.tick(m);  // the move is held back
  clock.ms += 1;
  view.touch(TouchSample{});
  view.tick(m);
  TEST_ASSERT_EQUAL(LV_INDEV_STATE_RELEASED, lv_indev_get_state(indev));
}

// --- In-place updates ------------------------------------------------------------------

/// What a page shows, in tree order: object, position relative to the page,
/// size, text, font and colours. Hidden subtrees are left out.
void dumpTree(lv_obj_t* o, const lv_area_t& origin, std::string& out) {
  if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) return;
  lv_area_t a;
  lv_obj_get_coords(o, &a);
  char buf[512];
  snprintf(buf, sizeof buf, "%p %d,%d %dx%d bg=%06x/%d bd=%06x/%d tc=%06x f=%p",
           static_cast<const void*>(lv_obj_get_class(o)), static_cast<int>(a.x1 - origin.x1),
           static_cast<int>(a.y1 - origin.y1), static_cast<int>(lv_area_get_width(&a)),
           static_cast<int>(lv_area_get_height(&a)),
           static_cast<unsigned>(lv_color_to_u32(lv_obj_get_style_bg_color(o, 0)) & 0xFFFFFF),
           static_cast<int>(lv_obj_get_style_bg_opa(o, 0)),
           static_cast<unsigned>(lv_color_to_u32(lv_obj_get_style_border_color(o, 0)) & 0xFFFFFF),
           static_cast<int>(lv_obj_get_style_border_width(o, 0)),
           static_cast<unsigned>(lv_color_to_u32(lv_obj_get_style_text_color(o, 0)) & 0xFFFFFF),
           static_cast<const void*>(lv_obj_get_style_text_font(o, 0)));
  out += buf;
  if (lv_obj_check_type(o, &lv_label_class)) {
    out += " \"";
    out += lv_label_get_text(o);
    out += "\"";
  }
  if (lv_obj_check_type(o, &lv_arc_class)) {
    snprintf(buf, sizeof buf, " arc=%d/%06x", static_cast<int>(lv_arc_get_value(o)),
             static_cast<unsigned>(
                 lv_color_to_u32(lv_obj_get_style_arc_color(o, LV_PART_INDICATOR)) & 0xFFFFFF));
    out += buf;
  }
  if (lv_obj_check_type(o, &lv_bar_class)) {
    snprintf(buf, sizeof buf, " bar=%d/%06x", static_cast<int>(lv_bar_get_value(o)),
             static_cast<unsigned>(
                 lv_color_to_u32(lv_obj_get_style_bg_color(o, LV_PART_INDICATOR)) & 0xFFFFFF));
    out += buf;
  }
  out += "\n";
  for (uint32_t i = 0; i < lv_obj_get_child_count(o); ++i) dumpTree(lv_obj_get_child(o, i), origin, out);
}

/// How a page is looked at: GUI size and, on Drucker, the printer shown
/// before and after the update.
struct View {
  UiDensity density = UiDensity::Normal;
  uint8_t printerBefore = 0, printerAfter = 0;
};

void showPage(GuiRig& r, Tab t, uint8_t printer) {
  if (t == Tab::Printer) {
    r.gui->openPrinter(printer);
  } else {
    r.gui->selectTab(t, false);
  }
  r.advance(500);
  r.render();
}

/// Page `t` as dumpTree() sees it after `second`; with `first`, built from
/// `first` and then updated. `inPlace`: the update kept the page's widgets.
std::string pageAfter(Tab t, Data* first, Data& second, const View& view,
                      bool* inPlace = nullptr) {
  GuiCaps caps = GuiRig::defaultCaps();
  caps.density = view.density;
  GuiRig r(800, 480, caps);
  lv_obj_t* before = nullptr;
  if (first != nullptr) {
    r.gui->update(first->bind());
    showPage(r, t, view.printerBefore);
    // The last widget: the first may be the printer chips, which move
    // between head and body in place (Gui::placeChips()).
    before = lv_obj_get_child(tabPage(t), -1);
  }
  r.gui->update(second.bind());
  showPage(r, t, view.printerAfter);
  if (inPlace != nullptr) *inPlace = before != nullptr && before == lv_obj_get_child(tabPage(t), -1);
  lv_obj_t* page = tabRoot(t);
  lv_obj_update_layout(page);
  lv_area_t origin;
  lv_obj_get_coords(page, &origin);
  std::string out;
  dumpTree(page, origin, out);
  return out;
}

/// Updating `from` to `to` in place shows what a fresh build of `to` shows.
void checkInPlace(Tab t, Data& from, Data& to, bool expectInPlace, const char* what,
                  const View& view = View{}) {
  bool inPlace = false;
  const std::string patched = pageAfter(t, &from, to, view, &inPlace);
  const std::string fresh = pageAfter(t, nullptr, to, view);
  TEST_ASSERT_EQUAL_MESSAGE(expectInPlace, inPlace, what);
  TEST_ASSERT_EQUAL_STRING_MESSAGE(fresh.c_str(), patched.c_str(), what);
}

using Change = void (*)(Data&);

/// Data changes that keep or change the pages' shape.
struct Transition {
  const char* what;
  Change change;
  bool overviewInPlace, printerInPlace;
};

const Transition kTransitions[] = {
    {"near finish", [](Data& s) { s.poll.printers[0] = statusFrom(kNearFinish, 1, "Plastik-Pepi"); },
     true, true},
    {"paused", [](Data& s) { s.poll.printers[0] = statusFrom(kPause, 1, "Plastik-Pepi"); }, true,
     true},
    {"finished", [](Data& s) { s.poll.printers[0] = statusFrom(kFinish, 1, "Plastik-Pepi"); }, true,
     true},
    {"failed", [](Data& s) { s.poll.printers[0] = statusFrom(kFailed, 1, "Plastik-Pepi"); }, true,
     true},
    {"offline", [](Data& s) { s.poll.printers[0] = statusFrom(kOffline, 1, "Plastik-Pepi"); }, true,
     false},  // no filament section
    {"status missing", [](Data& s) { s.poll.printers[0].available = false; }, true, false},
    {"stale data",
     [](Data& s) {
       s.d.now = kNow + 3600;
       s.d.lastAttemptEpoch = kNow + 3500;
       s.d.lastOutcome = PollOutcome::Unreachable;
     },
     true, true},
    {"renamed, door open, no chamber, nozzle cooling",
     [](Data& s) {
       copyString(s.poll.printers[0].name, "Pepi");
       s.poll.printers[0].doorOpen = true;
       s.poll.printers[0].temps.hasChamber = !s.poll.printers[0].temps.hasChamber;
       s.poll.printers[0].temps.nozzleTarget = 0;
     },
     true, true},
    {"tray emptied, other tray active",
     [](Data& s) {
       s.ams.printers[0].units[0].trays[0].loaded = false;
       s.ams.printers[0].units[0].trays[1].remainPct = -1;
       s.ams.printers[0].trayNow = s.ams.printers[0].trayNow == 1 ? 2 : 1;
     },
     true, true},
    {"HMS errors", [](Data& s) { s.poll.printers[0] = statusFrom(kHms, 1, "Plastik-Pepi"); }, true,
     false},
    {"long printer name (the chips wrap)",
     [](Data& s) {
       copyString(s.poll.printers[1].name, "Bambi im Keller neben dem Filamentregal links");
     },
     true, true},
    {"long job name",
     [](Data& s) {
       copyString(s.poll.printers[0].jobName,
                  "Ein_sehr_langer_Auftragsname_der_nicht_in_die_Karte_passt_v2.3mf");
     },
     true, true},
    {"one AMS unit less", [](Data& s) { s.ams.printers[0].unitCount -= 1; }, true, false},
    {"no external spool", [](Data& s) { s.ams.printers[0].externalCount = 0; }, true, false},
    {"alerts", [](Data& s) { sampleAlerts(s, false); }, false, true},
    {"no data", [](Data& s) { s.hasPoll = false; }, false, false},
};

void test_pages_update_in_place() {
  for (UiDensity density : {UiDensity::Compact, UiDensity::Normal, UiDensity::Large}) {
    View view;
    view.density = density;
    for (const Transition& tr : kTransitions) {
      Data from = base();
      Data to = base();
      tr.change(to);
      checkInPlace(Tab::Overview, from, to, tr.overviewInPlace, tr.what, view);
      checkInPlace(Tab::Printer, from, to, tr.printerInPlace, tr.what, view);
      // And back.
      checkInPlace(Tab::Overview, to, from, tr.overviewInPlace, tr.what, view);
      checkInPlace(Tab::Printer, to, from, tr.printerInPlace, tr.what, view);
    }
  }
  // Another printer of the same shape (its own AMS copy, another tray
  // active): chips, hero and trays are filled in place, both ways.
  {
    Data s = base();
    s.ams.printers[1] = s.ams.printers[0];
    s.ams.printers[1].trayNow = 0;
    s.poll.printers[1].trayNow = 0;
    View there;
    there.printerAfter = 1;
    checkInPlace(Tab::Printer, s, s, true, "printer 0 -> 1", there);
    View back;
    back.printerBefore = 1;
    checkInPlace(Tab::Printer, s, s, true, "printer 1 -> 0", back);
    // A printer with another AMS layout is a new shape.
    Data other = base();
    checkInPlace(Tab::Printer, other, other, false, "printer 0 -> 1, other AMS", there);
  }
  // "+ N weitere" HMS errors appear and go.
  {
    Data from = base();
    from.poll.printers[0] = statusFrom(kManyHms, 1, "Plastik-Pepi");
    Data to = from;
    to.poll.printers[0].hmsDropped = 0;
    checkInPlace(Tab::Printer, from, to, true, "HMS overflow gone");
    checkInPlace(Tab::Printer, to, from, true, "HMS overflow back");
  }
  // Same number of HMS errors, other ones; more alerts than before.
  Data from = base();
  from.poll.printers[0] = statusFrom(kHms, 1, "Plastik-Pepi");
  from.alerts.push(event(AlertKind::PrintPaused, 1, "Plastik-Pepi", "", kNow - 60));
  Data to = from;
  to.poll.printers[0].hms[0].description[0] = '\0';
  to.poll.printers[0].hms[1].severity = 1;
  sampleAlerts(to, false);
  checkInPlace(Tab::Overview, from, to, true, "more alerts");
  checkInPlace(Tab::Printer, from, to, true, "other HMS errors");
}

void test_unchanged_pages_not_rebuilt() {
  GuiRig r(800, 480);
  Data s = base();
  r.gui->update(s.bind());
  for (int i = 0; i < 6; ++i) r.gui->tick(s.bind());
  const Tab far[] = {Tab::Queue, Tab::Today, Tab::Settings};
  lv_obj_t* first[3];
  auto ticks = [&] {
    for (int i = 0; i < 6; ++i) r.gui->tick(s.bind());
  };
  auto rebuilt = [&](size_t i) {
    lv_obj_t* now = lv_obj_get_child(tabPage(far[i]), 0);
    const bool changed = now != first[i];
    first[i] = now;
    return changed;
  };
  for (size_t i = 0; i < 3; ++i) first[i] = lv_obj_get_child(tabPage(far[i]), 0);
  // The same data again, and a printer change: none of them shows it.
  r.gui->update(s.bind());
  s.poll.printers[0].progress += 1.0f;
  r.gui->update(s.bind());
  ticks();
  for (size_t i = 0; i < 3; ++i) TEST_ASSERT_FALSE(rebuilt(i));
  // Each page follows its own data.
  copyString(s.queue.items[0].name, "Neu");
  r.gui->update(s.bind());
  ticks();
  TEST_ASSERT_TRUE(rebuilt(0));
  TEST_ASSERT_FALSE(rebuilt(1));
  TEST_ASSERT_FALSE(rebuilt(2));
  s.history.items[0].result = PrintResult::Failed;
  r.gui->update(s.bind());
  ticks();
  TEST_ASSERT_FALSE(rebuilt(0));
  TEST_ASSERT_TRUE(rebuilt(1));
  s.settings.brightness = 40;
  r.gui->update(s.bind());
  ticks();
  TEST_ASSERT_TRUE(rebuilt(2));
  TEST_ASSERT_FALSE(rebuilt(1));
  // A new day: scheduled times and end times may read differently.
  s.d.now += 24 * 3600;
  r.gui->update(s.bind());
  ticks();
  TEST_ASSERT_TRUE(rebuilt(0));
  TEST_ASSERT_TRUE(rebuilt(1));
  // Another time zone, a clock that is not set yet, and back.
  s.d.tz.utcOffsetMin = static_cast<int16_t>(s.d.tz.utcOffsetMin + 60);
  r.gui->update(s.bind());
  ticks();
  TEST_ASSERT_TRUE(rebuilt(0));
  TEST_ASSERT_TRUE(rebuilt(1));
  const int64_t now = s.d.now;
  s.d.now = 0;
  r.gui->update(s.bind());
  ticks();
  TEST_ASSERT_TRUE(rebuilt(1));
  s.d.now = now;
  r.gui->update(s.bind());
  ticks();
  TEST_ASSERT_TRUE(rebuilt(1));
  // Einstellungen: alert count, acknowledging, an announced update, firmware.
  rebuilt(0);
  rebuilt(2);
  s.alerts.push(event(AlertKind::PrintPaused, 1, "Plastik-Pepi", "", kNow - 60));
  r.gui->update(s.bind());
  ticks();
  TEST_ASSERT_TRUE(rebuilt(2));
  s.alerts.acknowledgeAll();
  r.gui->update(s.bind());
  ticks();
  TEST_ASSERT_TRUE(rebuilt(2));
  copyString(s.d.ota.announced, "0.4.0");
  r.gui->update(s.bind());
  ticks();
  TEST_ASSERT_TRUE(rebuilt(2));
  s.d.info.firmware = "0.3.1";
  r.gui->update(s.bind());
  ticks();
  TEST_ASSERT_TRUE(rebuilt(2));
  TEST_ASSERT_FALSE(rebuilt(0));
}

void test_unchanged_data_redraws_nothing() {
  GuiRig r(800, 480);
  Data s = base();
  r.gui->update(s.bind());
  for (Tab t : {Tab::Overview, Tab::Printer}) {
    r.gui->selectTab(t, false);
    r.advance(1000);  // rail transitions done
    r.render();
    const unsigned before = r.panel.pushes;
    r.gui->update(s.bind());
    r.advance(100);
    r.render();
    TEST_ASSERT_EQUAL_UINT(before, r.panel.pushes);
  }
}

// --- Memory -------------------------------------------------------------------------------------

/// Heap the GUI holds with the largest data (four printers with AMS, a full
/// queue, today's list, alerts) on every page, plus a settings sub page and
/// the alert modal. Host pointers are 8 bytes (the ESP32's 4), so the device
/// needs less; the limit keeps the GUI's share of the LVGL heap from
/// creeping up unnoticed.
void test_gui_heap_budget() {
  const size_t before = __sanitizer_get_current_allocated_bytes();
  size_t peak = 0;
  {
    GuiRig r(800, 480);
    // The rig's framebuffer stands in for the panel's own memory.
    const size_t panelBytes = r.panel.fb.capacity() * sizeof(Color);
    Data s = base();
    s.poll.printers[2] = statusFrom(kManyHms, 3, "X1C Keller");
    s.poll.printers[3] = statusFrom(kRunning, 4, "A1 mini");
    s.poll.printerCount = 4;
    s.ams.printers[2] = amsFrom(kTwoAms);
    s.ams.printers[3] = amsFrom(kTwoAms);
    sampleAlerts(s, false);
    r.gui->update(s.bind());
    r.gui->openPrinter(2);
    r.gui->openSubPage(Gui::SubPage::Alerts);
    r.gui->showAlerts(s.bind());
    r.render();
    peak = __sanitizer_get_current_allocated_bytes() - before - panelBytes;
    printf("GUI heap incl. draw buffer (host, 64-bit pointers): %zu bytes\n", peak);
  }
  // ~180 KB at 800x480 incl. the 94 KB band buffer; LVGL's heap on the
  // device is 512 KB.
  TEST_ASSERT_TRUE_MESSAGE(peak < 224 * 1024, "GUI heap above budget");
  // Everything is given back when the GUI goes away.
  TEST_ASSERT_TRUE(__sanitizer_get_current_allocated_bytes() - before < 4 * 1024);
}

// --- Render cost probe ---------------------------------------------------------------------
// Off by default. POCKET_PROBE=1 prints, per 800x480 screen, the object
// count and the host time to build and to render it in full; POCKET_PROBE=2
// also times the overview and printer page without labels, radii, arcs and
// borders (where the drawing time goes). Run the test binary directly:
//   POCKET_PROBE=2 build/test/test_gui   (after building test/ with CMake)

namespace {
uint32_t countObjs(lv_obj_t* o) {
  uint32_t n = 1;
  for (uint32_t i = 0; i < lv_obj_get_child_count(o); ++i) n += countObjs(lv_obj_get_child(o, i));
  return n;
}
double msSince(std::chrono::steady_clock::time_point t0) {
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}
}  // namespace

void test_render_cost_probe() {
  if (getenv("POCKET_PROBE") == nullptr) return;
  for (const Shot& shot : shots()) {
    GuiRig r(800, 480);
    Data s = shot.data();
    auto t0 = std::chrono::steady_clock::now();
    r.gui->update(s.bind());
    if (shot.act) shot.act(r, s);
    const double build = msSince(t0);
    r.advance(400);
    r.render();
    lv_obj_t* scr = lv_screen_active();
    t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 20; ++i) {
      lv_obj_mark_layout_as_dirty(scr);
      lv_obj_update_layout(scr);
    }
    const double layout = msSince(t0) / 20;
    const int reps = strcmp(getenv("POCKET_PROBE"), "2") == 0 ? 300 : 20;
    if (reps > 20 && shot.name != "07_printer_running" && shot.name != "04_overview_four_alert") continue;
    t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < reps; ++i) {
      lv_obj_invalidate(scr);
      lv_refr_now(r.disp);
    }
    const double draw = msSince(t0) / reps;
    if (reps > 20) {
      auto timeIt = [&]() {
        auto t1 = std::chrono::steady_clock::now();
        for (int i = 0; i < reps; ++i) {
          lv_obj_invalidate(scr);
          lv_refr_now(r.disp);
        }
        return msSince(t1) / reps;
      };
      std::function<void(lv_obj_t*, int)> walk = [&](lv_obj_t* o, int mode) {
        if (mode == 0 && lv_obj_check_type(o, &lv_label_class)) lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
        if (mode == 1) lv_obj_set_style_radius(o, 0, 0);
        if (mode == 2 && lv_obj_check_type(o, &lv_arc_class)) lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
        if (mode == 3) lv_obj_set_style_border_width(o, 0, 0);
        for (uint32_t i = 0; i < lv_obj_get_child_count(o); ++i) walk(lv_obj_get_child(o, i), mode);
      };
      const char* names[] = {"no labels", "+no radius", "+no arcs", "+no borders"};
      for (int m = 0; m < 4; ++m) {
        walk(scr, m);
        printf("PROBE   %-12s render %7.2f ms\n", names[m], timeIt());
      }
    }
    printf("PROBE %-32s objs %4u build %7.2f layout %6.2f render %7.2f ms\n", shot.name.c_str(),
           countObjs(scr) + countObjs(lv_layer_top()), build, layout, draw);
  }
}

// --- Scroll cost probe ---------------------------------------------------------------------
// Off by default. POCKET_PROBE=scroll drags a finger up each scrolling page
// in every GUI size, one frame per 16 px step as on the device, and prints
// per page: the scroll container (in % of the screen), the pixels drawn per
// step (% of the screen) and the host time per step; then what the label,
// arc and bar widgets of the page cost (the step time minus the step time
// with them hidden). Host times are relative (Debug + ASan); the pixels
// drawn per step are what the device redraws (docs/zephyr.md, "Scrolling").
//   POCKET_PROBE=scroll build/test/test_gui

namespace {

struct ScrollCost {
  double containerPct = 0;
  double pxPct = 0;  ///< drawn per step
  double ms = 0;     ///< per step
  int steps = 0;     ///< that scrolled
};

/// Drags the finger `steps` x 16 px up the page (down again past its end)
/// and measures the frames in between. The first frames, before the drag
/// passes LVGL's scroll limit, are not counted.
ScrollCost measureScroll(GuiRig& r, int steps) {
  ScrollCost c;
  lv_obj_t* page = scrolledPage(r);
  if (page == nullptr) return c;
  lv_area_t a;
  lv_obj_get_coords(page, &a);
  const double screen = static_cast<double>(r.panel.w_) * r.panel.h_;
  c.containerPct = 100.0 * lv_area_get_size(&a) / screen;
  const int32_t x = (a.x1 + a.x2) / 2;
  int32_t y = a.y2 - 20;
  int dir = -1;
  r.pt = {x, y};
  r.down = true;
  r.gui->setPointerDown(true);
  r.read();
  r.render();
  for (int i = 0; i < 3; ++i) {  // past the scroll limit
    y += dir * 16;
    r.pt = {x, y};
    r.read();
    r.render();
  }
  uint64_t px = 0;
  double ms = 0;
  for (int i = 0; i < steps; ++i) {
    const int32_t before = lv_obj_get_scroll_y(page);
    y += dir * 16;
    r.pt = {x, y};
    r.read();
    const bool moved = lv_obj_get_scroll_y(page) != before;
    const uint64_t p0 = r.panel.pushedPx;
    const auto t0 = std::chrono::steady_clock::now();
    r.render();
    if (moved) {
      ms += msSince(t0);
      px += r.panel.pushedPx - p0;
      ++c.steps;
    }
    // At either end: drag back the other way (the finger stays down).
    if (!moved || y < a.y1 + 20 || y > a.y2 - 20) dir = -dir;
  }
  r.down = false;
  r.read();
  r.gui->setPointerDown(false);
  r.advance(600);
  if (c.steps > 0) {
    c.pxPct = 100.0 * static_cast<double>(px) / c.steps / screen;
    c.ms = ms / c.steps;
  }
  return c;
}

/// Stops drawing every object of `cls` below `o` (and with it its
/// children); the layout stays as it is.
void hideAll(lv_obj_t* o, const lv_obj_class_t* cls) {
  if (lv_obj_check_type(o, cls)) {
    lv_obj_set_style_opa(o, LV_OPA_TRANSP, 0);
    return;
  }
  for (uint32_t i = 0; i < lv_obj_get_child_count(o); ++i) hideAll(lv_obj_get_child(o, i), cls);
}

uint32_t countType(lv_obj_t* o, const lv_obj_class_t* cls) {
  uint32_t n = lv_obj_check_type(o, cls) ? 1 : 0;
  for (uint32_t i = 0; i < lv_obj_get_child_count(o); ++i) n += countType(lv_obj_get_child(o, i), cls);
  return n;
}

}  // namespace

void test_scroll_cost_probe() {
  const char* probe = getenv("POCKET_PROBE");
  if (probe == nullptr || strcmp(probe, "scroll") != 0) return;
  const char* pages[] = {"04_overview_four_alert", "07_printer_running", "09_printer_hms", "12_queue",
                         "14_today", "18_settings", "19_settings_display"};
  constexpr int kSteps = 200;
  const std::vector<Shot> list = shots();
  for (const Size& sz : kSizes) {
    printf("SCROLL %dx%d%s\n", sz.w, sz.h, sz.suffix);
    for (const Shot& shot : list) {
      bool wanted = false;
      for (const char* p : pages) wanted = wanted || shot.name == p;
      if (!wanted) continue;
      struct Variant {
        const char* name;
        const lv_obj_class_t* hidden;
      };
      const Variant variants[] = {{"", nullptr},
                                  {"label", &lv_label_class},
                                  {"arc", &lv_arc_class},
                                  {"bar", &lv_bar_class}};
      ScrollCost all;
      char costs[160] = "";
      for (const Variant& v : variants) {
        GuiRig r(sz.w, sz.h, capsFor(sz));
        Data s = shot.data();
        r.gui->update(s.bind());
        if (shot.act) shot.act(r, s);
        r.advance(400);
        r.render();
        lv_obj_t* page = scrolledPage(r);
        if (page == nullptr) break;
        uint32_t n = 0;
        if (v.hidden != nullptr) {
          n = countType(page, v.hidden);
          if (n == 0) continue;
          hideAll(page, v.hidden);
          r.render();
        }
        const ScrollCost c = measureScroll(r, kSteps);
        if (c.steps == 0) break;
        if (v.hidden == nullptr) {
          all = c;
        } else {
          const size_t len = strlen(costs);
          snprintf(costs + len, sizeof costs - len, " %s x%u %.2f ms", v.name, n, all.ms - c.ms);
        }
      }
      if (all.steps == 0) {
        printf("SCROLL   %-26s does not scroll\n", shot.name.c_str());
        continue;
      }
      printf("SCROLL   %-26s container %4.1f%% drawn/step %4.1f%% %6.2f ms/step |%s\n",
             shot.name.c_str(), all.containerPct, all.pxPct, all.ms, costs);
    }
  }
}

void test_config_errors_in_german() {
  TEST_ASSERT_EQUAL_STRING("", configErrorGerman(ConfigKey::WifiSsid, ConfigError::Ok));
  TEST_ASSERT_EQUAL_STRING("Mindestens 8 Zeichen",
                           configErrorGerman(ConfigKey::WifiPassword, ConfigError::TooShort));
  TEST_ASSERT_EQUAL_STRING("Zu lang", configErrorGerman(ConfigKey::ApiKey, ConfigError::TooLong));
  TEST_ASSERT_NOT_NULL(strstr(configErrorGerman(ConfigKey::ServerUrl, ConfigError::BadUrl),
                              "http://192.168.1.10:8000"));
  TEST_ASSERT_NOT_NULL(strstr(configErrorGerman(ConfigKey::WifiPassword, ConfigError::BadChars),
                              "Umlaute"));
  char buf[16];
  utcOffsetText(60, buf, sizeof buf);
  TEST_ASSERT_EQUAL_STRING("UTC+01:00", buf);
  utcOffsetText(-570, buf, sizeof buf);
  TEST_ASSERT_EQUAL_STRING("UTC-09:30", buf);
  utcOffsetText(0, buf, sizeof buf);
  TEST_ASSERT_EQUAL_STRING("UTC+00:00", buf);
}

// --- Keyboard ---------------------------------------------------------------------------

namespace {

/// Button id of `label` on the model's current layer (fails if missing).
uint16_t keyId(const KeyboardModel& k, const char* label) {
  for (uint16_t i = 0; i < k.buttonCount(); ++i) {
    if (strcmp(k.label(i), label) == 0) return i;
  }
  std::string msg = std::string("no key ") + label;
  TEST_FAIL_MESSAGE(msg.c_str());
  return 0;
}

std::string pressText(KeyboardModel& k, const char* label) {
  const KeyPress p = k.press(keyId(k, label));
  return p.kind == KeyKind::Text ? std::string(p.text) : std::string();
}

}  // namespace

void test_keyboard_types_every_ascii_character_and_umlauts() {
  KeyboardModel k;
  std::string all;
  const KeyLayer layers[] = {KeyLayer::Lower, KeyLayer::Upper, KeyLayer::Symbols};
  for (KeyLayer want : layers) {
    k.reset();
    if (want == KeyLayer::Upper) k.press(keyId(k, icon::kShift));
    if (want == KeyLayer::Symbols) k.press(keyId(k, "?123"));
    TEST_ASSERT_EQUAL(want, k.layer());
    // The map and the per-button accessors agree.
    uint16_t n = 0;
    for (const char* const* m = k.map(); (*m)[0] != '\0'; ++m) {
      if (strcmp(*m, "\n") != 0) {
        TEST_ASSERT_EQUAL_STRING(*m, k.label(n));
        TEST_ASSERT_TRUE(k.width(n) >= 1 && k.width(n) <= 15);
        ++n;
      }
    }
    TEST_ASSERT_EQUAL_UINT16(n, k.buttonCount());
    TEST_ASSERT_NULL(k.label(n));
    for (uint16_t i = 0; i < n; ++i) {
      KeyboardModel probe = k;
      const KeyPress p = probe.press(i);
      if (p.kind == KeyKind::Text) all += p.text;
    }
  }
  for (char c = 0x20; c < 0x7F; ++c) {
    std::string msg = std::string("missing '") + c + "'";
    TEST_ASSERT_TRUE_MESSAGE(all.find(c) != std::string::npos, msg.c_str());
  }
  for (const char* u : {"ä", "ö", "ü", "ß", "Ä", "Ö", "Ü"}) {
    TEST_ASSERT_TRUE_MESSAGE(all.find(u) != std::string::npos, u);
  }
}

void test_keyboard_qwertz_rows() {
  KeyboardModel k;
  // German layout: z next to t, y bottom left, umlauts at the right end.
  TEST_ASSERT_EQUAL_UINT16(keyId(k, "t") + 1, keyId(k, "z"));
  TEST_ASSERT_EQUAL_UINT16(keyId(k, icon::kShift) + 1, keyId(k, "y"));
  TEST_ASSERT_EQUAL_UINT16(keyId(k, "p") + 1, keyId(k, "ü"));
  TEST_ASSERT_EQUAL_UINT16(keyId(k, "l") + 1, keyId(k, "ö"));
  TEST_ASSERT_EQUAL_UINT16(keyId(k, "ö") + 1, keyId(k, "ä"));
  TEST_ASSERT_EQUAL_UINT16(keyId(k, "0") + 1, keyId(k, "ß"));
}

void test_keyboard_shift_once_then_caps_lock() {
  KeyboardModel k;
  TEST_ASSERT_EQUAL_STRING("a", pressText(k, "a").c_str());
  k.press(keyId(k, icon::kShift));
  TEST_ASSERT_TRUE(k.shiftOnce());
  TEST_ASSERT_EQUAL_STRING("Ä", pressText(k, "Ä").c_str());
  // One letter, then lower case again.
  TEST_ASSERT_EQUAL(KeyLayer::Lower, k.layer());
  TEST_ASSERT_EQUAL_STRING("b", pressText(k, "b").c_str());
  // Twice: caps lock until shift is pressed again.
  k.press(keyId(k, icon::kShift));
  k.press(keyId(k, icon::kShift));
  TEST_ASSERT_TRUE(k.capsLock());
  TEST_ASSERT_EQUAL_STRING("C", pressText(k, "C").c_str());
  TEST_ASSERT_EQUAL_STRING("D", pressText(k, "D").c_str());
  TEST_ASSERT_EQUAL_STRING("1", pressText(k, "1").c_str());
  TEST_ASSERT_EQUAL(KeyLayer::Upper, k.layer());
  // The locked shift key shows a lock.
  k.press(keyId(k, icon::kLock));
  TEST_ASSERT_FALSE(k.capsLock());
  TEST_ASSERT_EQUAL(KeyLayer::Lower, k.layer());
  // A digit or symbol after a single shift keeps the shift for the letter.
  k.press(keyId(k, icon::kShift));
  TEST_ASSERT_EQUAL_STRING("-", pressText(k, "-").c_str());
  TEST_ASSERT_TRUE(k.shiftOnce());
}

void test_keyboard_symbols_layer_and_back() {
  KeyboardModel k;
  k.press(keyId(k, "?123"));
  TEST_ASSERT_EQUAL(KeyLayer::Symbols, k.layer());
  TEST_ASSERT_EQUAL_STRING("#", pressText(k, "#").c_str());
  TEST_ASSERT_EQUAL(KeyLayer::Symbols, k.layer());  // stays for more symbols
  TEST_ASSERT_EQUAL(KeyKind::Backspace, k.press(keyId(k, icon::kBackspace)).kind);
  TEST_ASSERT_EQUAL(KeyKind::Ok, k.press(keyId(k, "OK")).kind);
  TEST_ASSERT_EQUAL_STRING(" ", pressText(k, " ").c_str());
  k.press(keyId(k, "ABC"));
  TEST_ASSERT_EQUAL(KeyLayer::Lower, k.layer());
  // Caps lock survives a trip to the symbols.
  k.press(keyId(k, icon::kShift));
  k.press(keyId(k, icon::kShift));
  k.press(keyId(k, "?123"));
  k.press(keyId(k, "ABC"));
  TEST_ASSERT_TRUE(k.capsLock());
  TEST_ASSERT_EQUAL(KeyLayer::Upper, k.layer());
  TEST_ASSERT_EQUAL(KeyKind::None, k.press(999).kind);
}

void test_fits_bytes_counts_utf8_bytes() {
  TEST_ASSERT_TRUE(fitsBytes(30, "ä", 32));
  TEST_ASSERT_FALSE(fitsBytes(31, "ä", 32));
  TEST_ASSERT_TRUE(fitsBytes(31, "a", 32));
  TEST_ASSERT_FALSE(fitsBytes(32, "a", 32));
  TEST_ASSERT_FALSE(fitsBytes(40, "", 32));
}

// --- Device config: setup wizard, keyboard, Netzwerk / Bambuddy -------------------------

void test_setup_skipped_when_config_complete() {
  ConfigFixture fx;
  fx.fill();
  GuiRig r(800, 480);
  r.gui->setConfig(&fx.port);
  TEST_ASSERT_FALSE(r.gui->setupShown());
  // The settings tab leads to both config pages.
  Data s = base();
  r.gui->update(s.bind());
  r.gui->selectTab(Tab::Settings, false);
  r.advance(100);
  TEST_ASSERT_NOT_NULL(r.find("Netzwerk"));
  TEST_ASSERT_NOT_NULL(r.find("Bambuddy"));
}

void test_setup_wizard_from_fresh_to_app() {
  ConfigFixture fx;
  GuiRig r(800, 480, [] {
    GuiCaps c = GuiRig::defaultCaps();
    c.density = UiDensity::Compact;  // the 7" CrowPanel
    return c;
  }());
  Data s = base();
  s.d.connection = ConnectionInfo{};
  r.gui->update(s.bind());
  r.gui->setConfig(&fx.port);
  TEST_ASSERT_TRUE(r.gui->setupShown());
  TEST_ASSERT_EQUAL(Gui::SetupStep::Wifi, r.gui->setupStep());
  TEST_ASSERT_NOT_NULL(r.find("Suche WLAN-Netzwerke …"));
  // The scan runs on the app thread; the list follows its result.
  fx.scan();
  r.gui->tick(s.d);
  r.advance(100);
  TEST_ASSERT_NOT_NULL(r.find("Werkstatt"));
  TEST_ASSERT_NOT_NULL(r.find("Küche"));
  TEST_ASSERT_NOT_NULL(r.find("-75 dBm · nicht unterstützt"));
  // "Weiter" waits for a network.
  lv_obj_t* next = lv_obj_get_parent(r.find("Weiter"));
  TEST_ASSERT_TRUE(lv_obj_has_state(next, LV_STATE_DISABLED));

  r.tapText("Küche");
  TEST_ASSERT_TRUE(r.gui->entry().isOpen());
  TEST_ASSERT_NOT_NULL(r.find("Passwort für Küche"));
  // Hidden by default; the eye shows it.
  TEST_ASSERT_TRUE(lv_textarea_get_password_mode(r.gui->entry().field()));
  typeText(r.gui->entry(), "kurz");
  r.tapText("OK");
  TEST_ASSERT_NOT_NULL(r.find("Mindestens 8 Zeichen"));
  TEST_ASSERT_TRUE(r.gui->entry().isOpen());
  TEST_ASSERT_EQUAL_STRING("", fx.get("wifi.ssid").c_str());  // all or nothing
  typeText(r.gui->entry(), "-Passwort!");
  r.tapText(icon::kEye);
  TEST_ASSERT_FALSE(lv_textarea_get_password_mode(r.gui->entry().field()));
  TEST_ASSERT_NOT_NULL(r.find("kurz-Passwort!"));
  r.tapText("OK");
  r.advance(100);
  TEST_ASSERT_FALSE(r.gui->entry().isOpen());
  TEST_ASSERT_EQUAL_STRING("Küche", fx.get("wifi.ssid").c_str());
  TEST_ASSERT_EQUAL_STRING("kurz-Passwort!", fx.get("wifi.password").c_str());

  // On to the server, then back and forth.
  TEST_ASSERT_EQUAL(Gui::SetupStep::Server, r.gui->setupStep());
  r.tapText("Zurück");
  r.advance(100);
  TEST_ASSERT_EQUAL(Gui::SetupStep::Wifi, r.gui->setupStep());
  TEST_ASSERT_NOT_NULL(r.find("Gewählt: Küche"));
  r.tapText("Weiter");
  r.advance(100);
  TEST_ASSERT_EQUAL(Gui::SetupStep::Server, r.gui->setupStep());
  r.tapText("Server-Adresse");
  TEST_ASSERT_EQUAL_STRING("http://", r.gui->entry().text());
  typeText(r.gui->entry(), "192.168.1.10:8000/");
  r.tapText("OK");
  r.advance(100);
  TEST_ASSERT_EQUAL_STRING("http://192.168.1.10:8000/", fx.get("bambuddy.url").c_str());

  TEST_ASSERT_EQUAL(Gui::SetupStep::ApiKey, r.gui->setupStep());
  r.tapText("API-Schlüssel");
  typeText(r.gui->entry(), "bb_abcdefghijklmnop9876");
  r.tapText("OK");
  r.advance(100);
  TEST_ASSERT_EQUAL_STRING("bb_abcdefghijklmnop9876", fx.get("bambuddy.api_key").c_str());
  TEST_ASSERT_TRUE(fx.port.complete());

  // The test starts by itself; the steps come from the app.
  TEST_ASSERT_EQUAL(Gui::SetupStep::Test, r.gui->setupStep());
  TEST_ASSERT_EQUAL(Action::Retry, r.gui->takeAction());
  s.d.connection.step(ConnStep::Wifi) = ui::StepState::Ok;
  s.d.connection.step(ConnStep::Server) = ui::StepState::Active;
  copyString(s.d.connection.server, "192.168.1.10:8000");
  r.gui->showConnection(s.bind());
  r.advance(100);
  TEST_ASSERT_FALSE(r.gui->connectionShown());  // on the wizard's card
  TEST_ASSERT_NOT_NULL(r.find("Teste Verbindung …"));
  TEST_ASSERT_NULL(r.find("Fertig"));
  for (auto& st : s.d.connection.steps) st = ui::StepState::Ok;
  r.gui->update(s.bind());
  r.advance(100);
  TEST_ASSERT_NOT_NULL(r.find("Alles bereit."));
  r.tapText("Fertig");
  r.advance(100);
  TEST_ASSERT_FALSE(r.gui->setupShown());
  TEST_ASSERT_EQUAL_PTR(r.gui->mainScreen(), screen(r));
}

void test_setup_test_failure_goes_back_to_the_step() {
  ConfigFixture fx;
  fx.fill();
  GuiRig r(800, 480);
  Data s = base();
  r.gui->update(s.bind());
  r.gui->setConfig(&fx.port);
  r.gui->openSetup(Gui::SetupStep::Test);
  TEST_ASSERT_EQUAL(Action::Retry, r.gui->takeAction());
  s.d.connection.step(ConnStep::ApiKey) = ui::StepState::Failed;
  s.d.connection.step(ConnStep::Data) = ui::StepState::Pending;
  s.d.connection.error = ConnError::KeyRejected;
  s.d.connection.httpStatus = 401;
  r.gui->update(s.bind());
  r.advance(100);
  TEST_ASSERT_NOT_NULL(r.find("Schlüssel abgelehnt (HTTP 401)"));
  TEST_ASSERT_NULL(r.find("Fertig"));
  r.tapText("Erneut testen");
  TEST_ASSERT_EQUAL(Action::Retry, r.gui->takeAction());
  r.gui->update(s.bind());
  r.advance(100);
  r.tapText("Ändern");
  r.advance(100);
  TEST_ASSERT_EQUAL(Gui::SetupStep::ApiKey, r.gui->setupStep());
  // The key is shown masked, never in clear text.
  TEST_ASSERT_NOT_NULL(r.find("bb_...9876"));
  TEST_ASSERT_NULL(r.find("bb_abcdefghijklmnop9876"));
  r.tapText("Weiter");
  r.advance(100);
  TEST_ASSERT_EQUAL(Action::Retry, r.gui->takeAction());
  r.gui->update(s.bind());
  r.advance(100);
  r.tapText("Später");  // the server may be down today
  r.advance(100);
  TEST_ASSERT_FALSE(r.gui->setupShown());
}

// --- Am Handy eingeben ------------------------------------------------------------------------

void test_phone_setup_from_the_bambuddy_page() {
  ConfigFixture fx;
  fx.fill();
  GuiRig r(800, 480);
  Data s = base();
  r.gui->update(s.bind());
  r.gui->setConfig(&fx.port);
  r.gui->openSubPage(Gui::SubPage::Server);
  r.advance(100);
  tapShown(r, "Am Handy eingeben");
  TEST_ASSERT_EQUAL(Action::PhoneSetup, r.gui->takeAction());
  TEST_ASSERT_NOT_NULL(r.find("Verbinde mit dem WLAN …"));
  r.gui->tick(r.gui->data());  // the app has not answered yet
  TEST_ASSERT_NOT_NULL(r.find("Verbinde mit dem WLAN …"));
  TEST_ASSERT_TRUE(fx.phone.start());
  r.gui->tick(r.gui->data());
  r.advance(100);
  TEST_ASSERT_NOT_NULL(r.find("http://192.168.1.50/"));
  TEST_ASSERT_NOT_NULL(r.find("482 913"));
  TEST_ASSERT_NOT_NULL(GuiRig::findType(lv_layer_top(), &lv_qrcode_class));
  // The phone stores a new key: the dialog goes, the page tests.
  fx.post("pin=482913&key=bb_fromthephone12345");
  TEST_ASSERT_EQUAL_STRING("bb_fromthephone12345", fx.service.current().apiKey);
  r.gui->tick(r.gui->data());
  r.advance(100);
  TEST_ASSERT_NULL(r.find("482 913"));
  TEST_ASSERT_EQUAL(Gui::SubPage::Server, r.gui->subPage());
  TEST_ASSERT_EQUAL(Action::Retry, r.gui->takeAction());
  TEST_ASSERT_TRUE(fx.phone.active());  // the phone waits for the outcome
  r.gui->update(s.bind());
  for (int i = 0; i < 4; ++i) fx.phone.poll();
  TEST_ASSERT_TRUE(fx.answer().find("\"ok\":true") != std::string::npos);
  TEST_ASSERT_TRUE(fx.answer().find("Verbindung erfolgreich") != std::string::npos);
  TEST_ASSERT_FALSE(fx.phone.active());
  TEST_ASSERT_FALSE(fx.net.opened);
  r.advance(100);
  TEST_ASSERT_NOT_NULL(r.find("bb_...2345"));  // the page shows the new key, masked
}

void test_phone_setup_in_the_wizard_reports_a_failed_test() {
  ConfigFixture fx;
  fx.service.set("wifi.ssid", "Werkstatt");
  GuiRig r(800, 480);
  Data s = base();
  r.gui->update(s.bind());
  r.gui->setConfig(&fx.port);
  TEST_ASSERT_TRUE(r.gui->setupShown());
  r.gui->openSetup(Gui::SetupStep::Server);
  r.advance(100);
  tapShown(r, "Am Handy eingeben");
  TEST_ASSERT_EQUAL(Action::PhoneSetup, r.gui->takeAction());
  fx.phone.start();
  r.gui->tick(r.gui->data());
  fx.post("pin=482913&url=http%3A%2F%2F10.0.0.9%3A8000&key=bb_fromthephone12345");
  r.gui->tick(r.gui->data());
  r.advance(100);
  TEST_ASSERT_EQUAL(Gui::SetupStep::Test, r.gui->setupStep());
  TEST_ASSERT_EQUAL(Action::Retry, r.gui->takeAction());
  s.d.connection.step(ConnStep::ApiKey) = ui::StepState::Failed;
  s.d.connection.step(ConnStep::Data) = ui::StepState::Pending;
  s.d.connection.error = ConnError::KeyRejected;
  s.d.connection.httpStatus = 401;
  r.gui->update(s.bind());
  for (int i = 0; i < 4; ++i) fx.phone.poll();
  const std::string a = fx.answer();
  TEST_ASSERT_TRUE(a.find("\"ok\":false") != std::string::npos);
  TEST_ASSERT_TRUE(a.find("Schlüssel abgelehnt (HTTP 401)") != std::string::npos);
  r.advance(100);
  TEST_ASSERT_NOT_NULL(r.find("Schlüssel abgelehnt (HTTP 401)"));
}

void test_phone_setup_in_the_wizard_goes_on_to_the_missing_step() {
  ConfigFixture fx;
  fx.service.set("wifi.ssid", "Werkstatt");
  GuiRig r(800, 480);
  Data s = base();
  r.gui->update(s.bind());
  r.gui->setConfig(&fx.port);
  r.gui->openSetup(Gui::SetupStep::Server);
  r.gui->openPhone();
  r.gui->takeAction();
  fx.phone.start();
  r.gui->tick(r.gui->data());
  fx.post("pin=482913&url=http%3A%2F%2F10.0.0.9%3A8000");  // no key yet
  r.gui->tick(r.gui->data());
  r.advance(100);
  TEST_ASSERT_EQUAL(Gui::SetupStep::ApiKey, r.gui->setupStep());
  TEST_ASSERT_EQUAL(Action::None, r.gui->takeAction());  // nothing to test yet
  for (int i = 0; i < 4; ++i) fx.phone.poll();
  TEST_ASSERT_TRUE(fx.answer().find("nächsten Schritt") != std::string::npos);
  TEST_ASSERT_FALSE(fx.phone.active());
}

void test_phone_setup_stops_with_its_dialog() {
  ConfigFixture fx;
  fx.fill();
  GuiRig r(800, 480);
  Data s = base();
  r.gui->update(s.bind());
  r.gui->setConfig(&fx.port);
  r.gui->openSubPage(Gui::SubPage::Network);
  r.advance(100);
  tapShown(r, "Am Handy eingeben");
  TEST_ASSERT_EQUAL(Action::PhoneSetup, r.gui->takeAction());
  fx.phone.start();
  r.gui->tick(r.gui->data());
  r.advance(100);
  TEST_ASSERT_TRUE(fx.net.opened);
  r.tapText("Abbrechen");
  r.advance(100);
  TEST_ASSERT_FALSE(fx.net.opened);
  TEST_ASSERT_FALSE(fx.phone.active());
  // Leaving the page with the dialog up stops it too.
  r.gui->openPhone();
  fx.phone.start();
  r.gui->tick(r.gui->data());
  TEST_ASSERT_TRUE(fx.phone.active());
  r.gui->closeSubPage();
  TEST_ASSERT_FALSE(fx.phone.active());
  // A server without its dialog (it went another way) is stopped.
  fx.phone.start();
  r.gui->tick(r.gui->data());
  TEST_ASSERT_FALSE(fx.phone.active());
}

void test_phone_setup_shows_lockout_and_expiry() {
  ConfigFixture fx;
  fx.fill();
  fx.random.values = {482913, 111222};
  GuiRig r(800, 480);
  Data s = base();
  r.gui->update(s.bind());
  r.gui->setConfig(&fx.port);
  r.gui->openSubPage(Gui::SubPage::Server);
  r.gui->openPhone();
  r.gui->takeAction();
  fx.phone.start();
  r.gui->tick(r.gui->data());
  r.advance(100);
  TEST_ASSERT_NOT_NULL(r.find("Noch 5:00 Min. · unverschlüsselt, nur im Heimnetz nutzen"));
  for (unsigned i = 0; i < kPhoneSetupMaxTries; ++i) fx.post("pin=000000");
  r.gui->tick(r.gui->data());
  r.advance(100);
  TEST_ASSERT_NOT_NULL(r.find("111 222"));
  TEST_ASSERT_NOT_NULL(r.find("Zu viele falsche PINs: neue PIN, gilt in 30 s."));
  fx.clock.advanceMs(kPhoneSetupMaxMs);
  fx.phone.poll();
  r.gui->tick(r.gui->data());
  r.advance(100);
  TEST_ASSERT_NOT_NULL(r.find("Beendet"));
  r.tapText("Neu starten");
  TEST_ASSERT_EQUAL(Action::PhoneSetup, r.gui->takeAction());
  TEST_ASSERT_NOT_NULL(r.find("Verbinde mit dem WLAN …"));
}

void test_phone_setup_without_wifi_explains() {
  ConfigFixture fx;
  GuiRig r(800, 480);
  Data s = base();
  r.gui->update(s.bind());
  r.gui->setConfig(&fx.port);
  r.gui->openSetup(Gui::SetupStep::ApiKey);
  fx.wifi.connected = false;
  r.advance(100);
  tapShown(r, "Am Handy eingeben");
  r.gui->takeAction();
  fx.phone.start();
  r.gui->tick(r.gui->data());
  r.advance(100);
  TEST_ASSERT_NOT_NULL(r.find("Dafür muss das Gerät im WLAN sein"));
  TEST_ASSERT_NOT_NULL(r.find("Richte zuerst das WLAN ein; danach geht der Rest am Handy."));
  r.tapText("Schließen");
  r.advance(100);
  TEST_ASSERT_NULL(r.find("Dafür muss das Gerät im WLAN sein"));
}

void test_keyboard_entry_utf8_limits_and_keys() {
  ConfigFixture fx;
  GuiRig r(800, 480);
  r.gui->setConfig(&fx.port);
  fx.scan();
  r.gui->tick(r.gui->data());
  r.advance(100);
  tapShown(r, "Anderes Netzwerk …");
  TextEntry& t = r.gui->entry();
  TEST_ASSERT_TRUE(t.isOpen());
  TEST_ASSERT_FALSE(lv_textarea_get_password_mode(t.field()));
  // Real taps on the keys: shift for one capital, then umlauts.
  tapKey(r, icon::kShift);
  tapKey(r, "K");
  tapKey(r, "ü");
  tapKey(r, "c");
  tapKey(r, "h");
  tapKey(r, "e");
  TEST_ASSERT_EQUAL_STRING("Küche", t.text());
  TEST_ASSERT_EQUAL(6u, strlen(t.text()));  // ü is two bytes
  // The released shift is no longer highlighted (same button count per layer).
  r.advance(40);
  for (uint16_t i = 0; i < t.model().buttonCount(); ++i) {
    if (strcmp(t.model().label(i), icon::kShift) == 0) {
      TEST_ASSERT_FALSE(
          lv_buttonmatrix_has_button_ctrl(t.keyboard(), i, LV_BUTTONMATRIX_CTRL_CHECKED));
    }
  }
  tapKey(r, icon::kBackspace);
  TEST_ASSERT_EQUAL_STRING("Küch", t.text());
  // The SSID limit is 32 bytes: an umlaut no longer fits at 31.
  typeText(t, "-abcdefghijklmnopqrstuvwxy");  // 5 + 26 = 31 bytes
  TEST_ASSERT_EQUAL(31u, strlen(t.text()));
  typeText(t, "ä");
  TEST_ASSERT_EQUAL(31u, strlen(t.text()));
  TEST_ASSERT_NOT_NULL(r.find("Maximale Länge erreicht"));
  typeText(t, "z");
  TEST_ASSERT_EQUAL(32u, strlen(t.text()));
  // The symbols layer and back.
  tapKey(r, icon::kBackspace);
  tapKey(r, "?123");
  tapKey(r, "#");
  tapKey(r, "ABC");
  TEST_ASSERT_EQUAL('#', t.text()[31]);
  // OK asks for the password of the typed network.
  tapKey(r, "OK");
  r.advance(100);
  TEST_ASSERT_TRUE(r.gui->entry().isOpen());
  TEST_ASSERT_TRUE(lv_textarea_get_password_mode(r.gui->entry().field()));
  r.tapText("Abbrechen");
  r.advance(100);
  TEST_ASSERT_FALSE(r.gui->entry().isOpen());
  TEST_ASSERT_EQUAL_STRING("", fx.get("wifi.ssid").c_str());
}

void test_open_network_is_stored_without_a_password() {
  ConfigFixture fx;
  GuiRig r(800, 480);
  r.gui->setConfig(&fx.port);
  fx.scan();
  r.gui->tick(r.gui->data());
  r.advance(100);
  r.tapText("Gast");
  r.advance(100);
  TEST_ASSERT_FALSE(r.gui->entry().isOpen());
  TEST_ASSERT_EQUAL_STRING("Gast", fx.get("wifi.ssid").c_str());
  TEST_ASSERT_EQUAL(Gui::SetupStep::Server, r.gui->setupStep());
  // A network that needs a user name cannot be picked.
  r.tapText("Zurück");
  r.advance(100);
  fx.scan();  // the step scans again
  r.gui->tick(r.gui->data());
  tapShown(r, "Firma");
  r.advance(100);
  TEST_ASSERT_FALSE(r.gui->entry().isOpen());
  TEST_ASSERT_EQUAL(Gui::SetupStep::Wifi, r.gui->setupStep());
}

void test_settings_pages_store_through_the_config() {
  ConfigFixture fx;
  fx.fill();
  GuiRig r(800, 480);
  Data s = base();
  r.gui->update(s.bind());
  r.gui->setConfig(&fx.port);
  r.gui->openSubPage(Gui::SubPage::Server);
  r.advance(100);
  TEST_ASSERT_NOT_NULL(r.find("http://192.168.1.10:8000"));
  TEST_ASSERT_NOT_NULL(r.find("bb_...9876"));
  TEST_ASSERT_NULL(r.find("bb_abcdefghijklmnop9876"));
  // A poll's new data leaves the page alone: an open dropdown stays open.
  lv_obj_t* poll = r.controlOf("Abfrage", &lv_dropdown_class);
  TEST_ASSERT_NOT_NULL(poll);
  lv_dropdown_open(poll);
  r.gui->update(s.bind());
  r.advance(100);
  TEST_ASSERT_EQUAL_PTR(poll, r.controlOf("Abfrage", &lv_dropdown_class));
  TEST_ASSERT_TRUE(lv_dropdown_is_open(poll));
  lv_dropdown_close(poll);
  // A change from the serial shell shows up with the next data.
  TEST_ASSERT_EQUAL(ConfigError::Ok, fx.service.set("bambuddy.url", "http://10.0.0.9"));
  r.gui->update(s.bind());
  r.advance(100);
  TEST_ASSERT_NOT_NULL(r.find("http://10.0.0.9"));
  // A failed flash write of a change shows up with the next data.
  DeviceConfig taken;
  TEST_ASSERT_TRUE(fx.service.takeChange(taken));
  TEST_ASSERT_FALSE(fx.service.save(taken));  // no flash in this fixture
  r.gui->update(s.bind());
  r.advance(100);
  TEST_ASSERT_NOT_NULL(r.find("Nicht gespeichert (Flash-Fehler) – gilt bis zum Neustart."));
  // The key: hidden while edited, stored at OK, shown masked again.
  r.tapText("API-Schlüssel");
  TEST_ASSERT_TRUE(lv_textarea_get_password_mode(r.gui->entry().field()));
  TEST_ASSERT_EQUAL_STRING("", r.gui->entry().text());  // the stored key stays hidden
  typeText(r.gui->entry(), "bb_zyxwvutsrqpo4321");
  r.tapText("OK");
  r.advance(100);
  TEST_ASSERT_EQUAL_STRING("bb_zyxwvutsrqpo4321", fx.get("bambuddy.api_key").c_str());
  TEST_ASSERT_NOT_NULL(r.find("bb_...4321"));
  // A bad URL stays in the entry with the reason.
  r.tapText("Server-Adresse");
  lv_textarea_set_text(r.gui->entry().field(), "ftp://x");
  r.tapText("OK");
  TEST_ASSERT_NOT_NULL(r.find("Keine gültige Adresse – z. B. http://192.168.1.10:8000"));
  r.tapText("Abbrechen");
  r.advance(100);
  TEST_ASSERT_EQUAL_STRING("http://10.0.0.9", fx.get("bambuddy.url").c_str());

  // "Verbindung testen": the steps on the page, not the connection screen.
  r.tapText("Verbindung testen");
  TEST_ASSERT_EQUAL(Action::Retry, r.gui->takeAction());
  s.d.connection.step(ConnStep::Server) = ui::StepState::Failed;
  s.d.connection.error = ConnError::ServerUnreachable;
  r.gui->showConnection(s.bind());
  TEST_ASSERT_FALSE(r.gui->connectionShown());
  r.gui->update(s.bind());
  r.advance(100);
  TEST_ASSERT_NOT_NULL(r.find("Server nicht erreichbar"));
  TEST_ASSERT_NOT_NULL(r.find("Verbindung testen"));
}

void test_network_page_wifi_and_time() {
  ConfigFixture fx;
  fx.fill();
  GuiRig r(800, 480);
  Data s = base();
  r.gui->update(s.bind());
  r.gui->setConfig(&fx.port);
  r.gui->openSubPage(Gui::SubPage::Network);
  r.advance(100);
  TEST_ASSERT_NOT_NULL(r.find("Werkstatt"));
  TEST_ASSERT_NOT_NULL(r.find("********"));
  TEST_ASSERT_NULL(r.find("geheim-123"));
  // The password of the configured network: never shown again, a new one
  // replaces it, "Abbrechen" keeps it.
  r.tapText("Passwort");
  TEST_ASSERT_TRUE(r.gui->entry().isOpen());
  TEST_ASSERT_EQUAL_STRING("", r.gui->entry().text());
  r.tapText("Abbrechen");
  r.advance(100);
  TEST_ASSERT_EQUAL_STRING("geheim-123", fx.get("wifi.password").c_str());
  // Another network from the scan list, back to Netzwerk after the password.
  r.tapText("WLAN");
  r.advance(100);
  TEST_ASSERT_EQUAL(Gui::SubPage::WifiPick, r.gui->subPage());
  fx.scan();
  r.gui->tick(s.d);
  r.advance(100);
  r.tapText("Gast");
  r.advance(100);
  TEST_ASSERT_EQUAL(Gui::SubPage::Network, r.gui->subPage());
  TEST_ASSERT_EQUAL_STRING("Gast", fx.get("wifi.ssid").c_str());
  TEST_ASSERT_EQUAL_STRING("", fx.get("wifi.password").c_str());
  TEST_ASSERT_NOT_NULL(r.find("kein Passwort"));
  // Back from WLAN wählen goes to Netzwerk.
  r.tapText("WLAN");
  r.advance(100);
  r.gui->subBack();
  TEST_ASSERT_EQUAL(Gui::SubPage::Network, r.gui->subPage());

  // Time zone: a preset, then another zone with its own offset and DST.
  lv_obj_t* dd = r.controlOf("Zeitzone", &lv_dropdown_class);
  TEST_ASSERT_NOT_NULL(dd);
  size_t n = 0;
  const TimeZonePreset* p = timeZonePresets(n);
  uint32_t london = 0;
  while (strcmp(p[london].name, "Europe/London") != 0) ++london;
  lv_dropdown_set_selected(dd, london);
  lv_obj_send_event(dd, LV_EVENT_VALUE_CHANGED, nullptr);
  r.advance(100);
  TEST_ASSERT_EQUAL_STRING("Europe/London", fx.get("time.zone").c_str());
  TEST_ASSERT_EQUAL_STRING("0", fx.get("time.utc_offset").c_str());
  dd = r.controlOf("Zeitzone", &lv_dropdown_class);
  lv_dropdown_set_selected(dd, static_cast<uint32_t>(n));  // "Andere …"
  lv_obj_send_event(dd, LV_EVENT_VALUE_CHANGED, nullptr);
  TEST_ASSERT_TRUE(r.gui->entry().isOpen());
  lv_textarea_set_text(r.gui->entry().field(), "");
  typeText(r.gui->entry(), "America/New_York");
  r.tapText("OK");
  r.advance(100);
  TEST_ASSERT_EQUAL_STRING("America/New_York", fx.get("time.zone").c_str());
  TEST_ASSERT_NOT_NULL(r.find("UTC+00:00"));
  for (int i = 0; i < 4 * 5; ++i) r.gui->stepUtcOffset(-1);
  r.advance(100);
  TEST_ASSERT_EQUAL_STRING("-300", fx.get("time.utc_offset").c_str());
  TEST_ASSERT_NOT_NULL(r.find("UTC-05:00"));
  r.gui->setEuDst(false);
  TEST_ASSERT_EQUAL_STRING("off", fx.get("time.eu_dst").c_str());
  // NTP server.
  tapShown(r, "Zeitserver (NTP)");
  TEST_ASSERT_TRUE(r.gui->entry().isOpen());
  lv_textarea_set_text(r.gui->entry().field(), "");
  typeText(r.gui->entry(), "time.example.org");
  r.tapText("OK");
  r.advance(100);
  TEST_ASSERT_EQUAL_STRING("time.example.org", fx.get("time.ntp_server").c_str());
}

void test_lvgl_view_routes_steps_to_the_setup_wizard() {
  ConfigFixture fx;
  FramebufferPanel panel(800, 480);
  TestClock clock;
  Data s = base();
  ViewModel m;
  m.nowEpoch = kNow;
  m.settings = &s.settings;
  m.connection.wifi = pocket::StepState::Failed;
  m.connection.wifiResult = WifiResult::NotConfigured;
  UiContext ctx;
  ctx.config = &fx.port;
  {
    LvglView view(panel, clock, ctx, GuiCaps{});
    view.setDisplayOn(true);
    // An unconfigured device: the wizard, not the failed connection screen.
    view.showConnection(m);
    TEST_ASSERT_TRUE(view.gui().setupShown());
    TEST_ASSERT_FALSE(view.gui().connectionShown());
    view.showData(m);
    TEST_ASSERT_TRUE(view.gui().setupShown());
    TEST_ASSERT_TRUE(fx.service.takeScanRequest());  // the Wi-Fi step scans
    // The test of the last step: Retry reaches the app, the steps the card.
    fx.fill();
    view.gui().openSetup(Gui::SetupStep::Test);
    TEST_ASSERT_EQUAL(ViewAction::RetryConnection, view.tick(m));
    m.connection.wifi = pocket::StepState::Ok;
    m.connection.server = pocket::StepState::Running;
    view.showConnection(m);
    TEST_ASSERT_FALSE(view.gui().connectionShown());
    m.connection.server = m.connection.apiKey = m.connection.data = pocket::StepState::Ok;
    view.showData(m);
    TEST_ASSERT_NOT_NULL(GuiRig::findText(lv_screen_active(), "Alles bereit."));
  }
  {
    // A complete config: straight to the app.
    LvglView view(panel, clock, ctx, GuiCaps{});
    view.showData(m);
    TEST_ASSERT_FALSE(view.gui().setupShown());
  }
}

// --- Screenshots --------------------------------------------------------------------------------------

void test_render_all_screens() {
  const std::vector<Shot> list = shots();
  makeDir(SCREENS_DIR);
  for (const Size& sz : kSizes) {
    char dir[256];
    snprintf(dir, sizeof dir, "%s/%dx%d%s", SCREENS_DIR, sz.w, sz.h, sz.suffix);
    makeDir(dir);
    for (const Shot& shot : list) {
      GuiRig r(sz.w, sz.h, capsFor(sz));
      Data s = shot.data();
      r.gui->update(s.bind());
      if (shot.act) shot.act(r, s);
      r.advance(400);
      r.render();
      const std::string path = std::string(dir) + "/" + shot.name + ".png";
      TEST_ASSERT_TRUE_MESSAGE(r.panel.savePng(path), path.c_str());
    }
  }
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_fmt_never_cuts_utf8);
  RUN_TEST(test_freshness_text);
  RUN_TEST(test_battery_texts);
  RUN_TEST(test_status_bar_battery_follows_data);
  RUN_TEST(test_times_and_temperatures);
  RUN_TEST(test_rail_switches_tabs);
  RUN_TEST(test_swipe_changes_tab);
  RUN_TEST(test_card_opens_printer_page);
  RUN_TEST(test_refresh_button_and_camera);
  RUN_TEST(test_switch_edits_setting);
  RUN_TEST(test_dropdown_and_time_picker_edit_values);
  RUN_TEST(test_alert_modal_acknowledges_and_opens_printer);
  RUN_TEST(test_connection_retry_and_continue);
  RUN_TEST(test_calibration_from_four_taps);
  RUN_TEST(test_calibration_flipped_retry_and_cancel);
  RUN_TEST(test_alert_ends_calibration);
  RUN_TEST(test_edit_queue_coalesces_and_is_bounded);
  RUN_TEST(test_rebuild_waits_for_the_finger);
  RUN_TEST(test_hidden_pages_follow_when_shown);
  RUN_TEST(test_hidden_main_caught_up);
  RUN_TEST(test_pages_kept_and_rebuilt_one_at_a_time);
  RUN_TEST(test_catch_up_builds_only_what_can_be_seen);
  RUN_TEST(test_rail_switches_without_animation);
  RUN_TEST(test_tap_closing_camera_shows_current_pages);
  RUN_TEST(test_display_page_follows_calibration);
  RUN_TEST(test_flip_row_follows_caps);
  RUN_TEST(test_speaker_rows_follow_caps_and_output);
  RUN_TEST(test_metrics_per_density);
  RUN_TEST(test_tab_heads_and_scrollbar);
  RUN_TEST(test_compact_fits_more);
  RUN_TEST(test_density_row);
  RUN_TEST(test_density_change_rebuilds_gui);
  RUN_TEST(test_stored_density_builds_gui_once);
  RUN_TEST(test_slider_drag_is_not_a_back_swipe);
  RUN_TEST(test_volume_slider_drag_and_tap);
  RUN_TEST(test_slider_disabled_while_auto_brightness);
  RUN_TEST(test_alert_modal_kept_across_refresh);
  RUN_TEST(test_lvgl_view_backlight_after_first_frame_and_page);
  RUN_TEST(test_lvgl_view_routes_steps_to_the_setup_wizard);
  RUN_TEST(test_lvgl_view_direct_mode_double_buffers);
  RUN_TEST(test_lvgl_view_touch_drawn_in_same_tick);
  RUN_TEST(test_pages_update_in_place);
  RUN_TEST(test_unchanged_data_redraws_nothing);
  RUN_TEST(test_unchanged_pages_not_rebuilt);
  RUN_TEST(test_gui_heap_budget);
  RUN_TEST(test_config_errors_in_german);
  RUN_TEST(test_keyboard_types_every_ascii_character_and_umlauts);
  RUN_TEST(test_keyboard_qwertz_rows);
  RUN_TEST(test_keyboard_shift_once_then_caps_lock);
  RUN_TEST(test_keyboard_symbols_layer_and_back);
  RUN_TEST(test_fits_bytes_counts_utf8_bytes);
  RUN_TEST(test_setup_skipped_when_config_complete);
  RUN_TEST(test_phone_setup_from_the_bambuddy_page);
  RUN_TEST(test_phone_setup_in_the_wizard_reports_a_failed_test);
  RUN_TEST(test_phone_setup_in_the_wizard_goes_on_to_the_missing_step);
  RUN_TEST(test_phone_setup_stops_with_its_dialog);
  RUN_TEST(test_phone_setup_shows_lockout_and_expiry);
  RUN_TEST(test_phone_setup_without_wifi_explains);
  RUN_TEST(test_setup_wizard_from_fresh_to_app);
  RUN_TEST(test_setup_test_failure_goes_back_to_the_step);
  RUN_TEST(test_keyboard_entry_utf8_limits_and_keys);
  RUN_TEST(test_open_network_is_stored_without_a_password);
  RUN_TEST(test_settings_pages_store_through_the_config);
  RUN_TEST(test_network_page_wifi_and_time);
  RUN_TEST(test_render_all_screens);
  RUN_TEST(test_render_cost_probe);
  RUN_TEST(test_scroll_cost_probe);
  return UNITY_END();
}
