#include "core/scheduler.h"

namespace pocket {

const char* wakeReasonName(WakeReason r) {
  switch (r) {
    case WakeReason::Poll:
      return "poll";
    case WakeReason::PreFinish:
      return "pre_finish";
    case WakeReason::Finish:
      return "finish";
  }
  return "unknown";
}

WakePlan planNextWake(const PollSnapshot& last, const AlertState& alerts, int64_t nowEpoch,
                      const SchedulerConfig& cfg) {
  const int64_t earliestAllowed = nowEpoch + static_cast<int64_t>(cfg.minSleepSec);
  int64_t pollAt = nowEpoch + static_cast<int64_t>(cfg.pollIntervalSec);
  if (pollAt < earliestAllowed) pollAt = earliestAllowed;

  WakePlan plan;
  plan.wakeEpoch = pollAt;
  plan.reason = WakeReason::Poll;
  plan.printerId = -1;
  if (last.outcome != PollOutcome::Ok) return plan;

  bool haveCandidate = false;
  int64_t best = 0;
  int32_t bestId = -1;
  WakeReason bestReason = WakeReason::PreFinish;
  const uint8_t n = last.printerCount < kMaxPrinters ? last.printerCount : kMaxPrinters;
  for (uint8_t i = 0; i < n; ++i) {
    const PrinterStatus& p = last.printers[i];
    if (!p.available || !p.connected || p.state != PrintState::Running || p.remainingMin < 0) {
      continue;
    }
    const PrinterAlertState* slot = alerts.find(p.id);
    const bool preFinishDone = slot != nullptr && slot->preFinishFired;
    int64_t target = 0;
    if (preFinishDone) {
      // One Finish wake at the ETA stored with the pre-finish alert; once a
      // poll happened at/after it, fall back to the regular poll interval
      // (an undershooting ETA would otherwise re-wake every minSleep).
      if (slot->finishEta == 0) continue;
      target = slot->finishEta + kFinishWakeMarginSec;
      if (target <= last.epoch) continue;
    } else if (cfg.preFinishWake) {
      target = last.epoch + static_cast<int64_t>(p.remainingMin) * 60 -
               static_cast<int64_t>(cfg.preFinishLeadMin) * 60;
    } else {
      target = last.epoch + static_cast<int64_t>(p.remainingMin) * 60 + kFinishWakeMarginSec;
    }
    if (!haveCandidate || target < best) {
      haveCandidate = true;
      best = target;
      bestId = p.id;
      bestReason = preFinishDone || !cfg.preFinishWake ? WakeReason::Finish : WakeReason::PreFinish;
    }
  }
  if (!haveCandidate) return plan;

  if (best < earliestAllowed) best = earliestAllowed;
  if (best < pollAt) {  // ties go to the regular poll
    plan.wakeEpoch = best;
    plan.reason = bestReason;
    plan.printerId = bestId;
  }
  return plan;
}

bool isQuietTime(int64_t nowUtc, const TimeZone& tz, const QuietHours& q) {
  return q.enabled && inDailyWindow(localMinuteOfDay(nowUtc, tz), q.startMin, q.endMin);
}

bool isStale(int64_t lastSuccessEpoch, int64_t nowEpoch, uint32_t pollIntervalSec,
             uint8_t factor) {
  if (lastSuccessEpoch <= 0) return true;
  const int64_t maxAge = static_cast<int64_t>(pollIntervalSec) * factor;
  return nowEpoch - lastSuccessEpoch > maxAge;
}

int64_t etaEpoch(const PrinterStatus& s, int64_t pollEpoch) {
  if (s.remainingMin < 0) return 0;
  return pollEpoch + static_cast<int64_t>(s.remainingMin) * 60;
}

}  // namespace pocket
