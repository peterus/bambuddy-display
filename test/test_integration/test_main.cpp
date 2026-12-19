// End-to-end host tests: Bambuddy 1.4.0 fixtures (real + derived) flow through
// the parser, the alert engine and the wake scheduler, as one poll each.

#include <string.h>
#include <unity.h>

#include <string>

#include "core/alerts.h"
#include "core/json_parse.h"
#include "core/scheduler.h"
#include "fixtures.h"
#include "net/fake_bambuddy_client.h"

using namespace pocket;

namespace {

constexpr int64_t kT0 = 1797342454;  // 2026-12-15T13:47:34Z
constexpr int64_t kPollSec = config::kPollIntervalSec;

AlertState state;
AlertEventList events;
AlertConfig cfg;
int64_t now = kT0;

// One poll whose single printer status comes from `fixture`.
PollSnapshot pollFromFixture(const char* fixture) {
  std::string json = loadFixture(fixture);
  PollSnapshot snap;
  snap.outcome = PollOutcome::Ok;
  snap.epoch = now;
  TEST_ASSERT_EQUAL(ParseResult::Ok,
                    parsePrinterStatus(json.data(), json.size(), snap.printers[0]));
  snap.printerCount = 1;
  return snap;
}

const PollSnapshot& step(const char* fixture) {
  static PollSnapshot snap;
  snap = pollFromFixture(fixture);
  evaluateAlerts(snap, cfg, state, events);
  now += kPollSec;
  return snap;
}

const char* kRunning = "bambuddy-1.4.0/printer_1_status_running.json";
const char* kNearFinish = "bambuddy-1.4.0/derived/status_near_finish.json";
const char* kFinish = "bambuddy-1.4.0/derived/status_finish.json";
const char* kPause = "bambuddy-1.4.0/derived/status_pause.json";
const char* kFailed = "bambuddy-1.4.0/derived/status_failed.json";
const char* kOffline = "bambuddy-1.4.0/derived/status_offline.json";
const char* kHms = "bambuddy-1.4.0/derived/status_hms.json";

size_t countKind(AlertKind k) {
  size_t n = 0;
  for (uint8_t i = 0; i < events.count; ++i) n += events.items[i].kind == k;
  return n;
}

}  // namespace

void setUp() {
  state = AlertState{};
  events = AlertEventList{};
  now = kT0;
}

void tearDown() {}

void test_running_print_schedules_pre_finish_wake() {
  const PollSnapshot& snap = step(kRunning);
  TEST_ASSERT_EQUAL_UINT8(0, events.count);
  SchedulerConfig sc;
  sc.pollIntervalSec = 4 * 3600;  // long interval so the ETA wins
  WakePlan plan = planNextWake(snap, state, snap.epoch, sc);
  TEST_ASSERT_EQUAL(WakeReason::PreFinish, plan.reason);
  TEST_ASSERT_EQUAL_INT32(1, plan.printerId);
  // remaining_time 107 min -> wake at ETA - 5 min.
  TEST_ASSERT_EQUAL_INT64(snap.epoch + (107 - 5) * 60, plan.wakeEpoch);
}

void test_full_print_lifecycle_alerts_once_each() {
  step(kRunning);
  TEST_ASSERT_EQUAL_UINT8(0, events.count);

  step(kNearFinish);
  TEST_ASSERT_EQUAL_UINT8(1, events.count);
  TEST_ASSERT_EQUAL(AlertKind::PreFinish, events.items[0].kind);
  TEST_ASSERT_EQUAL(AlertTone::PreFinish, alertTone(events.items[0].kind));
  TEST_ASSERT_EQUAL_STRING("Plastik-Pepi", events.items[0].printerName);
  TEST_ASSERT_EQUAL_STRING("P2S_AMS_Riser_BS", events.items[0].detail);

  step(kNearFinish);  // same state again: nothing new
  TEST_ASSERT_EQUAL_UINT8(0, events.count);

  const PollSnapshot& done = step(kFinish);
  TEST_ASSERT_EQUAL_UINT8(1, events.count);
  TEST_ASSERT_EQUAL(AlertKind::PrintFinished, events.items[0].kind);
  TEST_ASSERT_EQUAL(AlertTone::Done, alertTone(events.items[0].kind));

  // Finished printer: only the regular poll is scheduled.
  WakePlan plan = planNextWake(done, state, done.epoch, SchedulerConfig{});
  TEST_ASSERT_EQUAL(WakeReason::Poll, plan.reason);

  step(kFinish);
  TEST_ASSERT_EQUAL_UINT8(0, events.count);
}

