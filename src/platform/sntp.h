#pragma once
// SNTP (RFC 4330) packet helpers, hardware independent. The Wio layer sends
// the 48-byte request over UDP port 123 and hands the reply to parseNtpReply.

#include <stddef.h>
#include <stdint.h>

namespace pocket {

constexpr size_t kNtpPacketSize = 48;
/// Replies before this instant are rejected as bogus (2026-01-01T00:00:00Z).
constexpr int64_t kMinPlausibleEpoch = 1767225600;

/// Client request (LI 0, VN 4, mode 3). `nonce` goes into the transmit
/// timestamp and must come back as the reply's originate timestamp.
void buildNtpRequest(uint8_t (&packet)[kNtpPacketSize], uint64_t nonce);

/// Validates a server reply (length, mode 4, stratum 1..15, not "alarm",
/// originate == nonce) and extracts the transmit time as UTC epoch seconds
/// (rounded to the nearest second, NTP era 0/1 handled).
bool parseNtpReply(const uint8_t* packet, size_t length, uint64_t nonce, int64_t& epochOut);

}  // namespace pocket
