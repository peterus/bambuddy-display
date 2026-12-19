// Unit tests for src/core/json_parse: printers, printer status and queue
// parsers against real (and derived) Bambuddy 1.4.0 responses, streaming
// behaviour and robustness against malformed input.

#include <ArduinoJson.h>
#include <string.h>
#include <unity.h>

#include <string>

#include "core/json_parse.h"
#include "core/time_util.h"
#include "fixtures.h"

using namespace pocket;

void setUp() {}
void tearDown() {}

namespace {

std::string fx(const char* name) {
  return loadFixture((std::string("bambuddy-1.4.0/") + name).c_str());
}

PrinterStatus statusFrom(const char* name) {
  std::string json = fx(name);
  PrinterStatus st;
  TEST_ASSERT_EQUAL_STRING("Ok", parseResultName(parsePrinterStatus(json.data(), json.size(), st)));
  return st;
}

ParseResult queueFrom(const std::string& json, QueueSnapshot& q) {
  return parseQueue(json.data(), json.size(), q);
}

/// Delivers at most one byte per readBytes() call and counts bytes read.
class TrickleSource : public ByteSource {
 public:
  explicit TrickleSource(const std::string& s) : inner_(s.data(), s.size()) {}
  int read() override {
    int c = inner_.read();
    if (c >= 0) ++count;
    return c;
  }
  size_t readBytes(char* buffer, size_t length) override {
    size_t n = inner_.readBytes(buffer, length > 0 ? 1 : 0);
    count += n;
    return n;
  }
  size_t count = 0;

 private:
  MemorySource inner_;
};

/// One queue element as JSON text.
std::string queueItem(int id, const char* status, int position) {
  char buf[256];
  snprintf(buf, sizeof buf,
           "{\"id\":%d,\"printer_id\":1,\"status\":\"%s\",\"position\":%d,"
           "\"archive_name\":\"job%d\"}",
           id, status, position, id);
  return buf;
}

}  // namespace

// --- MemorySource / streaming ---------------------------------------------

void test_memory_source_read_and_read_bytes() {
  const char data[] = "ab\xff" "cd";
  MemorySource src(data, 5);
  TEST_ASSERT_EQUAL_INT('a', src.read());
  char buf[8] = {};
  TEST_ASSERT_EQUAL_UINT(1, src.readBytes(buf, 1));
  TEST_ASSERT_EQUAL_CHAR('b', buf[0]);
  TEST_ASSERT_EQUAL_INT(255, src.read());  // byte, not sign-extended
  TEST_ASSERT_EQUAL_UINT(2, src.readBytes(buf, 8));
  TEST_ASSERT_EQUAL_STRING_LEN("cd", buf, 2);
  TEST_ASSERT_EQUAL_INT(-1, src.read());
  TEST_ASSERT_EQUAL_UINT(0, src.readBytes(buf, 8));
}

// The queue parser relies on ArduinoJson consuming exactly one value from a
// stream and nothing after the closing brace.
void test_arduinojson_stops_right_after_object_in_stream() {
  const char data[] = "{\"a\":1} ,{\"b\":2}";
  MemorySource src(data, strlen(data));
  ByteSource& in = src;
  JsonDocument doc;
  TEST_ASSERT_TRUE(deserializeJson(doc, in) == DeserializationError::Ok);
  TEST_ASSERT_EQUAL_INT(1, doc["a"].as<int>());
  TEST_ASSERT_EQUAL_INT(' ', in.read());
  TEST_ASSERT_EQUAL_INT(',', in.read());
}

void test_parse_result_names() {
  TEST_ASSERT_EQUAL_STRING("Ok", parseResultName(ParseResult::Ok));
  TEST_ASSERT_EQUAL_STRING("InvalidJson", parseResultName(ParseResult::InvalidJson));
  TEST_ASSERT_EQUAL_STRING("NoMemory", parseResultName(ParseResult::NoMemory));
  TEST_ASSERT_EQUAL_STRING("WrongShape", parseResultName(ParseResult::WrongShape));
  TEST_ASSERT_EQUAL_STRING("TooLarge", parseResultName(ParseResult::TooLarge));
}

// --- Printers --------------------------------------------------------------

void test_printers_fixture() {
  std::string json = fx("printers.json");
  PrinterList list;
  TEST_ASSERT_EQUAL(ParseResult::Ok, parsePrinters(json.data(), json.size(), list));
  TEST_ASSERT_EQUAL_UINT8(1, list.count);
  TEST_ASSERT_EQUAL_UINT8(0, list.dropped);
  TEST_ASSERT_EQUAL_INT32(1, list.items[0].id);
  TEST_ASSERT_EQUAL_STRING("Plastik-Pepi", list.items[0].name);
  TEST_ASSERT_EQUAL_STRING("P2S", list.items[0].model);
  TEST_ASSERT_TRUE(list.items[0].isActive);
}

void test_printers_keeps_first_max_and_counts_dropped() {
  std::string json = "[";
  for (int i = 1; i <= 6; ++i) {
    if (i > 1) json += ",";
    json += "{\"id\":" + std::to_string(i) + ",\"name\":\"P" + std::to_string(i) +
            "\",\"model\":null,\"is_active\":" + (i == 2 ? "false" : "true") + "}";
  }
  json += "]";
  PrinterList list;
  TEST_ASSERT_EQUAL(ParseResult::Ok, parsePrinters(json.data(), json.size(), list));
  TEST_ASSERT_EQUAL_UINT8(kMaxPrinters, list.count);
  TEST_ASSERT_EQUAL_UINT8(6 - kMaxPrinters, list.dropped);
  TEST_ASSERT_EQUAL_INT32(4, list.items[3].id);
  TEST_ASSERT_EQUAL_STRING("P4", list.items[3].name);
  TEST_ASSERT_EQUAL_STRING("", list.items[0].model);
  TEST_ASSERT_FALSE(list.items[1].isActive);
}

void test_printers_empty_array() {
  PrinterList list;
  list.count = 3;
  TEST_ASSERT_EQUAL(ParseResult::Ok, parsePrinters(" [ ] ", 5, list));
  TEST_ASSERT_EQUAL_UINT8(0, list.count);
  TEST_ASSERT_EQUAL_UINT8(0, list.dropped);
}

void test_printers_bad_input() {
  PrinterList list;
  TEST_ASSERT_EQUAL(ParseResult::WrongShape, parsePrinters("{\"id\":1}", 8, list));
  TEST_ASSERT_EQUAL(ParseResult::InvalidJson, parsePrinters("", 0, list));
  TEST_ASSERT_EQUAL(ParseResult::InvalidJson, parsePrinters("[{\"id\":1", 8, list));
  TEST_ASSERT_EQUAL(ParseResult::InvalidJson, parsePrinters("garbage", 7, list));
  TEST_ASSERT_EQUAL(ParseResult::WrongShape, parsePrinters("[1,2]", 5, list));
}

