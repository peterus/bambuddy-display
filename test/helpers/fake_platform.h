#pragma once
// In-memory fakes of the platform interfaces and a recording IView for host
// tests of the app state machine. Every fake records the calls it got.

#include <stdint.h>
#include <string.h>

#include <deque>
#include <functional>
#include <string>
#include <vector>

#include "app/view.h"
#include "platform/persist.h"
#include "platform/platform.h"
#include "platform/touch.h"

namespace pocket {

class FakeClock : public IClock {
 public:
  uint32_t ms = 1000;
  int64_t epoch = 0;   ///< 0 = not set
  unsigned sets = 0;

  uint32_t millis() override { return ms; }
  int64_t nowEpoch() override { return epoch; }
  void setEpoch(int64_t e) override {
    epoch = e;
    ++sets;
  }
  /// Advances both clocks (epoch only when set).
  void advanceMs(uint32_t d) {
    ms += d;
    if (epoch > 0) {
      subMs_ += d;
      epoch += subMs_ / 1000;
      subMs_ %= 1000;
    }
  }

 private:
  uint32_t subMs_ = 0;
};

class FakeWifi : public IWifi {
 public:
  /// Result of every join() once `script` is used up.
  WifiResult result = WifiResult::Connected;
  /// Results of the next join() calls, in order (front first).
  std::deque<WifiResult> script;
  bool connected = false;
  unsigned connects = 0;     ///< join() calls
  unsigned disconnects = 0;
  unsigned powerOffs = 0;
  /// Hint of every join() call (channel 0 = no hint).
  std::vector<WifiAp> hints;
  std::vector<uint32_t> timeouts;
  /// AP reported by currentAp() while connected (channel 0: unknown).
  WifiAp ap{6};
  const char* ssidName = "testnet";
  FakeClock* clock = nullptr;   ///< optional: join() advances it
  uint32_t connectCostMs = 0;
  /// Called at the start of every join() (e.g. to inspect the store
  /// right before network I/O).
  std::function<void()> onConnect;

  WifiResult join(const WifiAp* hint, uint32_t timeoutMs) override {
    if (connected) return WifiResult::Connected;
    ++connects;
    hints.push_back(hint != nullptr ? *hint : WifiAp{});
    timeouts.push_back(timeoutMs);
    if (onConnect) onConnect();
    if (clock != nullptr) clock->advanceMs(connectCostMs);
    WifiResult r = result;
    if (!script.empty()) {
      r = script.front();
      script.pop_front();
    }
    connected = r == WifiResult::Connected;
    return r;
  }
  void disconnect() override {
    ++disconnects;
    connected = false;
  }
  bool currentAp(WifiAp& out) override {
    if (!connected || ap.channel == 0) return false;
    out = ap;
    return true;
  }
  bool isConnected() override { return connected; }
  int16_t rssi() override { return connected ? -55 : 0; }
  const char* ssid() override { return ssidName; }
  void powerOff() override {
    ++powerOffs;
    connected = false;
  }
  // Device config (setCredentials()) and scans.
  std::string ssidSet;
  std::string passwordSet;
  unsigned credentialSets = 0;
  void setCredentials(const char* s, const char* p) override {
    ssidSet = s;
    passwordSet = p;
    ++credentialSets;
    ssidName = ssidSet.c_str();
  }
  /// Access points scan() reports (false: the radio cannot scan).
  std::vector<WifiScanEntry> scanAps;
  bool scanOk = true;
  unsigned scans = 0;
  bool scan(WifiScanList& out, uint32_t /*timeoutMs*/) override {
    ++scans;
    out = WifiScanList{};
    for (const WifiScanEntry& e : scanAps) out.add(e);
    return scanOk;
  }
};

class FakeTimeSync : public ITimeSync {
 public:
  bool ok = true;
  int64_t epoch = 1797292800;  // 2026-12-15T00:00:00Z
  unsigned syncs = 0;
  std::string server;  ///< setServer()
  void setServer(const char* host) override { server = host; }
  bool sync(uint32_t /*timeoutMs*/, int64_t& out) override {
    ++syncs;
    if (!ok) return false;
    out = epoch;
    return true;
  }
};

class FakePower : public IPower {
 public:
  WakeCause cause = WakeCause::PowerOn;
  /// Cause reported after the next sleep() (then reset to Timer).
  WakeCause nextCause = WakeCause::Timer;
  std::vector<uint32_t> sleeps;
  unsigned feeds = 0;
  FakeClock* clock = nullptr;  ///< optional: sleep() advances it
  bool usbHost = false;
  MotionWake motion;           ///< last setMotionWake()
  unsigned motionSets = 0;

