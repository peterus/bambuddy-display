// Unit tests for src/net/bambuddy_client: request paths, error mapping and
// pollAll() driven by FakeBambuddyClient.

#include <stdio.h>
#include <string.h>
#include <unity.h>

#include <string>

#include "net/bambuddy_client.h"
#include "net/fake_bambuddy_client.h"

using namespace pocket;

void setUp() {}
void tearDown() {}

namespace {

Printer makePrinter(int32_t id, bool active) {
  Printer p;
  p.id = id;
  snprintf(p.name, sizeof p.name, "P%d", static_cast<int>(id));
  copyString(p.model, "P2S");
  p.isActive = active;
  return p;
}

PrinterStatus makeStatus(int32_t id, PrintState state) {
  PrinterStatus s;
  s.id = id;
  snprintf(s.name, sizeof s.name, "P%d", static_cast<int>(id));
  s.connected = true;
  s.state = state;
  return s;
}

}  // namespace

// --- Paths -------------------------------------------------------------------

void test_printers_path() {
  TEST_ASSERT_EQUAL_STRING("/api/v1/printers/", kPrintersPath);
}

void test_status_path() {
  char buf[64];
  TEST_ASSERT_TRUE(buildStatusPath(1, buf, sizeof buf));
  TEST_ASSERT_EQUAL_STRING("/api/v1/printers/1/status", buf);
  TEST_ASSERT_TRUE(buildStatusPath(123456, buf, sizeof buf));
  TEST_ASSERT_EQUAL_STRING("/api/v1/printers/123456/status", buf);
}

void test_status_path_truncation() {
  char buf[26];  // exactly "/api/v1/printers/1/status" + NUL
  TEST_ASSERT_TRUE(buildStatusPath(1, buf, sizeof buf));
  TEST_ASSERT_FALSE(buildStatusPath(12, buf, sizeof buf));
  TEST_ASSERT_FALSE(buildStatusPath(1, buf, 0));
  TEST_ASSERT_FALSE(buildStatusPath(1, nullptr, 10));
}

void test_pending_queue_path() {
  char buf[64];
  TEST_ASSERT_TRUE(buildPendingQueuePath(-1, buf, sizeof buf));
  TEST_ASSERT_EQUAL_STRING("/api/v1/queue/?status=pending", buf);
  TEST_ASSERT_TRUE(buildPendingQueuePath(0, buf, sizeof buf));
  TEST_ASSERT_EQUAL_STRING("/api/v1/queue/?printer_id=0&status=pending", buf);
  TEST_ASSERT_TRUE(buildPendingQueuePath(7, buf, sizeof buf));
  TEST_ASSERT_EQUAL_STRING("/api/v1/queue/?printer_id=7&status=pending", buf);
  char small[20];
  TEST_ASSERT_FALSE(buildPendingQueuePath(7, small, sizeof small));
  TEST_ASSERT_FALSE(buildPendingQueuePath(-1, small, sizeof small));
}

// --- Error mapping -------------------------------------------------------------

void test_fetch_error_names() {
  TEST_ASSERT_EQUAL_STRING("None", fetchErrorName(FetchError::None));
  TEST_ASSERT_EQUAL_STRING("WifiDown", fetchErrorName(FetchError::WifiDown));
  TEST_ASSERT_EQUAL_STRING("Unreachable", fetchErrorName(FetchError::Unreachable));
  TEST_ASSERT_EQUAL_STRING("Unauthorized", fetchErrorName(FetchError::Unauthorized));
  TEST_ASSERT_EQUAL_STRING("HttpStatus", fetchErrorName(FetchError::HttpStatus));
  TEST_ASSERT_EQUAL_STRING("Parse", fetchErrorName(FetchError::Parse));
}

void test_to_poll_outcome() {
  TEST_ASSERT_EQUAL(PollOutcome::Ok, toPollOutcome(FetchError::None));
  TEST_ASSERT_EQUAL(PollOutcome::Unreachable, toPollOutcome(FetchError::WifiDown));
  TEST_ASSERT_EQUAL(PollOutcome::Unreachable, toPollOutcome(FetchError::Unreachable));
  TEST_ASSERT_EQUAL(PollOutcome::Unauthorized, toPollOutcome(FetchError::Unauthorized));
  TEST_ASSERT_EQUAL(PollOutcome::Error, toPollOutcome(FetchError::HttpStatus));
  TEST_ASSERT_EQUAL(PollOutcome::Error, toPollOutcome(FetchError::Parse));
}

// --- pollAll ---------------------------------------------------------------------