// --- Printer status ----------------------------------------------------------

void test_status_running_fixture_all_fields() {
  PrinterStatus st = statusFrom("printer_1_status_running.json");
  TEST_ASSERT_EQUAL_INT32(1, st.id);
  TEST_ASSERT_EQUAL_STRING("Plastik-Pepi", st.name);
  TEST_ASSERT_TRUE(st.connected);
  TEST_ASSERT_EQUAL(PrintState::Running, st.state);
  TEST_ASSERT_EQUAL_STRING("RUNNING", st.stateRaw);
  TEST_ASSERT_EQUAL_STRING("P2S_AMS_Riser_BS", st.jobName);
  TEST_ASSERT_EQUAL_STRING("Printing", st.stageName);
  TEST_ASSERT_EQUAL_FLOAT(68.0f, st.progress);
  TEST_ASSERT_EQUAL_INT32(107, st.remainingMin);
  TEST_ASSERT_EQUAL_INT32(126, st.layerNum);
  TEST_ASSERT_EQUAL_INT32(235, st.totalLayers);
  TEST_ASSERT_EQUAL_FLOAT(251.0f, st.temps.nozzle);
  TEST_ASSERT_EQUAL_FLOAT(250.0f, st.temps.nozzleTarget);
  TEST_ASSERT_EQUAL_FLOAT(70.0f, st.temps.bed);
  TEST_ASSERT_EQUAL_FLOAT(70.0f, st.temps.bedTarget);
  TEST_ASSERT_TRUE(st.temps.hasChamber);
  TEST_ASSERT_EQUAL_FLOAT(44.0f, st.temps.chamber);
  TEST_ASSERT_EQUAL_FLOAT(0.0f, st.temps.chamberTarget);
  TEST_ASSERT_FALSE(st.doorOpen);
  TEST_ASSERT_EQUAL_INT16(-53, st.wifiSignal);
  TEST_ASSERT_EQUAL_INT16(3, st.trayNow);
  TEST_ASSERT_EQUAL_UINT8(0, st.hmsCount);
  TEST_ASSERT_EQUAL_UINT8(0, st.hmsDropped);
  TEST_ASSERT_LESS_THAN(kParseBudgetBytes, lastParsePeakBytes());
}

void test_status_failed() {
  PrinterStatus st = statusFrom("derived/status_failed.json");
  TEST_ASSERT_EQUAL(PrintState::Failed, st.state);
  TEST_ASSERT_EQUAL_STRING("FAILED", st.stateRaw);
}

void test_status_pause() {
  PrinterStatus st = statusFrom("derived/status_pause.json");
  TEST_ASSERT_EQUAL(PrintState::Pause, st.state);
  TEST_ASSERT_EQUAL_STRING("Paused due to filament runout", st.stageName);
}

void test_status_finish() {
  PrinterStatus st = statusFrom("derived/status_finish.json");
  TEST_ASSERT_EQUAL(PrintState::Finish, st.state);
  TEST_ASSERT_EQUAL_FLOAT(100.0f, st.progress);
  TEST_ASSERT_EQUAL_INT32(0, st.remainingMin);
  TEST_ASSERT_EQUAL_INT32(235, st.layerNum);
  TEST_ASSERT_EQUAL_INT32(235, st.totalLayers);
}

void test_status_offline() {
  PrinterStatus st = statusFrom("derived/status_offline.json");
  TEST_ASSERT_FALSE(st.connected);
  TEST_ASSERT_EQUAL(PrintState::Running, st.state);  // last known
}

void test_status_near_finish() {
  PrinterStatus st = statusFrom("derived/status_near_finish.json");
  TEST_ASSERT_EQUAL(PrintState::Running, st.state);
  TEST_ASSERT_EQUAL_INT32(4, st.remainingMin);
  TEST_ASSERT_EQUAL_FLOAT(98.0f, st.progress);
}

void test_status_hms() {
  PrinterStatus st = statusFrom("derived/status_hms.json");
  TEST_ASSERT_EQUAL_UINT8(2, st.hmsCount);
  TEST_ASSERT_EQUAL_UINT8(0, st.hmsDropped);
  TEST_ASSERT_EQUAL_STRING("0x8004", st.hms[0].code);
  TEST_ASSERT_EQUAL_STRING("03008004", st.hms[0].fullCode);
  TEST_ASSERT_EQUAL_UINT8(2, st.hms[0].severity);
  TEST_ASSERT_EQUAL_INT16(3, st.hms[0].module);
  TEST_ASSERT_EQUAL_STRING("Filament ran out. Please load new filament.", st.hms[0].description);
  TEST_ASSERT_EQUAL_STRING("0x3000a", st.hms[1].code);
  TEST_ASSERT_EQUAL_STRING("050002000003000A", st.hms[1].fullCode);
  TEST_ASSERT_EQUAL_UINT8(3, st.hms[1].severity);
  TEST_ASSERT_EQUAL_INT16(5, st.hms[1].module);
  TEST_ASSERT_EQUAL_STRING("", st.hms[1].description);
}

void test_status_many_hms_truncates() {
  PrinterStatus st = statusFrom("derived/status_many_hms.json");
  TEST_ASSERT_EQUAL_UINT8(kMaxHmsErrors, st.hmsCount);
  TEST_ASSERT_EQUAL_UINT8(6 - kMaxHmsErrors, st.hmsDropped);
  TEST_ASSERT_EQUAL_STRING("0x8001", st.hms[0].code);
  TEST_ASSERT_EQUAL_STRING("0x8004", st.hms[3].code);
}

void test_status_from_trickle_stream() {
  std::string json = fx("printer_1_status_running.json");
  TrickleSource src(json);
  PrinterStatus st;
  TEST_ASSERT_EQUAL(ParseResult::Ok, parsePrinterStatus(src, st));
  TEST_ASSERT_EQUAL_INT32(107, st.remainingMin);
  TEST_ASSERT_EQUAL_INT16(3, st.trayNow);
}

