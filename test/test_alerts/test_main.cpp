// Unit tests for the alert rules engine and the alert log (src/core/alerts).
// Inputs are built by hand; no JSON parsing involved.

#include <stdio.h>
#include <string.h>
#include <unity.h>

#include <initializer_list>
#include <type_traits>

#include "core/alerts.h"

using namespace pocket;

static_assert(std::is_trivially_copyable<AlertState>::value, "AlertState must be POD-copyable");
static_assert(std::is_trivially_copyable<AlertLog>::value, "AlertLog must be POD-copyable");
static_assert(std::is_trivially_copyable<PollSnapshot>::value,
              "PollSnapshot must be POD-copyable");

namespace {

constexpr int64_t kT0 = 1797342454;  // 2026-12-15T13:47:34Z

AlertState state;
AlertEventList events;
AlertConfig cfg;  // lead 5, tolerance 2, threshold 3
int64_t pollNo = 0;

PrinterStatus printer(int32_t id, PrintState st, bool connected = true,
                      int32_t remainingMin = -1) {
  PrinterStatus p;
  p.id = id;
  char name[kNameLen];
  snprintf(name, sizeof name, "P%d", static_cast<int>(id));
  copyString(p.name, name);
  p.connected = connected;
  p.state = st;
  copyString(p.stateRaw, printStateName(st));
  char job[kFileNameLen];
  snprintf(job, sizeof job, "job%d.3mf", static_cast<int>(id));
  copyString(p.jobName, job);
  copyString(p.stageName, st == PrintState::Pause ? "Paused by user" : "Printing");
  p.remainingMin = remainingMin;
  return p;
}

void addHms(PrinterStatus& p, const char* fullCode, const char* description = "") {
  HmsError& e = p.hms[p.hmsCount++];
  copyString(e.fullCode, fullCode);
  copyString(e.code, "0x0");
  copyString(e.description, description);
  e.severity = 2;
}

PollSnapshot poll(std::initializer_list<PrinterStatus> printers,
                  PollOutcome outcome = PollOutcome::Ok) {
  PollSnapshot s;
  s.outcome = outcome;
  s.epoch = kT0 + 60 * (++pollNo);
  for (const auto& p : printers) s.printers[s.printerCount++] = p;
  return s;
}

PollSnapshot failedPoll(PollOutcome outcome = PollOutcome::Unreachable) {
  return poll({}, outcome);
}

PollSnapshot run(const PollSnapshot& s) {
  evaluateAlerts(s, cfg, state, events);
  return s;
}

void runOne(const PrinterStatus& p) { run(poll({p})); }

void expectNoEvents() { TEST_ASSERT_EQUAL_UINT8(0, events.count); }

void expectSingle(AlertKind kind, int32_t printerId = 1) {
  TEST_ASSERT_EQUAL_UINT8(1, events.count);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(kind), static_cast<int>(events.items[0].kind));
  TEST_ASSERT_EQUAL_INT32(printerId, events.items[0].printerId);
}

}  // namespace

void setUp() {
  state = AlertState{};
  events = AlertEventList{};
  cfg = AlertConfig{};
  pollNo = 0;
}
void tearDown() {}

// --- tone / names --------------------------------------------------------------

void test_alert_tone_mapping() {
  TEST_ASSERT_EQUAL_INT((int)AlertTone::Problem, (int)alertTone(AlertKind::PrintFailed));
  TEST_ASSERT_EQUAL_INT((int)AlertTone::Problem, (int)alertTone(AlertKind::PrintPaused));
  TEST_ASSERT_EQUAL_INT((int)AlertTone::Problem, (int)alertTone(AlertKind::HmsError));
  TEST_ASSERT_EQUAL_INT((int)AlertTone::Problem, (int)alertTone(AlertKind::PrinterOffline));
  TEST_ASSERT_EQUAL_INT((int)AlertTone::Problem,
                        (int)alertTone(AlertKind::ServerUnreachable));
  TEST_ASSERT_EQUAL_INT((int)AlertTone::Problem, (int)alertTone(AlertKind::AuthRejected));
  TEST_ASSERT_EQUAL_INT((int)AlertTone::Done, (int)alertTone(AlertKind::PrintFinished));
  TEST_ASSERT_EQUAL_INT((int)AlertTone::PreFinish, (int)alertTone(AlertKind::PreFinish));
}

void test_alert_kind_names() {
  TEST_ASSERT_EQUAL_STRING("print_failed", alertKindName(AlertKind::PrintFailed));
  TEST_ASSERT_EQUAL_STRING("print_paused", alertKindName(AlertKind::PrintPaused));
  TEST_ASSERT_EQUAL_STRING("hms_error", alertKindName(AlertKind::HmsError));
  TEST_ASSERT_EQUAL_STRING("printer_offline", alertKindName(AlertKind::PrinterOffline));
  TEST_ASSERT_EQUAL_STRING("print_finished", alertKindName(AlertKind::PrintFinished));
  TEST_ASSERT_EQUAL_STRING("pre_finish", alertKindName(AlertKind::PreFinish));
  TEST_ASSERT_EQUAL_STRING("server_unreachable", alertKindName(AlertKind::ServerUnreachable));
  TEST_ASSERT_EQUAL_STRING("auth_rejected", alertKindName(AlertKind::AuthRejected));
  TEST_ASSERT_EQUAL_STRING("unknown", alertKindName(static_cast<AlertKind>(0)));
}

// --- basics ------------------------------------------------------------------------

void test_idle_printer_no_events_and_slot_created() {
  TEST_ASSERT_NULL(state.find(1));
  runOne(printer(1, PrintState::Idle));
  expectNoEvents();
  const PrinterAlertState* s = state.find(1);
  TEST_ASSERT_NOT_NULL(s);
  TEST_ASSERT_TRUE(s->lastConnected);
  TEST_ASSERT_EQUAL_INT((int)PrintState::Idle, (int)s->lastState);
  TEST_ASSERT_NULL(state.find(2));
}

void test_output_list_is_cleared_each_poll() {
  runOne(printer(1, PrintState::Failed));
  TEST_ASSERT_EQUAL_UINT8(1, events.count);
  runOne(printer(1, PrintState::Failed));
  expectNoEvents();
}

// --- FAILED ------------------------------------------------------------------------