  WakeCause wakeCause() override { return cause; }
  void setMotionWake(const MotionWake& m) override {
    motion = m;
    ++motionSets;
  }
  void sleep(uint32_t seconds) override {
    sleeps.push_back(seconds);
    cause = nextCause;
    nextCause = WakeCause::Timer;
    if (clock != nullptr) clock->advanceMs(seconds * 1000u);
  }
  void feedWatchdog() override { ++feeds; }
  bool usbHostActive() override { return usbHost; }
};

/// Scripted touch panel: read() returns the queued samples one by one,
/// then "not touched".
class FakeTouch : public ITouch {
 public:
  std::deque<TouchSample> samples;
  TouchCalibration calibration;
  unsigned calibrations = 0;  ///< setCalibration() calls
  bool flipped = false;

  TouchSample read() override {
    if (samples.empty()) return TouchSample{};
    TouchSample s = samples.front();
    samples.pop_front();
    return s;
  }
  bool calibratable() const override { return true; }
  void setCalibration(const TouchCalibration& c) override {
    calibration = c;
    ++calibrations;
  }
  void setFlipped(bool f) override { flipped = f; }

  /// A short tap at (x, y): one pressed sample, then the release.
  void tap(int16_t x = 100, int16_t y = 100) {
    TouchSample s;
    s.pressed = true;
    s.point = TouchPoint{x, y};
    samples.push_back(s);
    s.pressed = false;
    samples.push_back(s);
  }
};

class FakeBuzzer : public IBuzzer {
 public:
  std::vector<BeepPattern> played;
  bool isBusy = false;
  unsigned stops = 0;
  std::vector<uint8_t> volumes;  ///< every setVolume() call
  void play(BeepPattern p) override { played.push_back(p); }
  void update() override {}
  bool busy() override { return isBusy; }
  void stop() override { ++stops; }
  void setVolume(uint8_t percent) override { volumes.push_back(percent); }
};

/// Defaults to a discharging Battery Chassis (battery mode); see onCable()
/// and noChassis() for external power.
class FakeBattery : public IBattery {
 public:
  BatteryInfo info = discharging();
  unsigned reads = 0;
  unsigned failReads = 0;  ///< the next N reads see no gauge (I2C glitch)
  BatteryInfo read() override {
    ++reads;
    if (failReads > 0) {
      --failReads;
      return noChassis();
    }
    return info;
  }