void test_poll_all_success() {
  FakeBambuddyClient fake;
  fake.addPrinter(makePrinter(1, true));
  fake.addPrinter(makePrinter(2, true));
  fake.setStatus(makeStatus(1, PrintState::Running));
  fake.setStatus(makeStatus(2, PrintState::Idle));
  PollSnapshot snap;
  snap.printerCount = 3;  // stale data must be replaced
  pollAll(fake, 1800000000, snap);
  TEST_ASSERT_EQUAL(PollOutcome::Ok, snap.outcome);
  TEST_ASSERT_EQUAL_INT64(1800000000, snap.epoch);
  TEST_ASSERT_EQUAL_UINT8(2, snap.printerCount);
  TEST_ASSERT_EQUAL_INT32(1, snap.printers[0].id);
  TEST_ASSERT_EQUAL(PrintState::Running, snap.printers[0].state);
  TEST_ASSERT_EQUAL_INT32(2, snap.printers[1].id);
  TEST_ASSERT_EQUAL(PrintState::Idle, snap.printers[1].state);
  TEST_ASSERT_EQUAL_UINT(1, fake.printersCalls);
  TEST_ASSERT_EQUAL_UINT(2, fake.statusCalls);
  TEST_ASSERT_EQUAL_UINT(0, fake.queueCalls);
  TEST_ASSERT_EQUAL_UINT8(2, fake.requestedStatusCount);
  TEST_ASSERT_EQUAL_INT32(1, fake.requestedStatusIds[0]);
  TEST_ASSERT_EQUAL_INT32(2, fake.requestedStatusIds[1]);
}

// Status body without id/name (API variant): identity must come from the list.
class AnonymousStatusClient : public FakeBambuddyClient {
 public:
  FetchResult fetchStatus(int32_t printerId, PrinterStatus& out, AmsInfo* ams = nullptr) override {
    FetchResult r = FakeBambuddyClient::fetchStatus(printerId, out, ams);
    out.id = 0;
    out.name[0] = '\0';
    return r;
  }
};

void test_poll_all_uses_printer_list_identity() {
  AnonymousStatusClient fake;
  fake.addPrinter(makePrinter(7, true));
  fake.addPrinter(makePrinter(8, true));
  fake.setStatus(makeStatus(7, PrintState::Running));
  fake.setStatus(makeStatus(8, PrintState::Idle));
  PollSnapshot snap;
  pollAll(fake, 1800000000, snap);
  TEST_ASSERT_EQUAL(PollOutcome::Ok, snap.outcome);
  TEST_ASSERT_EQUAL_INT32(7, snap.printers[0].id);
  TEST_ASSERT_EQUAL_INT32(8, snap.printers[1].id);
  TEST_ASSERT_TRUE(snap.printers[0].name[0] != '\0');
  TEST_ASSERT_EQUAL(PrintState::Running, snap.printers[0].state);
}

void test_poll_all_no_printers_is_ok() {
  FakeBambuddyClient fake;
  PollSnapshot snap;
  pollAll(fake, 42, snap);
  TEST_ASSERT_EQUAL(PollOutcome::Ok, snap.outcome);
  TEST_ASSERT_EQUAL_INT64(42, snap.epoch);
  TEST_ASSERT_EQUAL_UINT8(0, snap.printerCount);
}

void test_poll_all_printers_unauthorized() {
  FakeBambuddyClient fake;
  fake.addPrinter(makePrinter(1, true));
  fake.printersError = FetchResult{FetchError::Unauthorized, 401, ParseResult::Ok};
  PollSnapshot snap;
  PollSnapshot& ret = pollAll(fake, 100, snap);
  TEST_ASSERT_EQUAL_PTR(&snap, &ret);
  TEST_ASSERT_EQUAL(PollOutcome::Unauthorized, snap.outcome);
  TEST_ASSERT_EQUAL_INT64(100, snap.epoch);
  TEST_ASSERT_EQUAL_UINT8(0, snap.printerCount);
  TEST_ASSERT_EQUAL_UINT(0, fake.statusCalls);
}

void test_poll_all_status_unreachable_stops() {
  FakeBambuddyClient fake;
  fake.addPrinter(makePrinter(1, true));
  fake.addPrinter(makePrinter(2, true));
  fake.addPrinter(makePrinter(3, true));
  fake.setStatus(makeStatus(1, PrintState::Running));
  fake.setStatus(makeStatus(3, PrintState::Running));
  fake.setStatusError(2, FetchResult{FetchError::Unreachable, 0, ParseResult::Ok});
  PollSnapshot snap;
  pollAll(fake, 100, snap);
  TEST_ASSERT_EQUAL(PollOutcome::Unreachable, snap.outcome);
  TEST_ASSERT_EQUAL_INT64(100, snap.epoch);
  TEST_ASSERT_EQUAL_UINT8(1, snap.printerCount);
  TEST_ASSERT_EQUAL_UINT(2, fake.statusCalls);  // printer 3 not requested
}

