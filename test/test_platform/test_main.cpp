// Unit tests for the hardware-independent platform helpers: persisted
// records and beep patterns.

#include <string.h>
#include <unity.h>

#include "platform/persist.h"
#include "platform/tone.h"

using namespace pocket;

void setUp() {}
void tearDown() {}

namespace {

struct Payload {
  uint32_t a = 0;
  char text[16] = {};
  int64_t b = 0;
};

}  // namespace

void test_crc32_known_vector() {
  TEST_ASSERT_EQUAL_HEX32(0xCBF43926u, crc32("123456789", 9));
  TEST_ASSERT_EQUAL_HEX32(0xCBF43926u, crc32("6789", 4, crc32("12345", 5)));
}

void test_record_roundtrip() {
  uint8_t block[128] = {};
  MemoryStateStore store(block, sizeof block);
  Payload p;
  p.a = 7;
  strcpy(p.text, "hello");
  p.b = -5;
  TEST_ASSERT_TRUE(saveRecord(store, 3, p));
  Payload q;
  TEST_ASSERT_EQUAL(LoadResult::Ok, loadRecord(store, 3, q));
  TEST_ASSERT_EQUAL_UINT32(7, q.a);
  TEST_ASSERT_EQUAL_STRING("hello", q.text);
  TEST_ASSERT_EQUAL_INT64(-5, q.b);
}

void test_record_rejects_garbage_and_resets_value() {
  uint8_t block[128];
  memset(block, 0xA5, sizeof block);  // RAM contents after power-on
  MemoryStateStore store(block, sizeof block);
  Payload q;
  q.a = 99;
  TEST_ASSERT_EQUAL(LoadResult::Empty, loadRecord(store, 1, q));
  TEST_ASSERT_EQUAL_UINT32(0, q.a);
}

void test_record_rejects_version_size_crc() {
  uint8_t block[128] = {};
  MemoryStateStore store(block, sizeof block);
  Payload p;
  p.a = 1;
  TEST_ASSERT_TRUE(saveRecord(store, 2, p));
  Payload q;
  TEST_ASSERT_EQUAL(LoadResult::BadVersion, loadRecord(store, 3, q));
  uint64_t other = 0;
  TEST_ASSERT_EQUAL(LoadResult::BadSize, loadRecord(store, 2, other));
  block[sizeof(RecordHeader) + 1] ^= 0x01;  // flip one payload bit
  TEST_ASSERT_EQUAL(LoadResult::BadCrc, loadRecord(store, 2, q));
  TEST_ASSERT_EQUAL_UINT32(0, q.a);
}

void test_record_too_large_for_store() {
  uint8_t block[sizeof(RecordHeader) + 4] = {};
  MemoryStateStore store(block, sizeof block);
  Payload p;
  TEST_ASSERT_FALSE(saveRecord(store, 1, p));
  uint32_t small = 5;
  TEST_ASSERT_TRUE(saveRecord(store, 1, small));
}

void test_record_erase() {
  uint8_t block[128] = {};
  MemoryStateStore store(block, sizeof block);
  Payload p;
  TEST_ASSERT_TRUE(saveRecord(store, 1, p));
  TEST_ASSERT_TRUE(eraseRecord(store));
  TEST_ASSERT_EQUAL(LoadResult::Empty, loadRecord(store, 1, p));
}

void test_memory_store_bounds() {
  uint8_t block[16] = {};
  MemoryStateStore store(block, sizeof block);
  uint8_t buf[8];
  TEST_ASSERT_TRUE(store.read(8, buf, 8));
  TEST_ASSERT_FALSE(store.read(9, buf, 8));
  TEST_ASSERT_FALSE(store.write(17, buf, 0));
  TEST_ASSERT_FALSE(store.write(SIZE_MAX, buf, 2));
}

// --- Tone patterns --------------------------------------------------------------

void test_tone_sequence_problem() {
  ToneSequencer s;
  TEST_ASSERT_FALSE(s.active());
  s.start(BeepPattern::Problem, 1000);
  TEST_ASSERT_TRUE(s.active());
  TEST_ASSERT_EQUAL_UINT16(2700, s.update(1000));
  TEST_ASSERT_EQUAL_UINT16(2700, s.update(1149));
  TEST_ASSERT_EQUAL_UINT16(0, s.update(1150));
  TEST_ASSERT_EQUAL_UINT16(2700, s.update(1250));
  const uint32_t end = 1000 + patternDurationMs(BeepPattern::Problem);
  TEST_ASSERT_EQUAL_UINT16(2700, s.update(end - 1));
  TEST_ASSERT_EQUAL_UINT16(0, s.update(end));
  TEST_ASSERT_FALSE(s.active());
}

void test_tone_skips_elapsed_steps() {
  ToneSequencer s;
  s.start(BeepPattern::Done, 0);
  // Late update jumps straight to the step that is current now.
  TEST_ASSERT_EQUAL_UINT16(3000, s.update(150 + 60 + 150 + 60 + 10));
}

void test_tone_ms_to_step_end() {
  ToneSequencer s;
  TEST_ASSERT_EQUAL_UINT32(0, s.msToStepEnd(0));  // inactive
  s.start(BeepPattern::Done, 1000);
  TEST_ASSERT_EQUAL_UINT16(1800, s.update(1000));
  TEST_ASSERT_EQUAL_UINT32(150, s.msToStepEnd(1000));
  TEST_ASSERT_EQUAL_UINT32(1, s.msToStepEnd(1149));
  // The step boundary is the pattern's, not the time of the late update.
  TEST_ASSERT_EQUAL_UINT16(0, s.update(1170));
  TEST_ASSERT_EQUAL_UINT32(40, s.msToStepEnd(1170));
  TEST_ASSERT_EQUAL_UINT16(3000, s.update(1000 + 150 + 60 + 150 + 60));
  TEST_ASSERT_EQUAL_UINT32(250, s.msToStepEnd(1000 + 150 + 60 + 150 + 60));
  TEST_ASSERT_EQUAL_UINT16(0, s.update(1000 + patternDurationMs(BeepPattern::Done)));
  TEST_ASSERT_FALSE(s.active());
  TEST_ASSERT_EQUAL_UINT32(0, s.msToStepEnd(1000 + patternDurationMs(BeepPattern::Done)));
}

void test_tone_patterns_nonempty() {
  TEST_ASSERT_TRUE(patternDurationMs(BeepPattern::Short) > 0);
  TEST_ASSERT_TRUE(patternDurationMs(BeepPattern::Done) > patternDurationMs(BeepPattern::Short));
  TEST_ASSERT_TRUE(patternDurationMs(BeepPattern::Problem) < 1000);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_crc32_known_vector);
  RUN_TEST(test_record_roundtrip);
  RUN_TEST(test_record_rejects_garbage_and_resets_value);
  RUN_TEST(test_record_rejects_version_size_crc);
  RUN_TEST(test_record_too_large_for_store);
  RUN_TEST(test_record_erase);
  RUN_TEST(test_memory_store_bounds);
  RUN_TEST(test_tone_sequence_problem);
  RUN_TEST(test_tone_skips_elapsed_steps);
  RUN_TEST(test_tone_ms_to_step_end);
  RUN_TEST(test_tone_patterns_nonempty);
  return UNITY_END();
}
