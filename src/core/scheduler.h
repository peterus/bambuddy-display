#pragma once
// Wake scheduling and related time policies (design §Goals 1, 3, 5, 7).

#include <stdint.h>

#include "config.h"
#include "core/alerts.h"
#include "core/model.h"
#include "core/time_util.h"

namespace pocket {

enum class WakeReason : uint8_t {
  Poll,       ///< regular background poll
  PreFinish,  ///< ETA − lead minutes of a running print
  Finish,     ///< stored ETA + 1 min of a running print whose pre-finish fired
};

const char* wakeReasonName(WakeReason r);

struct WakePlan {
  int64_t wakeEpoch = 0;   ///< UTC seconds
  WakeReason reason = WakeReason::Poll;
  int32_t printerId = -1;  ///< PreFinish/Finish: printer whose ETA was chosen
};

struct SchedulerConfig {
  uint32_t pollIntervalSec = config::kPollIntervalSec;
  uint16_t preFinishLeadMin = config::kPreFinishLeadMin;
  uint32_t minSleepSec = config::kMinSleepSec;
  /// false: the pre-finish alert is switched off, so a running print wakes
  /// the device only at its ETA (+ kFinishWakeMarginSec, reason Finish)
  /// instead of at ETA − lead.
  bool preFinishWake = true;
};

/// Margin after the ETA for a Finish wake, so FINISH is already reported.
constexpr int64_t kFinishWakeMarginSec = 60;

/// Next wake = min(now + poll interval, per-printer target) over connected,
/// available, RUNNING printers with a known remaining time. While the
/// pre-finish alert has not fired, the target is ETA − lead (PreFinish) with
/// ETA = `last.epoch + remainingMin`. Once it has fired, the target is
/// PrinterAlertState::finishEta + kFinishWakeMarginSec (Finish), only while
/// finishEta != 0 and the target is still after `last.epoch`: after one poll
/// at/after it there is no Finish wake anymore (no re-wake loop on an
/// undershooting ETA), just the regular poll. The result is never earlier
/// than now + minSleepSec; ties go to the regular poll. If the last poll
/// failed, only the poll interval is used. With cfg.preFinishWake false the
/// not-yet-fired target is the ETA + kFinishWakeMarginSec (Finish) instead.
WakePlan planNextWake(const PollSnapshot& last, const AlertState& alerts,
                      int64_t nowEpoch, const SchedulerConfig& cfg);

struct QuietHours {
  bool enabled = config::kQuietHoursEnabled;
  uint16_t startMin = config::kQuietStartMinute;
  uint16_t endMin = config::kQuietEndMinute;
};

/// True during quiet hours: alerts light the display but must not beep.
/// Never true while quiet hours are disabled.
bool isQuietTime(int64_t nowUtc, const TimeZone& tz, const QuietHours& q);

/// True if data from `lastSuccessEpoch` must be shown as stale: older than
/// `factor` poll intervals, or never polled (lastSuccessEpoch <= 0).
bool isStale(int64_t lastSuccessEpoch, int64_t nowEpoch,
             uint32_t pollIntervalSec = config::kPollIntervalSec,
             uint8_t factor = config::kStaleAfterPollIntervals);

/// Expected finish time (UTC) of a status taken at `pollEpoch`, or 0 if the
/// remaining time is unknown.
int64_t etaEpoch(const PrinterStatus& s, int64_t pollEpoch);

}  // namespace pocket
