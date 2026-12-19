// Unit tests for the power log (platform/power_log.*), its serial dump
// (app/power_log_dump.*) and the QSPI flash map it lives in.

#include <string.h>
#include <unity.h>

#include <string>
#include <vector>

#include "app/power_log_dump.h"
#include "core/model.h"
#include "core/scheduler.h"
#include "platform/flash_log.h"
#include "platform/flash_map.h"
#include "platform/power_log.h"
#include "platform/wifi_join.h"

using namespace pocket;

void setUp() {}
void tearDown() {}

namespace {

constexpr uint32_t kSector = 512;  // 8 slots per sector
constexpr uint32_t kSlotsPerSector = kSector / kPowerLogSlot;
constexpr uint32_t kSectors = 4;
constexpr uint32_t kSlots = kSectors * kSlotsPerSector;

struct Flash {
  uint8_t block[kSectors * kSector];
  MemoryNorFlash nor{block, sizeof block, kSector};
};

PowerEvent wakeEvent(uint32_t epoch, uint16_t mah = 500) {
  PowerEvent e;
  e.type = static_cast<uint8_t>(PowerEventType::Wake);
  e.cause = static_cast<uint8_t>(WakeCause::Timer);
  e.epoch = epoch;
  e.flags = kPowerFlagBattery;
  e.batPercent = 77;
  e.batMv = 3901;
  e.batMah = mah;
  e.avgMa = -12;
  return e;
}

/// All records oldest first, as the dump walks them.
std::vector<std::pair<uint32_t, PowerEvent>> readAll(PowerLog& log) {
  std::vector<std::pair<uint32_t, PowerEvent>> out;
  PowerLog::Cursor c = log.begin();
  uint32_t seq = 0;
  PowerEvent e;
  while (!c.done()) {
    if (log.next(c, 1000, seq, e)) out.emplace_back(seq, e);
  }
  return out;
}

std::vector<std::string> g_lines;
void capture(const char* line) { g_lines.emplace_back(line); }

void type(PowerLogDump& d, const char* text) {
  for (const char* p = text; *p != '\0'; ++p) d.feed(*p);
}

}  // namespace

// --- Flash map ----------------------------------------------------------------------

void test_flash_map_power_log_region() {
  using namespace flash_map;
  TEST_ASSERT_FALSE(overlaps(kPowerLog, kOtaStage));
  TEST_ASSERT_FALSE(overlaps(kPowerLog, kSettings));
  TEST_ASSERT_TRUE(contains(kQspi, kPowerLog));
  TEST_ASSERT_TRUE(aligned(kPowerLog, kQspiSector));
  TEST_ASSERT_EQUAL_HEX32(kOtaStage.end(), kPowerLog.start);
  TEST_ASSERT_EQUAL_HEX32(kSettings.start, kPowerLog.end());
  TEST_ASSERT_EQUAL_UINT32(0, kQspiSector % kPowerLogSlot);
  // Sanity of the helpers themselves.
  TEST_ASSERT_TRUE(overlaps(Range{0, 10}, Range{9, 1}));
  TEST_ASSERT_FALSE(overlaps(Range{0, 10}, Range{10, 1}));
}

// --- Records ------------------------------------------------------------------------

void test_empty_log() {
  Flash f;
  PowerLog log(f.nor);
  PowerEvent e;
  TEST_ASSERT_FALSE(log.newest(e));
  const PowerLogSummary s = log.summary();
  TEST_ASSERT_EQUAL_UINT32(0, s.count);
  TEST_ASSERT_EQUAL_UINT32(0, s.newestSeq);
  TEST_ASSERT_TRUE(readAll(log).empty());
  TEST_ASSERT_EQUAL_UINT32(0, f.nor.erases);  // reading never erases
}

