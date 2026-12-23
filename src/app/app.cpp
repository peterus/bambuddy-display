#include "app/app.h"

#include <stdio.h>
#include <string.h>

#include <initializer_list>

#include "app/ui_adapter.h"
#include "core/version.h"

namespace pocket {

const char* stepStateName(StepState s) {
  switch (s) {
    case StepState::Pending:
      return "pending";
    case StepState::Running:
      return "running";
    case StepState::Ok:
      return "ok";
    case StepState::Failed:
      return "failed";
    case StepState::Skipped:
      return "skipped";
  }
  return "?";
}

const char* appModeName(AppMode m) {
  switch (m) {
    case AppMode::Boot:
      return "Boot";
    case AppMode::Interactive:
      return "Interactive";
    case AppMode::Alerting:
      return "Alerting";
    case AppMode::Sleeping:
      return "Sleeping";
  }
  return "?";
}

namespace {

template <typename T>
void bump(T& counter) {
  if (counter != static_cast<T>(~T(0))) ++counter;
}

/// Most urgent pattern among the events (Problem > Done > Short).
BeepPattern patternFor(const AlertEventList& events) {
  BeepPattern p = BeepPattern::Short;
  for (uint8_t i = 0; i < events.count; ++i) {
    switch (alertTone(events.items[i].kind)) {
      case AlertTone::Problem:
        return BeepPattern::Problem;
      case AlertTone::Done:
        p = BeepPattern::Done;
        break;
      case AlertTone::PreFinish:
        break;
    }
  }
  return p;
}

/// Stand-in when the board has no settings flash: every access fails.
class NoFlash : public INorFlash {
 public:
  uint32_t size() override { return 0; }
  uint32_t sectorSize() override { return 0; }
  bool read(uint32_t, void*, size_t) override { return false; }
  bool program(uint32_t, const void*, size_t) override { return false; }
  bool eraseSector(uint32_t) override { return false; }
};

NoFlash g_noFlash;

INorFlash& flashOf(const AppExtras& x) { return x.flash != nullptr ? *x.flash : g_noFlash; }

/// The settings an AppConfig stands for (the defaults of the settings pages).
Settings settingsFrom(const AppConfig& c) {
  Settings s;
  s.pollIntervalMin = static_cast<uint16_t>(c.scheduler.pollIntervalSec / 60);
  s.idleTimeoutSec = static_cast<uint16_t>(c.idleTimeoutSec);
  s.quietEnabled = c.quietHours.enabled;
  s.quietStartMin = c.quietHours.startMin;
  s.quietEndMin = c.quietHours.endMin;
  s.preFinishLeadMin = c.scheduler.preFinishLeadMin;
  s.mainsMode = c.mainsMode;
  s.mainsRefreshSec = static_cast<uint16_t>(c.mainsRefreshSec);
  return s;
}

/// The touch calibration stored in `s` (config.h defaults if none).
TouchCalibration calibrationOf(const Settings& s) {
  TouchCalibration c;
  if (s.touchCalibrated) {
    c.rawXLeft = s.touchXLeft;
    c.rawXRight = s.touchXRight;
    c.rawYTop = s.touchYTop;
    c.rawYBottom = s.touchYBottom;
    c.swapXY = s.touchSwapXY;
  }
  return c;
}

}  // namespace

App::App(const AppDeps& deps, const AppConfig& cfg, const AppExtras& extras)
    : d_(deps),
      tone_(deps.buzzer, extras.speaker),
      base_(cfg),
      cfg_(cfg),
      x_(extras),
      settings_(settingsFrom(cfg)),
      settingsLog_(flashOf(extras), 0, kFlashLogSectors, kFlashSlotBytes),
      learnedLog_(flashOf(extras), kFlashLogSectors, kFlashLogSectors, kFlashSlotBytes),
      powerFilter_(cfg.power) {
  model_.poll = &state_.lastGoodPoll;
  model_.queue = &queue_;
  model_.ams = &ams_;
  model_.history = &history_;
  model_.alerts = &state_.log;
  model_.settings = &settings_;
  model_.device.firmware = kFirmwareVersion;
  model_.tz = &cfg_.timeZone;
}

int64_t App::now() { return d_.clock.nowEpoch(); }

uint32_t App::awakeMs() { return d_.clock.millis() - wakeStartMs_; }

void App::begin() {
  // The data source id comes from the config: before the state is loaded.
  if (x_.config != nullptr) applyStoredConfig();
  loadResult_ = loadRecord(d_.store, kPersistentStateVersion, state_);
  if (loadResult_ == LoadResult::Ok && state_.sourceId != cfg_.sourceId) {
    resetValue(state_);
    loadResult_ = LoadResult::Empty;
  }
  state_.sourceId = cfg_.sourceId;

  // Settings: the backup-RAM copy, else (power-on, version change) flash.
  if (loadResult_ == LoadResult::Ok && state_.settingsValid) {
    settings_ = state_.settings;
    // Not probed (no settings-store access on a normal wake): the last
    // known health.
    flashOk_ = x_.flash != nullptr && !state_.flashFailed;
  } else if (x_.flash != nullptr) {
    Settings stored = settings_;
    settingsLoad_ = settingsLog_.loadValue(kSettingsVersion, stored);
    if (settingsLoad_ == LoadResult::BadVersion) {
      // A record of an earlier firmware: its fields are a prefix of
      // Settings, the ones added since keep their defaults.
      // Version 3 saved a padding byte where toneOutput is now: only its
      // fields are copied.
      Settings old = settings_;
      uint8_t v3[kSettingsV3RecordBytes];
      bool ok = settingsLog_.load(kSettingsV3, v3, sizeof v3) == LoadResult::Ok;
      if (ok) {
        memcpy(static_cast<void*>(&old), v3, kSettingsV3Bytes);
      } else {
        ok = settingsLog_.load(kSettingsV2, &old, kSettingsV2Bytes) == LoadResult::Ok;
      }
      if (ok) {
        stored = old;
        settingsLoad_ = LoadResult::Ok;
      }
    }
    flashOk_ = settingsLoad_ != LoadResult::StoreError;
    state_.flashFailed = !flashOk_;
    if (settingsLoad_ == LoadResult::Ok) settings_ = stored;
    LearnedValues learned;
    if (loadResult_ != LoadResult::Ok &&
        learnedLog_.loadValue(kLearnedVersion, learned) == LoadResult::Ok) {
      state_.battery = learned.battery;
      // Keep the learned rate, not the measuring window: the time the
      // device was off (or a swapped battery) is no consumption.
      state_.battery.anchorEpoch = 0;
      state_.battery.anchorMah = 0;
      state_.rtc = learned.rtc;
    }
  }
  sanitize(settings_);
  state_.settings = settings_;
  state_.settingsValid = true;
  // An edit whose save did not happen before the last reset or sleep.
  settingsDirty_ = state_.settingsUnsaved && x_.flash != nullptr &&
                   state_.settingsSaveFails < kMaxSettingsSaveTries;
  settingsChangedMs_ = d_.clock.millis();
  applySettings();
  d_.view.restorePage(state_.viewPage);
  wake(d_.power.wakeCause());
}

void App::applySettings() {
  const Settings& s = settings_;
  cfg_.scheduler.pollIntervalSec = s.pollIntervalSec();
  cfg_.scheduler.preFinishLeadMin = s.preFinishLeadMin;
  cfg_.scheduler.preFinishWake = s.alertEnabled(AlertKind::PreFinish);
  cfg_.alerts.preFinishLeadMin = s.preFinishLeadMin;
  cfg_.idleTimeoutSec = s.idleTimeoutSec;
  cfg_.quietHours.enabled = s.quietEnabled;
  cfg_.quietHours.startMin = s.quietStartMin;
  cfg_.quietHours.endMin = s.quietEndMin;
  cfg_.mainsMode = s.mainsMode;
  cfg_.mainsRefreshSec = s.mainsRefreshSec;
  d_.view.applySettings(s);
  d_.touch.setFlipped(s.flipped);
  d_.touch.setCalibration(calibrationOf(s));
  tone_.select(s.toneOutput, s.volume);
  if (!s.mainsMode && (mains_ || powerFilter_.pending())) {
    // Switched off: back to the battery rules at once.
    powerFilter_ = PowerSourceFilter(cfg_.power);
    if (mains_) onPowerChange();
  }
  updateBrightness(d_.clock.millis(), true);
}

namespace {

/// crc32 over NUL-terminated strings (the NUL separates them).
uint32_t hashStrings(std::initializer_list<const char*> parts) {
  uint32_t h = 0;
  for (const char* p : parts) h = crc32(p, strlen(p) + 1, h);
  return h;
}

}  // namespace

void App::applyStoredConfig() { applyDeviceConfig(x_.config->current(), true); }

void App::applyDeviceConfig(const DeviceConfig& c, bool atBoot) {
  const uint32_t wifiHash = hashStrings({c.wifiSsid, c.wifiPassword});
  const uint32_t serverHash = hashStrings({c.serverUrl, c.apiKey});
  const uint32_t ntpHash = hashStrings({c.ntpServer});
  char tzBuf[8];
  snprintf(tzBuf, sizeof tzBuf, "%d%c", static_cast<int>(c.utcOffsetMin), c.euDst ? 'D' : 'S');
  const uint32_t tzHash = hashStrings({c.timeZone, tzBuf});
  const bool wifiChanged = atBoot || wifiHash != wifiHash_;
  const bool serverChanged = atBoot || serverHash != serverHash_;
  const bool ntpChanged = atBoot || ntpHash != ntpHash_;
  const bool tzChanged = atBoot || tzHash != tzHash_;
  wifiHash_ = wifiHash;
  serverHash_ = serverHash;
  ntpHash_ = ntpHash;
  tzHash_ = tzHash;
  configured_ = configComplete(c);

  if (wifiChanged) {
    d_.wifi.setCredentials(c.wifiSsid, c.wifiPassword);
    model_.connection.ssid = d_.wifi.ssid();
  }
  if (serverChanged) {
    d_.client.setServer(c.serverUrl, c.apiKey);
    formatServerLabel(c.serverUrl, serverLabel_, sizeof serverLabel_);
    model_.server = serverLabel_;
  }
  if (ntpChanged) d_.timeSync.setServer(c.ntpServer);
  if (tzChanged) {
    d_.client.setTimeZoneName(c.timeZone);
    TimeZone tz;
    tz.utcOffsetMin = c.utcOffsetMin;
    tz.euDst = c.euDst;
    cfg_.timeZone = base_.timeZone = tz;
  }
  const uint32_t sourceId = configSourceId(c);
  if (atBoot) {
    cfg_.sourceId = base_.sourceId = sourceId;
    return;
  }

  if (wifiChanged) {
    // Another network: drop the link to the old one and its channel.
    d_.wifi.disconnect();
    resetValue(state_.wifi);
    model_.device.ip[0] = '\0';
  }
  if (sourceId != cfg_.sourceId) {
    // Another server: its data, alerts and history are not this one's (as
    // a reboot with another source would drop them, see begin()).
    cfg_.sourceId = base_.sourceId = state_.sourceId = sourceId;
    resetValue(state_.lastGoodPoll);
    state_.lastSuccessEpoch = 0;
    resetValue(state_.alerts);
    resetValue(state_.log);
    resetValue(current_);
    queueValid_ = amsValid_ = historyValid_ = false;
    resetValue(events_);
    if (mode_ == AppMode::Alerting) {
      tone_.stop();
      alertBeeping_ = false;
      enterInteractive();
    }
  }
  if (ntpChanged) ntpTried_ = false;
  if (tzChanged) {
    historyValid_ = false;
    historyForce_ = true;
  }
  if (wifiChanged || serverChanged || ntpChanged || tzChanged) configRefresh_ = true;
  persist();
}

void App::pollConfig(bool scans) {
  if (x_.config == nullptr) return;
  if (scans && x_.config->takeScanRequest()) {
    WifiScanList list;
    const bool ok = d_.wifi.scan(list, config::kWifiScanTimeoutMs);
    d_.power.feedWatchdog();
    x_.config->publishScan(list, ok);
  }
  DeviceConfig c;
  if (!x_.config->takeChange(c)) return;
  x_.config->save(c);
  d_.power.feedWatchdog();
  applyDeviceConfig(c, false);
}

void App::onSettingsChanged() {
  applySettings();
  state_.settings = settings_;
  state_.settingsUnsaved = true;
  settingsDirty_ = true;
  state_.settingsSaveFails = 0;
  settingsChangedMs_ = d_.clock.millis();
}

void App::saveSettings() {
  if (x_.flash == nullptr) {
    settingsDirty_ = false;
    state_.settingsUnsaved = false;
    return;
  }
  flashOk_ = settingsLog_.saveValue(kSettingsVersion, settings_);
  state_.flashFailed = !flashOk_;
  state_.settingsUnsaved = !flashOk_;
  // A failed save is retried (after the save delay, or on the next wake)
  // at most kMaxSettingsSaveTries times in total: a broken flash must not
  // cost an erase attempt on every wake. A new edit starts over.
  if (flashOk_) {
    state_.settingsSaveFails = 0;
  } else if (state_.settingsSaveFails < 0xFF) {
    ++state_.settingsSaveFails;
  }
  settingsDirty_ = !flashOk_ && state_.settingsSaveFails < kMaxSettingsSaveTries;
  settingsChangedMs_ = d_.clock.millis();
  persist();  // the unsaved / health flags
  d_.power.feedWatchdog();
}

void App::checkpointLearned(bool force) {
  if (x_.flash == nullptr) return;
  const int64_t t = now();
  if (t <= 0 || (!force && state_.learnedSavedEpoch > 0 &&
                 t - state_.learnedSavedEpoch < static_cast<int64_t>(config::kLearnedCheckpointSec))) {
    return;
  }
  if (state_.battery.windows == 0 && state_.rtc.samples == 0) return;  // nothing learned
  LearnedValues v;
  v.battery = state_.battery;
  v.rtc = state_.rtc;
  // Counts as done even if it failed: retried at the next checkpoint, not
  // on every cycle (a broken flash would otherwise be hammered).
  learnedLog_.saveValue(kLearnedVersion, v);
  state_.learnedSavedEpoch = t;
  d_.power.feedWatchdog();
}

void App::updateBrightness(uint32_t ms, bool immediate) {
  if (!settings_.autoBrightness || x_.light == nullptr) {
    d_.view.setBrightness(settings_.brightness);
    return;
  }
  if (!displayOn_) return;
  if (!immediate && ms - lastLightMs_ < config::kLightSampleMs) return;
  if (immediate) brightness_.reset();
  lastLightMs_ = ms;
  d_.view.setBrightness(brightness_.update(x_.light->read(), ms));
}

int32_t App::minutesLeft() const {
  if (!lastBattery_.present || lastExternal_) return -1;
  return minutesToEmpty(state_.battery, chargeUnits(lastBattery_.remainingMah, lastBattery_.percent, lastBattery_.mahKnown));
}

void App::wake(WakeCause cause) {
  wakeStartMs_ = d_.clock.millis();
  lastInputMs_ = wakeStartMs_;
  resetValue(current_);
  queueValid_ = false;
  amsValid_ = false;
  historyValid_ = false;
  historyTried_ = false;
  ntpTried_ = false;
  resetValue(events_);
  model_.connection = ConnectionView{};
  model_.connection.ssid = d_.wifi.ssid();
  model_.device.wakeCause = cause;

  DeviceCounters& c = state_.counters;
  bump(c.wakes);
  switch (cause) {
    case WakeCause::Timer:
      bump(c.timerWakes);
      break;
    case WakeCause::Button:
      bump(c.buttonWakes);
      state_.motionStreak = 0;
      break;
    case WakeCause::Motion:
      bump(c.motionWakes);
      if (!quietNow()) bump(state_.motionStreak);
      break;
    case WakeCause::Watchdog:
      bump(c.watchdogResets);
      bump(state_.watchdogStreak);
      // The hang may have been the fast reconnect itself: search the network
      // instead of retrying the cached AP.
      resetValue(state_.wifi);
      break;
    case WakeCause::PowerOn:
      state_.motionStreak = 0;
      // A board without a fuel gauge only ever cold-boots: report mains
      // from the first sample, not after the debounce.
      powerFilter_.armColdBoot();
      break;
  }
  // Picked up: like a key wake (display on, refresh). Except in quiet hours
  // (a sleep armed in the evening can end after quiet start): then it is a
  // background wake, and the next sleep is not armed (goToSleep()).
  const bool motionLit = cause == WakeCause::Motion && !quietNow();
  interactiveWake_ = cause == WakeCause::Button || motionLit || cause == WakeCause::PowerOn;
  inputSeen_ = interactiveWake_;

  if (!interactiveWake_ && state_.watchdogStreak >= kMaxWatchdogStreak) {
    // The radio hung repeatedly: don't touch it now, retry after a poll
    // interval. Reset the streak so the next wake tries again.
    state_.watchdogStreak = 0;
    bump(c.pollFailures);
    current_.outcome = PollOutcome::Unreachable;
    current_.epoch = now();
    samplePower();  // for the power log; no radio involved
    logWake();
    goToSleep();
    return;
  }
  // Persist the counters (and watchdog streak) before risky network I/O.
  persist();
  samplePower();
  logWake();

  if (interactiveWake_) {
    setDisplay(true);
    refreshModel();
    d_.view.showConnection(model_);
  }

  const uint8_t newEvents = runCycle(interactiveWake_, true);
  if (powerFilter_.mains() != mains_) onPowerChange();
  if (newEvents > 0) {
    enterAlerting();
  } else if (interactiveWake_) {
    enterInteractive();
    refreshModel();
    if (state_.log.unacknowledgedCount() > 0) {
      d_.view.showAlerts(model_);
    } else {
      d_.view.showData(model_);
    }
  } else if (mains_ || (powerFilter_.pending() && !powerFilter_.pendingWeak())) {
    // Background wake on (maybe) external power: stay awake, display off
    // until the mains display policy (or a key) switches it on. A resting
    // battery current alone does not count here: right after the wake it
    // may be a stale reading of the sleeping fuel gauge.
    enterInteractive();
    if (mains_) applyMainsDisplay(d_.clock.millis());
  } else {
    goToSleep();
  }
}

BatteryInfo App::readBattery() {
  BatteryInfo b = d_.battery.read();
  // A gauge with neither current sense nor a rate (MAX17043): the rate and
  // the charging decision come from its charge over time, kept across sleeps.
  if (b.present && b.socQ8Known && !b.rateKnown && !b.currentKnown) {
    observeSoc(state_.socTrend, now(), b.socQ8);
    b.rateKnown = state_.socTrend.rateKnown;
    b.rateDeciPctPerHour = state_.socTrend.rateDeciPctPerHour;
    b.charging = state_.socTrend.charging;
  }
  return b;
}

void App::samplePower() {
  const BatteryInfo b = readBattery();
  model_.device.battery = b;
  lastBattery_ = b;
  if (b.present) batterySeen_ = true;
  PowerSample s;
  s.batteryPresent = b.present;
  s.charging = b.charging;
  s.currentMa = b.currentMa;
  s.currentKnown = b.currentKnown;
  s.usbHost = d_.power.usbHostActive();
  if (b.present) {
    // Charging or on the cable (also with mains mode switched off, e.g. a
    // full battery on a PC port): not a consumption window.
    const bool external = mains_ || b.charging || (b.currentKnown && b.currentMa > 0);
    lastExternal_ = external;
    // A full cell in percent units (MAX17048) may rest on the charger with
    // rate 0 and "not charging": no consumption window for the learner (the
    // display still shows battery rules, as it cannot tell).
    const bool full = !b.mahKnown && b.percent >= 100;
    observe(state_.battery, estimateConfigFor(b.mahKnown), now(),
            chargeUnits(b.remainingMah, b.percent, b.mahKnown), external || full);
  }
  lastPowerSampleMs_ = d_.clock.millis();
  if (cfg_.mainsMode) powerFilter_.update(s, lastPowerSampleMs_);
}

void App::onPowerChange() {
  mains_ = powerFilter_.mains();
  model_.device.mains = mains_;
  if (mains_) return;  // the mains display policy takes over in loop()
  // Unplugged: battery rules from now on, starting with a full idle period
  // on a lit display (awake on battery means the display is on).
  inputSeen_ = true;
  lastInputMs_ = d_.clock.millis();
  if (!displayOn_ && (mode_ == AppMode::Interactive || mode_ == AppMode::Alerting)) {
    setDisplay(true);
    showCurrent();
  }
}

bool App::quietNow() {
  const int64_t t = now();
  // Without a valid clock quiet hours are unknown: keep the display on.
  return t > 0 && isQuietTime(t, cfg_.timeZone, cfg_.quietHours);
}

void App::applyMainsDisplay(uint32_t ms) {
  // Forget the input once its idle period is over, so the millis() wrap
  // (~49.7 days) cannot bring it back.
  if (inputSeen_ && ms - lastInputMs_ >= cfg_.idleTimeoutSec * 1000u) inputSeen_ = false;
  const bool recentInput = inputSeen_;
  const bool want = mode_ == AppMode::Alerting || recentInput || !quietNow();
  if (want == displayOn_) return;
  setDisplay(want);
  if (want) showCurrent();
}

void App::setDisplay(bool on) {
  displayOn_ = on;
  if (on) updateBrightness(d_.clock.millis(), true);
  d_.view.setDisplayOn(on);
}

void App::showCurrent() {
  refreshModel();
  if (mode_ == AppMode::Alerting || state_.log.unacknowledgedCount() > 0) {
    d_.view.showAlerts(model_);
  } else {
    d_.view.showData(model_);
  }
}

void App::connectWifi(bool showSteps) {
  ConnectionView& cv = model_.connection;
  if (!configured_) {
    // Nothing to join (or no server to talk to): no radio time spent.
    cv.wifi = StepState::Failed;
    cv.wifiResult = WifiResult::NotConfigured;
    return;
  }
  if (d_.wifi.isConnected()) {
    cv.wifi = StepState::Ok;
    return;
  }
  cv.wifi = StepState::Running;
  if (showSteps) {
    refreshModel();
    d_.view.showConnection(model_);
  }
  const uint32_t start = d_.clock.millis();
  const WifiJoinOutcome o = joinWifi(d_.wifi, state_.wifi, cfg_.wifi);
  d_.power.feedWatchdog();
  cv.wifiJoinMs = d_.clock.millis() - start;
  cv.wifiJoinPath = o.path;
  cv.wifiAttempts = o.attempts;
  const WifiResult r = o.result;
  cv.wifiResult = r;
  if (r == WifiResult::Connected) {
    cv.wifi = StepState::Ok;
  } else {
    cv.wifi = StepState::Failed;
    bump(state_.counters.wifiFailures);
  }
}

void App::syncTime() {
  int64_t epoch = 0;
  if (d_.timeSync.sync(cfg_.ntpTimeoutMs, epoch)) {
    const int64_t before = d_.clock.nowEpoch();
    if (before > 0) {
      int64_t diff = before - epoch;
      if (diff > INT32_MAX) diff = INT32_MAX;
      if (diff < INT32_MIN) diff = INT32_MIN;
      state_.clockCorrectionSec = static_cast<int32_t>(diff);
      // The RTC was set to lastSyncEpoch then: it counted before − last
      // ticks while epoch − last seconds really passed. Every wake syncs,
      // so one gap is often shorter than the rate needs (a 5-min poll):
      // gaps are summed until the window is long enough.
      const int64_t ticks = before - state_.lastSyncEpoch;
      const int64_t real = epoch - state_.lastSyncEpoch;
      const int64_t maxGap = 7 * 24 * 3600;
      if (state_.lastSyncEpoch > 0 && ticks > 0 && real > 0 && ticks < maxGap && real < maxGap) {
        state_.rtcWindowTicks += static_cast<int32_t>(ticks);
        state_.rtcWindowReal += static_cast<int32_t>(real);
        const RtcRateConfig rc;
        if (state_.rtcWindowTicks >= rc.minWindowSec && state_.rtcWindowReal >= rc.minWindowSec) {
          observeSync(state_.rtc, state_.rtcWindowTicks, state_.rtcWindowReal, rc);
          state_.rtcWindowTicks = state_.rtcWindowReal = 0;
        }
      } else {
        state_.rtcWindowTicks = state_.rtcWindowReal = 0;  // clock jump / first sync
      }
    } else {
      state_.rtcWindowTicks = state_.rtcWindowReal = 0;  // RTC was not running (power-on)
    }
    state_.lastSyncEpoch = epoch;
    d_.clock.setEpoch(epoch);
    model_.connection.timeSynced = true;
  } else {
    bump(state_.counters.ntpFailures);
  }
  d_.power.feedWatchdog();
}

uint8_t App::runCycle(bool showSteps, bool firstOfWake) {
  if (firstOfWake) lastScheduledPollMs_ = d_.clock.millis();
  ConnectionView& cv = model_.connection;
  cv.server = cv.apiKey = cv.data = StepState::Pending;
  connectWifi(showSteps);

  if (cv.wifi == StepState::Ok) {
    cv.rssi = d_.wifi.rssi();
    model_.device.rssi = cv.rssi;
    // A co-processor call for the info page: per cycle, and only while the
    // display is on (no extra eRPC on background wakes).
    if (displayOn_) d_.wifi.localIp(model_.device.ip, sizeof model_.device.ip);
    // One SNTP attempt per wake: refreshes while awake reuse a success and
    // do not retry (and re-count) a failure every kInteractiveRefreshSec.
    // On external power the wake never ends: repeat it now and then.
    if (!ntpTried_ ||
        (mains_ && d_.clock.millis() - lastNtpMs_ >= cfg_.mainsNtpResyncSec * 1000u)) {
      ntpTried_ = true;
      lastNtpMs_ = d_.clock.millis();
      syncTime();
    }
    cv.server = StepState::Running;
    if (showSteps) {
      refreshModel();
      d_.view.showConnection(model_);
    }
    pollAll(d_.client, now(), current_, &ams_);
    d_.power.feedWatchdog();
  } else {
    model_.device.ip[0] = '\0';
    resetValue(current_);
    current_.epoch = now();
    current_.outcome = PollOutcome::Unreachable;
    cv.server = cv.apiKey = cv.data = StepState::Skipped;
  }
  cv.outcome = current_.outcome;

  if (cv.wifi == StepState::Ok) {
    switch (current_.outcome) {
      case PollOutcome::Ok:
        cv.server = cv.apiKey = cv.data = StepState::Ok;
        break;
      case PollOutcome::Unreachable:
        cv.server = StepState::Failed;
        cv.apiKey = cv.data = StepState::Skipped;
        break;
      case PollOutcome::Unauthorized:
        cv.server = StepState::Ok;
        cv.apiKey = StepState::Failed;
        cv.data = StepState::Skipped;
        break;
      case PollOutcome::Error:
        cv.server = cv.apiKey = StepState::Ok;
        cv.data = StepState::Failed;
        break;
    }
  }

  if (configured_) bump(state_.counters.polls);
  if (current_.outcome == PollOutcome::Ok) {
    state_.lastGoodPoll = current_;
    state_.lastSuccessEpoch = current_.epoch;
    fetchQueue();
    amsValid_ = true;
    fetchHistory(historyForce_);
  } else {
    queueValid_ = false;
    amsValid_ = false;
    if (configured_) bump(state_.counters.pollFailures);
  }
  historyForce_ = false;

  if (!configured_) {
    // Not a failing server: none is set up. No alert, nothing logged.
    resetValue(events_);
  } else if (current_.outcome == PollOutcome::Ok || firstOfWake) {
    evaluateAlerts(current_, cfg_.alerts, state_.alerts, events_);
    // Switched-off kinds still update the engine state (no re-alert when
    // switched on again) but are not shown, logged or beeped.
    filterAlerts(settings_, events_);
    state_.log.pushAll(events_);
  } else {
    // Failed refreshes while awake (every kInteractiveRefreshSec) must not
    // count towards the "N failed polls in a row" server alert, which is
    // meant per scheduled poll; the user sees the failure on screen anyway.
    resetValue(events_);
  }
  samplePower();
  lastPollMs_ = d_.clock.millis();
  // The cycle completed: whatever hung before, the radio works again.
  state_.watchdogStreak = 0;
  checkpointLearned();
  persist();
  if (showSteps) {
    refreshModel();
    d_.view.showConnection(model_);
  }
  return events_.count;
}

void App::fetchQueue() {
  QueueSnapshot q;
  queueValid_ = d_.client.fetchPendingQueue(-1, q).ok();
  if (queueValid_) queue_ = q;
  d_.power.feedWatchdog();
}

void App::fetchHistory(bool force) {
  // Background wakes (and mains quiet hours) never pay for it; nobody would
  // look at it.
  const int64_t t = now();
  // Nor while the "Heute" page is hidden: it is the only consumer.
  if (!displayOn_ || t < kMinValidEpoch) return;
  const uint32_t ms = d_.clock.millis();
  // Failures are retried at the refresh interval too: a server without the
  // route (older Bambuddy) must not cost a request every 30 s.
  const bool due = force || !historyTried_ || (historyValid_ && t >= historyDay_.end) ||
                   ms - lastHistoryMs_ >= cfg_.historyRefreshSec * 1000u;
  if (!due) return;
  historyTried_ = true;
  lastHistoryMs_ = ms;
  char day[11];
  const LocalDay today = localDay(t, cfg_.timeZone, day, sizeof day);
  HistorySnapshot h;
  if (d_.client.fetchHistory(day, today.start, today.end, h).ok()) {
    history_ = h;
    historyDay_ = today;
    historyValid_ = true;
  } else if (t >= historyDay_.end) {
    historyValid_ = false;  // yesterday's list must not pass for today's
  }
  d_.power.feedWatchdog();
}

void App::runCamera() {
  int32_t printerId = 0;
  ISnapshotSink* sink = d_.view.cameraSink(printerId);
  if (sink == nullptr) return;
  FetchResult r{FetchError::WifiDown};
  connectWifi(false);
  if (model_.connection.wifi == StepState::Ok) {
    char token[kMaxCameraTokenLen + 1] = {};
    r = d_.client.fetchCameraToken(token, sizeof token);
    d_.power.feedWatchdog();
    // Without Bambuddy auth (or on a server without the token route, or one
    // answering it with something unusable) the snapshot works without a
    // token; a transport failure ends it here.
    if (r.error == FetchError::HttpStatus || r.error == FetchError::Unauthorized ||
        r.error == FetchError::Parse) {
      token[0] = '\0';
      r = FetchResult{};
    }
    if (r.ok()) {
      r = d_.client.fetchCameraSnapshot(printerId, token, *sink);
      d_.power.feedWatchdog();
    }
  }
  // The request may have blocked for seconds; idle starts now.
  lastInputMs_ = d_.clock.millis();
  refreshModel();
  d_.view.showCamera(r, model_);
}

void App::enterInteractive() {
  mode_ = AppMode::Interactive;
  lastInputMs_ = d_.clock.millis();
}

void App::enterAlerting() {
  mode_ = AppMode::Alerting;
  alertStartMs_ = d_.clock.millis();
  lastInputMs_ = alertStartMs_;
  setDisplay(true);
  refreshModel();
  d_.view.showAlerts(model_);
  beepForEvents();
}

void App::beepForEvents() {
  alertPattern_ = settings_.beepStyle == BeepStyle::Gentle ? BeepPattern::Short
                                                           : patternFor(events_);
  // Only one-shot for the gentle pre-finish beep; problems and "done" repeat
  // until acknowledged or kAlertBeepMaxSec (unless repeating is off).
  alertBeeping_ = settings_.beepRepeat && patternFor(events_) != BeepPattern::Short;
  const int64_t t = now();
  // Without a valid clock quiet hours are unknown: beeping is the safer
  // failure mode for an alert device.
  const bool quiet = t > 0 && isQuietTime(t, cfg_.timeZone, cfg_.quietHours);
  if (quiet || !settings_.beepEnabled) {
    alertBeeping_ = false;
    return;
  }
  tone_.play(alertPattern_);
  lastBeepMs_ = d_.clock.millis();
}

void App::goToSleep() {
  mode_ = AppMode::Sleeping;
  if (x_.phone != nullptr) x_.phone->stop();
  const int64_t t = now();
  WakePlan plan;
  int64_t seconds = cfg_.scheduler.pollIntervalSec;
  if (t > 0) {
    plan = planNextWake(current_, state_.alerts, t, cfg_.scheduler);
    seconds = plan.wakeEpoch - t;
  } else {
    // Without a wall clock, ETAs and stored finish times are meaningless:
    // just poll again after the regular interval.
    plan.wakeEpoch = 0;
    plan.reason = WakeReason::Poll;
  }
  state_.nextWake = plan;
  if (seconds < static_cast<int64_t>(cfg_.scheduler.minSleepSec)) seconds = cfg_.scheduler.minSleepSec;
  if (seconds > static_cast<int64_t>(cfg_.scheduler.pollIntervalSec)) {
    seconds = cfg_.scheduler.pollIntervalSec;
  }
  // Getting here means this wake did not hang: clear the watchdog streak.
  state_.watchdogStreak = 0;
  state_.viewPage = d_.view.page();
  if (settingsDirty_) saveSettings();
  checkpointLearned();
  persist();
  tone_.stop();
  setDisplay(false);
  d_.wifi.powerOff();
  // Not in quiet hours: a vibrating desk must not light the display at night.
  const MotionWake motion = motionWakeFor(settings_.motionWake && !quietNow(),
                                          settings_.motionSensitivity, state_.motionStreak,
                                          config::kMotionWakeMaxStreak);
  d_.power.setMotionWake(motion);
  logSleep(plan.reason, static_cast<uint32_t>(seconds), motion);
  // A config change the shell made while this was going on: into flash
  // before a deep sleep resets the MCU (no scan: the radio is off).
  pollConfig(false);
  // The RTC counts ticks of the (inaccurate) ULP oscillator: convert the
  // real sleep into ticks with the learned rate (1:1 until learned).
  d_.power.sleep(rtcTicksFor(state_.rtc, static_cast<uint32_t>(seconds)));
  // On boards where the MCU resets on wake this is not reached. If sleep()
  // returns, the next loop() pass handles the wake; doing it here would
  // recurse once per sleep.
}

void App::handleTouch(const TouchSample& t) {
  if (t.pressed) {
    lastInputMs_ = d_.clock.millis();
    inputSeen_ = true;
    state_.motionStreak = 0;  // somebody is using it: motion wakes count again
    if (alertBeeping_) {
      // Any touch silences the beeper; only the alert's button acknowledges.
      tone_.stop();
      alertBeeping_ = false;
    }
  }
  if (swallowTouch_) {
    if (!t.pressed) swallowTouch_ = false;
    return;
  }
  if (t.pressed && !displayOn_) {
    // Display off while awake (quiet hours on mains, or a background wake
    // still deciding the power source): the touch only switches it on; the
    // rest of the gesture is not passed on (no click-through).
    swallowTouch_ = true;
    touchForwarded_ = false;
    setDisplay(true);
    showCurrent();
    return;
  }
  if (!displayOn_) return;
  // Every sample while pressed (the finger moves), the release once.
  if (t.pressed || touchForwarded_) {
    d_.view.touch(t);
    touchForwarded_ = t.pressed;
  }
}

void App::startPhoneSetup() {
  if (x_.phone == nullptr) return;
  // A network stored in this pass is the one to join.
  pollConfig(false);
  bool haveWifi = true;
  if (x_.config != nullptr) {
    char ssid[kWifiSsidMax + 1];
    x_.config->get(configKeyName(ConfigKey::WifiSsid), true, ssid, sizeof ssid);
    haveWifi = ssid[0] != '\0';
  }
  // Not joined yet: the config may still be incomplete (the wizard's server
  // and key steps), which keeps the poll cycles off the radio.
  if (haveWifi && !d_.wifi.isConnected()) {
    joinWifi(d_.wifi, state_.wifi, cfg_.wifi);
    d_.power.feedWatchdog();
  }
  x_.phone->start();  // NoWifi without a connection: the GUI explains
}

void App::handleAction(ViewAction action) {
  if (action == ViewAction::None) return;
  lastInputMs_ = d_.clock.millis();
  inputSeen_ = true;
  if (action == ViewAction::Acknowledge) {
    state_.log.acknowledgeAll();
    tone_.stop();
    alertBeeping_ = false;
    persist();
    enterInteractive();
    refreshModel();
    d_.view.showData(model_);
    return;
  }
  if (action == ViewAction::Camera) {
    runCamera();
    return;
  }
  if (action == ViewAction::PhoneSetup) {
    startPhoneSetup();
    // The join may have blocked for seconds.
    lastInputMs_ = d_.clock.millis();
    return;
  }
  if (action == ViewAction::TestTone) {
    // Asked for by the user: also in quiet hours, but not over an alert.
    if (!alertBeeping_) tone_.play(BeepPattern::Done);
    return;
  }
  if (action == ViewAction::OtaCheck || action == ViewAction::OtaInstall) {
    if (action == ViewAction::OtaCheck) {
      runOtaCheck();
    } else {
      runOtaInstall();
    }
    // The step may have blocked for seconds (Wi-Fi join, download).
    lastInputMs_ = d_.clock.millis();
    return;
  }
  if (action == ViewAction::EditSetting || action == ViewAction::FactoryReset ||
      action == ViewAction::SaveCalibration) {
    if (action == ViewAction::FactoryReset) {
      settings_ = settingsFrom(base_);
      sanitize(settings_);  // as at boot: the stored record must load unchanged
      onSettingsChanged();
      saveSettings();
    } else if (action == ViewAction::SaveCalibration) {
      const TouchCalibration c = d_.view.calibration();
      Settings next = settings_;
      next.touchCalibrated = true;
      next.touchXLeft = c.rawXLeft;
      next.touchXRight = c.rawXRight;
      next.touchYTop = c.rawYTop;
      next.touchYBottom = c.rawYBottom;
      next.touchSwapXY = c.swapXY;
      // sanitize() rejects a calibration that cannot be a real panel.
      sanitize(next);
      if (next.touchCalibrated) {
        settings_ = next;
        onSettingsChanged();
      }
    } else {
      const SettingEdit e = d_.view.settingEdit();
      if (setSetting(settings_, e.id, e.value)) onSettingsChanged();
    }
    persist();
    refreshModel();
    d_.view.showData(model_);
    return;
  }
  // A config change made in this pass (the GUI's setup pages) is applied
  // first: a connection test right after it tests the new values, and is
  // the refresh the change asks for.
  pollConfig(false);
  configRefresh_ = false;
  // (A time zone change just applied keeps its forced history refresh.)
  historyForce_ = historyForce_ || action == ViewAction::RefreshNow;
  const uint8_t n = runCycle(action == ViewAction::RetryConnection, false);
  // The refresh may have blocked for seconds (Wi-Fi join); idle starts now.
  lastInputMs_ = d_.clock.millis();
  refreshModel();
  if (n > 0) {
    enterAlerting();
  } else {
    d_.view.showData(model_);
  }
}

void App::loop() {
  if (mode_ == AppMode::Sleeping) {
    wake(d_.power.wakeCause());
    return;
  }
  if (mode_ != AppMode::Interactive && mode_ != AppMode::Alerting) return;
  d_.power.feedWatchdog();
  tone_.update();
  pollConfig(true);
  if (x_.phone != nullptr) {
    x_.phone->poll();
    // The user is busy on the phone: no idle sleep, the display stays on.
    if (x_.phone->active()) lastInputMs_ = d_.clock.millis();
  }

  if (d_.clock.millis() - lastPowerSampleMs_ >= cfg_.powerSampleMs) samplePower();
  if (powerFilter_.mains() != mains_) onPowerChange();

  handleTouch(d_.touch.read());
  if (displayOn_) {
    refreshModel();
    handleAction(d_.view.tick(model_));
  }
  if (mode_ != AppMode::Interactive && mode_ != AppMode::Alerting) return;

  const uint32_t ms = d_.clock.millis();
  if (settingsDirty_ && ms - settingsChangedMs_ >= cfg_.settingsSaveDelayMs) saveSettings();
  if (displayOn_) updateBrightness(ms, false);
  if (mode_ == AppMode::Alerting) {
    const uint32_t elapsed = ms - alertStartMs_;
    if (elapsed >= cfg_.alertMaxSec * 1000u) {
      if (!mains_) {
        // Unacknowledged: stays in the log and is shown first on the next wake.
        goToSleep();
        return;
      }
      // On external power: stop beeping, keep the alert unacknowledged.
      tone_.stop();
      alertBeeping_ = false;
      mode_ = AppMode::Interactive;
    } else if (alertBeeping_ && !tone_.busy() &&
               ms - lastBeepMs_ >= cfg_.alertRepeatSec * 1000u) {
      tone_.play(alertPattern_);
      lastBeepMs_ = ms;
    }
  } else if (!mains_) {
    // Battery: a background wake (display off) has nothing more to do unless
    // strong signs of mains are being confirmed; an interactive one sleeps
    // after the idle timeout unless a change to mains is pending.
    const bool background = !displayOn_;
    const bool waitForMains =
        powerFilter_.pending() && !(background && powerFilter_.pendingWeak());
    if (!waitForMains &&
        (background || ms - lastInputMs_ >= cfg_.idleTimeoutSec * 1000u)) {
      goToSleep();
      return;
    }
  }
  if (mains_) applyMainsDisplay(ms);

  uint32_t refreshSec = cfg_.interactiveRefreshSec;
  if (mains_) {
    refreshSec = cfg_.mainsRefreshSec;
    // Wi-Fi or server down: don't block keys in a join (up to ~24 s) or an
    // HTTP timeout (kHttpTimeoutMs) every 30 s.
    const bool down = model_.connection.wifi == StepState::Failed ||
                      current_.outcome == PollOutcome::Unreachable;
    if (down && cfg_.mainsWifiRetrySec > refreshSec) {
      refreshSec = cfg_.mainsWifiRetrySec;
    }
  }
  if (configRefresh_ || ms - lastPollMs_ >= refreshSec * 1000u) {
    // On mains the wake never ends: one refresh per poll interval counts as
    // the scheduled poll, so the server alert still fires after N failures.
    const bool scheduled =
        mains_ && ms - lastScheduledPollMs_ >= cfg_.scheduler.pollIntervalSec * 1000u;
    // After a config change the user watches the steps (if the display is on).
    const bool steps = configRefresh_ && displayOn_;
    configRefresh_ = false;
    const uint8_t n = runCycle(steps, scheduled);
    if (mains_) dailyOtaCheck();
    refreshModel();
    if (n > 0) {
      enterAlerting();
    } else if (!displayOn_) {
      // Nothing to draw; the display policy runs again next pass.
    } else if (mode_ == AppMode::Alerting) {
      d_.view.showAlerts(model_);  // keep the alert on screen until ack / timeout
    } else {
      d_.view.showData(model_);
    }
    return;
  }
}

PowerEvent App::powerEvent(PowerEventType type, const BatteryInfo& b) {
  PowerEvent e;
  e.type = static_cast<uint8_t>(type);
  const int64_t t = now();
  e.epoch = t > 0 && t <= static_cast<int64_t>(UINT32_MAX) ? static_cast<uint32_t>(t) : 0;
  if (b.present) {
    e.flags |= kPowerFlagBattery;
    if (b.charging) e.flags |= kPowerFlagCharging;
    e.batPercent = b.percent;
    e.batMv = b.millivolts;
    e.batMah = b.remainingMah;
    e.avgMa = b.currentMa;
    e.standbyMa = b.standbyMa;
  }
  if (mains_) e.flags |= kPowerFlagMains;
  if (interactiveWake_) e.flags |= kPowerFlagInteractive;
  e.motionStreak = state_.motionStreak;
  const DeviceCounters& c = state_.counters;
  e.wakes = c.wakes;
  e.motionWakes = c.motionWakes;
  e.watchdogResets = c.watchdogResets;
  e.logErrors = x_.powerLog->errors();
  return e;
}

void App::logWake() {
  if (x_.powerLog == nullptr) return;
  PowerEvent e = powerEvent(PowerEventType::Wake, lastBattery_);
  e.cause = static_cast<uint8_t>(model_.device.wakeCause);
  PowerEvent before;
  lastSleepDrain_ = x_.powerLog->newest(before) ? sleepDrainMilliMahPerHour(before, e) : -1;
  x_.powerLog->append(e);
  d_.power.feedWatchdog();
}

void App::logSleep(WakeReason reason, uint32_t seconds, const MotionWake& motion) {
  if (x_.powerLog == nullptr) return;
  // A fresh reading: the last sample may be minutes old (idle timeout).
  PowerEvent e = powerEvent(PowerEventType::Sleep, readBattery());
  e.cause = static_cast<uint8_t>(reason);
  if (motion.enabled) e.flags |= kPowerFlagMotionArmed;
  e.awakeMs = awakeMs();
  const ConnectionView& cv = model_.connection;
  e.wifiJoinMs = cv.wifiJoinMs;
  e.wifiPath = static_cast<uint8_t>(cv.wifiJoinPath);
  e.wifiAttempts = cv.wifiAttempts;
  e.wifiResult = static_cast<uint8_t>(cv.wifiResult);
  e.outcome = static_cast<uint8_t>(current_.outcome);
  e.sleepSec = seconds;
  x_.powerLog->append(e);
  d_.power.feedWatchdog();
}

void App::persist() {
  saveRecord(d_.store, kPersistentStateVersion, state_);
}

void App::refreshModel() {
  model_.nowEpoch = now();
  model_.hasData = state_.lastGoodPoll.outcome == PollOutcome::Ok;
  model_.lastSuccessEpoch = state_.lastSuccessEpoch;
  model_.stale = !model_.hasData ||
                 (model_.nowEpoch > 0 &&
                  isStale(state_.lastSuccessEpoch, model_.nowEpoch, cfg_.scheduler.pollIntervalSec));
  model_.lastOutcome = current_.outcome;
  model_.lastAttemptEpoch = current_.epoch;
  model_.queueValid = queueValid_;
  model_.amsValid = amsValid_;
  model_.historyValid = historyValid_;
  model_.historyDayEnd = historyDay_.end;
  model_.device.nextWake = state_.nextWake;
  model_.device.counters = state_.counters;
  model_.device.awakeMs = awakeMs();
  model_.device.clockCorrectionSec = state_.clockCorrectionSec;
  model_.device.minutesLeft = minutesLeft();
  model_.device.onCable = lastExternal_;
  // May cost one co-processor call the first time: only for a lit display.
  if (displayOn_) model_.device.radioFirmware = d_.wifi.radioFirmware();
  model_.device.consumptionMilliMahPerHour =
      state_.battery.windows > 0 ? state_.battery.rateMilliMahPerHour : 0;
  model_.device.rtcRateKnown = state_.rtc.ppm != 0;
  model_.device.rtcDeviationPpm =
      model_.device.rtcRateKnown ? static_cast<int32_t>(state_.rtc.ppm) - 1000000 : 0;
  model_.device.flashOk = flashOk_;
  model_.device.powerLog = x_.powerLog != nullptr;
  if (x_.powerLog != nullptr) {
    const PowerLogSummary s = x_.powerLog->summary();
    model_.device.powerLogCount = s.count;
    model_.device.powerLogSinceEpoch = s.oldestEpoch;
    model_.device.powerLogErrors = x_.powerLog->errors();
  }
  model_.device.sleepDrainMilliMahPerHour = lastSleepDrain_;
  model_.otaConfigured = x_.ota != nullptr && x_.ota->configured();
  // Announced only while newer than this firmware (cleared by the update).
  FwVersion announced, running;
  const bool newer = parseVersion(state_.otaAnnounced, announced) &&
                     parseVersion(kFirmwareVersion, running) &&
                     compareVersions(announced, running) > 0;
  snprintf(model_.ota.announced, sizeof model_.ota.announced, "%s",
           newer ? state_.otaAnnounced : "");
}

// --- Firmware update ----------------------------------------------------------------

void App::announceOta(const OtaManifest& m) {
  snprintf(state_.otaAnnounced, sizeof state_.otaAnnounced, "%s",
           otaIsNewer(m, kFirmwareVersion) ? m.version : "");
}

void App::runOtaCheck() {
  OtaStatus& s = model_.ota;
  s.phase = OtaPhase::Checking;
  s.error = OtaError::None;
  s.httpStatus = 0;
  s.version[0] = '\0';
  s.size = 0;
  s.percent = 0;
  refreshModel();
  if (x_.ota == nullptr || !x_.ota->configured()) {
    s.phase = OtaPhase::Failed;
    s.error = OtaError::NotConfigured;
    d_.view.showOta(model_);
    return;
  }
  d_.view.showOta(model_);
  connectWifi(false);
  OtaError e = OtaError::WifiDown;
  if (model_.connection.wifi == StepState::Ok) e = x_.ota->check(otaManifest_);
  d_.power.feedWatchdog();
  if (e != OtaError::None) {
    s.phase = OtaPhase::Failed;
    s.error = e;
    s.httpStatus = e == OtaError::HttpStatus ? x_.ota->lastHttpStatus() : 0;
  } else {
    snprintf(s.version, sizeof s.version, "%s", otaManifest_.version);
    s.size = otaManifest_.size;
    s.phase = otaIsNewer(otaManifest_, kFirmwareVersion) ? OtaPhase::Available : OtaPhase::UpToDate;
    announceOta(otaManifest_);
    persist();
  }
  refreshModel();
  d_.view.showOta(model_);
}

namespace {

/// Download progress -> view, every 5 % (and the watchdog on every call).
/// 0 % is on screen already (drawn before the Wi-Fi rejoin).
class OtaProgressView : public IOtaProgress {
 public:
  OtaProgressView(IView& view, IPower& power, ViewModel& model)
      : view_(view), power_(power), model_(model) {}
  void onProgress(uint32_t done, uint32_t total) override {
    power_.feedWatchdog();
    const uint8_t pct =
        total > 0 ? static_cast<uint8_t>(static_cast<uint64_t>(done) * 100u / total) : 0;
    if (pct < model_.ota.percent + 5u && pct < 100) return;
    model_.ota.percent = pct;
    view_.showOta(model_);
  }