void test_failed_at_first_observation_fires_once() {
  const PollSnapshot s = run(poll({printer(1, PrintState::Failed)}));
  expectSingle(AlertKind::PrintFailed);
  TEST_ASSERT_EQUAL_STRING("P1", events.items[0].printerName);
  TEST_ASSERT_EQUAL_INT64(s.epoch, events.items[0].epoch);
  runOne(printer(1, PrintState::Failed));
  expectNoEvents();
}

void test_failed_rearms_after_clearing() {
  runOne(printer(1, PrintState::Running));
  runOne(printer(1, PrintState::Failed));
  expectSingle(AlertKind::PrintFailed);
  runOne(printer(1, PrintState::Idle));
  expectNoEvents();
  runOne(printer(1, PrintState::Failed));
  expectSingle(AlertKind::PrintFailed);
}

// --- PAUSE -------------------------------------------------------------------------

void test_pause_fires_with_stage_detail_once() {
  runOne(printer(1, PrintState::Running));
  runOne(printer(1, PrintState::Pause));
  expectSingle(AlertKind::PrintPaused);
  TEST_ASSERT_EQUAL_STRING("Paused by user", events.items[0].detail);
  runOne(printer(1, PrintState::Pause));
  expectNoEvents();
}

void test_pause_running_pause_fires_twice() {
  runOne(printer(1, PrintState::Pause));
  expectSingle(AlertKind::PrintPaused);
  runOne(printer(1, PrintState::Running));
  expectNoEvents();
  runOne(printer(1, PrintState::Pause));
  expectSingle(AlertKind::PrintPaused);
}

// --- FINISH ------------------------------------------------------------------------

void test_finish_at_first_observation_does_not_fire() {
  runOne(printer(1, PrintState::Finish));
  expectNoEvents();
}

void test_running_to_finish_fires_done_once() {
  runOne(printer(1, PrintState::Running, true, 30));
  runOne(printer(1, PrintState::Finish));
  expectSingle(AlertKind::PrintFinished);
  TEST_ASSERT_EQUAL_STRING("job1.3mf", events.items[0].detail);
  TEST_ASSERT_EQUAL_INT((int)AlertTone::Done, (int)alertTone(events.items[0].kind));
  runOne(printer(1, PrintState::Finish));
  expectNoEvents();
}

void test_pause_to_finish_fires() {
  runOne(printer(1, PrintState::Pause));
  runOne(printer(1, PrintState::Finish));
  expectSingle(AlertKind::PrintFinished);
}

void test_idle_to_finish_does_not_fire() {
  runOne(printer(1, PrintState::Idle));
  runOne(printer(1, PrintState::Finish));
  expectNoEvents();
}

// --- offline -----------------------------------------------------------------------

void test_offline_fires_on_transition_only() {
  runOne(printer(1, PrintState::Idle));
  runOne(printer(1, PrintState::Idle, false));
  expectSingle(AlertKind::PrinterOffline);
  runOne(printer(1, PrintState::Idle, false));
  expectNoEvents();
  runOne(printer(1, PrintState::Idle, true));
  expectNoEvents();
  runOne(printer(1, PrintState::Idle, false));
  expectSingle(AlertKind::PrinterOffline);
}

void test_first_observed_disconnected_no_event() {
  runOne(printer(1, PrintState::Failed, false));
  expectNoEvents();
  runOne(printer(1, PrintState::Failed, false));
  expectNoEvents();
}

void test_disconnected_printer_state_rules_suspended() {
  runOne(printer(1, PrintState::Running));
  runOne(printer(1, PrintState::Failed, false));  // stale FAILED while offline
  expectSingle(AlertKind::PrinterOffline);
  TEST_ASSERT_EQUAL_INT((int)PrintState::Running, (int)state.find(1)->lastState);
  TEST_ASSERT_FALSE(state.find(1)->lastConnected);
}

void test_running_offline_finish_after_reconnect_fires_finished() {
  runOne(printer(1, PrintState::Running, true, 60));
  runOne(printer(1, PrintState::Running, false, 60));
  expectSingle(AlertKind::PrinterOffline);
  runOne(printer(1, PrintState::Finish, true));
  expectSingle(AlertKind::PrintFinished);
}

void test_paused_fired_flag_kept_while_offline() {
  runOne(printer(1, PrintState::Pause));
  expectSingle(AlertKind::PrintPaused);
  runOne(printer(1, PrintState::Pause, false));
  expectSingle(AlertKind::PrinterOffline);
  runOne(printer(1, PrintState::Pause, true));
  expectNoEvents();  // same pause, already reported
}

// --- HMS ---------------------------------------------------------------------------

void test_hms_two_new_codes_two_events() {
  PrinterStatus p = printer(1, PrintState::Running);
  addHms(p, "0300800400010001", "Nozzle clog");
  addHms(p, "0C0003000002000A");
  runOne(p);
  TEST_ASSERT_EQUAL_UINT8(2, events.count);
  TEST_ASSERT_EQUAL_INT((int)AlertKind::HmsError, (int)events.items[0].kind);
  TEST_ASSERT_EQUAL_UINT64(0x0300800400010001ULL, events.items[0].hmsCode);
  TEST_ASSERT_EQUAL_STRING("Nozzle clog", events.items[0].detail);
  TEST_ASSERT_EQUAL_UINT64(0x0C0003000002000AULL, events.items[1].hmsCode);
  TEST_ASSERT_EQUAL_STRING("0C0003000002000A", events.items[1].detail);  // no description
  runOne(p);
  expectNoEvents();
}

void test_hms_code_vanishes_and_returns_fires_again() {
  PrinterStatus both = printer(1, PrintState::Running);
  addHms(both, "0300800400010001");
  addHms(both, "0C0003000002000A");
  PrinterStatus one = printer(1, PrintState::Running);
  addHms(one, "0300800400010001");
  runOne(both);
  TEST_ASSERT_EQUAL_UINT8(2, events.count);
  runOne(one);
  expectNoEvents();
  runOne(both);
  expectSingle(AlertKind::HmsError);
  TEST_ASSERT_EQUAL_UINT64(0x0C0003000002000AULL, events.items[0].hmsCode);
}

void test_hms_key_zero_ignored() {
  PrinterStatus p = printer(1, PrintState::Running);
  HmsError& e = p.hms[p.hmsCount++];
  copyString(e.fullCode, "garbage");
  copyString(e.code, "");
  runOne(p);
  expectNoEvents();
  TEST_ASSERT_EQUAL_UINT8(0, state.find(1)->activeHmsCount);
}