void test_poll_all_status_404_marks_printer_unavailable() {
  FakeBambuddyClient fake;
  fake.addPrinter(makePrinter(1, true));
  fake.addPrinter(makePrinter(2, true));
  fake.addPrinter(makePrinter(3, true));
  fake.setStatus(makeStatus(1, PrintState::Running));
  fake.setStatus(makeStatus(3, PrintState::Pause));
  // Printer 2 has no canned status -> 404.
  PollSnapshot snap;
  pollAll(fake, 5, snap);
  TEST_ASSERT_EQUAL(PollOutcome::Ok, snap.outcome);
  TEST_ASSERT_EQUAL_UINT8(3, snap.printerCount);
  TEST_ASSERT_TRUE(snap.printers[0].available);
  TEST_ASSERT_EQUAL_INT32(1, snap.printers[0].id);
  TEST_ASSERT_EQUAL(PrintState::Running, snap.printers[0].state);
  TEST_ASSERT_TRUE(snap.printers[0].connected);
  TEST_ASSERT_FALSE(snap.printers[1].available);
  TEST_ASSERT_EQUAL_INT32(2, snap.printers[1].id);
  TEST_ASSERT_EQUAL_STRING("P2", snap.printers[1].name);
  TEST_ASSERT_FALSE(snap.printers[1].connected);
  TEST_ASSERT_TRUE(snap.printers[2].available);
  TEST_ASSERT_EQUAL(PrintState::Pause, snap.printers[2].state);
  TEST_ASSERT_EQUAL_UINT(3, fake.statusCalls);
}

void test_poll_all_status_parse_error_marks_printer_unavailable() {
  FakeBambuddyClient fake;
  fake.addPrinter(makePrinter(1, true));
  fake.addPrinter(makePrinter(2, true));
  fake.setStatus(makeStatus(2, PrintState::Idle));
  fake.setStatusError(1, FetchResult{FetchError::Parse, 200, ParseResult::InvalidJson});
  PollSnapshot snap;
  pollAll(fake, 5, snap);
  TEST_ASSERT_EQUAL(PollOutcome::Ok, snap.outcome);
  TEST_ASSERT_EQUAL_UINT8(2, snap.printerCount);
  TEST_ASSERT_FALSE(snap.printers[0].available);
  TEST_ASSERT_EQUAL_INT32(1, snap.printers[0].id);
  TEST_ASSERT_EQUAL_STRING("P1", snap.printers[0].name);
  TEST_ASSERT_TRUE(snap.printers[1].available);
  TEST_ASSERT_EQUAL(PrintState::Idle, snap.printers[1].state);
}

void test_poll_all_status_transport_and_auth_errors_fail_poll() {
  const FetchResult errors[] = {
      FetchResult{FetchError::Unauthorized, 401, ParseResult::Ok},
      FetchResult{FetchError::Unreachable, 0, ParseResult::Ok},
      FetchResult{FetchError::WifiDown, 0, ParseResult::Ok},
  };
  const PollOutcome expected[] = {PollOutcome::Unauthorized, PollOutcome::Unreachable,
                                  PollOutcome::Unreachable};
  for (size_t i = 0; i < 3; ++i) {
    FakeBambuddyClient fake;
    fake.addPrinter(makePrinter(1, true));
    fake.setStatus(makeStatus(1, PrintState::Idle));
    fake.statusError = errors[i];
    PollSnapshot snap;
    pollAll(fake, 5, snap);
    TEST_ASSERT_EQUAL(expected[i], snap.outcome);
  }
}

void test_poll_all_skips_inactive_printers() {
  FakeBambuddyClient fake;
  fake.addPrinter(makePrinter(1, false));
  fake.addPrinter(makePrinter(2, true));
  fake.addPrinter(makePrinter(3, false));
  fake.addPrinter(makePrinter(4, true));
  fake.setStatus(makeStatus(2, PrintState::Running));
  fake.setStatus(makeStatus(4, PrintState::Pause));
  PollSnapshot snap;
  pollAll(fake, 7, snap);
  TEST_ASSERT_EQUAL(PollOutcome::Ok, snap.outcome);
  TEST_ASSERT_EQUAL_UINT8(2, snap.printerCount);
  TEST_ASSERT_EQUAL_INT32(2, snap.printers[0].id);
  TEST_ASSERT_EQUAL_INT32(4, snap.printers[1].id);
  TEST_ASSERT_EQUAL_UINT8(2, fake.requestedStatusCount);
  TEST_ASSERT_EQUAL_INT32(2, fake.requestedStatusIds[0]);
  TEST_ASSERT_EQUAL_INT32(4, fake.requestedStatusIds[1]);
}

