#pragma once
// Integrity-checked records on top of an IStateStore.
//
// Layout: [RecordHeader][payload]. The payload is written first and the
// header (with the CRC-32 of the payload) last, so a reset in the middle of a
// save leaves a record that fails validation instead of a half-new one.
// loadRecord() accepts a record only if magic, version, payload size and CRC
// all match; otherwise the caller falls back to a default-constructed value
// (as core/alerts.h requires for AlertState / AlertLog).

#include <new>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <type_traits>

#include "platform/platform.h"

namespace pocket {

/// CRC-32 (IEEE 802.3, reflected, as zlib). Pass the previous result to
/// continue a running CRC.
uint32_t crc32(const void* data, size_t length, uint32_t crc = 0);

struct RecordHeader {
  uint32_t magic = 0;
  uint16_t version = 0;
  uint16_t reserved = 0;
  uint32_t size = 0;
  uint32_t crc = 0;
};

constexpr uint32_t kRecordMagic = 0x504B5442;  // "BTKP"

enum class LoadResult : uint8_t { Ok = 0, Empty, BadVersion, BadSize, BadCrc, StoreError };

const char* loadResultName(LoadResult r);

/// Raw variants (used by the templates; exposed for tests).
bool saveRecordBytes(IStateStore& store, uint16_t version, const void* payload, size_t size);
LoadResult loadRecordBytes(IStateStore& store, uint16_t version, void* payload, size_t size);
/// Invalidates the stored record (e.g. on a factory reset).
bool eraseRecord(IStateStore& store);

template <typename T>
bool saveRecord(IStateStore& store, uint16_t version, const T& value) {
  static_assert(std::is_trivially_copyable<T>::value, "persisted types must be trivially copyable");
  return saveRecordBytes(store, version, &value, sizeof(T));
}

/// On anything but Ok, `value` is reset to T{}.
template <typename T>
LoadResult loadRecord(IStateStore& store, uint16_t version, T& value) {
  static_assert(std::is_trivially_copyable<T>::value, "persisted types must be trivially copyable");
  LoadResult r = loadRecordBytes(store, version, &value, sizeof(T));
  // In place (T is trivially copyable, so trivially destructible too): no
  // T-sized temporary on the stack, and GCC 14 (ESP32-S3 toolchain) hits an
  // internal compiler error on `value = T{}` for the persisted state.
  if (r != LoadResult::Ok) new (&value) T();
  return r;
}

/// IStateStore over a plain memory block (host tests; a device store wraps a
/// .noinit / backup-RAM block the same way).
class MemoryStateStore : public IStateStore {
 public:
  MemoryStateStore(void* block, size_t size) : block_(static_cast<uint8_t*>(block)), size_(size) {}
  size_t capacity() const override { return size_; }
  bool read(size_t offset, void* dst, size_t size) override {
    if (offset > size_ || size > size_ - offset) return false;
    memcpy(dst, block_ + offset, size);
    return true;
  }
  bool write(size_t offset, const void* src, size_t size) override {
    if (offset > size_ || size > size_ - offset) return false;
    memcpy(block_ + offset, src, size);
    return true;
  }

 private:
  uint8_t* block_;
  size_t size_;
};

}  // namespace pocket