void test_append_roundtrip_and_survives_reboot() {
  Flash f;
  {
    PowerLog log(f.nor);
    TEST_ASSERT_TRUE(log.append(wakeEvent(1000)));
    PowerEvent s = wakeEvent(1010, 499);
    s.type = static_cast<uint8_t>(PowerEventType::Sleep);
    s.awakeMs = 4200;
    TEST_ASSERT_TRUE(log.append(s));
  }
  PowerLog log(f.nor);  // reboot: fresh object over the same flash
  PowerEvent e;
  TEST_ASSERT_TRUE(log.newest(e));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(PowerEventType::Sleep), e.type);
  TEST_ASSERT_EQUAL_UINT32(4200, e.awakeMs);
  const PowerLogSummary s = log.summary();
  TEST_ASSERT_EQUAL_UINT32(2, s.count);
  TEST_ASSERT_EQUAL_UINT32(1000, s.oldestEpoch);
  TEST_ASSERT_EQUAL_UINT32(2, s.newestSeq);
  const auto all = readAll(log);
  TEST_ASSERT_EQUAL(2, all.size());
  TEST_ASSERT_EQUAL_UINT32(1, all[0].first);
  TEST_ASSERT_EQUAL_UINT32(1000, all[0].second.epoch);
  TEST_ASSERT_EQUAL_UINT16(3901, all[0].second.batMv);
  TEST_ASSERT_EQUAL_UINT32(2, all[1].first);
  TEST_ASSERT_TRUE(log.append(wakeEvent(1300)));
  TEST_ASSERT_EQUAL_UINT32(3, log.summary().newestSeq);
}

void test_ring_wraps_and_keeps_order() {
  Flash f;
  {
    PowerLog log(f.nor);
    for (uint32_t i = 1; i <= kSlots * 2 + 3; ++i) TEST_ASSERT_TRUE(log.append(wakeEvent(i)));
  }
  PowerLog log(f.nor);
  const auto all = readAll(log);
  // The sector being filled holds 3; the other three are full.
  TEST_ASSERT_EQUAL(3 * kSlotsPerSector + 3, all.size());
  for (size_t i = 1; i < all.size(); ++i) {
    TEST_ASSERT_EQUAL_UINT32(all[i - 1].first + 1, all[i].first);
    TEST_ASSERT_EQUAL_UINT32(all[i].first, all[i].second.epoch);
  }
  TEST_ASSERT_EQUAL_UINT32(kSlots * 2 + 3, all.back().first);
  const PowerLogSummary s = log.summary();
  TEST_ASSERT_EQUAL_UINT32(all.size(), s.count);
  TEST_ASSERT_EQUAL_UINT32(all.front().second.epoch, s.oldestEpoch);
  // One erase per sector entered: 2 rounds + the 3rd round's first sector.
  TEST_ASSERT_EQUAL_UINT32(2 * kSectors + 1, f.nor.erases);
}

void test_corrupt_record_is_skipped() {
  Flash f;
  {
    PowerLog log(f.nor);
    for (uint32_t i = 1; i <= 5; ++i) log.append(wakeEvent(i));
  }
  f.block[2 * kPowerLogSlot + 20] ^= 0x01;  // a payload bit of seq 3
  PowerLog log(f.nor);
  const auto all = readAll(log);
  TEST_ASSERT_EQUAL(4, all.size());
  TEST_ASSERT_EQUAL_UINT32(2, all[1].first);
  TEST_ASSERT_EQUAL_UINT32(4, all[2].first);
  // The bad slot is not reused: the next record follows the newest.
  TEST_ASSERT_TRUE(log.append(wakeEvent(6)));
  TEST_ASSERT_EQUAL_UINT32(6, readAll(log).back().first);
}

void test_torn_write_moves_on_to_erased_slot() {
  Flash f;
  {
    PowerLog log(f.nor);
    log.append(wakeEvent(1));
    f.nor.failAtProgram = f.nor.programs + 1;  // the next program tears
    TEST_ASSERT_FALSE(log.append(wakeEvent(2)));
    TEST_ASSERT_EQUAL_UINT32(1, log.errors());
  }
  f.nor.revive();
  PowerLog log(f.nor);  // reboot
  TEST_ASSERT_TRUE(log.append(wakeEvent(3)));
  const auto all = readAll(log);
  TEST_ASSERT_EQUAL(2, all.size());
  TEST_ASSERT_EQUAL_UINT32(1, all[0].second.epoch);
  TEST_ASSERT_EQUAL_UINT32(3, all[1].second.epoch);
  TEST_ASSERT_EQUAL_UINT32(2, all[1].first);
}

