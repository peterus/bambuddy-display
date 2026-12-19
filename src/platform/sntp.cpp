#include "platform/sntp.h"

#include <string.h>

namespace pocket {

namespace {

constexpr int64_t kNtpToUnix = 2208988800LL;  // 1900-01-01 -> 1970-01-01

uint64_t readBe64(const uint8_t* p) {
  uint64_t v = 0;
  for (int i = 0; i < 8; ++i) v = (v << 8) | p[i];
  return v;
}

void writeBe64(uint8_t* p, uint64_t v) {
  for (int i = 7; i >= 0; --i) {
    p[i] = static_cast<uint8_t>(v & 0xFF);
    v >>= 8;
  }
}

}  // namespace

void buildNtpRequest(uint8_t (&packet)[kNtpPacketSize], uint64_t nonce) {
  memset(packet, 0, sizeof packet);
  packet[0] = (0 << 6) | (4 << 3) | 3;  // LI 0, version 4, client
  writeBe64(packet + 40, nonce);
}

bool parseNtpReply(const uint8_t* packet, size_t length, uint64_t nonce, int64_t& epochOut) {
  if (packet == nullptr || length < kNtpPacketSize) return false;
  const uint8_t li = packet[0] >> 6;
  const uint8_t mode = packet[0] & 0x07;
  const uint8_t stratum = packet[1];
  if (mode != 4 || li == 3 || stratum == 0 || stratum > 15) return false;
  if (readBe64(packet + 24) != nonce) return false;  // not an answer to our request

  const uint64_t tx = readBe64(packet + 40);
  uint32_t secs = static_cast<uint32_t>(tx >> 32);
  const uint32_t frac = static_cast<uint32_t>(tx & 0xFFFFFFFFu);
  if (secs == 0 && frac == 0) return false;
  // Era handling (RFC 4330 §3): values with the top bit clear are in era 1
  // (from 2036-02-07 on).
  int64_t ntp = secs;
  if ((secs & 0x80000000u) == 0) ntp += 0x100000000LL;
  int64_t epoch = ntp - kNtpToUnix;
  if (frac >= 0x80000000u) ++epoch;
  if (epoch < kMinPlausibleEpoch) return false;
  epochOut = epoch;
  return true;
}

}  // namespace pocket
