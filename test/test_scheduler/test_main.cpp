// Unit tests for wake planning, quiet hours, staleness and ETA (src/core/scheduler).

#include <unity.h>

#include <initializer_list>

#include "core/scheduler.h"

using namespace pocket;

namespace {

constexpr int64_t kT0 = 1797342454;  // 2026-12-15T13:47:34Z
const SchedulerConfig kCfg;          // 15 min interval, lead 5, min sleep 60 s
const TimeZone kVienna{60, true};
const QuietHours kQuiet;             // 22:00-07:00

PrinterStatus printer(int32_t id, PrintState st, int32_t remainingMin, bool connected = true) {
  PrinterStatus p;
  p.id = id;
  p.state = st;
  p.remainingMin = remainingMin;
  p.connected = connected;
  return p;
}

PollSnapshot poll(std::initializer_list<PrinterStatus> printers,
                  PollOutcome outcome = PollOutcome::Ok, int64_t epoch = kT0) {
  PollSnapshot s;
  s.outcome = outcome;
  s.epoch = epoch;
  for (const auto& p : printers) s.printers[s.printerCount++] = p;
  return s;
}

void expectPoll(const WakePlan& w, int64_t now) {
  TEST_ASSERT_EQUAL_INT((int)WakeReason::Poll, (int)w.reason);
  TEST_ASSERT_EQUAL_INT64(now + kCfg.pollIntervalSec, w.wakeEpoch);
  TEST_ASSERT_EQUAL_INT32(-1, w.printerId);
}

void expectPreFinish(const WakePlan& w, int64_t epoch, int32_t printerId) {
  TEST_ASSERT_EQUAL_INT((int)WakeReason::PreFinish, (int)w.reason);
  TEST_ASSERT_EQUAL_INT64(epoch, w.wakeEpoch);
  TEST_ASSERT_EQUAL_INT32(printerId, w.printerId);
}

int64_t iso(const char* s) {
  int64_t e = 0;
  TEST_ASSERT_TRUE_MESSAGE(parseIso8601(s, e), s);
  return e;
}

}  // namespace

void setUp() {}
void tearDown() {}

void test_wake_reason_names() {
  TEST_ASSERT_EQUAL_STRING("poll", wakeReasonName(WakeReason::Poll));
  TEST_ASSERT_EQUAL_STRING("pre_finish", wakeReasonName(WakeReason::PreFinish));
  TEST_ASSERT_EQUAL_STRING("finish", wakeReasonName(WakeReason::Finish));
}

// --- planNextWake ------------------------------------------------------------------

void test_no_printers_poll_interval() {
  expectPoll(planNextWake(poll({}), AlertState{}, kT0, kCfg), kT0);
}

void test_running_far_from_end_uses_poll() {
  WakePlan w = planNextWake(poll({printer(1, PrintState::Running, 107)}), AlertState{},
                            kT0, kCfg);
  // 107 min left -> ETA - 5 min = +102 min, but that is beyond the 15-min
  // poll interval, so the regular poll wins.
  expectPoll(w, kT0);
}

void test_running_near_end_schedules_prefinish() {
  WakePlan w = planNextWake(poll({printer(1, PrintState::Running, 12)}), AlertState{},
                            kT0, kCfg);
  expectPreFinish(w, kT0 + 7 * 60, 1);
}

void test_prefinish_target_from_poll_epoch_not_now() {
  // Poll 2 min ago with 107 min left; long poll interval so the ETA wins.
  SchedulerConfig cfg;
  cfg.pollIntervalSec = 6 * 3600;
  const int64_t now = kT0 + 120;
  WakePlan w = planNextWake(poll({printer(1, PrintState::Running, 107)}), AlertState{},
                            now, cfg);
  expectPreFinish(w, kT0 + 102 * 60, 1);
}

void test_remaining_200_uses_poll() {
  expectPoll(planNextWake(poll({printer(1, PrintState::Running, 200)}), AlertState{}, kT0,
                          kCfg),
             kT0);
}

void test_two_printers_earliest_wins() {
  WakePlan w = planNextWake(
      poll({printer(1, PrintState::Running, 18), printer(2, PrintState::Running, 11)}),
      AlertState{}, kT0, kCfg);
  expectPreFinish(w, kT0 + 6 * 60, 2);
}