// --- Fake ------------------------------------------------------------------------

void test_fake_queue_and_reset() {
  FakeBambuddyClient fake;
  QueueSnapshot q;
  q.count = 1;
  q.pendingTotal = 3;
  q.items[0].id = 23;
  fake.queue = q;
  QueueSnapshot out;
  TEST_ASSERT_TRUE(fake.fetchPendingQueue(1, out).ok());
  TEST_ASSERT_EQUAL_UINT16(3, out.pendingTotal);
  TEST_ASSERT_EQUAL_INT32(23, out.items[0].id);
  TEST_ASSERT_EQUAL_INT32(1, fake.lastQueuePrinterId);
  fake.queueError = FetchResult{FetchError::HttpStatus, 500, ParseResult::Ok};
  FetchResult r = fake.fetchPendingQueue(-1, out);
  TEST_ASSERT_EQUAL(FetchError::HttpStatus, r.error);
  TEST_ASSERT_EQUAL_INT16(500, r.httpStatus);
  TEST_ASSERT_EQUAL_UINT(2, fake.queueCalls);
  fake.resetCounters();
  TEST_ASSERT_EQUAL_UINT(0, fake.queueCalls);
  TEST_ASSERT_EQUAL_UINT8(0, fake.requestedStatusCount);
}


void test_history_path() {
  char buf[128];
  TEST_ASSERT_TRUE(buildHistoryPath("2026-12-15", "Europe/Vienna", 40, buf, sizeof buf));
  TEST_ASSERT_EQUAL_STRING(
      "/api/v1/archives/prints?date_from=2026-12-15&date_to=2026-12-15&tz=Europe%2FVienna&limit=40",
      buf);
  TEST_ASSERT_TRUE(buildHistoryPath("2026-01-02", "UTC", 1, buf, sizeof buf));
  TEST_ASSERT_EQUAL_STRING(
      "/api/v1/archives/prints?date_from=2026-01-02&date_to=2026-01-02&tz=UTC&limit=1", buf);
  // Unsafe or empty values never reach the request line.
  TEST_ASSERT_FALSE(buildHistoryPath("2026-12-15&x=1", "UTC", 1, buf, sizeof buf));
  TEST_ASSERT_FALSE(buildHistoryPath("2026-12-15", "Europe/Vi enna", 1, buf, sizeof buf));
  TEST_ASSERT_FALSE(buildHistoryPath("", "UTC", 1, buf, sizeof buf));
  TEST_ASSERT_FALSE(buildHistoryPath("2026-12-15", nullptr, 1, buf, sizeof buf));
  TEST_ASSERT_FALSE(buildHistoryPath("2026-12-15", "UTC", 0, buf, sizeof buf));
  TEST_ASSERT_FALSE(buildHistoryPath("2026-12-15", "Europe/Vienna", 40, buf, 60));
  // '+' would decode as a space; the longest zone name still fits.
  TEST_ASSERT_TRUE(buildHistoryPath("2026-12-15", "Etc/GMT+5", 1, buf, sizeof buf));
  TEST_ASSERT_NOT_NULL(strstr(buf, "&tz=Etc%2FGMT%2B5&"));
  char big[256];
  const std::string slashes(47, '/');
  TEST_ASSERT_TRUE(buildHistoryPath("2026-12-15", slashes.c_str(), 1, big, sizeof big));
  TEST_ASSERT_FALSE(buildHistoryPath("2026-12-15", "", 1, buf, sizeof buf));
}