void test_hms_falls_back_to_code_in_detail() {
  PrinterStatus p = printer(1, PrintState::Running);
  HmsError& e = p.hms[p.hmsCount++];
  copyString(e.code, "0x8004");
  runOne(p);
  expectSingle(AlertKind::HmsError);
  TEST_ASSERT_EQUAL_UINT64(0x8004ULL, events.items[0].hmsCode);
  TEST_ASSERT_EQUAL_STRING("0x8004", events.items[0].detail);
}

void test_hms_not_evaluated_while_offline() {
  runOne(printer(1, PrintState::Running));
  PrinterStatus p = printer(1, PrintState::Running, false);
  addHms(p, "0300800400010001");
  runOne(p);
  expectSingle(AlertKind::PrinterOffline);
  p.connected = true;
  runOne(p);
  expectSingle(AlertKind::HmsError);
}

// --- pre-finish --------------------------------------------------------------------

void test_prefinish_fires_at_lead_plus_tolerance_once() {
  runOne(printer(1, PrintState::Running, true, 8));
  expectNoEvents();
  runOne(printer(1, PrintState::Running, true, 7));
  expectSingle(AlertKind::PreFinish);
  TEST_ASSERT_EQUAL_INT32(7, events.items[0].remainingMin);
  TEST_ASSERT_EQUAL_STRING("job1.3mf", events.items[0].detail);
  TEST_ASSERT_EQUAL_INT((int)AlertTone::PreFinish, (int)alertTone(events.items[0].kind));
  runOne(printer(1, PrintState::Running, true, 5));
  expectNoEvents();
  runOne(printer(1, PrintState::Running, true, 0));
  expectNoEvents();
}

void test_prefinish_unknown_remaining_ignored() {
  runOne(printer(1, PrintState::Running, true, -1));
  expectNoEvents();
}

void test_prefinish_only_while_running() {
  runOne(printer(1, PrintState::Prepare, true, 3));
  expectNoEvents();
  runOne(printer(1, PrintState::Pause, true, 3));
  expectSingle(AlertKind::PrintPaused);
}

void test_prefinish_not_repeated_after_pause_resume() {
  runOne(printer(1, PrintState::Running, true, 6));
  expectSingle(AlertKind::PreFinish);
  runOne(printer(1, PrintState::Pause, true, 6));
  expectSingle(AlertKind::PrintPaused);
  runOne(printer(1, PrintState::Running, true, 6));
  expectNoEvents();
}

void test_prefinish_rearms_after_finish_for_next_print() {
  runOne(printer(1, PrintState::Running, true, 7));
  expectSingle(AlertKind::PreFinish);
  runOne(printer(1, PrintState::Finish));
  expectSingle(AlertKind::PrintFinished);
  runOne(printer(1, PrintState::Running, true, 120));
  expectNoEvents();
  runOne(printer(1, PrintState::Running, true, 4));
  expectSingle(AlertKind::PreFinish);
}

void test_prefinish_rearms_after_idle() {
  runOne(printer(1, PrintState::Running, true, 2));
  expectSingle(AlertKind::PreFinish);
  runOne(printer(1, PrintState::Idle));
  expectNoEvents();
  runOne(printer(1, PrintState::Running, true, 2));
  expectSingle(AlertKind::PreFinish);
}

void test_prefinish_respects_config() {
  cfg.preFinishLeadMin = 10;
  cfg.preFinishToleranceMin = 0;
  runOne(printer(1, PrintState::Running, true, 11));
  expectNoEvents();
  runOne(printer(1, PrintState::Running, true, 10));
  expectSingle(AlertKind::PreFinish);
}

// --- server ------------------------------------------------------------------------

void test_server_failures_threshold_fires_once() {
  run(failedPoll());
  expectNoEvents();
  run(failedPoll());
  expectNoEvents();
  run(failedPoll());
  expectSingle(AlertKind::ServerUnreachable, kServerPrinterId);
  TEST_ASSERT_EQUAL_STRING("", events.items[0].printerName);
  run(failedPoll());
  expectNoEvents();
  run(poll({}));
  expectNoEvents();
  TEST_ASSERT_EQUAL_UINT8(0, state.consecutiveFailures);
  run(failedPoll());
  run(failedPoll());
  expectNoEvents();
  run(failedPoll());
  expectSingle(AlertKind::ServerUnreachable, kServerPrinterId);
}

void test_server_ok_in_between_resets_counter() {
  run(failedPoll());
  run(failedPoll());
  run(poll({}));
  run(failedPoll());
  run(failedPoll());
  expectNoEvents();
}

void test_server_unauthorized_kind_is_latest_failure() {
  run(failedPoll(PollOutcome::Unreachable));
  run(failedPoll(PollOutcome::Unreachable));
  run(failedPoll(PollOutcome::Unauthorized));
  expectSingle(AlertKind::AuthRejected, kServerPrinterId);
}

void test_server_auth_rejected_after_unreachable_alerts_too() {
  for (int i = 0; i < 3; ++i) run(failedPoll(PollOutcome::Unreachable));
  expectSingle(AlertKind::ServerUnreachable, kServerPrinterId);
  run(failedPoll(PollOutcome::Unauthorized));
  expectSingle(AlertKind::AuthRejected, kServerPrinterId);
  run(failedPoll(PollOutcome::Unauthorized));
  expectNoEvents();
}

void test_server_error_counts_as_unreachable() {
  run(failedPoll(PollOutcome::Error));
  run(failedPoll(PollOutcome::Error));
  run(failedPoll(PollOutcome::Error));
  expectSingle(AlertKind::ServerUnreachable, kServerPrinterId);
}

void test_server_failure_counter_saturates() {
  for (int i = 0; i < 600; ++i) run(failedPoll());
  TEST_ASSERT_EQUAL_UINT8(255, state.consecutiveFailures);
  expectNoEvents();
  TEST_ASSERT_TRUE(state.serverAlertFired);
}

void test_failed_poll_does_not_touch_printer_state() {
  runOne(printer(1, PrintState::Running, true, 60));
  AlertState before = state;
  // A failed poll that (incorrectly) still carries printer data must be ignored.
  PollSnapshot s = poll({printer(1, PrintState::Failed, false)}, PollOutcome::Unreachable);
  run(s);
  expectNoEvents();
  TEST_ASSERT_EQUAL_MEMORY(before.printers, state.printers, sizeof state.printers);
  // An empty failed poll must not free the slot either.
  run(failedPoll());
  TEST_ASSERT_NOT_NULL(state.find(1));
  runOne(printer(1, PrintState::Finish));
  expectSingle(AlertKind::PrintFinished);
}