void test_status_nulls_and_fallbacks() {
  const char json[] =
      "{\"id\":2,\"name\":null,\"connected\":null,\"state\":null,"
      "\"current_print\":\"fallback\",\"subtask_name\":null,\"progress\":null,"
      "\"remaining_time\":null,\"layer_num\":null,\"total_layers\":null,"
      "\"temperatures\":{\"bed\":null,\"nozzle\":21.5,\"chamber\":null},"
      "\"hms_errors\":null,\"wifi_signal\":null,\"door_open\":null,"
      "\"tray_now\":null,\"stg_cur_name\":null}";
  PrinterStatus st;
  TEST_ASSERT_EQUAL(ParseResult::Ok, parsePrinterStatus(json, strlen(json), st));
  TEST_ASSERT_EQUAL_INT32(2, st.id);
  TEST_ASSERT_EQUAL_STRING("", st.name);
  TEST_ASSERT_FALSE(st.connected);
  TEST_ASSERT_EQUAL(PrintState::Unknown, st.state);
  TEST_ASSERT_EQUAL_STRING("", st.stateRaw);
  TEST_ASSERT_EQUAL_STRING("fallback", st.jobName);
  TEST_ASSERT_EQUAL_STRING("", st.stageName);
  TEST_ASSERT_EQUAL_FLOAT(-1.0f, st.progress);  // null = unknown
  TEST_ASSERT_EQUAL_INT32(-1, st.remainingMin);
  TEST_ASSERT_EQUAL_INT32(0, st.layerNum);
  TEST_ASSERT_EQUAL_FLOAT(21.5f, st.temps.nozzle);
  TEST_ASSERT_EQUAL_FLOAT(0.0f, st.temps.bed);
  TEST_ASSERT_FALSE(st.temps.hasChamber);
  TEST_ASSERT_EQUAL_UINT8(0, st.hmsCount);
  TEST_ASSERT_EQUAL_INT16(0, st.wifiSignal);
  TEST_ASSERT_FALSE(st.doorOpen);
  TEST_ASSERT_EQUAL_INT16(-1, st.trayNow);
}

void test_status_missing_fields_and_no_temperatures() {
  PrinterStatus st;
  TEST_ASSERT_EQUAL(ParseResult::Ok, parsePrinterStatus("{}", 2, st));
  TEST_ASSERT_EQUAL_INT32(-1, st.remainingMin);
  TEST_ASSERT_EQUAL_INT16(-1, st.trayNow);
  TEST_ASSERT_FALSE(st.temps.hasChamber);
}

void test_status_bad_input() {
  PrinterStatus st;
  TEST_ASSERT_EQUAL(ParseResult::WrongShape, parsePrinterStatus("[]", 2, st));
  TEST_ASSERT_EQUAL(ParseResult::WrongShape, parsePrinterStatus("null", 4, st));
  TEST_ASSERT_EQUAL(ParseResult::WrongShape, parsePrinterStatus("\"x\"", 3, st));
  TEST_ASSERT_EQUAL(ParseResult::InvalidJson, parsePrinterStatus("", 0, st));
  TEST_ASSERT_EQUAL(ParseResult::InvalidJson, parsePrinterStatus("<html>", 6, st));
  std::string json = fx("printer_1_status_running.json");
  TEST_ASSERT_EQUAL(ParseResult::InvalidJson,
                    parsePrinterStatus(json.data(), json.size() / 2, st));
}

void test_status_huge_string_is_no_memory() {
  std::string json = "{\"id\":1,\"subtask_name\":\"" + std::string(kParseBudgetBytes, 'x') + "\"}";
  PrinterStatus st;
  TEST_ASSERT_EQUAL(ParseResult::NoMemory, parsePrinterStatus(json.data(), json.size(), st));
}

// --- Queue -------------------------------------------------------------------

void test_queue_printer_1_pending_fixture() {
  QueueSnapshot q;
  TEST_ASSERT_EQUAL(ParseResult::Ok, queueFrom(fx("queue_printer_1_pending.json"), q));
  TEST_ASSERT_EQUAL_UINT8(5, q.count);
  TEST_ASSERT_EQUAL_UINT16(5, q.pendingTotal);
  TEST_ASSERT_EQUAL_UINT16(0, q.printingTotal);
  const int32_t ids[] = {23, 24, 26, 27, 28};
  for (int i = 0; i < 5; ++i) {
    TEST_ASSERT_EQUAL_INT32(ids[i], q.items[i].id);
    TEST_ASSERT_EQUAL_INT32(i + 2, q.items[i].position);
    TEST_ASSERT_EQUAL(QueueStatus::Pending, q.items[i].status);
    TEST_ASSERT_EQUAL_INT32(1, q.items[i].printerId);
    TEST_ASSERT_EQUAL_STRING("Plastik-Pepi", q.items[i].printerName);
    TEST_ASSERT_EQUAL_INT64(0, q.items[i].scheduledEpoch);
  }
  // id 23 has no archive: falls back to the library file name.
  TEST_ASSERT_EQUAL_STRING("P2S AMS Riser BS.gcode.3mf", q.items[0].name);
  TEST_ASSERT_TRUE(q.items[0].manualStart);
  TEST_ASSERT_EQUAL_STRING("", q.items[0].waitingReason);
  TEST_ASSERT_EQUAL_UINT32(23072, q.items[0].printTimeSec);
  TEST_ASSERT_EQUAL_STRING("Easy-Rearrange Shelves for Filament Containers", q.items[1].name);
  TEST_ASSERT_FALSE(q.items[1].manualStart);
  TEST_ASSERT_EQUAL_STRING("Busy: Plastik-Pepi", q.items[1].waitingReason);
  TEST_ASSERT_EQUAL_UINT32(16507, q.items[1].printTimeSec);
}

void test_queue_all_counts_and_keeps_only_pending() {
  QueueSnapshot q;
  TEST_ASSERT_EQUAL(ParseResult::Ok, queueFrom(fx("queue_all.json"), q));
  TEST_ASSERT_EQUAL_UINT16(5, q.pendingTotal);
  TEST_ASSERT_EQUAL_UINT16(1, q.printingTotal);
  TEST_ASSERT_EQUAL_UINT8(5, q.count);
  for (int i = 0; i < q.count; ++i) {
    TEST_ASSERT_EQUAL(QueueStatus::Pending, q.items[i].status);
  }
  TEST_ASSERT_EQUAL_INT32(23, q.items[0].id);
  TEST_ASSERT_EQUAL_INT32(28, q.items[4].id);
}