void test_torn_first_slot_of_sector() {
  Flash f;
  PowerLog log(f.nor);
  for (uint32_t i = 1; i <= kSlotsPerSector; ++i) log.append(wakeEvent(i));
  // Sector 1 erased, its first record torn: sector 0 stays the newest.
  f.nor.failAtProgram = f.nor.programs + 1;
  TEST_ASSERT_FALSE(log.append(wakeEvent(100)));
  f.nor.revive();
  PowerLog again(f.nor);
  TEST_ASSERT_TRUE(again.append(wakeEvent(101)));
  const auto all = readAll(again);
  TEST_ASSERT_EQUAL(kSlotsPerSector + 1, all.size());
  TEST_ASSERT_EQUAL_UINT32(101, all.back().second.epoch);
}

void test_corrupt_first_slot_of_newest_sector() {
  Flash f;
  {
    PowerLog log(f.nor);
    for (uint32_t i = 1; i <= kSlotsPerSector + 3; ++i) log.append(wakeEvent(i));
  }
  f.block[kSector + 20] ^= 0x01;  // slot 0 of sector 1 (seq 9) rots
  PowerLog log(f.nor);
  PowerEvent e;
  TEST_ASSERT_TRUE(log.newest(e));
  TEST_ASSERT_EQUAL_UINT32(kSlotsPerSector + 3, e.epoch);
  TEST_ASSERT_TRUE(log.append(wakeEvent(100)));
  const auto all = readAll(log);
  // Only the rotten record is gone; nothing was erased, no seq reused.
  TEST_ASSERT_EQUAL(kSlotsPerSector + 3, all.size());
  TEST_ASSERT_EQUAL_UINT32(kSlotsPerSector + 4, all.back().first);
  TEST_ASSERT_EQUAL_UINT32(100, all.back().second.epoch);
}

void test_failures_are_counted_and_capped() {
  Flash f;
  PowerLog log(f.nor);
  f.nor.failAtProgram = 1;  // first program fails, all later ops too
  for (int i = 0; i < 10; ++i) TEST_ASSERT_FALSE(log.append(wakeEvent(i)));
  TEST_ASSERT_EQUAL_UINT32(kPowerLogMaxErrors, log.errors());
  // After the cap the flash is left alone.
  TEST_ASSERT_TRUE(f.nor.eraseCalls + f.nor.programCalls <= 2 * kPowerLogMaxErrors);
}

void test_unusable_flash_fails_cleanly() {
  uint8_t tiny[kSector];
  MemoryNorFlash one{tiny, sizeof tiny, kSector};  // a single sector: no ring
  PowerLog log(one);
  TEST_ASSERT_FALSE(log.append(wakeEvent(1)));
  PowerEvent e;
  TEST_ASSERT_FALSE(log.newest(e));
  TEST_ASSERT_TRUE(log.begin().done());
  TEST_ASSERT_EQUAL_UINT32(1, log.errors());  // counted once, not per call

  MemoryNorFlash gone{tiny, 0, kSector};  // chip did not initialise: size 0
  PowerLog none(gone);
  TEST_ASSERT_FALSE(none.append(wakeEvent(1)));
  TEST_ASSERT_EQUAL_UINT32(1, none.errors());
}

void test_clear_empties_the_log() {
  Flash f;
  PowerLog log(f.nor);
  for (uint32_t i = 1; i <= 10; ++i) log.append(wakeEvent(i));
  TEST_ASSERT_TRUE(log.clear());
  TEST_ASSERT_EQUAL_UINT32(0, log.summary().count);
  TEST_ASSERT_TRUE(readAll(log).empty());
  TEST_ASSERT_TRUE(log.append(wakeEvent(42)));
  TEST_ASSERT_EQUAL_UINT32(1, log.summary().count);
}

void test_next_is_bounded_per_call() {
  Flash f;
  PowerLog log(f.nor);
  log.append(wakeEvent(1));
  PowerLog::Cursor c = log.begin();
  uint32_t seq = 0;
  PowerEvent e;
  // The walk starts after the newest sector: three empty sectors first, one
  // slot read each (an erased slot ends its sector).
  for (uint32_t s = 1; s < kSectors; ++s) {
    TEST_ASSERT_FALSE(log.next(c, 1, seq, e));
    TEST_ASSERT_EQUAL_UINT32(s * kSlotsPerSector, c.index);
  }
  TEST_ASSERT_TRUE(log.next(c, 1, seq, e));
  TEST_ASSERT_EQUAL_UINT32(1, seq);
  TEST_ASSERT_FALSE(c.done());
  TEST_ASSERT_FALSE(log.next(c, 1, seq, e));
  TEST_ASSERT_TRUE(c.done());
}