namespace {
PrinterStatus unavailable(int32_t id) {
  PrinterStatus p = printer(id, PrintState::Unknown, false);
  p.available = false;
  return p;
}
}  // namespace

void test_all_printers_unavailable_counts_as_failed_poll() {
  for (int i = 0; i < 2; ++i) {
    run(poll({unavailable(1), unavailable(2)}));
    expectNoEvents();
  }
  run(poll({unavailable(1), unavailable(2)}));
  expectSingle(AlertKind::ServerUnreachable, kServerPrinterId);
  run(poll({unavailable(1), unavailable(2)}));
  expectNoEvents();
  TEST_ASSERT_TRUE(state.serverAlertFired);
  // A poll with an available printer resets the counter.
  run(poll({printer(1, PrintState::Idle), unavailable(2)}));
  expectNoEvents();
  TEST_ASSERT_EQUAL_UINT8(0, state.consecutiveFailures);
  TEST_ASSERT_FALSE(state.serverAlertFired);
}

void test_some_printers_available_is_ok_poll() {
  run(failedPoll());
  run(failedPoll());
  run(poll({unavailable(1), printer(2, PrintState::Idle)}));
  expectNoEvents();
  TEST_ASSERT_EQUAL_UINT8(0, state.consecutiveFailures);
}

void test_all_unavailable_keeps_printer_state() {
  run(poll({printer(1, PrintState::Running, true, 30), printer(2, PrintState::Idle)}));
  AlertState before = state;
  run(poll({unavailable(1)}));  // printer 2 missing too: slot must not be freed
  expectNoEvents();
  TEST_ASSERT_EQUAL_MEMORY(before.printers, state.printers, sizeof state.printers);
  TEST_ASSERT_EQUAL_UINT8(1, state.consecutiveFailures);
  runOne(printer(1, PrintState::Finish));
  expectSingle(AlertKind::PrintFinished);
}

// --- slots -------------------------------------------------------------------------

void test_printer_removed_from_list_frees_slot() {
  run(poll({printer(1, PrintState::Running), printer(2, PrintState::Running)}));
  TEST_ASSERT_NOT_NULL(state.find(1));
  TEST_ASSERT_NOT_NULL(state.find(2));
  run(poll({printer(2, PrintState::Running)}));
  TEST_ASSERT_NULL(state.find(1));
  TEST_ASSERT_NOT_NULL(state.find(2));
  // Printer 1 coming back is a first observation again: FINISH does not fire.
  run(poll({printer(1, PrintState::Finish), printer(2, PrintState::Running)}));
  expectNoEvents();
}

void test_max_printers_all_tracked_and_freed_slot_reused() {
  run(poll({printer(1, PrintState::Idle), printer(2, PrintState::Idle),
            printer(3, PrintState::Idle), printer(4, PrintState::Idle)}));
  for (int id = 1; id <= 4; ++id) TEST_ASSERT_NOT_NULL(state.find(id));
  run(poll({printer(1, PrintState::Idle), printer(2, PrintState::Idle),
            printer(3, PrintState::Idle), printer(5, PrintState::Failed)}));
  TEST_ASSERT_NULL(state.find(4));
  expectSingle(AlertKind::PrintFailed, 5);
  TEST_ASSERT_NOT_NULL(state.find(5));
}

void test_events_ordered_per_printer_in_poll_order() {
  run(poll({printer(7, PrintState::Pause), printer(3, PrintState::Failed)}));
  TEST_ASSERT_EQUAL_UINT8(2, events.count);
  TEST_ASSERT_EQUAL_INT32(7, events.items[0].printerId);
  TEST_ASSERT_EQUAL_INT32(3, events.items[1].printerId);
}

void test_worst_case_poll_fits_without_dropping() {
  PollSnapshot s;
  s.outcome = PollOutcome::Ok;
  s.epoch = kT0;
  for (int id = 1; id <= static_cast<int>(kMaxPrinters); ++id) {
    PrinterStatus p = printer(id, PrintState::Running);
    p.remainingMin = 1;  // pre-finish
    char code[kHmsCodeLen];
    for (int h = 0; h < static_cast<int>(kMaxHmsErrors); ++h) {
      snprintf(code, sizeof code, "%04X%04X", id, h + 1);
      addHms(p, code);
    }
    s.printers[s.printerCount++] = p;
  }
  run(s);  // per printer: 4 HMS + PreFinish
  for (uint8_t i = 0; i < s.printerCount; ++i) s.printers[i].state = PrintState::Pause;
  for (uint8_t i = 0; i < s.printerCount; ++i) s.printers[i].hmsCount = 0;
  run(s);
  for (uint8_t i = 0; i < s.printerCount; ++i) {
    PrinterStatus& p = s.printers[i];
    p.state = PrintState::Failed;
    char code[kHmsCodeLen];
    for (int h = 0; h < static_cast<int>(kMaxHmsErrors); ++h) {
      snprintf(code, sizeof code, "%04X%04X", p.id, h + 1);
      addHms(p, code);
    }
  }
  run(s);  // per printer: FAILED + 4 re-armed HMS
  TEST_ASSERT_EQUAL_UINT8(kMaxPrinters * (kMaxHmsErrors + 1), events.count);
  TEST_ASSERT_EQUAL_UINT8(0, events.dropped);
  TEST_ASSERT_TRUE(events.count <= kMaxEventsPerPoll);
  run(s);  // nothing repeats
  TEST_ASSERT_EQUAL_UINT8(0, events.count);

  // Job change: per printer Finished (previous job) + PreFinish + every HMS.
  state = AlertState{};
  for (uint8_t i = 0; i < s.printerCount; ++i) {
    PrinterStatus& p = s.printers[i];
    p.state = PrintState::Running;
    p.hmsCount = 0;
    p.remainingMin = 100;
    p.progress = 95;  // nearly done, so the job change counts as finished
  }
  run(s);
  TEST_ASSERT_EQUAL_UINT8(0, events.count);
  for (uint8_t i = 0; i < s.printerCount; ++i) {
    PrinterStatus& p = s.printers[i];
    copyString(p.jobName, "next.3mf");
    p.remainingMin = 1;
    char code[kHmsCodeLen];
    for (int h = 0; h < static_cast<int>(kMaxHmsErrors); ++h) {
      snprintf(code, sizeof code, "%04X%04X", p.id, h + 1);
      addHms(p, code);
    }
  }
  run(s);
  TEST_ASSERT_EQUAL_UINT8(kMaxPrinters * (kMaxHmsErrors + 2), events.count);
  TEST_ASSERT_EQUAL_UINT8(0, events.dropped);
  TEST_ASSERT_TRUE(events.count <= kMaxEventsPerPoll);
}