 private:
  IView& view_;
  IPower& power_;
  ViewModel& model_;
};

}  // namespace

bool App::otaPowerAllowed() {
  samplePower();  // a fresh reading for the decision
  // With a Battery Chassis the battery level alone decides. External power
  // cannot be proven right now: the gauge's charging flag and the mains
  // decision rest on an averaged current that lags an unplug, and a USB host is
  // no evidence of external power (see core/power_source). Below the limit the user
  // charges to the limit first.
  // A gauge that answered earlier in this boot but not now is a glitch, not
  // "no battery": its charge counts as unknown (0).
  const bool present = lastBattery_.present || batterySeen_;
  const uint8_t percent = lastBattery_.present ? lastBattery_.percent : 0;
  return otaPowerOk(present, percent, false, cfg_.otaMinBatteryPercent);
}

void App::runOtaInstall() {
  OtaStatus& s = model_.ota;
  if (s.phase != OtaPhase::Available || x_.ota == nullptr) return;  // nothing found to install
  if (!otaPowerAllowed()) {
    s.phase = OtaPhase::Failed;
    s.error = OtaError::LowBattery;
    refreshModel();
    d_.view.showOta(model_);
    return;
  }
  tone_.stop();
  s.phase = OtaPhase::Downloading;
  s.percent = 0;
  refreshModel();
  d_.view.showOta(model_);  // before the rejoin, which may block for seconds
  OtaProgressView progress(d_.view, d_.power, model_);
  OtaError e = OtaError::WifiDown;
  connectWifi(false);  // the link may have dropped since the check
  if (model_.connection.wifi == StepState::Ok) e = x_.ota->download(otaManifest_, &progress);
  d_.power.feedWatchdog();
  if (e == OtaError::None) {
    // Everything that must survive goes to backup RAM / flash first: the
    // installer resets into the new firmware.
    // The download took up to minutes: the power situation is checked again
    // right before the point of no return.
    if (!otaPowerAllowed()) {
      e = OtaError::LowBattery;
    } else {
      if (settingsDirty_) saveSettings();
      checkpointLearned(true);
      persist();
      s.phase = OtaPhase::Installing;
      d_.view.showOta(model_);
      e = x_.ota->install(otaManifest_);
    }
    // Returning at all means the copy did not happen (or, on the host, that
    // a fake pretended it did).
    if (e == OtaError::None) e = OtaError::InstallFailed;
  }
  s.phase = OtaPhase::Failed;
  s.error = e;
  s.httpStatus = e == OtaError::HttpStatus ? x_.ota->lastHttpStatus() : 0;
  refreshModel();
  d_.view.showOta(model_);
}

void App::dailyOtaCheck() {
  if (x_.ota == nullptr || !x_.ota->configured() || !d_.wifi.isConnected()) return;
  const int64_t t = now();
  if (t <= 0) return;  // clock unknown: the interval cannot be judged
  // Due once the clock is a full interval away from the last check in
  // either direction (an SNTP correction may move it back a little).
  const int64_t last = state_.otaCheckEpoch;
  const int64_t interval = static_cast<int64_t>(cfg_.otaCheckSec);
  if (last != 0 && t - last < interval && last - t < interval) return;
  state_.otaCheckEpoch = t;  // also on failure: next try in otaCheckSec
  OtaManifest m;
  if (x_.ota->check(m) == OtaError::None) announceOta(m);
  d_.power.feedWatchdog();
  persist();
}

}  // namespace pocket