// --- CSV ------------------------------------------------------------------------------

void test_csv_wake_and_sleep_rows() {
  const std::string header = powerLogCsvHeader();
  TEST_ASSERT_EQUAL_STRING(
      "seq,type,epoch,cause,battery,bat_pct,bat_mv,bat_mah,avg_ma,stby_ma,charging,mains,"
      "interactive,motion_armed,motion_streak,awake_ms,wifi_ms,wifi_path,wifi_tries,wifi_result,"
      "outcome,sleep_s,wakes,motion_wakes,watchdog,log_err",
      header.c_str());
  char buf[256];
  PowerEvent w = wakeEvent(1765000000);
  w.cause = static_cast<uint8_t>(WakeCause::Motion);
  w.motionStreak = 2;
  w.standbyMa = -3;
  w.wakes = 120;
  w.motionWakes = 40;
  formatPowerLogCsv(7, w, buf, sizeof buf);
  TEST_ASSERT_EQUAL_STRING("7,wake,1765000000,Motion,1,77,3901,500,-12,-3,0,0,0,0,2,,,,,,,,120,40,0,0",
                           buf);

  PowerEvent s;
  s.type = static_cast<uint8_t>(PowerEventType::Sleep);
  s.cause = static_cast<uint8_t>(WakeReason::PreFinish);
  s.flags = kPowerFlagBattery | kPowerFlagMotionArmed | kPowerFlagInteractive;
  s.epoch = 1765000030;
  s.batPercent = 76;
  s.batMv = 3880;
  s.batMah = 498;
  s.avgMa = -95;
  s.awakeMs = 31000;
  s.wifiJoinMs = 1800;
  s.wifiPath = static_cast<uint8_t>(WifiJoinPath::Fast);
  s.wifiAttempts = 1;
  s.wifiResult = static_cast<uint8_t>(WifiResult::Connected);
  s.outcome = static_cast<uint8_t>(PollOutcome::Unreachable);
  s.sleepSec = 300;
  s.logErrors = 1;
  formatPowerLogCsv(8, s, buf, sizeof buf);
  TEST_ASSERT_EQUAL_STRING(
      "8,sleep,1765000030,pre_finish,1,76,3880,498,-95,0,0,0,1,1,0,31000,1800,fast,1,Connected,"
      "unreachable,300,0,0,0,1",
      buf);
  // Same column count as the header.
  size_t commas = 0;
  for (const char* p = buf; *p != '\0'; ++p) commas += *p == ',';
  size_t headerCommas = 0;
  for (char ch : header) headerCommas += ch == ',';
  TEST_ASSERT_EQUAL(headerCommas, commas);
  // Truncation never overruns.
  char small[8];
  formatPowerLogCsv(8, s, small, sizeof small);
  TEST_ASSERT_EQUAL(7u, strlen(small));
}

void test_sleep_drain() {
  PowerEvent s = wakeEvent(10000, 500);
  s.type = static_cast<uint8_t>(PowerEventType::Sleep);
  PowerEvent w = wakeEvent(10000 + 1800, 498);  // 2 mAh in half an hour
  TEST_ASSERT_EQUAL_INT32(4000, sleepDrainMilliMahPerHour(s, w));
  PowerEvent noClock = w;
  noClock.epoch = 0;
  TEST_ASSERT_EQUAL_INT32(-1, sleepDrainMilliMahPerHour(s, noClock));
  PowerEvent noCharge = w;
  noCharge.batMah = 0;
  TEST_ASSERT_EQUAL_INT32(-1, sleepDrainMilliMahPerHour(s, noCharge));
  PowerEvent gained = w;
  gained.batMah = 520;  // charged meanwhile
  TEST_ASSERT_EQUAL_INT32(-1, sleepDrainMilliMahPerHour(s, gained));
  PowerEvent notSleep = s;
  notSleep.type = static_cast<uint8_t>(PowerEventType::Wake);
  TEST_ASSERT_EQUAL_INT32(-1, sleepDrainMilliMahPerHour(notSleep, w));
  PowerEvent same = w;
  same.batMah = 500;
  TEST_ASSERT_EQUAL_INT32(0, sleepDrainMilliMahPerHour(s, same));
  PowerEvent charging = w;
  charging.flags |= kPowerFlagCharging;
  TEST_ASSERT_EQUAL_INT32(-1, sleepDrainMilliMahPerHour(s, charging));
  PowerEvent mainsSleep = s;
  mainsSleep.flags |= kPowerFlagMains;
  TEST_ASSERT_EQUAL_INT32(-1, sleepDrainMilliMahPerHour(mainsSleep, w));
}

