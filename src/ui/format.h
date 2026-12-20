#pragma once
// German texts and formatting of the GUI (the user is Austrian; code and
// comments stay English). Pure functions without LVGL, host tested in
// test/test_gui. All strings are UTF-8; the fonts cover Latin-1 (ä ö ü ß °)
// plus – … · • € →.

#include <stddef.h>
#include <stdint.h>

#include "core/alerts.h"
#include "core/device_config.h"
#include "core/model.h"
#include "ui/ui_state.h"

namespace pocket {
namespace ui {

/// Visual category of a state (colour in theme.h).
enum class Tone : uint8_t { Neutral, Active, Ok, Warn, Error, Offline };

/// snprintf() that never ends in a cut UTF-8 sequence. Returns the length.
size_t fmt(char* buf, size_t size, const char* format, ...)
    __attribute__((format(printf, 3, 4)));

// --- Printers -------------------------------------------------------------------

/// Short state label ("Druckt", "Pausiert", "Offline", …), taking
/// availability and connection into account.
const char* printerStateLabel(const PrinterStatus& s);
Tone printerTone(const PrinterStatus& s);
/// A job worth showing progress for (active, finished or failed).
bool showsProgress(const PrinterStatus& s);
/// "42 %" ("– %" when unknown).
void formatPercent(float percent, char* buf, size_t size);
/// "noch 1 h 20 min" or "" when unknown / not running.
void remainingText(const PrinterStatus& s, char* buf, size_t size);
/// "fertig 16:45" (clock), "pausiert" while paused, "" when unknown. Uses
/// the poll time of the snapshot (`pollEpoch`).
void etaText(const UiData& d, const PrinterStatus& s, int64_t pollEpoch, char* buf, size_t size);
/// "215 / 220°", "24°" without a target.
void formatTemp(float value, float target, char* buf, size_t size);
/// File name for display: drops ".gcode.3mf" / ".3mf" / ".gcode".
const char* displayName(const char* name, char* buf, size_t size);
/// "0300-8004" style HMS code.
void formatHmsCode(const HmsError& e, char* buf, size_t size);
const char* hmsSeverityLabel(uint8_t severity);
Tone hmsTone(uint8_t severity);
/// "AMS 1", "AMS HT 1".
void amsUnitName(const AmsUnit& u, char* buf, size_t size);

// --- Time -----------------------------------------------------------------------

/// "HH:MM" local, "--:--" without a valid clock or epoch.
const char* clockText(const UiData& d, int64_t epoch, char* buf, size_t size);
/// "HH:MM" today, "d.m. HH:MM" on another day.
const char* dayAndClock(const UiData& d, int64_t epoch, char* buf, size_t size);

/// How far the clock may be behind the last poll (an SNTP step back of a
/// fast RTC) before the data's age counts as unknown.
constexpr int64_t kClockSkewSec = 60;

/// The data must not pass for current: none, old, or a clock that cannot
/// date it (unset, or more than kClockSkewSec behind the last poll).
bool dataStale(const UiData& d);

/// Freshness line of the status bar: "aktualisiert 14:32", or with `warn`
/// set "veraltet · Stand 14:02", "Uhrzeit unbekannt", "Noch keine Daten".
void freshnessText(const UiData& d, char* buf, size_t size, bool& warn);

// --- Alerts -----------------------------------------------------------------------

/// Headline of an alert ("Druck fehlgeschlagen", …).
const char* alertTitle(AlertKind k);
Tone alertToneOf(AlertKind k);
/// One-line description of an alert event.
void alertText(const AlertEvent& e, char* buf, size_t size);
/// "HH:MM" today, "d.m." before.
void alertTime(const UiData& d, int64_t epoch, char* buf, size_t size);

// --- Connection -------------------------------------------------------------------

const char* connStepLabel(ConnStep s);
/// Text for a failed connection step.
const char* connErrorText(ConnError e, int httpStatus, char* buf, size_t size);

// --- Device configuration -------------------------------------------------------------

/// Why a value for `k` was rejected (setup wizard, Netzwerk / Bambuddy
/// pages); "" for Ok.
const char* configErrorGerman(ConfigKey k, ConfigError e);
/// "UTC+01:00" for an offset in minutes.
void utcOffsetText(int32_t minutes, char* buf, size_t size);

// --- Queue / history ----------------------------------------------------------------

/// "Manueller Start", "geplant 16:00", "Drucker belegt", or "".
void queueReason(const UiData& d, const QueueItem& q, char* buf, size_t size);
const char* printResultLabel(PrintResult r);
Tone printResultTone(PrintResult r);

// --- Firmware update / info -------------------------------------------------------------

/// Error text of a failed update step.
const char* otaErrorText(const OtaInfo& o, char* buf, size_t size);
// --- Battery ------------------------------------------------------------------------

/// Battery glyph for a charge level (full / half / quarter / empty).
const char* batteryIcon(uint8_t percent);
/// Colour of the battery: Ok while charging, Error at 10 % or less, Warn at
/// 20 % or less, else Neutral.
Tone batteryTone(const BatteryInfo& b);
/// Status bar: "76 %", with the bolt in front while charging and the plug
/// on external power.
void batteryStatusText(const BatteryInfo& b, char* buf, size_t size);
/// "lädt", "Netzbetrieb", "am Kabel" or "Akkubetrieb".
const char* batteryStateLabel(const BatteryInfo& b);
/// Countdown: "ca. 2 T 5 h", "ca. 3 h 20 min"; "– (lädt)" / "– (Netz)" on
/// the cable, "–" while not learned yet.
void batteryLeftText(const BatteryInfo& b, char* buf, size_t size);
/// Charge rate: "+12,5 %/h", "-3,1 %/h" (German decimal comma).
void batteryRateText(int16_t deciPctPerHour, char* buf, size_t size);

/// "3 h 12 min" from milliseconds.
void uptimeText(uint32_t ms, char* buf, size_t size);
/// A duration in minutes as uptimeText() shows it (no overflow for long ones).
void minutesText(uint32_t minutes, char* buf, size_t size);
/// Quiet-hours minute of the day as "22:30".
void minuteText(uint16_t minuteOfDay, char* buf, size_t size);

}  // namespace ui
}  // namespace pocket