void test_pause_reports_stage_and_rearms() {
  step(kRunning);
  step(kPause);
  TEST_ASSERT_EQUAL_UINT8(1, countKind(AlertKind::PrintPaused));
  TEST_ASSERT_TRUE(strlen(events.items[0].detail) > 0);
  step(kPause);
  TEST_ASSERT_EQUAL_UINT8(0, countKind(AlertKind::PrintPaused));
  step(kRunning);
  step(kPause);
  TEST_ASSERT_EQUAL_UINT8(1, countKind(AlertKind::PrintPaused));
}

void test_failed_alerts_once() {
  step(kRunning);
  step(kFailed);
  TEST_ASSERT_EQUAL_UINT8(1, countKind(AlertKind::PrintFailed));
  TEST_ASSERT_EQUAL(AlertTone::Problem, alertTone(AlertKind::PrintFailed));
  step(kFailed);
  TEST_ASSERT_EQUAL_UINT8(0, countKind(AlertKind::PrintFailed));
}

void test_offline_then_finish_after_reconnect() {
  step(kRunning);
  step(kOffline);
  TEST_ASSERT_EQUAL_UINT8(1, events.count);
  TEST_ASSERT_EQUAL(AlertKind::PrinterOffline, events.items[0].kind);
  step(kOffline);
  TEST_ASSERT_EQUAL_UINT8(0, events.count);
  // The print finished while the printer was offline.
  step(kFinish);
  TEST_ASSERT_EQUAL_UINT8(1, countKind(AlertKind::PrintFinished));
}

void test_hms_codes_alert_once_per_code() {
  step(kRunning);
  step(kHms);
  TEST_ASSERT_EQUAL_UINT8(2, countKind(AlertKind::HmsError));
  TEST_ASSERT_EQUAL_STRING("Filament ran out. Please load new filament.",
                           events.items[0].detail);
  step(kHms);
  TEST_ASSERT_EQUAL_UINT8(0, countKind(AlertKind::HmsError));
  step(kRunning);  // cleared
  step(kHms);      // back again -> re-armed
  TEST_ASSERT_EQUAL_UINT8(2, countKind(AlertKind::HmsError));
}

void test_unauthorized_three_times_alerts_via_fake_client() {
  FakeBambuddyClient client;
  client.printersError.error = FetchError::Unauthorized;
  client.printersError.httpStatus = 401;
  PollSnapshot snap;
  for (int i = 0; i < 3; ++i) {
    pollAll(client, now, snap);
    evaluateAlerts(snap, cfg, state, events);
    now += kPollSec;
  }
  TEST_ASSERT_EQUAL(PollOutcome::Unauthorized, snap.outcome);
  TEST_ASSERT_EQUAL_UINT8(1, events.count);
  TEST_ASSERT_EQUAL(AlertKind::AuthRejected, events.items[0].kind);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_running_print_schedules_pre_finish_wake);
  RUN_TEST(test_full_print_lifecycle_alerts_once_each);
  RUN_TEST(test_pause_reports_stage_and_rearms);
  RUN_TEST(test_failed_alerts_once);
  RUN_TEST(test_offline_then_finish_after_reconnect);
  RUN_TEST(test_hms_codes_alert_once_per_code);
  RUN_TEST(test_unauthorized_three_times_alerts_via_fake_client);
  return UNITY_END();
}