// --- Serial dump ------------------------------------------------------------------------

void test_dump_prints_csv_in_chunks() {
  Flash f;
  PowerLog log(f.nor);
  for (uint32_t i = 1; i <= 12; ++i) log.append(wakeEvent(i));
  g_lines.clear();
  PowerLogDump dump(log, capture);
  type(dump, "powerlog\r\n");
  TEST_ASSERT_TRUE(dump.busy());
  uint32_t passes = 0;
  while (dump.busy()) {
    dump.poll(4);
    ++passes;
  }
  TEST_ASSERT_TRUE(passes > 3);
  TEST_ASSERT_EQUAL(15, g_lines.size());
  TEST_ASSERT_EQUAL_STRING("# powerlog: 12 records", g_lines[0].c_str());
  TEST_ASSERT_EQUAL_STRING(powerLogCsvHeader(), g_lines[1].c_str());
  TEST_ASSERT_EQUAL(0u, g_lines[2].rfind("1,wake,1,", 0));
  TEST_ASSERT_EQUAL(0u, g_lines[13].rfind("12,wake,12,", 0));
  TEST_ASSERT_EQUAL_STRING("# powerlog end: 12 rows", g_lines[14].c_str());
}

void test_dump_clear_and_unknown_commands() {
  Flash f;
  PowerLog log(f.nor);
  log.append(wakeEvent(1));
  g_lines.clear();
  PowerLogDump dump(log, capture);
  type(dump, "hello\n");
  TEST_ASSERT_FALSE(dump.busy());
  TEST_ASSERT_EQUAL(1, g_lines.size());
  TEST_ASSERT_EQUAL_STRING("# commands: powerlog, powerlog clear", g_lines[0].c_str());
  type(dump, "\n\r\n");  // empty lines are ignored
  TEST_ASSERT_EQUAL(1, g_lines.size());
  type(dump, "  powerlog clear \n");
  TEST_ASSERT_EQUAL_STRING("# powerlog cleared", g_lines.back().c_str());
  TEST_ASSERT_EQUAL_UINT32(0, log.summary().count);
  // An overlong line is dropped as a whole, the next one works.
  std::string junk(100, 'x');
  type(dump, junk.c_str());
  type(dump, "powerlog\n");
  TEST_ASSERT_EQUAL_STRING("# commands: powerlog, powerlog clear", g_lines.back().c_str());
  type(dump, "powerlog\n");  // empty log: header and end at once
  TEST_ASSERT_FALSE(dump.busy());
  TEST_ASSERT_EQUAL_STRING("# powerlog end: 0 rows", g_lines.back().c_str());
  log.append(wakeEvent(2));
  type(dump, "powerlog\n");
  TEST_ASSERT_TRUE(dump.busy());
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_flash_map_power_log_region);
  RUN_TEST(test_empty_log);
  RUN_TEST(test_append_roundtrip_and_survives_reboot);
  RUN_TEST(test_ring_wraps_and_keeps_order);
  RUN_TEST(test_corrupt_record_is_skipped);
  RUN_TEST(test_torn_write_moves_on_to_erased_slot);
  RUN_TEST(test_torn_first_slot_of_sector);
  RUN_TEST(test_corrupt_first_slot_of_newest_sector);
  RUN_TEST(test_failures_are_counted_and_capped);
  RUN_TEST(test_unusable_flash_fails_cleanly);
  RUN_TEST(test_clear_empties_the_log);
  RUN_TEST(test_next_is_bounded_per_call);
  RUN_TEST(test_csv_wake_and_sleep_rows);
  RUN_TEST(test_sleep_drain);
  RUN_TEST(test_dump_prints_csv_in_chunks);
  RUN_TEST(test_dump_clear_and_unknown_commands);
  return UNITY_END();
}