void test_fired_prefinish_ignored() {
  AlertState alerts;
  alerts.printers[0].inUse = true;
  alerts.printers[0].printerId = 2;
  alerts.printers[0].preFinishFired = true;
  alerts.printers[0].finishEta = kT0 + 14 * 60;
  // Printer 2's pre-finish (+9 min) is done; its finish wake (+15 min) ties
  // with the poll, so printer 1's pre-finish wins.
  WakePlan w = planNextWake(
      poll({printer(1, PrintState::Running, 18), printer(2, PrintState::Running, 14)}), alerts,
      kT0, kCfg);
  expectPreFinish(w, kT0 + 13 * 60, 1);

  alerts.printers[1].inUse = true;
  alerts.printers[1].printerId = 1;
  alerts.printers[1].preFinishFired = true;
  alerts.printers[1].finishEta = kT0 + 18 * 60;
  expectPoll(planNextWake(poll({printer(1, PrintState::Running, 18),
                                printer(2, PrintState::Running, 14)}),
                          alerts, kT0, kCfg),
             kT0);
}

void test_fired_flag_of_unused_slot_ignored() {
  AlertState alerts;
  alerts.printers[0].inUse = false;  // stale slot for printer 1
  alerts.printers[0].printerId = 1;
  alerts.printers[0].preFinishFired = true;
  WakePlan w = planNextWake(poll({printer(1, PrintState::Running, 12)}), alerts, kT0, kCfg);
  expectPreFinish(w, kT0 + 7 * 60, 1);
}

void test_paused_printer_ignored() {
  expectPoll(planNextWake(poll({printer(1, PrintState::Pause, 10)}), AlertState{}, kT0, kCfg),
             kT0);
}

void test_disconnected_printer_ignored() {
  expectPoll(planNextWake(poll({printer(1, PrintState::Running, 10, false)}), AlertState{},
                          kT0, kCfg),
             kT0);
}

void test_unknown_remaining_ignored() {
  expectPoll(planNextWake(poll({printer(1, PrintState::Running, -1)}), AlertState{}, kT0,
                          kCfg),
             kT0);
}

void test_target_in_past_clamped_to_min_sleep() {
  WakePlan w = planNextWake(poll({printer(1, PrintState::Running, 3)}), AlertState{}, kT0,
                            kCfg);
  expectPreFinish(w, kT0 + kCfg.minSleepSec, 1);
  // Also when the poll itself is old.
  const int64_t now = kT0 + 600;
  w = planNextWake(poll({printer(1, PrintState::Running, 12)}), AlertState{}, now, kCfg);
  expectPreFinish(w, now + kCfg.minSleepSec, 1);
}

void test_failed_poll_only_polls() {
  for (PollOutcome o : {PollOutcome::Unreachable, PollOutcome::Unauthorized,
                        PollOutcome::Error}) {
    expectPoll(planNextWake(poll({printer(1, PrintState::Running, 12)}, o), AlertState{},
                            kT0, kCfg),
               kT0);
  }
}

void test_tie_prefers_poll() {
  // ETA - lead == now + 15 min exactly.
  expectPoll(planNextWake(poll({printer(1, PrintState::Running, 20)}), AlertState{}, kT0,
                          kCfg),
             kT0);
  // One minute earlier -> pre-finish.
  expectPreFinish(planNextWake(poll({printer(1, PrintState::Running, 19)}), AlertState{},
                               kT0, kCfg),
                  kT0 + 14 * 60, 1);
}

void test_poll_interval_shorter_than_min_sleep_is_clamped() {
  SchedulerConfig cfg;
  cfg.pollIntervalSec = 10;
  cfg.minSleepSec = 60;
  WakePlan w = planNextWake(poll({}), AlertState{}, kT0, cfg);
  TEST_ASSERT_EQUAL_INT((int)WakeReason::Poll, (int)w.reason);
  TEST_ASSERT_EQUAL_INT64(kT0 + 60, w.wakeEpoch);
}

namespace {
struct Fired {
  int32_t id;
  int64_t finishEta;  ///< ETA stored when the pre-finish alert fired
};

AlertState firedFor(std::initializer_list<Fired> fired) {
  AlertState alerts;
  size_t i = 0;
  for (const Fired& f : fired) {
    alerts.printers[i].inUse = true;
    alerts.printers[i].printerId = f.id;
    alerts.printers[i].preFinishFired = true;
    alerts.printers[i].finishEta = f.finishEta;
    ++i;
  }
  return alerts;
}
}  // namespace