// Memory sanity: the full 63 KB history is streamed through a counting
// source; the per-element document stays small and does not grow with the
// length of the list.
void test_queue_all_streamed_with_bounded_memory() {
  std::string json = fx("queue_all.json");
  TrickleSource src(json);
  QueueSnapshot q;
  TEST_ASSERT_EQUAL(ParseResult::Ok, parseQueue(src, q));
  TEST_ASSERT_EQUAL_UINT16(5, q.pendingTotal);
  TEST_ASSERT_EQUAL_UINT(json.size(), src.count);  // read to the closing bracket
  size_t peakAll = lastParsePeakBytes();
  TEST_ASSERT_GREATER_THAN(0, peakAll);
  // One ArduinoJson slot pool (1 KB on 32-bit, 4 KB on 64-bit) plus a few
  // hundred bytes of strings; far below the 63 KB document.
  TEST_ASSERT_LESS_THAN(1024 * sizeof(void*) + 2048, peakAll);

  std::string one = "[" + queueItem(1, "pending", 1) + "]";
  QueueSnapshot q1;
  TEST_ASSERT_EQUAL(ParseResult::Ok, queueFrom(one, q1));
  TEST_ASSERT_LESS_THAN(lastParsePeakBytes() + 1024, peakAll);
}

void test_queue_keeps_lowest_positions_ties_by_id() {
  // 12 pending items in reverse order with duplicate positions.
  std::string json = "[";
  int id = 100;
  for (int pos = 12; pos >= 1; --pos) {
    if (pos != 12) json += ",";
    json += queueItem(id--, "pending", pos);
  }
  json += "," + queueItem(5, "pending", 3);  // ties with id 91 (pos 3), lower id
  json += "," + queueItem(6, "printing", 0);
  json += "]";
  QueueSnapshot q;
  TEST_ASSERT_EQUAL(ParseResult::Ok, queueFrom(json, q));
  TEST_ASSERT_EQUAL_UINT16(13, q.pendingTotal);
  TEST_ASSERT_EQUAL_UINT16(1, q.printingTotal);
  TEST_ASSERT_EQUAL_UINT8(kMaxQueueItems, q.count);
  const int32_t pos[] = {1, 2, 3, 3, 4, 5, 6, 7};
  for (size_t i = 0; i < kMaxQueueItems; ++i) {
    TEST_ASSERT_EQUAL_INT32(pos[i], q.items[i].position);
  }
  TEST_ASSERT_EQUAL_INT32(5, q.items[2].id);
  TEST_ASSERT_EQUAL_INT32(91, q.items[3].id);
  TEST_ASSERT_EQUAL_STRING("job5", q.items[2].name);
}

void test_queue_null_fields_and_scheduled_time() {
  std::string json =
      "[{\"id\":7,\"printer_id\":null,\"printer_name\":null,\"status\":\"pending\","
      "\"position\":1,\"archive_name\":null,\"library_file_name\":null,"
      "\"print_time_seconds\":null,\"waiting_reason\":null,\"manual_start\":null,"
      "\"scheduled_time\":\"2026-12-16T08:30:00Z\"},"
      "{\"id\":8,\"status\":\"pending\",\"position\":2,\"scheduled_time\":\"bogus\"}]";
  QueueSnapshot q;
  TEST_ASSERT_EQUAL(ParseResult::Ok, queueFrom(json, q));
  TEST_ASSERT_EQUAL_UINT8(2, q.count);
  TEST_ASSERT_EQUAL_INT32(-1, q.items[0].printerId);
  TEST_ASSERT_EQUAL_STRING("", q.items[0].printerName);
  TEST_ASSERT_EQUAL_STRING("", q.items[0].name);
  TEST_ASSERT_EQUAL_UINT32(0, q.items[0].printTimeSec);
  TEST_ASSERT_FALSE(q.items[0].manualStart);
  int64_t expected = 0;
  TEST_ASSERT_TRUE(parseIso8601("2026-12-16T08:30:00Z", expected));
  TEST_ASSERT_EQUAL_INT64(expected, q.items[0].scheduledEpoch);
  TEST_ASSERT_EQUAL_INT32(-1, q.items[1].printerId);
  TEST_ASSERT_EQUAL_INT64(0, q.items[1].scheduledEpoch);
}

void test_queue_empty_and_whitespace() {
  QueueSnapshot q;
  q.count = 2;
  q.pendingTotal = 9;
  TEST_ASSERT_EQUAL(ParseResult::Ok, queueFrom(" \r\n[ \n ]\n", q));
  TEST_ASSERT_EQUAL_UINT8(0, q.count);
  TEST_ASSERT_EQUAL_UINT16(0, q.pendingTotal);
  std::string spaced = " [ " + queueItem(1, "pending", 1) + " ,\n " + queueItem(2, "pending", 2) + " ] ";
  TEST_ASSERT_EQUAL(ParseResult::Ok, queueFrom(spaced, q));
  TEST_ASSERT_EQUAL_UINT8(2, q.count);
}

void test_queue_bad_input() {
  QueueSnapshot q;
  TEST_ASSERT_EQUAL(ParseResult::InvalidJson, queueFrom("", q));
  TEST_ASSERT_EQUAL(ParseResult::InvalidJson, queueFrom("   ", q));
  TEST_ASSERT_EQUAL(ParseResult::InvalidJson, queueFrom("<html>", q));
  TEST_ASSERT_EQUAL(ParseResult::WrongShape, queueFrom("{\"detail\":\"Not authenticated\"}", q));
  TEST_ASSERT_EQUAL(ParseResult::WrongShape, queueFrom("null", q));
  TEST_ASSERT_EQUAL(ParseResult::WrongShape, queueFrom("[1]", q));
  TEST_ASSERT_EQUAL(ParseResult::WrongShape, queueFrom("[\"a\",\"b\"]", q));
  TEST_ASSERT_EQUAL(ParseResult::InvalidJson, queueFrom("[", q));
  TEST_ASSERT_EQUAL(ParseResult::InvalidJson, queueFrom("[" + queueItem(1, "pending", 1), q));
  TEST_ASSERT_EQUAL(ParseResult::InvalidJson, queueFrom("[" + queueItem(1, "pending", 1) + ",", q));
  TEST_ASSERT_EQUAL(ParseResult::InvalidJson, queueFrom("[" + queueItem(1, "pending", 1) + ",]", q));
  TEST_ASSERT_EQUAL(ParseResult::InvalidJson, queueFrom("[" + queueItem(1, "pending", 1) + " x]", q));
  TEST_ASSERT_EQUAL(ParseResult::InvalidJson, queueFrom("[{\"id\":}]", q));
  std::string all = fx("queue_all.json");
  TEST_ASSERT_EQUAL(ParseResult::InvalidJson, queueFrom(all.substr(0, all.size() / 3), q));
}

