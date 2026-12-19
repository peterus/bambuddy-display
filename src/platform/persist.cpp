#include "platform/persist.h"

namespace pocket {

uint32_t crc32(const void* data, size_t length, uint32_t crc) {
  const uint8_t* p = static_cast<const uint8_t*>(data);
  crc = ~crc;
  for (size_t i = 0; i < length; ++i) {
    crc ^= p[i];
    for (int k = 0; k < 8; ++k) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
  }
  return ~crc;
}

const char* loadResultName(LoadResult r) {
  switch (r) {
    case LoadResult::Ok:
      return "Ok";
    case LoadResult::Empty:
      return "Empty";
    case LoadResult::BadVersion:
      return "BadVersion";
    case LoadResult::BadSize:
      return "BadSize";
    case LoadResult::BadCrc:
      return "BadCrc";
    case LoadResult::StoreError:
      return "StoreError";
  }
  return "?";
}

bool saveRecordBytes(IStateStore& store, uint16_t version, const void* payload, size_t size) {
  if (size > store.capacity() || store.capacity() - size < sizeof(RecordHeader)) return false;
  RecordHeader h;
  h.magic = kRecordMagic;
  h.version = version;
  h.size = static_cast<uint32_t>(size);
  h.crc = crc32(payload, size);
  // Invalidate first, then payload, then the real header: a torn save can
  // never pair a new header with an old payload or vice versa.
  RecordHeader blank;
  if (!store.write(0, &blank, sizeof blank)) return false;
  if (!store.write(sizeof(RecordHeader), payload, size)) return false;
  return store.write(0, &h, sizeof h);
}

LoadResult loadRecordBytes(IStateStore& store, uint16_t version, void* payload, size_t size) {
  RecordHeader h;
  if (!store.read(0, &h, sizeof h)) return LoadResult::StoreError;
  if (h.magic != kRecordMagic) return LoadResult::Empty;
  if (h.version != version) return LoadResult::BadVersion;
  if (h.size != size) return LoadResult::BadSize;
  if (!store.read(sizeof(RecordHeader), payload, size)) return LoadResult::StoreError;
  if (crc32(payload, size) != h.crc) return LoadResult::BadCrc;
  return LoadResult::Ok;
}

bool eraseRecord(IStateStore& store) {
  RecordHeader blank;
  return store.write(0, &blank, sizeof blank);
}

}  // namespace pocket
