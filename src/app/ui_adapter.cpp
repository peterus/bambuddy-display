#include "app/ui_adapter.h"

#include <stdio.h>

#include "net/http.h"

namespace pocket {

namespace {

ui::StepState toStep(StepState s) {
  switch (s) {
    case StepState::Running:
      return ui::StepState::Active;
    case StepState::Ok:
      return ui::StepState::Ok;
    case StepState::Failed:
      return ui::StepState::Failed;
    case StepState::Pending:
    case StepState::Skipped:
      break;
  }
  return ui::StepState::Pending;
}

ui::ConnError wifiError(WifiResult r) {
  switch (r) {
    case WifiResult::NoSsid:
      return ui::ConnError::WifiNotFound;
    case WifiResult::AuthFailed:
      return ui::ConnError::WifiAuth;
    case WifiResult::Timeout:
      return ui::ConnError::WifiTimeout;
    case WifiResult::NoModule:
      return ui::ConnError::WifiModule;
    case WifiResult::NotConfigured:
      return ui::ConnError::NotConfigured;
    case WifiResult::Connected:
      break;
  }
  return ui::ConnError::None;
}

void toConnection(const ConnectionView& cv, const char* server, ui::ConnectionInfo& out) {
  out.step(ui::ConnStep::Wifi) = toStep(cv.wifi);
  out.step(ui::ConnStep::Server) = toStep(cv.server);
  out.step(ui::ConnStep::ApiKey) = toStep(cv.apiKey);
  out.step(ui::ConnStep::Data) = toStep(cv.data);
  copyString(out.server, server != nullptr ? server : "");
  // The first failed step explains the failure.
  if (cv.wifi == StepState::Failed) {
    out.error = wifiError(cv.wifiResult);
  } else if (cv.server == StepState::Failed) {
    out.error = ui::ConnError::ServerUnreachable;
  } else if (cv.apiKey == StepState::Failed) {
    // 401, 403 or a key that was never sent (invalid in the config): the
    // status is not known here, so none is shown.
    out.error = ui::ConnError::KeyRejected;
  } else if (cv.data == StepState::Failed) {
    out.error = ui::ConnError::BadResponse;
  }
}

ui::OtaPhase toOtaPhase(OtaPhase p) {
  switch (p) {
    case OtaPhase::Checking: return ui::OtaPhase::Checking;
    case OtaPhase::UpToDate: return ui::OtaPhase::UpToDate;
    case OtaPhase::Available: return ui::OtaPhase::Available;
    case OtaPhase::Downloading: return ui::OtaPhase::Downloading;
    case OtaPhase::Installing: return ui::OtaPhase::Installing;
    case OtaPhase::Failed: return ui::OtaPhase::Failed;
    case OtaPhase::Idle: break;
  }
  return ui::OtaPhase::Idle;
}

ui::OtaError toOtaError(OtaError e) {
  switch (e) {
    case OtaError::None: return ui::OtaError::None;
    case OtaError::NotConfigured: return ui::OtaError::NotConfigured;
    case OtaError::WifiDown: return ui::OtaError::WifiDown;
    case OtaError::Unreachable: return ui::OtaError::Unreachable;
    case OtaError::HttpStatus: return ui::OtaError::HttpStatus;
    case OtaError::BadManifest: return ui::OtaError::BadManifest;
    case OtaError::BadSignature: return ui::OtaError::BadSignature;
    case OtaError::TooLarge: return ui::OtaError::TooLarge;
    case OtaError::SizeMismatch: return ui::OtaError::SizeMismatch;
    case OtaError::HashMismatch: return ui::OtaError::HashMismatch;
    case OtaError::FlashError: return ui::OtaError::FlashError;
    case OtaError::NotStaged: return ui::OtaError::NotStaged;
    case OtaError::NotBootable: return ui::OtaError::NotBootable;
    case OtaError::LowBattery: return ui::OtaError::LowBattery;
    case OtaError::InstallFailed: break;
  }
  return ui::OtaError::InstallFailed;
}

void toOta(const ViewModel& m, ui::OtaInfo& out) {
  out.configured = m.otaConfigured;
  out.phase = toOtaPhase(m.ota.phase);
  out.error = toOtaError(m.ota.error);
  out.httpStatus = m.ota.httpStatus;
  copyString(out.version, m.ota.version);
  out.size = m.ota.size;
  out.percent = m.ota.percent > 100 ? 100 : m.ota.percent;
  copyString(out.announced, m.ota.announced);
}

}  // namespace

bool connectionFailed(const ConnectionView& c) {
  return c.wifi == StepState::Failed || c.server == StepState::Failed ||
         c.apiKey == StepState::Failed || c.data == StepState::Failed;
}

void toUiData(const ViewModel& m, const UiContext& ctx, ui::UiData& out) {
  out = ui::UiData{};
  out.now = m.nowEpoch;
  out.tz = m.tz != nullptr ? *m.tz : ctx.tz;
  out.pollIntervalSec = ctx.pollIntervalSec;

  out.wifi.connected = m.connection.wifi == StepState::Ok;
  out.wifi.rssi = out.wifi.connected ? m.connection.rssi : 0;
  copyString(out.wifi.ssid, m.connection.ssid != nullptr ? m.connection.ssid : "");

  const BatteryInfo& b = m.device.battery;
  out.battery.present = b.present;
  out.battery.percent = b.percent > 100 ? 100 : b.percent;
  out.battery.millivolts = b.millivolts;
  out.battery.charging = b.charging;
  out.battery.rateDeciPctPerHour = b.rateDeciPctPerHour;
  out.battery.rateKnown = b.rateKnown;
  out.battery.external = m.device.mains;
  out.battery.minutesLeft = m.device.minutesLeft;
  out.battery.onCable = m.device.onCable;
  out.battery.remainingMah = b.remainingMah;
  out.battery.fullMah = b.fullMah;

  static const Settings kDefaults;
  out.settings = m.settings != nullptr ? m.settings : &kDefaults;
  if (m.settings != nullptr) out.pollIntervalSec = m.settings->pollIntervalSec();
  ui::DeviceInfo& info = out.info;
  info.firmware = m.device.firmware != nullptr ? m.device.firmware : "";
  copyString(info.ip, m.device.ip);
  info.radioFirmware = m.device.radioFirmware != nullptr ? m.device.radioFirmware : "";
  info.consumptionMilliMahPerHour = m.device.consumptionMilliMahPerHour;
  info.rtcDeviationPpm = m.device.rtcDeviationPpm;
  info.rtcRateKnown = m.device.rtcRateKnown;
  info.flashOk = m.device.flashOk;
  info.awakeMs = m.device.awakeMs;
  info.powerLog = m.device.powerLog;
  info.powerLogCount = m.device.powerLogCount;
  info.powerLogSinceEpoch = m.device.powerLogSinceEpoch;
  info.powerLogErrors = m.device.powerLogErrors;
  info.sleepDrainMilliMahPerHour = m.device.sleepDrainMilliMahPerHour;
  toOta(m, out.ota);

  toConnection(m.connection, m.server != nullptr ? m.server : ctx.server, out.connection);

  const DeviceCounters& c = m.device.counters;
  out.stats.wakes = c.wakes;
  out.stats.polls = c.polls;
  out.stats.pollFailures = c.pollFailures;
  out.stats.wifiFailures = c.wifiFailures;
  out.stats.ntpFailures = c.ntpFailures;
  out.stats.watchdogResets = c.watchdogResets;

  if (m.hasData && m.poll != nullptr && m.poll->outcome == PollOutcome::Ok) {
    out.poll = m.poll;
    out.lastSuccessEpoch = m.lastSuccessEpoch;
  }
  out.queue = m.queueValid ? m.queue : nullptr;
  // AMS data belongs to the poll it came with: only with that poll.
  out.ams = m.amsValid && out.poll != nullptr ? m.ams : nullptr;
  // "Today" ends at local midnight, also while the device stays awake.
  out.history = m.historyValid && m.nowEpoch < m.historyDayEnd ? m.history : nullptr;
  out.alerts = m.alerts;
  out.lastOutcome = m.lastOutcome;
  out.lastAttemptEpoch = m.lastAttemptEpoch;

  // The stored plan was made at the last sleep; once passed it is history.
  // On external power the device does not sleep at all.
  out.hasNextWake = !m.device.mains && m.nowEpoch > 0 && m.device.nextWake.wakeEpoch > m.nowEpoch;
  if (out.hasNextWake) out.nextWake = m.device.nextWake;
}

ui::CameraInfo toCameraInfo(const FetchResult& r) {
  ui::CameraInfo c;
  switch (r.error) {
    case FetchError::None:
      c.state = ui::CameraState::Shown;
      break;
    case FetchError::WifiDown:
    case FetchError::Unreachable:
      c.state = ui::CameraState::Unreachable;
      break;
    case FetchError::Unauthorized:
      c.state = ui::CameraState::Unauthorized;
      break;
    case FetchError::HttpStatus:
      if (r.httpStatus == 404) {
        c.state = ui::CameraState::NoCamera;
      } else {
        c.state = ui::CameraState::Failed;
        snprintf(c.detail, sizeof c.detail, "HTTP %d", static_cast<int>(r.httpStatus));
      }
      break;
    case FetchError::Parse:
      c.state = ui::CameraState::Failed;
      switch (r.parse) {
        case ParseResult::TooLarge:
          copyString(c.detail, "Bild zu groß");
          break;
        case ParseResult::NoMemory:
          copyString(c.detail, "Zu wenig Speicher");
          break;
        case ParseResult::Ok:
        case ParseResult::InvalidJson:
        case ParseResult::WrongShape:
          copyString(c.detail, "Bild nicht lesbar");
          break;
      }
      break;
  }
  return c;
}

void formatServerLabel(const char* baseUrl, char* buf, size_t size) {
  if (size == 0) return;
  buf[0] = '\0';
  UrlParts url;
  if (baseUrl == nullptr || !parseBaseUrl(baseUrl, url)) return;
  if (url.port == 80) {
    snprintf(buf, size, "%s", url.host);
  } else {
    snprintf(buf, size, "%s:%u", url.host, static_cast<unsigned>(url.port));
  }
}

uint8_t encodePage(const ui::NavState& nav) {
  if (nav.tab >= ui::Tab::Count || nav.printer >= kMaxPrinters) return 0;
  return static_cast<uint8_t>(static_cast<uint8_t>(nav.tab) | (nav.printer << 4));
}

ui::NavState decodePage(uint8_t page) {
  ui::NavState nav;
  const uint8_t tab = page & 0x0F;
  const uint8_t printer = page >> 4;
  if (tab < static_cast<uint8_t>(ui::Tab::Count) && printer < kMaxPrinters) {
    nav.tab = static_cast<ui::Tab>(tab);
    nav.printer = printer;
  }
  return nav;
}

}  // namespace pocket