void test_queue_huge_element_is_no_memory() {
  std::string big = ",\"library_file_name\":\"" + std::string(kParseBudgetBytes, 'y') + "\"";
  std::string json = "[" + queueItem(1, "pending", 1) +
         ",{\"id\":2,\"status\":\"pending\",\"position\":2" + big + "}]";
  QueueSnapshot q;
  TEST_ASSERT_EQUAL(ParseResult::NoMemory, queueFrom(json, q));
}

void test_status_non_finite_and_huge_floats() {
  const char json[] =
      "{\"progress\":1e300,\"temperatures\":{\"nozzle\":\"nan\",\"bed\":\"inf\","
      "\"bed_target\":-1e300,\"chamber\":\"-inf\",\"nozzle_target\":\"220.5\"}}";
  PrinterStatus st;
  TEST_ASSERT_EQUAL(ParseResult::Ok, parsePrinterStatus(json, strlen(json), st));
  TEST_ASSERT_EQUAL_FLOAT(1e6f, st.progress);
  TEST_ASSERT_EQUAL_FLOAT(0.0f, st.temps.nozzle);
  TEST_ASSERT_EQUAL_FLOAT(0.0f, st.temps.bed);
  TEST_ASSERT_EQUAL_FLOAT(-1e6f, st.temps.bedTarget);
  TEST_ASSERT_EQUAL_FLOAT(0.0f, st.temps.chamber);
  TEST_ASSERT_EQUAL_FLOAT(220.5f, st.temps.nozzleTarget);
}

void test_status_utf8_name_truncated_on_codepoint_boundary() {
  // 63 ASCII bytes + "Ä" (C3 84): the 64-byte buffer holds 63 bytes, so the
  // cut would fall between C3 and 84; the lead byte must go too.
  std::string name(kFileNameLen - 1, 'a');
  std::string json = "{\"subtask_name\":\"" + name + "\xC3\x84\"}";
  PrinterStatus st;
  TEST_ASSERT_EQUAL(ParseResult::Ok, parsePrinterStatus(json.data(), json.size(), st));
  TEST_ASSERT_EQUAL_STRING(name.c_str(), st.jobName);
}

// --- copyString ----------------------------------------------------------------

void test_copy_string_utf8_boundary() {
  char buf[2];
  copyString(buf, "\xC3\x84");  // "Ä" does not fit -> dropped entirely
  TEST_ASSERT_EQUAL_STRING("", buf);
  char buf3[3];
  copyString(buf3, "\xC3\x84x");  // fits exactly up to the boundary
  TEST_ASSERT_EQUAL_STRING("\xC3\x84", buf3);
  char buf4[4];
  copyString(buf4, "a\xE2\x82\xAC");  // "a€": € (3 bytes) cut -> "a"
  TEST_ASSERT_EQUAL_STRING("a", buf4);
  char buf5[5];
  copyString(buf5, "a\xE2\x82\xAC");  // fits completely
  TEST_ASSERT_EQUAL_STRING("a\xE2\x82\xAC", buf5);
  copyString(buf4, "abcdef");  // plain ASCII truncation unchanged
  TEST_ASSERT_EQUAL_STRING("abc", buf4);
  copyString(buf4, "ab\xF0\x9F\x98\x80");  // 4-byte emoji cut after 1 byte
  TEST_ASSERT_EQUAL_STRING("ab", buf4);
}

// --- Size caps -------------------------------------------------------------------

void test_queue_too_many_elements() {
  std::string ok = "[";
  for (size_t i = 0; i < kMaxArrayElements; ++i) ok += (i == 0 ? "{}" : ",{}");
  ok += "]";
  QueueSnapshot q;
  TEST_ASSERT_EQUAL(ParseResult::Ok, queueFrom(ok, q));
  std::string tooMany = ok.substr(0, ok.size() - 1) + ",{}]";
  TEST_ASSERT_EQUAL(ParseResult::TooLarge, queueFrom(tooMany, q));
  PrinterList list;
  TEST_ASSERT_EQUAL(ParseResult::TooLarge,
                    parsePrinters(tooMany.data(), tooMany.size(), list));
}

void test_too_many_bytes() {
  // Whitespace counts: an endless stream of blanks must not keep us busy.
  std::string blanks = "[" + std::string(kMaxResponseBytes, ' ') + "]";
  QueueSnapshot q;
  TEST_ASSERT_EQUAL(ParseResult::TooLarge, queueFrom(blanks, q));
  // Many small (filtered-out) fields: the element fits in memory but the
  // response is too long.
  std::string pad;
  while (pad.size() < kMaxResponseBytes) pad += "\"zzzzzzzzzzzzzzzzzzzz\":1,";
  std::string queue = "[{" + pad + "\"id\":1}]";
  TEST_ASSERT_EQUAL(ParseResult::TooLarge, queueFrom(queue, q));
  std::string status = "{" + pad + "\"id\":1}";
  PrinterStatus st;
  TEST_ASSERT_EQUAL(ParseResult::TooLarge,
                    parsePrinterStatus(status.data(), status.size(), st));
  // Just below the cap is fine.
  std::string fits = "[" + std::string(kMaxResponseBytes - 2, ' ') + "]";
  TEST_ASSERT_EQUAL(ParseResult::Ok, queueFrom(fits, q));
}


// --- AMS (status parser with AmsInfo) ----------------------------------------

AmsInfo amsFrom(const char* name, PrinterStatus* stOut = nullptr) {
  std::string json = fx(name);
  PrinterStatus st;
  AmsInfo ams;
  TEST_ASSERT_EQUAL_STRING("Ok",
                           parseResultName(parsePrinterStatus(json.data(), json.size(), st, &ams)));
  if (stOut != nullptr) *stOut = st;
  return ams;
}

