#include "ui/format.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "config.h"
#include "core/scheduler.h"
#include "core/time_util.h"
#include "ui/icons.h"

namespace pocket {
namespace ui {

size_t fmt(char* buf, size_t size, const char* format, ...) {
  if (buf == nullptr || size == 0) return 0;
  va_list ap;
  va_start(ap, format);
  const int n = vsnprintf(buf, size, format, ap);
  va_end(ap);
  if (n < 0) {
    buf[0] = '\0';
    return 0;
  }
  if (static_cast<size_t>(n) < size) return static_cast<size_t>(n);
  // Truncated: drop a partially copied UTF-8 sequence at the end.
  size_t len = size - 1;
  size_t lead = len;
  while (lead > 0 && (static_cast<unsigned char>(buf[lead - 1]) & 0xC0) == 0x80) --lead;
  if (lead > 0) {
    const unsigned char c = static_cast<unsigned char>(buf[lead - 1]);
    const size_t need = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
    if (len - (lead - 1) < need) len = lead - 1;
  }
  buf[len] = '\0';
  return len;
}

// --- Printers -------------------------------------------------------------------

const char* printerStateLabel(const PrinterStatus& s) {
  if (!s.available) return "Keine Daten";
  if (!s.connected) return "Offline";
  switch (s.state) {
    case PrintState::Idle: return "Bereit";
    case PrintState::Prepare: return "Vorbereitung";
    case PrintState::Slicing: return "Slicen";
    case PrintState::Running: return "Druckt";
    case PrintState::Pause: return "Pausiert";
    case PrintState::Failed: return "Fehlgeschlagen";
    case PrintState::Finish: return "Fertig";
    case PrintState::Unknown: break;
  }
  return "Unbekannt";
}

Tone printerTone(const PrinterStatus& s) {
  if (!s.available || !s.connected) return Tone::Offline;
  if (s.hmsCount > 0 && s.state != PrintState::Failed) {
    // A severity-1 HMS error (print stopped) shows red even while the state
    // still reads RUNNING; warnings/notifications keep the state colour.
    for (uint8_t i = 0; i < s.hmsCount && i < kMaxHmsErrors; ++i) {
      if (s.hms[i].severity == 1) return Tone::Error;
    }
  }
  switch (s.state) {
    case PrintState::Running:
    case PrintState::Prepare:
    case PrintState::Slicing: return Tone::Active;
    case PrintState::Pause: return Tone::Warn;
    case PrintState::Failed: return Tone::Error;
    case PrintState::Finish: return Tone::Ok;
    case PrintState::Idle:
    case PrintState::Unknown: break;
  }
  return Tone::Neutral;
}

bool showsProgress(const PrinterStatus& s) {
  return s.available && s.connected &&
         (isPrintActive(s.state) || s.state == PrintState::Finish ||
          s.state == PrintState::Failed);
}

void formatPercent(float p, char* buf, size_t size) {
  if (!(p >= 0)) {  // also NaN
    fmt(buf, size, "– %%");
    return;
  }
  int v = static_cast<int>(p + 0.5f);
  if (v > 100) v = 100;
  fmt(buf, size, "%d %%", v);
}

namespace {

/// "1 h 05 min", "12 min", "2 T 3 h" (German units, spaced).
void durationText(int32_t minutes, char* buf, size_t size) {
  if (minutes < 0) minutes = 0;
  const long m = minutes;
  if (m < 60) {
    fmt(buf, size, "%ld min", m);
  } else if (m < 24 * 60) {
    fmt(buf, size, "%ld h %02ld min", m / 60, m % 60);
  } else {
    fmt(buf, size, "%ld T %ld h", m / (24 * 60), (m % (24 * 60)) / 60);
  }
}

bool runningLike(PrintState s) {
  return s == PrintState::Running || s == PrintState::Pause || s == PrintState::Prepare;
}

}  // namespace

void remainingText(const PrinterStatus& s, char* buf, size_t size) {
  if (size == 0) return;
  buf[0] = '\0';
  if (!s.available || !s.connected || s.remainingMin < 0 || !runningLike(s.state)) return;
  char dur[24];
  durationText(s.remainingMin, dur, sizeof dur);
  fmt(buf, size, "noch %s", dur);
}

void etaText(const UiData& d, const PrinterStatus& s, int64_t pollEpoch, char* buf, size_t size) {
  if (size == 0) return;
  buf[0] = '\0';
  if (!s.available || !s.connected || !runningLike(s.state)) return;
  if (s.state == PrintState::Pause) {
    fmt(buf, size, "pausiert");
    return;
  }
  if (s.remainingMin < 0 || !d.clockValid() || pollEpoch <= 0) return;
  char clock[8];
  clockText(d, etaEpoch(s, pollEpoch), clock, sizeof clock);
  fmt(buf, size, "fertig %s", clock);
}

void formatTemp(float v, float target, char* buf, size_t size) {
  const int iv = static_cast<int>(v + (v >= 0 ? 0.5f : -0.5f));
  if (target > 0) {
    fmt(buf, size, "%d / %d°", iv, static_cast<int>(target + 0.5f));
  } else {
    fmt(buf, size, "%d°", iv);
  }
}

const char* displayName(const char* name, char* buf, size_t size) {
  fmt(buf, size, "%s", name != nullptr ? name : "");
  static const char* const kSuffixes[] = {".gcode.3mf", ".3mf", ".gcode"};
  for (const char* suffix : kSuffixes) {
    const size_t n = strlen(buf), k = strlen(suffix);
    if (n > k && strcmp(buf + n - k, suffix) == 0) {
      buf[n - k] = '\0';
      break;
    }
  }
  return buf;
}

void formatHmsCode(const HmsError& e, char* buf, size_t size) {
  const char* fc = e.fullCode;
  const size_t n = strlen(fc);
  if (n == 8) {
    fmt(buf, size, "%.4s-%.4s", fc, fc + 4);
  } else if (n == 16) {
    fmt(buf, size, "%.4s-%.4s-%.4s-%.4s", fc, fc + 4, fc + 8, fc + 12);
  } else {
    fmt(buf, size, "%s", e.code[0] != '\0' ? e.code : "?");
  }
}

const char* hmsSeverityLabel(uint8_t sev) {
  switch (sev) {
    case 1: return "Fehler";
    case 2: return "Warnung";
    case 3: return "Hinweis";
    default: return "HMS";
  }
}

Tone hmsTone(uint8_t sev) {
  return sev == 1 ? Tone::Error : (sev == 2 ? Tone::Warn : Tone::Active);
}

void amsUnitName(const AmsUnit& u, char* buf, size_t size) {
  if (u.id >= 128) {
    fmt(buf, size, "AMS HT %d", u.id - 127);
  } else {
    fmt(buf, size, "AMS %d", u.id + 1);
  }
}

// --- Time -----------------------------------------------------------------------

const char* clockText(const UiData& d, int64_t epoch, char* buf, size_t size) {
  if (!d.clockValid() || epoch <= 0) {
    fmt(buf, size, "--:--");
    return buf;
  }
  return formatClock(epoch, d.tz, buf, size);
}

const char* dayAndClock(const UiData& d, int64_t epoch, char* buf, size_t size) {
  char clock[8];
  clockText(d, epoch, clock, sizeof clock);
  if (d.clockValid() && epoch > 0) {
    const CivilTime now = toLocal(d.now, d.tz), at = toLocal(epoch, d.tz);
    if (now.year != at.year || now.month != at.month || now.day != at.day) {
      fmt(buf, size, "%u.%u. %s", static_cast<unsigned>(at.day), static_cast<unsigned>(at.month),
          clock);
      return buf;
    }
  }
  fmt(buf, size, "%s", clock);
  return buf;
}

namespace {

bool clockUntrusted(const UiData& d) {
  return !d.clockValid() || d.now + kClockSkewSec < d.lastSuccessEpoch;
}

}  // namespace

bool dataStale(const UiData& d) {
  if (d.poll == nullptr || d.lastSuccessEpoch <= 0) return true;
  if (clockUntrusted(d)) return true;
  return isStale(d.lastSuccessEpoch, d.now, d.pollIntervalSec);
}

void freshnessText(const UiData& d, char* buf, size_t size, bool& warn) {
  warn = dataStale(d);
  if (d.poll == nullptr || d.lastSuccessEpoch <= 0) {
    fmt(buf, size, "Noch keine Daten");
    return;
  }
  if (clockUntrusted(d)) {
    fmt(buf, size, "Uhrzeit unbekannt");
    return;
  }
  char clock[8];
  clockText(d, d.lastSuccessEpoch, clock, sizeof clock);
  if (warn) {
    fmt(buf, size, "veraltet · Stand %s", clock);
  } else {
    fmt(buf, size, "aktualisiert %s", clock);
  }
}

// --- Alerts -----------------------------------------------------------------------

const char* alertTitle(AlertKind k) {
  switch (k) {
    case AlertKind::PrintFailed: return "Druck fehlgeschlagen";
    case AlertKind::PrintPaused: return "Druck pausiert";
    case AlertKind::HmsError: return "Druckerfehler (HMS)";
    case AlertKind::PrinterOffline: return "Drucker offline";
    case AlertKind::PrintFinished: return "Druck fertig";
    case AlertKind::PreFinish: return "Gleich fertig";
    case AlertKind::ServerUnreachable: return "Server nicht erreichbar";
    case AlertKind::AuthRejected: return "API-Schlüssel abgelehnt";
  }
  return "Meldung";
}

Tone alertToneOf(AlertKind k) {
  switch (k) {
    case AlertKind::PrintFinished: return Tone::Ok;
    case AlertKind::PreFinish: return Tone::Active;
    case AlertKind::PrintPaused:
    case AlertKind::PrinterOffline: return Tone::Warn;
    case AlertKind::PrintFailed:
    case AlertKind::HmsError:
    case AlertKind::ServerUnreachable:
    case AlertKind::AuthRejected: return Tone::Error;
  }
  return Tone::Neutral;
}

void alertText(const AlertEvent& e, char* buf, size_t size) {
  switch (e.kind) {
    case AlertKind::PreFinish:
      if (e.remainingMin >= 0) {
        char dur[24];
        durationText(e.remainingMin, dur, sizeof dur);
        fmt(buf, size, "Noch ca. %s · %s", dur, e.detail);
      } else {
        fmt(buf, size, "%s", e.detail);
      }
      return;
    case AlertKind::PrinterOffline:
      fmt(buf, size, "Nicht mehr mit Bambuddy verbunden");
      return;
    case AlertKind::ServerUnreachable:
      fmt(buf, size, "Bambuddy antwortet nicht (WLAN / Server prüfen)");
      return;
    case AlertKind::AuthRejected:
      fmt(buf, size, "Bitte API-Schlüssel in Bambuddy prüfen");
      return;
    case AlertKind::PrintFailed:
    case AlertKind::PrintPaused:
    case AlertKind::HmsError:
    case AlertKind::PrintFinished:
      break;
  }
  fmt(buf, size, "%s", e.detail);
}

void alertTime(const UiData& d, int64_t epoch, char* buf, size_t size) {
  if (!d.clockValid() || epoch <= 0) {
    fmt(buf, size, "--:--");
    return;
  }
  const CivilTime now = toLocal(d.now, d.tz), at = toLocal(epoch, d.tz);
  if (now.year != at.year || now.month != at.month || now.day != at.day) {
    fmt(buf, size, "%u.%u.", static_cast<unsigned>(at.day), static_cast<unsigned>(at.month));
  } else {
    formatClock(epoch, d.tz, buf, size);
  }
}

// --- Connection -------------------------------------------------------------------

const char* connStepLabel(ConnStep s) {
  switch (s) {
    case ConnStep::Wifi: return "WLAN";
    case ConnStep::Server: return "Server";
    case ConnStep::ApiKey: return "API-Schlüssel";
    case ConnStep::Data: return "Daten";
    case ConnStep::Count: break;
  }
  return "";
}

const char* connErrorText(ConnError e, int httpStatus, char* buf, size_t size) {
  if (size == 0) return buf;
  const char* t = "";
  switch (e) {
    case ConnError::None: t = ""; break;
    case ConnError::WifiNotFound: t = "WLAN nicht gefunden"; break;
    case ConnError::WifiAuth: t = "WLAN-Passwort falsch"; break;
    case ConnError::WifiTimeout: t = "WLAN: Zeitüberschreitung"; break;
    case ConnError::WifiModule: t = "WLAN-Modul antwortet nicht"; break;
    case ConnError::ServerUnreachable: t = "Server nicht erreichbar"; break;
    case ConnError::ServerTimeout: t = "Server antwortet nicht"; break;
    case ConnError::HttpError:
      fmt(buf, size, "Serverfehler (HTTP %d)", httpStatus);
      return buf;
    case ConnError::KeyRejected:
      if (httpStatus > 0) {
        fmt(buf, size, "Schlüssel abgelehnt (HTTP %d)", httpStatus);
      } else {
        fmt(buf, size, "Schlüssel abgelehnt");
      }
      return buf;
    case ConnError::BadResponse: t = "Unerwartete Antwort"; break;
    case ConnError::NotConfigured: t = "Nicht eingerichtet (WLAN, Server, API-Schlüssel)"; break;
  }
  fmt(buf, size, "%s", t);
  return buf;
}

// --- Device configuration -------------------------------------------------------------

const char* configErrorGerman(ConfigKey k, ConfigError e) {
  switch (e) {
    case ConfigError::Ok: return "";
    case ConfigError::UnknownKey: return "Unbekannte Einstellung";
    case ConfigError::TooLong: return "Zu lang";
    case ConfigError::TooShort:
      return k == ConfigKey::WifiPassword ? "Mindestens 8 Zeichen" : "Zu kurz";
    case ConfigError::BadChars:
      switch (k) {
        case ConfigKey::WifiPassword: return "Ungültige Zeichen (keine Umlaute; 64 Zeichen: nur 0-9, a-f)";
        case ConfigKey::ApiKey: return "Ungültige Zeichen (keine Leerzeichen, keine Umlaute)";
        case ConfigKey::NtpServer: return "Nur Buchstaben, Ziffern, - und .";
        case ConfigKey::TimeZone: return "Nur Buchstaben, Ziffern und / _ + -";
        default: break;
      }
      return "Ungültige Zeichen";
    case ConfigError::BadUrl: return "Keine gültige Adresse – z. B. http://192.168.1.10:8000";
    case ConfigError::BadNumber:
    case ConfigError::OutOfRange: return "Ungültiger Wert";
    case ConfigError::StoreFailed: return "Speichern fehlgeschlagen";
  }
  return "";
}

void utcOffsetText(int32_t minutes, char* buf, size_t size) {
  const char sign = minutes < 0 ? '-' : '+';
  const int32_t a = minutes < 0 ? -minutes : minutes;
  fmt(buf, size, "UTC%c%02d:%02d", sign, static_cast<int>(a / 60), static_cast<int>(a % 60));
}

// --- Queue / history ----------------------------------------------------------------

void queueReason(const UiData& d, const QueueItem& q, char* buf, size_t size) {
  if (q.manualStart) {
    fmt(buf, size, "Manueller Start");
  } else if (q.scheduledEpoch > 0) {
    char when[24];
    dayAndClock(d, q.scheduledEpoch, when, sizeof when);
    fmt(buf, size, "geplant %s", when);
  } else if (q.waitingReason[0] != '\0') {
    // Bambuddy reports "Busy: <printer>"; show it in German.
    if (strncmp(q.waitingReason, "Busy", 4) == 0) {
      fmt(buf, size, "Drucker belegt");
    } else {
      fmt(buf, size, "%s", q.waitingReason);
    }
  } else if (size > 0) {
    buf[0] = '\0';
  }
}

const char* printResultLabel(PrintResult r) {
  switch (r) {
    case PrintResult::Completed: return "Fertig";
    case PrintResult::Failed: return "Fehlgeschlagen";
    case PrintResult::Cancelled: return "Abgebrochen";
    case PrintResult::Unknown: break;
  }
  return "Beendet";
}

Tone printResultTone(PrintResult r) {
  switch (r) {
    case PrintResult::Completed: return Tone::Ok;
    case PrintResult::Failed: return Tone::Error;
    case PrintResult::Cancelled: return Tone::Warn;
    case PrintResult::Unknown: break;
  }
  return Tone::Neutral;
}

// --- Firmware update / info -------------------------------------------------------------

const char* otaErrorText(const OtaInfo& o, char* buf, size_t size) {
  switch (o.error) {
    case OtaError::WifiDown: return "Kein WLAN";
    case OtaError::Unreachable: return "Server nicht erreichbar";
    case OtaError::HttpStatus:
      fmt(buf, size, "HTTP %d", static_cast<int>(o.httpStatus));
      return buf;
    case OtaError::BadManifest: return "Ungültiges Manifest";
    case OtaError::BadSignature: return "Signatur ungültig";
    case OtaError::TooLarge: return "Datei zu groß";
    case OtaError::SizeMismatch: return "Größe stimmt nicht";
    case OtaError::HashMismatch: return "Prüfsumme falsch";
    case OtaError::FlashError: return "Flash-Fehler";
    case OtaError::NotStaged: return "Nicht bereit";
    case OtaError::NotBootable: return "Image nicht startbar";
    case OtaError::LowBattery:
      fmt(buf, size, "Akku unter %u %% – bitte laden",
          static_cast<unsigned>(config::kOtaMinBatteryPercent));
      return buf;
    case OtaError::NotConfigured: return "Nicht eingerichtet";
    case OtaError::None:
    case OtaError::InstallFailed: break;
  }
  return "Installation fehlgeschlagen";
}

// --- Battery ------------------------------------------------------------------------

const char* batteryIcon(uint8_t percent) {
  if (percent >= 75) return icon::kBatteryFull;
  if (percent >= 40) return icon::kBatteryHalf;
  if (percent >= 15) return icon::kBatteryLow;
  return icon::kBatteryEmpty;
}

Tone batteryTone(const BatteryInfo& b) {
  if (b.charging) return Tone::Ok;
  if (b.external) return Tone::Neutral;
  if (b.percent <= 10) return Tone::Error;
  if (b.percent <= 20) return Tone::Warn;
  return Tone::Neutral;
}

void batteryStatusText(const BatteryInfo& b, char* buf, size_t size) {
  const char* lead = b.charging ? icon::kBolt : (b.external ? icon::kPlug : nullptr);
  fmt(buf, size, "%s%s%s %u %%", lead != nullptr ? lead : "", lead != nullptr ? " " : "",
      batteryIcon(b.percent), static_cast<unsigned>(b.percent));
}

const char* batteryStateLabel(const BatteryInfo& b) {
  if (b.charging) return "lädt";
  if (b.external) return "Netzbetrieb";
  if (b.onCable) return "am Kabel";
  return "Akkubetrieb";
}

void batteryLeftText(const BatteryInfo& b, char* buf, size_t size) {
  if (b.charging) {
    fmt(buf, size, "– (lädt)");
  } else if (b.external || b.onCable) {
    fmt(buf, size, "– (Netz)");
  } else if (b.minutesLeft < 0) {
    fmt(buf, size, "–");
  } else {
    char t[24];
    minutesText(static_cast<uint32_t>(b.minutesLeft), t, sizeof t);
    fmt(buf, size, "ca. %s", t);
  }
}

void batteryRateText(int16_t deciPctPerHour, char* buf, size_t size) {
  const int v = deciPctPerHour;
  const unsigned a = static_cast<unsigned>(v < 0 ? -v : v);
  fmt(buf, size, "%s%u,%u %%/h", v < 0 ? "-" : (v > 0 ? "+" : ""), a / 10, a % 10);
}

void uptimeText(uint32_t ms, char* buf, size_t size) { minutesText(ms / 60000u, buf, size); }

void minutesText(uint32_t min, char* buf, size_t size) {
  if (min < 60) {
    fmt(buf, size, "%lu min", static_cast<unsigned long>(min));
  } else if (min < 24 * 60) {
    fmt(buf, size, "%lu h %02lu min", static_cast<unsigned long>(min / 60),
        static_cast<unsigned long>(min % 60));
  } else {
    fmt(buf, size, "%lu T %lu h", static_cast<unsigned long>(min / (24 * 60)),
        static_cast<unsigned long>((min % (24 * 60)) / 60));
  }
}

void minuteText(uint16_t minuteOfDay, char* buf, size_t size) {
  fmt(buf, size, "%02u:%02u", static_cast<unsigned>((minuteOfDay / 60) % 24),
      static_cast<unsigned>(minuteOfDay % 60));
}

}  // namespace ui
}  // namespace pocket
