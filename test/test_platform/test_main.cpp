// Unit tests for the hardware-independent platform helpers: persisted
// records, beep patterns and SNTP packets.

#include <string.h>
#include <unity.h>

#include "platform/persist.h"
#include "platform/sntp.h"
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

void test_tone_patterns_nonempty() {
  TEST_ASSERT_TRUE(patternDurationMs(BeepPattern::Short) > 0);
  TEST_ASSERT_TRUE(patternDurationMs(BeepPattern::Done) > patternDurationMs(BeepPattern::Short));
  TEST_ASSERT_TRUE(patternDurationMs(BeepPattern::Problem) < 1000);
}

// --- SNTP -----------------------------------------------------------------------

namespace {

void makeReply(uint8_t (&p)[kNtpPacketSize], uint64_t nonce, uint64_t tx) {
  memset(p, 0, sizeof p);
  p[0] = (0 << 6) | (4 << 3) | 4;
  p[1] = 2;
  for (int i = 0; i < 8; ++i) {
    p[24 + i] = static_cast<uint8_t>(nonce >> (56 - 8 * i));
    p[40 + i] = static_cast<uint8_t>(tx >> (56 - 8 * i));
  }
}

constexpr int64_t kEpoch = 1797292800;  // 2026-12-15T00:00:00Z
constexpr uint64_t kNtpSecs = static_cast<uint64_t>(kEpoch + 2208988800LL);

}  // namespace

void test_ntp_request() {
  uint8_t p[kNtpPacketSize];
  buildNtpRequest(p, 0x0102030405060708ull);
  TEST_ASSERT_EQUAL_HEX8(0x23, p[0]);
  TEST_ASSERT_EQUAL_HEX8(0x01, p[40]);
  TEST_ASSERT_EQUAL_HEX8(0x08, p[47]);
  TEST_ASSERT_EQUAL_HEX8(0x00, p[1]);
}

void test_ntp_reply_ok_and_rounding() {
  uint8_t p[kNtpPacketSize];
  makeReply(p, 42, kNtpSecs << 32);
  int64_t e = 0;
  TEST_ASSERT_TRUE(parseNtpReply(p, sizeof p, 42, e));
  TEST_ASSERT_EQUAL_INT64(kEpoch, e);
  makeReply(p, 42, (kNtpSecs << 32) | 0x80000000u);
  TEST_ASSERT_TRUE(parseNtpReply(p, sizeof p, 42, e));
  TEST_ASSERT_EQUAL_INT64(kEpoch + 1, e);
}

void test_ntp_reply_era1() {
  uint8_t p[kNtpPacketSize];
  // 2040-01-01T00:00:00Z = 2208988800 unix -> NTP 4417977600 (era 1).
  const uint64_t ntp = 4417977600ull - 0x100000000ull;
  makeReply(p, 1, ntp << 32);
  int64_t e = 0;
  TEST_ASSERT_TRUE(parseNtpReply(p, sizeof p, 1, e));
  TEST_ASSERT_EQUAL_INT64(2208988800LL, e);
}

void test_ntp_reply_rejected() {
  uint8_t p[kNtpPacketSize];
  int64_t e = 0;
  makeReply(p, 42, kNtpSecs << 32);
  TEST_ASSERT_FALSE(parseNtpReply(p, sizeof p - 1, 42, e));
  TEST_ASSERT_FALSE(parseNtpReply(p, sizeof p, 43, e));  // nonce mismatch
  p[1] = 0;                                              // kiss-o'-death
  TEST_ASSERT_FALSE(parseNtpReply(p, sizeof p, 42, e));
  makeReply(p, 42, kNtpSecs << 32);
  p[0] = (3 << 6) | (4 << 3) | 4;  // alarm: clock not synchronised
  TEST_ASSERT_FALSE(parseNtpReply(p, sizeof p, 42, e));
  makeReply(p, 42, kNtpSecs << 32);
  p[0] = (4 << 3) | 3;  // not a server reply
  TEST_ASSERT_FALSE(parseNtpReply(p, sizeof p, 42, e));
  makeReply(p, 42, static_cast<uint64_t>(3600 + 2208988800LL) << 32);  // 1970
  TEST_ASSERT_FALSE(parseNtpReply(p, sizeof p, 42, e));
  TEST_ASSERT_FALSE(parseNtpReply(nullptr, 48, 42, e));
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
  RUN_TEST(test_tone_patterns_nonempty);
  RUN_TEST(test_ntp_request);
  RUN_TEST(test_ntp_reply_ok_and_rounding);
  RUN_TEST(test_ntp_reply_era1);
  RUN_TEST(test_ntp_reply_rejected);
  return UNITY_END();
}