void test_ams_running_fixture() {
  PrinterStatus st;
  AmsInfo a = amsFrom("printer_1_status_running.json", &st);
  TEST_ASSERT_EQUAL_INT16(3, a.trayNow);
  TEST_ASSERT_EQUAL_INT16(st.trayNow, a.trayNow);
  TEST_ASSERT_EQUAL_UINT8(1, a.unitCount);
  TEST_ASSERT_EQUAL_UINT8(0, a.unitsDropped);
  const AmsUnit& u = a.units[0];
  TEST_ASSERT_EQUAL_INT16(0, u.id);
  TEST_ASSERT_EQUAL_INT8(24, u.humidityPct);
  TEST_ASSERT_TRUE(u.hasTemp);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 38.9f, u.tempC);
  TEST_ASSERT_EQUAL_UINT8(4, u.trayCount);
  TEST_ASSERT_TRUE(u.trays[0].loaded);
  TEST_ASSERT_EQUAL_STRING("PLA", u.trays[0].material);
  TEST_ASSERT_TRUE(u.trays[0].hasColor);
  TEST_ASSERT_EQUAL_HEX32(0x53331E, u.trays[0].colorRgb);
  TEST_ASSERT_EQUAL_INT8(-1, u.trays[0].remainPct);
  TEST_ASSERT_EQUAL_STRING("PETG", u.trays[3].material);
  TEST_ASSERT_EQUAL_INT8(96, u.trays[3].remainPct);
  TEST_ASSERT_EQUAL_INT16(3, u.trays[3].id);
  TEST_ASSERT_EQUAL_INT16(3, amsGlobalTray(u, 3));
  // vt_tray: present but empty (no spool on the external holder).
  TEST_ASSERT_EQUAL_UINT8(1, a.externalCount);
  TEST_ASSERT_EQUAL_INT16(254, a.external[0].id);
  TEST_ASSERT_FALSE(a.external[0].loaded);
}

void test_ams_two_units_and_ht() {
  AmsInfo a = amsFrom("derived/status_two_ams.json");
  TEST_ASSERT_EQUAL_UINT8(3, a.unitCount);
  TEST_ASSERT_EQUAL_INT16(6, a.trayNow);
  const AmsUnit& u1 = a.units[1];
  TEST_ASSERT_EQUAL_INT16(1, u1.id);
  TEST_ASSERT_EQUAL_INT8(41, u1.humidityPct);
  TEST_ASSERT_FALSE(u1.trays[1].loaded);
  TEST_ASSERT_FALSE(u1.trays[1].hasColor);  // "00000000": nothing to show
  TEST_ASSERT_EQUAL_STRING("PLA-CF", u1.trays[2].material);
  TEST_ASSERT_EQUAL_HEX32(0x1E90FF, u1.trays[2].colorRgb);
  TEST_ASSERT_EQUAL_INT8(45, u1.trays[2].remainPct);
  TEST_ASSERT_EQUAL_INT16(6, amsGlobalTray(u1, 2));
  const AmsUnit& ht = a.units[2];
  TEST_ASSERT_EQUAL_INT16(128, ht.id);
  TEST_ASSERT_EQUAL_INT8(-1, ht.humidityPct);
  TEST_ASSERT_FALSE(ht.hasTemp);
  TEST_ASSERT_EQUAL_UINT8(1, ht.trayCount);
  TEST_ASSERT_EQUAL_STRING("TPU", ht.trays[0].material);
  TEST_ASSERT_EQUAL_INT16(128, amsGlobalTray(ht, 0));
}

void test_ams_no_ams_external_spool() {
  AmsInfo a = amsFrom("derived/status_no_ams.json");
  TEST_ASSERT_EQUAL_UINT8(0, a.unitCount);
  TEST_ASSERT_EQUAL_INT16(254, a.trayNow);
  TEST_ASSERT_EQUAL_UINT8(1, a.externalCount);
  TEST_ASSERT_TRUE(a.external[0].loaded);
  TEST_ASSERT_EQUAL_STRING("PETG", a.external[0].material);
  TEST_ASSERT_EQUAL_HEX32(0xFF6A13, a.external[0].colorRgb);
}

void test_ams_bad_and_missing_values() {
  // Out-of-range / wrong-typed values fall back to "unknown"; non-object
  // entries are skipped; units beyond kMaxAmsUnits are counted.
  std::string json =
      "{\"id\":1,\"tray_now\":\"x\",\"ams\":[7,"
      "{\"id\":0,\"humidity\":250,\"temp\":\"warm\",\"tray\":[{\"id\":0,\"tray_type\":\"PLA\","
      "\"tray_color\":\"zz\",\"remain\":101},{\"id\":9,\"tray_type\":null},1,2,3,4]},"
      "{\"id\":1},{\"id\":2},{\"id\":3},{\"id\":4}],\"vt_tray\":{\"id\":254}}";
  PrinterStatus st;
  AmsInfo a;
  TEST_ASSERT_EQUAL(ParseResult::Ok, parsePrinterStatus(json.data(), json.size(), st, &a));
  TEST_ASSERT_EQUAL_INT16(-1, a.trayNow);
  TEST_ASSERT_EQUAL_UINT8(kMaxAmsUnits, a.unitCount);
  TEST_ASSERT_EQUAL_UINT8(1, a.unitsDropped);
  const AmsUnit& u = a.units[0];
  TEST_ASSERT_EQUAL_INT8(-1, u.humidityPct);
  TEST_ASSERT_FALSE(u.hasTemp);
  TEST_ASSERT_EQUAL_UINT8(2, u.trayCount);
  TEST_ASSERT_TRUE(u.trays[0].loaded);
  TEST_ASSERT_FALSE(u.trays[0].hasColor);
  TEST_ASSERT_EQUAL_INT8(-1, u.trays[0].remainPct);
  TEST_ASSERT_FALSE(u.trays[1].loaded);
  TEST_ASSERT_EQUAL_UINT8(0, a.units[1].trayCount);
  TEST_ASSERT_EQUAL_UINT8(0, a.externalCount);  // vt_tray must be an array
}

void test_ams_null_pointer_keeps_status_parse_unchanged() {
  std::string json = fx("printer_1_status_running.json");
  PrinterStatus a, b;
  AmsInfo ams;
  TEST_ASSERT_EQUAL(ParseResult::Ok, parsePrinterStatus(json.data(), json.size(), a));
  const size_t peakWithout = lastParsePeakBytes();
  TEST_ASSERT_EQUAL(ParseResult::Ok, parsePrinterStatus(json.data(), json.size(), b, &ams));
  TEST_ASSERT_EQUAL_MEMORY(&a, &b, sizeof a);
  // The AMS fields cost a few hundred bytes of document, well within budget.
  TEST_ASSERT_GREATER_OR_EQUAL(peakWithout, lastParsePeakBytes());
  TEST_ASSERT_LESS_THAN(kParseBudgetBytes, lastParsePeakBytes());
}

// --- History (archives/prints) -----------------------------------------------

/// [start, end) of 2026-12-15 in Vienna (CET = UTC+1).
int64_t dayStart() {
  CivilTime t;
  t.year = 2026;
  t.month = 12;
  t.day = 14;
  t.hour = 23;
  return epochFromCivil(t);
}
int64_t dayEnd() { return dayStart() + 86400; }

