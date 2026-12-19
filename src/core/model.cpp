#include "core/model.h"

#include <string.h>

namespace pocket {

void copyString(char* dst, size_t dstSize, const char* src) {
  if (dst == nullptr || dstSize == 0) return;
  if (src == nullptr) {
    dst[0] = '\0';
    return;
  }
  size_t n = strnlen(src, dstSize - 1);
  // Truncating: do not split a UTF-8 sequence (src[n] is the first byte not
  // copied; a continuation byte there means the cut is inside a codepoint).
  while (n > 0 && src[n] != '\0' && (static_cast<unsigned char>(src[n]) & 0xC0) == 0x80) --n;
  memcpy(dst, src, n);
  dst[n] = '\0';
}

namespace {

struct StateName {
  PrintState state;
  const char* name;
};

constexpr StateName kStateNames[] = {
    {PrintState::Idle, "IDLE"},       {PrintState::Prepare, "PREPARE"},
    {PrintState::Slicing, "SLICING"}, {PrintState::Running, "RUNNING"},
    {PrintState::Pause, "PAUSE"},     {PrintState::Failed, "FAILED"},
    {PrintState::Finish, "FINISH"},
};

struct QueueStatusName {
  QueueStatus status;
  const char* name;
};

constexpr QueueStatusName kQueueStatusNames[] = {
    {QueueStatus::Pending, "pending"},     {QueueStatus::Printing, "printing"},
    {QueueStatus::Completed, "completed"}, {QueueStatus::Cancelled, "cancelled"},
    {QueueStatus::Failed, "failed"},
};

// Parses up to 16 hex digits (optional "0x" prefix). Returns false on empty
// input, non-hex characters or overflow.
bool parseHex64(const char* s, uint64_t& out) {
  if (s == nullptr) return false;
  if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
  if (*s == '\0') return false;
  uint64_t v = 0;
  int digits = 0;
  for (; *s != '\0'; ++s) {
    char c = *s;
    uint8_t d;
    if (c >= '0' && c <= '9') {
      d = static_cast<uint8_t>(c - '0');
    } else if (c >= 'a' && c <= 'f') {
      d = static_cast<uint8_t>(c - 'a' + 10);
    } else if (c >= 'A' && c <= 'F') {
      d = static_cast<uint8_t>(c - 'A' + 10);
    } else {
      return false;
    }
    if (++digits > 16) return false;
    v = (v << 4) | d;
  }
  out = v;
  return true;
}

}  // namespace

PrintState parsePrintState(const char* s) {
  if (s == nullptr) return PrintState::Unknown;
  for (const auto& e : kStateNames) {
    if (strcmp(s, e.name) == 0) return e.state;
  }
  return PrintState::Unknown;
}

const char* printStateName(PrintState s) {
  for (const auto& e : kStateNames) {
    if (e.state == s) return e.name;
  }
  return "UNKNOWN";
}

bool isPrintActive(PrintState s) {
  return s == PrintState::Prepare || s == PrintState::Slicing ||
         s == PrintState::Running || s == PrintState::Pause;
}

uint64_t hmsKey(const HmsError& e) {
  uint64_t v = 0;
  if (parseHex64(e.fullCode, v) && v != 0) return v;
  if (parseHex64(e.code, v)) return v;
  return 0;
}

QueueStatus parseQueueStatus(const char* s) {
  if (s == nullptr) return QueueStatus::Unknown;
  for (const auto& e : kQueueStatusNames) {
    if (strcmp(s, e.name) == 0) return e.status;
  }
  return QueueStatus::Unknown;
}

int16_t amsGlobalTray(const AmsUnit& unit, uint8_t slot) {
  if (unit.id >= 128) return unit.id;
  return static_cast<int16_t>(unit.id * 4 + slot);
}

PrintResult parsePrintResult(const char* s) {
  if (s == nullptr) return PrintResult::Unknown;
  if (strcmp(s, "completed") == 0) return PrintResult::Completed;
  if (strcmp(s, "failed") == 0) return PrintResult::Failed;
  if (strcmp(s, "cancelled") == 0 || strcmp(s, "aborted") == 0) return PrintResult::Cancelled;
  return PrintResult::Unknown;
}

}  // namespace pocket