// --- back-to-back prints (job change) ----------------------------------------------

namespace {
PrinterStatus job(PrintState st, const char* name, float progress, int32_t remainingMin = -1) {
  PrinterStatus p = printer(1, st, true, remainingMin);
  copyString(p.jobName, name);
  p.progress = progress;
  return p;
}
}  // namespace

void test_job_change_running_to_running_finishes_previous_and_rearms() {
  runOne(job(PrintState::Running, "A.3mf", 90, 6));
  expectSingle(AlertKind::PreFinish);
  runOne(job(PrintState::Running, "B.3mf", 1, 120));
  expectSingle(AlertKind::PrintFinished);
  TEST_ASSERT_EQUAL_STRING("A.3mf", events.items[0].detail);
  TEST_ASSERT_FALSE(state.find(1)->preFinishFired);
  runOne(job(PrintState::Running, "B.3mf", 50, 60));
  expectNoEvents();
  runOne(job(PrintState::Running, "B.3mf", 95, 4));
  expectSingle(AlertKind::PreFinish);
  TEST_ASSERT_EQUAL_STRING("B.3mf", events.items[0].detail);
}

void test_job_empty_name_is_not_a_job_change() {
  runOne(job(PrintState::Running, "A.3mf", 90, 6));
  expectSingle(AlertKind::PreFinish);
  runOne(job(PrintState::Running, "", 92, 5));  // transient empty name
  expectNoEvents();
  runOne(job(PrintState::Running, "A.3mf", 94, 4));
  expectNoEvents();
}

void test_unknown_progress_is_not_a_job_change() {
  runOne(job(PrintState::Running, "A.3mf", 95, 5));
  expectSingle(AlertKind::PreFinish);
  runOne(job(PrintState::Running, "A.3mf", -1, 4));  // progress missing/null
  expectNoEvents();
  runOne(job(PrintState::Running, "A.3mf", 97, 3));
  expectNoEvents();
}

void test_resume_after_pause_rebases_finish_eta() {
  runOne(job(PrintState::Running, "A.3mf", 95, 5));
  expectSingle(AlertKind::PreFinish);
  const int64_t firstEta = state.find(1)->finishEta;
  runOne(job(PrintState::Pause, "A.3mf", 96, 4));
  expectSingle(AlertKind::PrintPaused);
  PrinterStatus resumed = job(PrintState::Running, "A.3mf", 96, 4);
  run(poll({resumed}));
  expectNoEvents();
  const int64_t pollEpoch = state.find(1)->finishEta - 3 * 60;
  TEST_ASSERT_TRUE(state.find(1)->finishEta > firstEta);
  // Rebased exactly once: a further RUNNING poll keeps it.
  const int64_t rebased = state.find(1)->finishEta;
  runOne(job(PrintState::Running, "A.3mf", 98, 1));
  TEST_ASSERT_EQUAL_INT64(rebased, state.find(1)->finishEta);
  (void)pollEpoch;
}

void test_progress_does_not_leak_into_next_job() {
  runOne(job(PrintState::Running, "A.3mf", 95, 5));
  expectSingle(AlertKind::PreFinish);
  runOne(job(PrintState::Running, "B.3mf", -1, 120));  // new job, progress unknown
  expectSingle(AlertKind::PrintFinished);
  runOne(job(PrintState::Running, "B.3mf", 2, 118));
  expectNoEvents();
}

void test_progress_does_not_leak_across_idle() {
  runOne(job(PrintState::Running, "B.3mf", 99, 1));
  expectSingle(AlertKind::PreFinish);
  runOne(job(PrintState::Finish, "B.3mf", 100));
  expectSingle(AlertKind::PrintFinished);
  runOne(job(PrintState::Idle, "B.3mf", 100));
  expectNoEvents();
  runOne(job(PrintState::Running, "C.3mf", -1, 90));
  expectNoEvents();
  runOne(job(PrintState::Running, "C.3mf", 1, 89));
  expectNoEvents();
}

void test_same_file_reprint_via_prepare_with_unknown_progress() {
  runOne(job(PrintState::Running, "A.3mf", 97, 3));
  expectSingle(AlertKind::PreFinish);
  runOne(job(PrintState::Prepare, "A.3mf", -1));
  expectSingle(AlertKind::PrintFinished);
  TEST_ASSERT_EQUAL_STRING("A.3mf", events.items[0].detail);
  runOne(job(PrintState::Running, "A.3mf", 0, 100));
  expectNoEvents();
  runOne(job(PrintState::Running, "A.3mf", 96, 4));
  expectSingle(AlertKind::PreFinish);
}

void test_failed_twice_with_different_jobs_alerts_twice() {
  runOne(job(PrintState::Failed, "A.3mf", 3));
  expectSingle(AlertKind::PrintFailed);
  runOne(job(PrintState::Failed, "B.3mf", 2));  // B ran and failed between polls
  expectSingle(AlertKind::PrintFailed);
  runOne(job(PrintState::Failed, "B.3mf", 2));
  expectNoEvents();
}

void test_finish_twice_with_different_jobs_alerts_twice() {
  runOne(job(PrintState::Running, "A.3mf", 50, 60));
  runOne(job(PrintState::Finish, "A.3mf", 100));
  expectSingle(AlertKind::PrintFinished);
  runOne(job(PrintState::Finish, "B.3mf", 100));  // B printed completely between polls
  expectSingle(AlertKind::PrintFinished);
  TEST_ASSERT_EQUAL_STRING("B.3mf", events.items[0].detail);
  runOne(job(PrintState::Finish, "B.3mf", 100));
  expectNoEvents();
}