void test_history_fixture_filters_sorts_and_counts() {
  std::string json = fx("derived/archives_prints_2026-12-15.json");
  HistorySnapshot h;
  TEST_ASSERT_EQUAL(ParseResult::Ok,
                    parseHistory(json.data(), json.size(), dayStart(), dayEnd(), h));
  TEST_ASSERT_EQUAL_UINT16(11, h.total);  // 112 ended on the 14th (local)
  TEST_ASSERT_EQUAL_UINT16(12, h.received);
  TEST_ASSERT_EQUAL_UINT16(9, h.completed);
  TEST_ASSERT_EQUAL_UINT16(1, h.failed);
  TEST_ASSERT_EQUAL_UINT16(1, h.cancelled);
  TEST_ASSERT_EQUAL_UINT8(kMaxHistoryItems, h.count);
  const int32_t order[] = {111, 109, 108, 110, 107, 106, 105, 104, 103, 102};
  for (size_t i = 0; i < kMaxHistoryItems; ++i) {
    TEST_ASSERT_EQUAL_INT32(order[i], h.items[i].id);
  }
  const HistoryItem& c = h.items[0];
  TEST_ASSERT_EQUAL(PrintResult::Cancelled, c.result);
  TEST_ASSERT_EQUAL_STRING("Plastik-Pepi", c.printerName);
  TEST_ASSERT_EQUAL_INT32(1, c.printerId);
  TEST_ASSERT_EQUAL_STRING("Easy-Rearrange Shelves for Filament Containers", c.name);
  TEST_ASSERT_EQUAL_UINT32(930, c.durationSec);
  int64_t end = 0;
  TEST_ASSERT_TRUE(parseIso8601("2026-12-15T18:20:30Z", end));
  TEST_ASSERT_EQUAL_INT64(end, c.endEpoch);
  TEST_ASSERT_EQUAL(PrintResult::Failed, h.items[3].result);
  TEST_ASSERT_EQUAL(PrintResult::Completed, h.items[1].result);
}

void test_history_streamed_with_bounded_memory() {
  std::string json = fx("derived/archives_prints_2026-12-15.json");
  TrickleSource src(json);
  HistorySnapshot h;
  TEST_ASSERT_EQUAL(ParseResult::Ok, parseHistory(src, dayStart(), dayEnd(), h));
  TEST_ASSERT_EQUAL_UINT16(11, h.total);
  TEST_ASSERT_LESS_THAN(1024 * sizeof(void*) + 2048, lastParsePeakBytes());
}

void test_history_missing_fields_and_duration_fallback() {
  std::string json =
      "{\"total\":3,\"items\":[{\"id\":1,\"status\":\"aborted\",\"print_name\":null,"
      "\"started_at\":\"2026-12-15T10:00:00\",\"completed_at\":\"2026-12-15T10:30:00\"},"
      "{\"id\":2,\"status\":\"completed\",\"completed_at\":null},"
      "{\"id\":3,\"status\":\"weird\",\"completed_at\":\"2026-12-15T12:00:00Z\","
      "\"duration_seconds\":-5}],\"deleted_archive_ids\":[1,2]}";
  HistorySnapshot h;
  TEST_ASSERT_EQUAL(ParseResult::Ok,
                    parseHistory(json.data(), json.size(), dayStart(), dayEnd(), h));
  TEST_ASSERT_EQUAL_UINT8(2, h.count);  // no end time: not "today"
  TEST_ASSERT_EQUAL_INT32(3, h.items[0].id);
  TEST_ASSERT_EQUAL(PrintResult::Unknown, h.items[0].result);
  TEST_ASSERT_EQUAL_UINT32(0, h.items[0].durationSec);
  TEST_ASSERT_EQUAL(PrintResult::Cancelled, h.items[1].result);
  TEST_ASSERT_EQUAL_UINT32(1800, h.items[1].durationSec);
  TEST_ASSERT_EQUAL_STRING("", h.items[1].name);
  TEST_ASSERT_EQUAL_UINT16(2, h.total);
  TEST_ASSERT_EQUAL_UINT16(1, h.cancelled);
}

void test_history_bad_input() {
  HistorySnapshot h;
  const char* bad[] = {"", "[]", "{\"items\":{}}", "{\"items\":[1]}", "{\"items\":[{}",
                       "{\"items\" [", "{\"a\":1,}", "nope"};
  const ParseResult want[] = {ParseResult::InvalidJson, ParseResult::WrongShape,
                              ParseResult::WrongShape,  ParseResult::WrongShape,
                              ParseResult::InvalidJson, ParseResult::InvalidJson,
                              ParseResult::InvalidJson, ParseResult::WrongShape};
  for (size_t i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
    TEST_ASSERT_EQUAL_STRING_MESSAGE(
        parseResultName(want[i]),
        parseResultName(parseHistory(bad[i], strlen(bad[i]), dayStart(), dayEnd(), h)), bad[i]);
  }
  // No "items" at all, or an empty list: nothing today.
  const char* empty[] = {"{}", "{\"total\":0,\"items\":[]}", " { \"items\" : [ ] } "};
  for (const char* e : empty) {
    TEST_ASSERT_EQUAL_STRING_MESSAGE(
        "Ok", parseResultName(parseHistory(e, strlen(e), dayStart(), dayEnd(), h)), e);
    TEST_ASSERT_EQUAL_UINT8(0, h.count);
  }
}


void test_history_skips_other_members() {
  // Members around "items" are skipped without being stored: strings with
  // escaped quotes and brackets, nested containers, numbers, literals.
  const char* item =
      "{\"id\":5,\"status\":\"completed\",\"completed_at\":\"2026-12-15T12:00:00Z\"}";
  const char* before[] = {
      "\"a\":\"x\\\"]}{[\\\\\"",
      "\"n\":{\"m\":[1,{\"k\":\"]\"},[[]]],\"s\":\"}\"}",
      "\"t\":-1.5e+3",
      "\"u\":true,\"v\":false,\"w\":null",
      "\"a_very_long_key_name_that_exceeds_the_key_buffer_items\":[]",
      "\"items_\":[{\"id\":1}]",
  };
  for (const char* b : before) {
    std::string json = std::string("{") + b + ",\"items\":[" + item + "]," + b + "}";
    HistorySnapshot h;
    TEST_ASSERT_EQUAL_STRING_MESSAGE(
        "Ok", parseResultName(parseHistory(json.data(), json.size(), dayStart(), dayEnd(), h)), b);
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(1, h.count, b);
    TEST_ASSERT_EQUAL_INT32(5, h.items[0].id);
  }
  // "items" that is not an array, and truncated / unbalanced skipped values.
  const struct {
    const char* json;
    ParseResult want;
  } bad[] = {
      {"{\"items\":null}", ParseResult::WrongShape},
      {"{\"a\":\"unterminated", ParseResult::InvalidJson},
      {"{\"a\":[1,2", ParseResult::InvalidJson},
      {"{\"a\":{\"b\":1}", ParseResult::InvalidJson},
      {"{\"a\":]}", ParseResult::InvalidJson},
      {"{\"a\" 1}", ParseResult::InvalidJson},
      {"{\"a\":1 \"b\":2}", ParseResult::InvalidJson},
      {"{a:1}", ParseResult::InvalidJson},
      {"{\"a\":\"\x01\"}", ParseResult::InvalidJson},
  };
  for (const auto& b : bad) {
    HistorySnapshot h;
    TEST_ASSERT_EQUAL_STRING_MESSAGE(
        parseResultName(b.want),
        parseResultName(parseHistory(b.json, strlen(b.json), dayStart(), dayEnd(), h)), b.json);
  }
  // Nesting beyond 32 levels in a skipped value is rejected; 32 is fine.
  for (int depth : {32, 33}) {
    std::string json = "{\"a\":" + std::string(depth, '[') + std::string(depth, ']') + "}";
    HistorySnapshot h;
    TEST_ASSERT_EQUAL(depth <= 32 ? ParseResult::Ok : ParseResult::InvalidJson,
                      parseHistory(json.data(), json.size(), dayStart(), dayEnd(), h));
  }
}