void test_finish_wake_after_prefinish_fired() {
  // 4 min left, pre-finish already fired -> wake at ETA + 1 min margin.
  WakePlan w = planNextWake(poll({printer(1, PrintState::Running, 4)}),
                            firedFor({{1, kT0 + 4 * 60}}), kT0, kCfg);
  TEST_ASSERT_EQUAL_INT((int)WakeReason::Finish, (int)w.reason);
  TEST_ASSERT_EQUAL_INT64(kT0 + 5 * 60, w.wakeEpoch);
  TEST_ASSERT_EQUAL_INT32(1, w.printerId);
}

void test_finish_wake_beyond_poll_interval_uses_poll() {
  expectPoll(planNextWake(poll({printer(1, PrintState::Running, 14)}),
                          firedFor({{1, kT0 + 14 * 60}}), kT0, kCfg),
             kT0);  // ETA + 1 min == poll time: tie goes to the poll
}

void test_finish_wake_clamped_to_min_sleep() {
  WakePlan w = planNextWake(poll({printer(1, PrintState::Running, 0)}), firedFor({{1, kT0}}),
                            kT0 + 300, kCfg);
  TEST_ASSERT_EQUAL_INT((int)WakeReason::Finish, (int)w.reason);
  TEST_ASSERT_EQUAL_INT64(kT0 + 300 + kCfg.minSleepSec, w.wakeEpoch);
}

void test_finish_and_prefinish_earliest_wins() {
  // Printer 1: pre-finish fired, finish wake at +9 min.
  // Printer 2: pre-finish target at +6 min wins.
  const PollSnapshot s =
      poll({printer(1, PrintState::Running, 8), printer(2, PrintState::Running, 11)});
  expectPreFinish(planNextWake(s, firedFor({{1, kT0 + 8 * 60}}), kT0, kCfg), kT0 + 6 * 60, 2);
  // Printer 2 at 16 min: its pre-finish (+11) is later than printer 1's finish (+9).
  const PollSnapshot s2 =
      poll({printer(1, PrintState::Running, 8), printer(2, PrintState::Running, 16)});
  WakePlan w = planNextWake(s2, firedFor({{1, kT0 + 8 * 60}}), kT0, kCfg);
  TEST_ASSERT_EQUAL_INT((int)WakeReason::Finish, (int)w.reason);
  TEST_ASSERT_EQUAL_INT64(kT0 + 9 * 60, w.wakeEpoch);
  TEST_ASSERT_EQUAL_INT32(1, w.printerId);
}

void test_finish_wake_needs_running_connected_known_remaining() {
  const AlertState fired = firedFor({{1, kT0 + 4 * 60}});
  expectPoll(planNextWake(poll({printer(1, PrintState::Pause, 4)}), fired, kT0, kCfg), kT0);
  expectPoll(planNextWake(poll({printer(1, PrintState::Running, 4, false)}), fired, kT0, kCfg),
             kT0);
  expectPoll(planNextWake(poll({printer(1, PrintState::Running, -1)}), fired, kT0, kCfg), kT0);
}

void test_finish_wake_uses_stored_eta() {
  // Pre-finish fired at kT0 with 2 min left; a later poll still says 2 min
  // (ETA undershoots) but the finish wake stays at the stored ETA + margin.
  const AlertState fired = firedFor({{1, kT0 + 2 * 60}});
  WakePlan w = planNextWake(poll({printer(1, PrintState::Running, 2)}), fired, kT0, kCfg);
  TEST_ASSERT_EQUAL_INT((int)WakeReason::Finish, (int)w.reason);
  TEST_ASSERT_EQUAL_INT64(kT0 + 2 * 60 + kFinishWakeMarginSec, w.wakeEpoch);
  const int64_t later = kT0 + 60;
  w = planNextWake(poll({printer(1, PrintState::Running, 2)}, PollOutcome::Ok, later), fired,
                   later, kCfg);
  TEST_ASSERT_EQUAL_INT((int)WakeReason::Finish, (int)w.reason);
  TEST_ASSERT_EQUAL_INT64(kT0 + 2 * 60 + kFinishWakeMarginSec, w.wakeEpoch);
}