void test_job_change_running_to_prepare() {
  runOne(job(PrintState::Running, "A.3mf", 97, 3));
  expectSingle(AlertKind::PreFinish);
  runOne(job(PrintState::Prepare, "B.3mf", 0));
  expectSingle(AlertKind::PrintFinished);
  TEST_ASSERT_EQUAL_STRING("A.3mf", events.items[0].detail);
  runOne(job(PrintState::Running, "B.3mf", 10, 7));
  expectSingle(AlertKind::PreFinish);
  TEST_ASSERT_EQUAL_STRING("B.3mf", events.items[0].detail);
}

void test_job_change_same_name_progress_drop_is_new_job() {
  runOne(job(PrintState::Running, "A.3mf", 95, 5));
  expectSingle(AlertKind::PreFinish);
  runOne(job(PrintState::Running, "A.3mf", 3, 100));
  expectSingle(AlertKind::PrintFinished);
  TEST_ASSERT_EQUAL_STRING("A.3mf", events.items[0].detail);
  runOne(job(PrintState::Running, "A.3mf", 97, 2));
  expectSingle(AlertKind::PreFinish);
}

void test_job_progress_increase_or_small_drop_is_same_job() {
  runOne(job(PrintState::Running, "A.3mf", 40, 60));
  runOne(job(PrintState::Running, "A.3mf", 60, 40));
  expectNoEvents();
  runOne(job(PrintState::Running, "A.3mf", 45, 40));  // 15-point jitter: same job
  expectNoEvents();
  runOne(job(PrintState::Running, "A.3mf", 96, 3));
  expectSingle(AlertKind::PreFinish);
  runOne(job(PrintState::Running, "A.3mf", 99, 1));
  expectNoEvents();
}

void test_job_change_resets_pause_flag_for_new_job() {
  runOne(job(PrintState::Pause, "A.3mf", 92));
  expectSingle(AlertKind::PrintPaused);
  runOne(job(PrintState::Pause, "B.3mf", 0));
  TEST_ASSERT_EQUAL_UINT8(2, events.count);
  TEST_ASSERT_EQUAL_INT((int)AlertKind::PrintFinished, (int)events.items[0].kind);
  TEST_ASSERT_EQUAL_STRING("A.3mf", events.items[0].detail);
  TEST_ASSERT_EQUAL_INT((int)AlertKind::PrintPaused, (int)events.items[1].kind);
}

void test_job_change_from_prepare_does_not_finish() {
  runOne(job(PrintState::Prepare, "A.3mf", 0));
  runOne(job(PrintState::Running, "B.3mf", 0, 100));
  expectNoEvents();
}

void test_prefinish_stores_finish_eta() {
  const PollSnapshot s = run(poll({printer(1, PrintState::Running, true, 6)}));
  expectSingle(AlertKind::PreFinish);
  TEST_ASSERT_EQUAL_INT64(s.epoch + 6 * 60, state.find(1)->finishEta);
  runOne(printer(1, PrintState::Running, true, 2));  // later polls keep the ETA
  TEST_ASSERT_EQUAL_INT64(s.epoch + 6 * 60, state.find(1)->finishEta);
  runOne(printer(1, PrintState::Finish));
  TEST_ASSERT_EQUAL_INT64(0, state.find(1)->finishEta);
}

void test_job_change_resets_finish_eta() {
  runOne(job(PrintState::Running, "A.3mf", 95, 6));
  TEST_ASSERT_NOT_EQUAL(0, state.find(1)->finishEta);
  runOne(job(PrintState::Running, "B.3mf", 1, 120));
  TEST_ASSERT_EQUAL_INT64(0, state.find(1)->finishEta);
}

void test_job_change_after_cancel_is_silent() {
  runOne(job(PrintState::Running, "A.3mf", 30, 90));
  expectNoEvents();
  runOne(job(PrintState::Running, "B.3mf", 1, 120));  // A cancelled at 30 %
  expectNoEvents();
  TEST_ASSERT_FALSE(state.find(1)->preFinishFired);
  // Same file restarted after a cancel (progress drop) is silent too.
  runOne(job(PrintState::Running, "B.3mf", 40, 60));
  runOne(job(PrintState::Pause, "B.3mf", 5));
  expectSingle(AlertKind::PrintPaused);
}

void test_job_change_at_90_percent_without_prefinish_finishes() {
  runOne(job(PrintState::Running, "A.3mf", 90, 30));  // slow ETA: no pre-finish
  expectNoEvents();
  runOne(job(PrintState::Running, "B.3mf", 1, 120));
  expectSingle(AlertKind::PrintFinished);
  TEST_ASSERT_EQUAL_STRING("A.3mf", events.items[0].detail);
}

// --- unknown state -------------------------------------------------------------------

void test_unknown_state_keeps_last_state_for_finish() {
  runOne(printer(1, PrintState::Running, true, 30));
  runOne(printer(1, PrintState::Unknown));
  expectNoEvents();
  TEST_ASSERT_EQUAL_INT((int)PrintState::Running, (int)state.find(1)->lastState);
  TEST_ASSERT_TRUE(state.find(1)->lastConnected);
  runOne(printer(1, PrintState::Finish));
  expectSingle(AlertKind::PrintFinished);
}

void test_unknown_state_does_not_rearm_prefinish() {
  runOne(printer(1, PrintState::Running, true, 6));
  expectSingle(AlertKind::PreFinish);
  runOne(printer(1, PrintState::Unknown, true, 5));
  expectNoEvents();
  runOne(printer(1, PrintState::Running, true, 4));
  expectNoEvents();
}

void test_unknown_state_still_evaluates_hms() {
  runOne(printer(1, PrintState::Running));
  PrinterStatus p = printer(1, PrintState::Unknown);
  addHms(p, "0300800400010001");
  runOne(p);
  expectSingle(AlertKind::HmsError);
}

// --- unavailable printers -------------------------------------------------------------

void test_unavailable_printer_keeps_state_and_slot() {
  runOne(printer(1, PrintState::Running, true, 30));
  AlertState before = state;
  PrinterStatus gone;
  gone.id = 1;
  copyString(gone.name, "P1");
  gone.available = false;  // connected = false, state Unknown: must not matter
  runOne(gone);
  expectNoEvents();
  TEST_ASSERT_NOT_NULL(state.find(1));
  TEST_ASSERT_EQUAL_MEMORY(before.printers, state.printers, sizeof state.printers);
  runOne(printer(1, PrintState::Finish));
  expectSingle(AlertKind::PrintFinished);
}