void test_history_skipped_value_hits_byte_cap() {
  // A huge skipped member is bounded by kMaxResponseBytes.
  std::string json = "{\"pad\":\"" + std::string(kMaxResponseBytes, 'x') + "\",\"items\":[]}";
  HistorySnapshot h;
  TEST_ASSERT_EQUAL(ParseResult::TooLarge,
                    parseHistory(json.data(), json.size(), dayStart(), dayEnd(), h));
}

void test_status_with_max_ams_and_hms_fits_budget() {
  // Worst plausible status: four full AMS units, two external spools and
  // many HMS errors, all with long strings, parsed in one document.
  std::string tray =
      "{\"id\":0,\"tray_type\":\"PETG-CF-Translucent\",\"tray_color\":\"7F7E83FF\","
      "\"remain\":96,\"tray_sub_brands\":\"" + std::string(60, 's') + "\"}";
  std::string unit = "{\"id\":0,\"humidity\":24,\"temp\":38.9,\"tray\":[" + tray + "," + tray +
                     "," + tray + "," + tray + "]}";
  std::string hms =
      "{\"code\":\"0x8004\",\"full_code\":\"0300800400010001\",\"severity\":2,\"module\":3,"
      "\"description\":\"" + std::string(90, 'd') + "\"}";
  std::string json = "{\"id\":1,\"name\":\"" + std::string(31, 'n') +
                     "\",\"state\":\"RUNNING\",\"subtask_name\":\"" + std::string(63, 'j') +
                     "\",\"tray_now\":3,\"ams\":[" + unit + "," + unit + "," + unit + "," + unit +
                     "],\"vt_tray\":[" + tray + "," + tray + "],\"hms_errors\":[";
  for (int i = 0; i < 8; ++i) json += (i > 0 ? "," : "") + hms;
  json += "]}";
  PrinterStatus st;
  AmsInfo a;
  TEST_ASSERT_EQUAL(ParseResult::Ok, parsePrinterStatus(json.data(), json.size(), st, &a));
  TEST_ASSERT_EQUAL_UINT8(4, a.unitCount);
  TEST_ASSERT_EQUAL_UINT8(2, a.externalCount);
  TEST_ASSERT_EQUAL_UINT8(kMaxHmsErrors, st.hmsCount);
  // Headroom left on the device (32-bit: half the pointer size of the host).
  TEST_ASSERT_LESS_THAN(kParseBudgetBytes * 3 / 4, lastParsePeakBytes());
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_memory_source_read_and_read_bytes);
  RUN_TEST(test_arduinojson_stops_right_after_object_in_stream);
  RUN_TEST(test_parse_result_names);
  RUN_TEST(test_printers_fixture);
  RUN_TEST(test_printers_keeps_first_max_and_counts_dropped);
  RUN_TEST(test_printers_empty_array);
  RUN_TEST(test_printers_bad_input);
  RUN_TEST(test_status_running_fixture_all_fields);
  RUN_TEST(test_status_failed);
  RUN_TEST(test_status_pause);
  RUN_TEST(test_status_finish);
  RUN_TEST(test_status_offline);
  RUN_TEST(test_status_near_finish);
  RUN_TEST(test_status_hms);
  RUN_TEST(test_status_many_hms_truncates);
  RUN_TEST(test_status_from_trickle_stream);
  RUN_TEST(test_status_nulls_and_fallbacks);
  RUN_TEST(test_status_missing_fields_and_no_temperatures);
  RUN_TEST(test_status_bad_input);
  RUN_TEST(test_status_huge_string_is_no_memory);
  RUN_TEST(test_queue_printer_1_pending_fixture);
  RUN_TEST(test_queue_all_counts_and_keeps_only_pending);
  RUN_TEST(test_queue_all_streamed_with_bounded_memory);
  RUN_TEST(test_queue_keeps_lowest_positions_ties_by_id);
  RUN_TEST(test_queue_null_fields_and_scheduled_time);
  RUN_TEST(test_queue_empty_and_whitespace);
  RUN_TEST(test_queue_bad_input);
  RUN_TEST(test_queue_huge_element_is_no_memory);
  RUN_TEST(test_status_non_finite_and_huge_floats);
  RUN_TEST(test_status_utf8_name_truncated_on_codepoint_boundary);
  RUN_TEST(test_copy_string_utf8_boundary);
  RUN_TEST(test_queue_too_many_elements);
  RUN_TEST(test_too_many_bytes);
  RUN_TEST(test_ams_running_fixture);
  RUN_TEST(test_ams_two_units_and_ht);
  RUN_TEST(test_ams_no_ams_external_spool);
  RUN_TEST(test_ams_bad_and_missing_values);
  RUN_TEST(test_ams_null_pointer_keeps_status_parse_unchanged);
  RUN_TEST(test_history_fixture_filters_sorts_and_counts);
  RUN_TEST(test_history_streamed_with_bounded_memory);
  RUN_TEST(test_history_missing_fields_and_duration_fallback);
  RUN_TEST(test_history_bad_input);
  RUN_TEST(test_history_skips_other_members);
  RUN_TEST(test_history_skipped_value_hits_byte_cap);
  RUN_TEST(test_status_with_max_ams_and_hms_fits_budget);
  return UNITY_END();
}