void test_poll_all_collects_ams_index_aligned() {
  FakeBambuddyClient fake;
  fake.addPrinter(makePrinter(1, true));
  fake.addPrinter(makePrinter(2, false));  // inactive: skipped
  fake.addPrinter(makePrinter(3, true));
  fake.addPrinter(makePrinter(4, true));
  fake.setStatus(makeStatus(1, PrintState::Running));
  fake.setStatus(makeStatus(3, PrintState::Idle));
  // Printer 4 has no status (404): unavailable, AMS entry empty.
  AmsInfo a1, a3;
  a1.unitCount = 1;
  a1.trayNow = 2;
  a3.externalCount = 1;
  a3.trayNow = 254;
  fake.setAms(1, a1);
  fake.setAms(3, a3);
  fake.setAms(4, a1);

  AmsSnapshot ams;
  ams.printers[3].unitCount = 3;  // stale content is reset
  PollSnapshot snap;
  pollAll(fake, 1000, snap, &ams);
  TEST_ASSERT_EQUAL(PollOutcome::Ok, snap.outcome);
  TEST_ASSERT_EQUAL_UINT8(3, snap.printerCount);
  TEST_ASSERT_EQUAL_UINT8(1, ams.printers[0].unitCount);
  TEST_ASSERT_EQUAL_INT16(2, ams.printers[0].trayNow);
  TEST_ASSERT_EQUAL_INT16(254, ams.printers[1].trayNow);
  TEST_ASSERT_EQUAL_UINT8(1, ams.printers[1].externalCount);
  TEST_ASSERT_FALSE(snap.printers[2].available);
  TEST_ASSERT_EQUAL_UINT8(0, ams.printers[2].unitCount);
  TEST_ASSERT_EQUAL_UINT8(0, ams.printers[3].unitCount);

  // Without an AmsSnapshot the poll is unchanged.
  PollSnapshot plain;
  pollAll(fake, 1000, plain);
  TEST_ASSERT_EQUAL_MEMORY(&snap, &plain, sizeof snap);
}

void test_fake_history_and_camera() {
  FakeBambuddyClient fake;
  fake.history.count = 1;
  fake.history.items[0].id = 7;
  HistorySnapshot h;
  TEST_ASSERT_TRUE(fake.fetchHistory("2026-12-15", 10, 20, h).ok());
  TEST_ASSERT_EQUAL_INT32(7, h.items[0].id);
  TEST_ASSERT_EQUAL_STRING("2026-12-15", fake.lastHistoryDay);
  TEST_ASSERT_EQUAL_INT64(10, fake.lastHistoryFrom);
  TEST_ASSERT_EQUAL_INT64(20, fake.lastHistoryTo);

  char token[16];
  TEST_ASSERT_TRUE(fake.fetchCameraToken(token, sizeof token).ok());
  TEST_ASSERT_EQUAL_STRING("tok", token);

  struct CountingSink : ISnapshotSink {
    size_t bytes = 0;
    ParseResult result = ParseResult::Ok;
    ParseResult consume(ByteSource& body) override {
      while (body.read() >= 0) ++bytes;
      return result;
    }
  } sink;
  fake.snapshot = "\xFF\xD8\xFF\xD9";
  fake.snapshotLength = 4;
  TEST_ASSERT_TRUE(fake.fetchCameraSnapshot(3, token, sink).ok());
  TEST_ASSERT_EQUAL_UINT(4, sink.bytes);
  TEST_ASSERT_EQUAL_INT32(3, fake.lastSnapshotPrinterId);
  TEST_ASSERT_EQUAL_STRING("tok", fake.lastSnapshotToken);
  sink.result = ParseResult::InvalidJson;
  FetchResult r = fake.fetchCameraSnapshot(3, "", sink);
  TEST_ASSERT_EQUAL(FetchError::Parse, r.error);
  TEST_ASSERT_EQUAL(ParseResult::InvalidJson, r.parse);
  fake.snapshotError = FetchResult{FetchError::HttpStatus, 404};
  TEST_ASSERT_EQUAL(FetchError::HttpStatus, fake.fetchCameraSnapshot(3, "", sink).error);
  TEST_ASSERT_EQUAL_UINT(3, fake.snapshotCalls);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_printers_path);
  RUN_TEST(test_status_path);
  RUN_TEST(test_status_path_truncation);
  RUN_TEST(test_pending_queue_path);
  RUN_TEST(test_fetch_error_names);
  RUN_TEST(test_to_poll_outcome);
  RUN_TEST(test_poll_all_success);
  RUN_TEST(test_poll_all_uses_printer_list_identity);
  RUN_TEST(test_poll_all_no_printers_is_ok);
  RUN_TEST(test_poll_all_printers_unauthorized);
  RUN_TEST(test_poll_all_status_unreachable_stops);
  RUN_TEST(test_poll_all_status_404_marks_printer_unavailable);
  RUN_TEST(test_poll_all_status_parse_error_marks_printer_unavailable);
  RUN_TEST(test_poll_all_status_transport_and_auth_errors_fail_poll);
  RUN_TEST(test_poll_all_skips_inactive_printers);
  RUN_TEST(test_fake_queue_and_reset);
  RUN_TEST(test_history_path);
  RUN_TEST(test_poll_all_collects_ams_index_aligned);
  RUN_TEST(test_fake_history_and_camera);
  return UNITY_END();
}