void test_unavailable_unseen_printer_no_events() {
  PrinterStatus gone = printer(1, PrintState::Failed);
  gone.available = false;
  runOne(gone);
  expectNoEvents();
}

// --- HMS truncation --------------------------------------------------------------------

namespace {
PrinterStatus hmsSubset(std::initializer_list<const char*> codes, uint8_t dropped) {
  PrinterStatus p = printer(1, PrintState::Running);
  for (const char* c : codes) addHms(p, c);
  p.hmsDropped = dropped;
  return p;
}
}  // namespace

void test_hms_truncated_rotation_does_not_realert() {
  runOne(hmsSubset({"A1", "A2", "A3", "A4"}, 2));
  TEST_ASSERT_EQUAL_UINT8(4, events.count);
  runOne(hmsSubset({"A3", "A4", "A5", "A6"}, 2));
  TEST_ASSERT_EQUAL_UINT8(2, events.count);
  TEST_ASSERT_EQUAL_UINT64(0xA5, events.items[0].hmsCode);
  TEST_ASSERT_EQUAL_UINT64(0xA6, events.items[1].hmsCode);
  runOne(hmsSubset({"A1", "A2", "A5", "A6"}, 2));
  expectNoEvents();
  runOne(hmsSubset({"A6", "A4", "A2", "A3"}, 2));
  expectNoEvents();
  // Complete list: vanished codes re-arm as usual.
  runOne(hmsSubset({"A1", "A2"}, 0));
  expectNoEvents();
  TEST_ASSERT_EQUAL_UINT8(2, state.find(1)->activeHmsCount);
  runOne(hmsSubset({"A1", "A2", "A5"}, 0));
  expectSingle(AlertKind::HmsError);
  TEST_ASSERT_EQUAL_UINT64(0xA5, events.items[0].hmsCode);
}

void test_hms_tracked_capacity_bounded() {
  runOne(hmsSubset({"B1", "B2", "B3", "B4"}, 10));
  runOne(hmsSubset({"B5", "B6", "B7", "B8"}, 10));
  TEST_ASSERT_EQUAL_UINT8(4, events.count);
  TEST_ASSERT_EQUAL_UINT8(kMaxTrackedHms, state.find(1)->activeHmsCount);
  runOne(hmsSubset({"B9", "BA", "BB", "BC"}, 10));
  TEST_ASSERT_EQUAL_UINT8(4, events.count);
  TEST_ASSERT_EQUAL_UINT8(kMaxTrackedHms, state.find(1)->activeHmsCount);
  // The current codes always survive; the oldest carried-over ones fall off.
  runOne(hmsSubset({"B9", "BA", "BB", "BC"}, 10));
  expectNoEvents();
}

// --- AlertLog ----------------------------------------------------------------------

namespace {
AlertEvent ev(int32_t id) {
  AlertEvent e;
  e.kind = AlertKind::PrintFailed;
  e.printerId = id;
  e.epoch = kT0 + id;
  return e;
}
}  // namespace

void test_log_newest_first() {
  AlertLog log;
  TEST_ASSERT_EQUAL_size_t(0, log.size());
  log.push(ev(1));
  log.push(ev(2));
  log.push(ev(3));
  TEST_ASSERT_EQUAL_size_t(3, log.size());
  TEST_ASSERT_EQUAL_INT32(3, log.newest(0).event.printerId);
  TEST_ASSERT_EQUAL_INT32(2, log.newest(1).event.printerId);
  TEST_ASSERT_EQUAL_INT32(1, log.newest(2).event.printerId);
}

void test_log_ring_wraparound() {
  AlertLog log;
  const int total = static_cast<int>(kAlertLogCapacity) + 5;
  for (int i = 1; i <= total; ++i) log.push(ev(i));
  TEST_ASSERT_EQUAL_size_t(kAlertLogCapacity, log.size());
  TEST_ASSERT_EQUAL_INT32(total, log.newest(0).event.printerId);
  TEST_ASSERT_EQUAL_INT32(total - static_cast<int>(kAlertLogCapacity) + 1,
                          log.newest(kAlertLogCapacity - 1).event.printerId);
}

void test_log_acknowledge() {
  AlertLog log;
  log.push(ev(1));
  log.push(ev(2));
  TEST_ASSERT_EQUAL_size_t(2, log.unacknowledgedCount());
  log.acknowledgeAll();
  TEST_ASSERT_EQUAL_size_t(0, log.unacknowledgedCount());
  TEST_ASSERT_TRUE(log.newest(0).acknowledged);
  log.push(ev(3));
  TEST_ASSERT_EQUAL_size_t(1, log.unacknowledgedCount());
  TEST_ASSERT_FALSE(log.newest(0).acknowledged);
  TEST_ASSERT_TRUE(log.newest(1).acknowledged);
}

void test_log_overwrite_resets_acknowledged() {
  AlertLog log;
  for (size_t i = 0; i < kAlertLogCapacity; ++i) log.push(ev(static_cast<int32_t>(i)));
  log.acknowledgeAll();
  log.push(ev(100));
  TEST_ASSERT_EQUAL_size_t(1, log.unacknowledgedCount());
  TEST_ASSERT_EQUAL_size_t(kAlertLogCapacity, log.size());
}

void test_log_push_all_and_clear() {
  AlertLog log;
  run(poll({printer(1, PrintState::Failed), printer(2, PrintState::Pause)}));
  log.pushAll(events);
  TEST_ASSERT_EQUAL_size_t(2, log.size());
  TEST_ASSERT_EQUAL_INT32(2, log.newest(0).event.printerId);
  TEST_ASSERT_EQUAL_INT32(1, log.newest(1).event.printerId);
  log.clear();
  TEST_ASSERT_EQUAL_size_t(0, log.size());
  TEST_ASSERT_EQUAL_size_t(0, log.unacknowledgedCount());
}