void test_no_finish_wake_loop_after_finish_wake() {
  // Finish wake happened at ETA + margin, printer still RUNNING with 0 min.
  const AlertState fired = firedFor({{1, kT0}});
  for (int64_t t : {kT0 + kFinishWakeMarginSec, kT0 + kFinishWakeMarginSec + 60,
                    kT0 + 20 * 60}) {
    expectPoll(planNextWake(poll({printer(1, PrintState::Running, 0)}, PollOutcome::Ok, t),
                            fired, t, kCfg),
               t);
    expectPoll(planNextWake(poll({printer(1, PrintState::Running, 1)}, PollOutcome::Ok, t),
                            fired, t, kCfg),
               t);
  }
}

void test_fired_without_stored_eta_no_finish_wake() {
  expectPoll(planNextWake(poll({printer(1, PrintState::Running, 4)}), firedFor({{1, 0}}), kT0,
                          kCfg),
             kT0);
}

void test_unavailable_printer_ignored() {
  PrinterStatus p = printer(1, PrintState::Running, 12);
  p.available = false;
  expectPoll(planNextWake(poll({p}), AlertState{}, kT0, kCfg), kT0);
  expectPoll(planNextWake(poll({p}), firedFor({{1, kT0 + 12 * 60}}), kT0, kCfg), kT0);
}

// --- quiet hours -------------------------------------------------------------------

void test_quiet_hours_winter_cet() {
  // CET = UTC+1.
  TEST_ASSERT_FALSE(isQuietTime(iso("2026-12-15T20:59:00Z"), kVienna, kQuiet));  // 21:59
  TEST_ASSERT_TRUE(isQuietTime(iso("2026-12-15T21:00:00Z"), kVienna, kQuiet));   // 22:00
  TEST_ASSERT_TRUE(isQuietTime(iso("2026-12-15T23:30:00Z"), kVienna, kQuiet));   // 00:30
  TEST_ASSERT_TRUE(isQuietTime(iso("2026-12-16T05:59:00Z"), kVienna, kQuiet));   // 06:59
  TEST_ASSERT_FALSE(isQuietTime(iso("2026-12-16T06:00:00Z"), kVienna, kQuiet));  // 07:00
  TEST_ASSERT_FALSE(isQuietTime(iso("2026-12-16T12:00:00Z"), kVienna, kQuiet));
}

void test_quiet_hours_summer_cest() {
  // CEST = UTC+2.
  TEST_ASSERT_FALSE(isQuietTime(iso("2026-07-01T19:59:00Z"), kVienna, kQuiet));  // 21:59
  TEST_ASSERT_TRUE(isQuietTime(iso("2026-07-01T20:00:00Z"), kVienna, kQuiet));   // 22:00
  TEST_ASSERT_TRUE(isQuietTime(iso("2026-07-02T04:59:00Z"), kVienna, kQuiet));   // 06:59
  TEST_ASSERT_FALSE(isQuietTime(iso("2026-07-02T05:00:00Z"), kVienna, kQuiet));  // 07:00
  // 20:59Z is 21:59 local in winter (not quiet) but 22:59 in summer (quiet).
  TEST_ASSERT_TRUE(isQuietTime(iso("2026-07-01T20:59:00Z"), kVienna, kQuiet));
}

void test_quiet_hours_disabled_when_start_equals_end() {
  const QuietHours off{0, 0};
  TEST_ASSERT_FALSE(isQuietTime(iso("2026-12-15T23:00:00Z"), kVienna, off));
}

// --- staleness ---------------------------------------------------------------------

void test_is_stale_boundaries() {
  const uint32_t iv = 900;
  TEST_ASSERT_FALSE(isStale(kT0, kT0, iv, 2));
  TEST_ASSERT_FALSE(isStale(kT0, kT0 + 1800, iv, 2));  // exactly 2 intervals: not older
  TEST_ASSERT_TRUE(isStale(kT0, kT0 + 1801, iv, 2));
  TEST_ASSERT_TRUE(isStale(0, kT0, iv, 2));             // never polled
  TEST_ASSERT_TRUE(isStale(-5, kT0, iv, 2));
  TEST_ASSERT_FALSE(isStale(kT0 + 30, kT0, iv, 2));     // clock went backwards slightly
}