  static BatteryInfo discharging() {
    BatteryInfo b;
    b.present = true;
    b.percent = 76;
    b.millivolts = 3912;
    b.currentMa = -110;
    return b;
  }
  /// Full battery resting on the cable.
  static BatteryInfo onCable() {
    BatteryInfo b = discharging();
    b.percent = 100;
    b.millivolts = 4180;
    b.currentMa = 0;
    return b;
  }
  /// Charger on the Battery Chassis port: the only "on the cable" signal
  /// that counts with a chassis (a USB host alone does not charge).
  static BatteryInfo charging() {
    BatteryInfo b = onCable();
    b.charging = true;
    b.currentMa = 250;
    return b;
  }
  static BatteryInfo noChassis() { return BatteryInfo{}; }
  /// MAX17043: no current sense, no rate, only the fine charge (1/256 %).
  static BatteryInfo socGauge(uint16_t socQ8) {
    BatteryInfo b = discharging();
    b.percent = static_cast<uint8_t>(socQ8 >> 8);
    b.currentMa = 0;
    b.currentKnown = false;
    b.mahKnown = false;
    b.socQ8 = socQ8;
    b.socQ8Known = true;
    return b;
  }
  /// MAX17048: no current sense, charge rate only (`rate` in 0.1 %/h).
  static BatteryInfo voltageGauge(int16_t rate, bool charging) {
    BatteryInfo b = discharging();
    b.currentMa = 0;
    b.currentKnown = false;
    b.remainingMah = 0;
    b.fullMah = 0;
    b.mahKnown = false;
    b.rateKnown = true;
    b.rateDeciPctPerHour = rate;
    b.charging = charging;
    return b;
  }
};

/// Records view calls as short strings ("on", "off", "conn", "data",
/// "alerts", "touch:down", "touch:up", "action:<n>"). tick() returns
/// `nextAction` once (the user's request).
class RecordingView : public IView {
 public:
  std::vector<std::string> calls;
  ViewModel last;
  bool displayOn = false;
  uint8_t pageValue = 0;
  ViewAction nextAction = ViewAction::None;
  SettingEdit nextEdit;      ///< reported by settingEdit()
  Settings applied;          ///< last applySettings()
  unsigned applies = 0;
  uint8_t brightness = 0;    ///< last setBrightness()

  void setDisplayOn(bool on) override {
    displayOn = on;
    calls.push_back(on ? "on" : "off");
  }
  void showConnection(const ViewModel& m) override {
    last = m;
    calls.push_back("conn");
  }
  void showData(const ViewModel& m) override {
    last = m;
    calls.push_back("data");
  }
  void showAlerts(const ViewModel& m) override {
    last = m;
    calls.push_back("alerts");
  }
  TouchCalibration nextCalibration;  ///< reported by calibration()
  unsigned ticks = 0;
  void touch(const TouchSample& s) override {
    calls.push_back(s.pressed ? "touch:down" : "touch:up");
  }
  /// Runs inside tick(), before the action is returned (what the GUI does
  /// in its event handlers, e.g. a config change).
  std::function<void()> onTick;
  ViewAction tick(const ViewModel& /*m*/) override {
    ++ticks;
    if (onTick) onTick();
    ViewAction a = nextAction;
    nextAction = ViewAction::None;
    if (a != ViewAction::None) {
      calls.push_back(std::string("action:") + std::to_string(static_cast<int>(a)));
    }
    return a;
  }
  TouchCalibration calibration() const override { return nextCalibration; }
  uint8_t page() const override { return pageValue; }
  void restorePage(uint8_t p) override { pageValue = p; }
  /// Camera: cameraSink() hands out `sink` for `cameraPrinter` (null = none
  /// requested); showCamera() records "camera:<FetchError>".
  ISnapshotSink* sink = nullptr;
  int32_t cameraPrinter = 0;
  FetchResult cameraResult;
  ISnapshotSink* cameraSink(int32_t& printerId) override {
    printerId = cameraPrinter;
    return sink;
  }
  void showCamera(const FetchResult& r, const ViewModel& m) override {
    last = m;
    cameraResult = r;
    calls.push_back(std::string("camera:") + fetchErrorName(r.error));
  }
  SettingEdit settingEdit() const override { return nextEdit; }
  void applySettings(const Settings& s) override {
    applied = s;
    ++applies;
  }
  void setBrightness(uint8_t percent) override { brightness = percent; }
  /// showOta(): records "ota:<phase>" and the status of every call.
  std::vector<OtaStatus> otaShown;
  void showOta(const ViewModel& m) override {
    last = m;
    otaShown.push_back(m.ota);
    calls.push_back(std::string("ota:") + otaPhaseName(m.ota.phase));
  }

  bool saw(const char* what) const {
    for (const std::string& c : calls) {
      if (c == what) return true;
    }
    return false;
  }
  size_t count(const char* what) const {
    size_t n = 0;
    for (const std::string& c : calls) n += c == what ? 1 : 0;
    return n;
  }
};

}  // namespace pocket