void test_garbage_restored_counters_are_clamped() {
  AlertLog log;
  log.head = 200;
  log.count = 250;
  TEST_ASSERT_EQUAL_size_t(kAlertLogCapacity, log.size());
  TEST_ASSERT_EQUAL_size_t(kAlertLogCapacity, log.unacknowledgedCount());
  log.push(ev(42));
  TEST_ASSERT_EQUAL_INT32(42, log.newest(0).event.printerId);
  TEST_ASSERT_EQUAL_size_t(kAlertLogCapacity, log.size());
  log.acknowledgeAll();
  TEST_ASSERT_EQUAL_size_t(0, log.unacknowledgedCount());

  runOne(printer(1, PrintState::Running));
  PrinterAlertState& slot = state.printers[0];
  TEST_ASSERT_EQUAL_INT32(1, slot.printerId);
  slot.activeHmsCount = 200;
  PrinterStatus p = printer(1, PrintState::Running);
  addHms(p, "0300800400010001");
  p.hmsDropped = 3;  // carry-over path reads the stored list
  runOne(p);
  expectSingle(AlertKind::HmsError);
  TEST_ASSERT_TRUE(state.find(1)->activeHmsCount <= kMaxTrackedHms);
  runOne(p);
  expectNoEvents();
}

void test_state_survives_byte_copy() {
  runOne(printer(1, PrintState::Pause));
  unsigned char raw[sizeof(AlertState)];
  memcpy(raw, &state, sizeof raw);
  AlertState restored;
  memcpy(&restored, raw, sizeof raw);
  state = restored;
  runOne(printer(1, PrintState::Pause));
  expectNoEvents();
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_alert_tone_mapping);
  RUN_TEST(test_alert_kind_names);
  RUN_TEST(test_idle_printer_no_events_and_slot_created);
  RUN_TEST(test_output_list_is_cleared_each_poll);
  RUN_TEST(test_failed_at_first_observation_fires_once);
  RUN_TEST(test_failed_rearms_after_clearing);
  RUN_TEST(test_pause_fires_with_stage_detail_once);
  RUN_TEST(test_pause_running_pause_fires_twice);
  RUN_TEST(test_finish_at_first_observation_does_not_fire);
  RUN_TEST(test_running_to_finish_fires_done_once);
  RUN_TEST(test_pause_to_finish_fires);
  RUN_TEST(test_idle_to_finish_does_not_fire);
  RUN_TEST(test_offline_fires_on_transition_only);
  RUN_TEST(test_first_observed_disconnected_no_event);
  RUN_TEST(test_disconnected_printer_state_rules_suspended);
  RUN_TEST(test_running_offline_finish_after_reconnect_fires_finished);
  RUN_TEST(test_paused_fired_flag_kept_while_offline);
  RUN_TEST(test_hms_two_new_codes_two_events);
  RUN_TEST(test_hms_code_vanishes_and_returns_fires_again);
  RUN_TEST(test_hms_key_zero_ignored);
  RUN_TEST(test_hms_falls_back_to_code_in_detail);
  RUN_TEST(test_hms_not_evaluated_while_offline);
  RUN_TEST(test_prefinish_fires_at_lead_plus_tolerance_once);
  RUN_TEST(test_prefinish_unknown_remaining_ignored);
  RUN_TEST(test_prefinish_only_while_running);
  RUN_TEST(test_prefinish_not_repeated_after_pause_resume);
  RUN_TEST(test_prefinish_rearms_after_finish_for_next_print);
  RUN_TEST(test_prefinish_rearms_after_idle);
  RUN_TEST(test_prefinish_respects_config);
  RUN_TEST(test_server_failures_threshold_fires_once);
  RUN_TEST(test_server_ok_in_between_resets_counter);
  RUN_TEST(test_server_unauthorized_kind_is_latest_failure);
  RUN_TEST(test_server_auth_rejected_after_unreachable_alerts_too);
  RUN_TEST(test_server_error_counts_as_unreachable);
  RUN_TEST(test_server_failure_counter_saturates);
  RUN_TEST(test_failed_poll_does_not_touch_printer_state);
  RUN_TEST(test_all_printers_unavailable_counts_as_failed_poll);
  RUN_TEST(test_some_printers_available_is_ok_poll);
  RUN_TEST(test_all_unavailable_keeps_printer_state);
  RUN_TEST(test_printer_removed_from_list_frees_slot);
  RUN_TEST(test_max_printers_all_tracked_and_freed_slot_reused);
  RUN_TEST(test_events_ordered_per_printer_in_poll_order);
  RUN_TEST(test_worst_case_poll_fits_without_dropping);
  RUN_TEST(test_job_change_running_to_running_finishes_previous_and_rearms);
  RUN_TEST(test_job_empty_name_is_not_a_job_change);
  RUN_TEST(test_unknown_progress_is_not_a_job_change);
  RUN_TEST(test_resume_after_pause_rebases_finish_eta);
  RUN_TEST(test_progress_does_not_leak_into_next_job);
  RUN_TEST(test_progress_does_not_leak_across_idle);
  RUN_TEST(test_same_file_reprint_via_prepare_with_unknown_progress);
  RUN_TEST(test_failed_twice_with_different_jobs_alerts_twice);
  RUN_TEST(test_finish_twice_with_different_jobs_alerts_twice);
  RUN_TEST(test_job_change_running_to_prepare);
  RUN_TEST(test_job_change_same_name_progress_drop_is_new_job);
  RUN_TEST(test_job_progress_increase_or_small_drop_is_same_job);
  RUN_TEST(test_job_change_resets_pause_flag_for_new_job);
  RUN_TEST(test_job_change_from_prepare_does_not_finish);
  RUN_TEST(test_prefinish_stores_finish_eta);
  RUN_TEST(test_job_change_resets_finish_eta);
  RUN_TEST(test_job_change_after_cancel_is_silent);
  RUN_TEST(test_job_change_at_90_percent_without_prefinish_finishes);
  RUN_TEST(test_unknown_state_keeps_last_state_for_finish);
  RUN_TEST(test_unknown_state_does_not_rearm_prefinish);
  RUN_TEST(test_unknown_state_still_evaluates_hms);
  RUN_TEST(test_unavailable_printer_keeps_state_and_slot);
  RUN_TEST(test_unavailable_unseen_printer_no_events);
  RUN_TEST(test_hms_truncated_rotation_does_not_realert);
  RUN_TEST(test_hms_tracked_capacity_bounded);
  RUN_TEST(test_log_newest_first);
  RUN_TEST(test_log_ring_wraparound);
  RUN_TEST(test_log_acknowledge);
  RUN_TEST(test_log_overwrite_resets_acknowledged);
  RUN_TEST(test_log_push_all_and_clear);
  RUN_TEST(test_garbage_restored_counters_are_clamped);
  RUN_TEST(test_state_survives_byte_copy);
  return UNITY_END();
}
