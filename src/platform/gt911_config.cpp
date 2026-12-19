#include "platform/gt911_config.h"

namespace pocket {

namespace {

constexpr size_t kChecksum = kGt911ConfigBlock - 2;
constexpr size_t kFresh = kGt911ConfigBlock - 1;

}  // namespace

uint8_t gt911ConfigChecksum(const uint8_t* block) {
  uint8_t sum = 0;
  for (size_t i = 0; i < kChecksum; ++i) sum = static_cast<uint8_t>(sum + block[i]);
  return static_cast<uint8_t>(~sum + 1u);
}

bool gt911ConfigValid(const uint8_t* block) {
  return block[0] != 0 && gt911ConfigChecksum(block) == block[kChecksum];
}

bool gt911SetIntTrigger(uint8_t* block, uint8_t trigger) {
  if (!gt911ConfigValid(block)) return false;
  const uint8_t old = block[kGt911ModuleSwitch1];
  const uint8_t want = static_cast<uint8_t>((old & ~0x03u) | (trigger & 0x03u));
  if (want == old) return false;
  block[kGt911ModuleSwitch1] = want;
  block[kChecksum] = gt911ConfigChecksum(block);
  block[kFresh] = 1;
  return true;
}

}  // namespace pocket
