#include "app/log_view.h"

#include <stdint.h>
#include <stdio.h>

namespace pocket {

namespace {

constexpr size_t kLineLen = 256;

const char* outcomeName(PollOutcome o) {
  switch (o) {
    case PollOutcome::Ok:
      return "ok";
    case PollOutcome::Unreachable:
      return "unreachable";
    case PollOutcome::Unauthorized:
      return "unauthorized";
    case PollOutcome::Error:
      return "error";
  }
  return "?";
}

}  // namespace

void LogView::emit(const char* line) {
  if (sink_ != nullptr) sink_(line);
}

void LogView::setDisplayOn(bool on) {
  if (display_ != nullptr) display_(on);
  emit(on ? "[view] display on" : "[view] display off");
}

/// The SSID as it may appear in a log: its first character (a whole UTF-8
/// sequence), then one '*' per further character (logs leave the device;
/// the length still helps to tell networks apart). `out` holds at least
/// kMaskedSsidLen bytes; an SSID is at most 32 bytes.
constexpr size_t kMaskedSsidLen = 40;

/// Length of the well-formed UTF-8 sequence at `s` (1..4), or 0 if it is
/// none (stray continuation byte, invalid lead, truncated sequence).
static size_t utf8Len(const char* s) {
  const uint8_t b = static_cast<uint8_t>(s[0]);
  size_t len = 0;
  if (b < 0x80) {
    len = 1;
  } else if (b >= 0xC2 && b <= 0xDF) {
    len = 2;
  } else if (b >= 0xE0 && b <= 0xEF) {
    len = 3;
  } else if (b >= 0xF0 && b <= 0xF4) {
    len = 4;
  }
  if (len < 2) return len;
  // Second byte: RFC 3629 excludes overlong forms (E0, F0), surrogates (ED)
  // and code points above U+10FFFF (F4).
  const uint8_t b1 = static_cast<uint8_t>(s[1]);
  uint8_t lo = 0x80, hi = 0xBF;
  if (b == 0xE0) lo = 0xA0;
  if (b == 0xED) hi = 0x9F;
  if (b == 0xF0) lo = 0x90;
  if (b == 0xF4) hi = 0x8F;
  if (b1 < lo || b1 > hi) return 0;  // also stops at '\0'
  for (size_t i = 2; i < len; ++i) {
    if ((static_cast<uint8_t>(s[i]) & 0xC0) != 0x80) return 0;
  }
  return len;
}

static void maskSsid(const char* ssid, char* out, size_t size) {
  if (size == 0) return;
  size_t n = 0;
  if (ssid != nullptr && ssid[0] != '\0') {
    // The first character only if it is well-formed UTF-8 (raw bytes of
    // other encodings must not reach the log); otherwise a '*' too.
    const size_t first = utf8Len(ssid);
    size_t i = 0;
    if (first > 0 && first + 1 <= size) {
      for (; i < first; ++i) out[n++] = ssid[i];
    } else if (n + 1 < size) {
      out[n++] = '*';
      i = 1;
    }
    for (; ssid[i] != '\0' && n + 1 < size; ++i) {
      if ((static_cast<uint8_t>(ssid[i]) & 0xC0) != 0x80) out[n++] = '*';
    }
  }
  out[n] = '\0';
}

const TimeZone& LogView::zoneOf(const ViewModel& m) const { return m.tz != nullptr ? *m.tz : tz_; }

void LogView::showConnection(const ViewModel& m) {
  const ConnectionView& c = m.connection;
  char ssid[kMaskedSsidLen];
  maskSsid(c.ssid, ssid, sizeof ssid);
  char line[kLineLen];
  snprintf(line, sizeof line,
           "[conn] wifi=%s(%s %ddBm %s/%u/%lums%s) server=%s key=%s data=%s outcome=%s ntp=%s",
           stepStateName(c.wifi), ssid, static_cast<int>(c.rssi),
           wifiJoinPathName(c.wifiJoinPath), static_cast<unsigned>(c.wifiAttempts),
           static_cast<unsigned long>(c.wifiJoinMs),
           c.wifi == StepState::Failed && c.wifiResult == WifiResult::NotConfigured
               ? " NOT CONFIGURED"
               : "",
           stepStateName(c.server), stepStateName(c.apiKey), stepStateName(c.data),
           outcomeName(c.outcome), c.timeSynced ? "ok" : "-");
  emit(line);
}

void LogView::showData(const ViewModel& m) {
  char line[kLineLen];
  char clock[8];
  formatClock(m.lastSuccessEpoch, zoneOf(m), clock, sizeof clock);
  snprintf(line, sizeof line, "[data] updated %s%s last=%s printers=%u queue=%u%s alerts=%u/%u",
           m.hasData ? clock : "--:--", m.stale ? " STALE" : "", outcomeName(m.lastOutcome),
           m.hasData && m.poll != nullptr ? static_cast<unsigned>(m.poll->printerCount) : 0u,
           m.queue != nullptr ? static_cast<unsigned>(m.queue->pendingTotal) : 0u,
           m.queueValid ? "" : "?",
           m.alerts != nullptr ? static_cast<unsigned>(m.alerts->unacknowledgedCount()) : 0u,
           m.alerts != nullptr ? static_cast<unsigned>(m.alerts->size()) : 0u);
  emit(line);
  if (!m.hasData || m.poll == nullptr) return;
  for (uint8_t i = 0; i < m.poll->printerCount; ++i) {
    const PrinterStatus& p = m.poll->printers[i];
    char eta[8] = "--:--";
    if (p.remainingMin >= 0 && m.lastSuccessEpoch > 0) {
      formatClock(etaEpoch(p, m.lastSuccessEpoch), zoneOf(m), eta, sizeof eta);
    }
    snprintf(line, sizeof line, "[data]  %s %s%s %.0f%% eta %s %s", p.name,
             p.available ? printStateName(p.state) : "N/A", p.connected ? "" : " (offline)",
             static_cast<double>(p.progress < 0 ? 0 : p.progress), eta, p.jobName);
    emit(line);
  }
  const DeviceStatus& d = m.device;
  // Gauges without current sense (MAX17048) give the charge rate instead.
  char cur[24];
  if (d.battery.currentKnown) {
    snprintf(cur, sizeof cur, "%dmA", static_cast<int>(d.battery.currentMa));
  } else if (d.battery.rateKnown) {
    snprintf(cur, sizeof cur, "%+.1f%%/h", static_cast<double>(d.battery.rateDeciPctPerHour) / 10.0);
  } else {
    snprintf(cur, sizeof cur, "-");
  }
  snprintf(line, sizeof line,
           "[dev]  pwr=%s bat=%s%u%% %umV%s cur=%s rssi=%d wake=%s join=%s/%u/%lums polls=%lu fail=%lu "
           "next=%s left=%ldmin mah=%u corr=%lds rtc=%ldppm",
           d.mains ? "mains" : "batt", d.battery.present ? "" : "none/", static_cast<unsigned>(d.battery.percent),
           static_cast<unsigned>(d.battery.millivolts), d.battery.charging ? " chg" : "", cur,
           static_cast<int>(d.rssi),
           wakeCauseName(d.wakeCause), wifiJoinPathName(m.connection.wifiJoinPath),
           static_cast<unsigned>(m.connection.wifiAttempts),
           static_cast<unsigned long>(m.connection.wifiJoinMs),
           static_cast<unsigned long>(d.counters.polls),
           static_cast<unsigned long>(d.counters.pollFailures),
           d.mains ? "-" : wakeReasonName(d.nextWake.reason), static_cast<long>(d.minutesLeft),
           static_cast<unsigned>(d.battery.remainingMah), static_cast<long>(d.clockCorrectionSec),
           static_cast<long>(d.rtcDeviationPpm));
  emit(line);
}

void LogView::showAlerts(const ViewModel& m) {
  char line[kLineLen];
  const AlertLog* log = m.alerts;
  const size_t n = log != nullptr ? log->size() : 0;
  snprintf(line, sizeof line, "[alerts] %u unacknowledged of %u",
           log != nullptr ? static_cast<unsigned>(log->unacknowledgedCount()) : 0u,
           static_cast<unsigned>(n));
  emit(line);
  for (size_t i = 0; i < n && i < 5; ++i) {
    const AlertLogEntry& e = log->newest(i);
    char clock[8];
    formatClock(e.event.epoch, zoneOf(m), clock, sizeof clock);
    snprintf(line, sizeof line, "[alerts]  %s%s %s %s %s", e.acknowledged ? "" : "* ",
             e.event.epoch > 0 ? clock : "--:--", alertKindName(e.event.kind),
             e.event.printerName, e.event.detail);
    emit(line);
  }
}

void LogView::showCamera(const FetchResult& result, const ViewModel& /*m*/) {
  char line[kLineLen];
  snprintf(line, sizeof line, "[camera] %s http=%d parse=%s", fetchErrorName(result.error),
           static_cast<int>(result.httpStatus), parseResultName(result.parse));
  emit(line);
}

void LogView::showOta(const ViewModel& m) {
  char line[kLineLen];
  const OtaStatus& o = m.ota;
  snprintf(line, sizeof line, "[ota] %s %s %u%% %s", otaPhaseName(o.phase),
           o.version[0] != '\0' ? o.version : "-", static_cast<unsigned>(o.percent),
           otaErrorName(o.error));
  emit(line);
}

}  // namespace pocket