void test_is_stale_defaults() {
  TEST_ASSERT_FALSE(isStale(kT0, kT0 + 2 * config::kPollIntervalSec));
  TEST_ASSERT_TRUE(isStale(kT0, kT0 + 2 * config::kPollIntervalSec + 1));
}

// --- ETA ---------------------------------------------------------------------------

void test_eta_epoch() {
  TEST_ASSERT_EQUAL_INT64(kT0 + 107 * 60,
                          etaEpoch(printer(1, PrintState::Running, 107), kT0));
  TEST_ASSERT_EQUAL_INT64(kT0, etaEpoch(printer(1, PrintState::Running, 0), kT0));
  TEST_ASSERT_EQUAL_INT64(0, etaEpoch(printer(1, PrintState::Running, -1), kT0));
}

void test_prefinish_disabled_wakes_at_eta() {
  SchedulerConfig cfg;
  cfg.preFinishWake = false;
  AlertState alerts;
  const WakePlan w = planNextWake(poll({printer(1, PrintState::Running, 10)}), alerts, kT0, cfg);
  TEST_ASSERT_EQUAL_INT((int)WakeReason::Finish, (int)w.reason);
  TEST_ASSERT_EQUAL_INT64(kT0 + 10 * 60 + kFinishWakeMarginSec, w.wakeEpoch);
  TEST_ASSERT_EQUAL_INT32(1, w.printerId);
  // Beyond the poll interval the regular poll still comes first.
  expectPoll(planNextWake(poll({printer(1, PrintState::Running, 30)}), alerts, kT0, cfg), kT0);
}

void test_quiet_hours_switched_off() {
  QuietHours q;
  q.enabled = false;
  TEST_ASSERT_FALSE(isQuietTime(iso("2026-12-15T23:00:00Z"), kVienna, q));
  TEST_ASSERT_TRUE(isQuietTime(iso("2026-12-15T23:00:00Z"), kVienna, kQuiet));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_wake_reason_names);
  RUN_TEST(test_no_printers_poll_interval);
  RUN_TEST(test_running_far_from_end_uses_poll);
  RUN_TEST(test_running_near_end_schedules_prefinish);
  RUN_TEST(test_prefinish_target_from_poll_epoch_not_now);
  RUN_TEST(test_remaining_200_uses_poll);
  RUN_TEST(test_two_printers_earliest_wins);
  RUN_TEST(test_fired_prefinish_ignored);
  RUN_TEST(test_fired_flag_of_unused_slot_ignored);
  RUN_TEST(test_paused_printer_ignored);
  RUN_TEST(test_disconnected_printer_ignored);
  RUN_TEST(test_unknown_remaining_ignored);
  RUN_TEST(test_target_in_past_clamped_to_min_sleep);
  RUN_TEST(test_failed_poll_only_polls);
  RUN_TEST(test_tie_prefers_poll);
  RUN_TEST(test_poll_interval_shorter_than_min_sleep_is_clamped);
  RUN_TEST(test_finish_wake_after_prefinish_fired);
  RUN_TEST(test_finish_wake_beyond_poll_interval_uses_poll);
  RUN_TEST(test_finish_wake_clamped_to_min_sleep);
  RUN_TEST(test_finish_and_prefinish_earliest_wins);
  RUN_TEST(test_finish_wake_needs_running_connected_known_remaining);
  RUN_TEST(test_finish_wake_uses_stored_eta);
  RUN_TEST(test_no_finish_wake_loop_after_finish_wake);
  RUN_TEST(test_fired_without_stored_eta_no_finish_wake);
  RUN_TEST(test_unavailable_printer_ignored);
  RUN_TEST(test_quiet_hours_winter_cet);
  RUN_TEST(test_quiet_hours_summer_cest);
  RUN_TEST(test_quiet_hours_disabled_when_start_equals_end);
  RUN_TEST(test_is_stale_boundaries);
  RUN_TEST(test_is_stale_defaults);
  RUN_TEST(test_eta_epoch);
  RUN_TEST(test_prefinish_disabled_wakes_at_eta);
  RUN_TEST(test_quiet_hours_switched_off);
  return UNITY_END();
}
