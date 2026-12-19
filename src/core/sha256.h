#pragma once
// SHA-256 (FIPS 180-4), streaming. Small and dependency free so the OTA code
// (net/ota_updater.h) hashes the same way on the host and on the device.

#include <stddef.h>
#include <stdint.h>

namespace pocket {

constexpr size_t kSha256Len = 32;

class Sha256 {
 public:
  Sha256() { reset(); }
  void reset();
  void update(const void* data, size_t length);
  /// Writes the digest; the object must be reset() before reuse.
  void finish(uint8_t out[kSha256Len]);

 private:
  void block(const uint8_t* p);

  uint32_t h_[8];
  uint8_t buf_[64];
  size_t used_ = 0;
  uint64_t bytes_ = 0;
};

/// One-shot helper.
void sha256(const void* data, size_t length, uint8_t out[kSha256Len]);

/// Constant-time comparison of two digests.
bool digestEqual(const uint8_t a[kSha256Len], const uint8_t b[kSha256Len]);

}  // namespace pocket
