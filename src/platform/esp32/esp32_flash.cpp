// ESP32: INorFlash over raw flash partitions (esp_partition_*). The IDF
// erases in 4 KB sectors and writes like NOR flash (bits only 1 -> 0), the
// semantics platform/flash_log.h and platform/power_log.h expect.

#include <Arduino.h>
#include <esp_ota_ops.h>
#include <esp_partition.h>

#include "platform/esp32/esp32_board.h"

namespace pocket {
namespace esp32 {

namespace {

/// Labels and subtypes of partitions_esp32_4MB.csv (custom data subtypes).
constexpr const char* kSettingsLabel = "pocket_cfg";
constexpr const char* kPowerLogLabel = "pocket_log";

}  // namespace

const esp_partition_t* Esp32PartitionFlash::partition() {
  if (looked_) return part_;
  looked_ = true;
  switch (region_) {
    case FlashRegion::Settings:
      part_ = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY,
                                       kSettingsLabel);
      break;
    case FlashRegion::PowerLog:
      part_ = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY,
                                       kPowerLogLabel);
      break;
    case FlashRegion::OtaStage:
      // The slot the running firmware is not in (nullptr without OTA slots).
      part_ = esp_ota_get_next_update_partition(nullptr);
      break;
  }
  // Whole sectors only (the logs work in sectors).
  if (part_ != nullptr && (part_->size == 0 || part_->size % kSectorSize != 0)) part_ = nullptr;
  return part_;
}

bool Esp32PartitionFlash::inRegion(const esp_partition_t* p, uint32_t addr, size_t size) const {
  return addr <= p->size && size <= p->size - addr;
}

uint32_t Esp32PartitionFlash::size() {
  const esp_partition_t* p = partition();
  return p != nullptr ? p->size : 0;
}

bool Esp32PartitionFlash::read(uint32_t addr, void* dst, size_t size) {
  const esp_partition_t* p = partition();
  if (p == nullptr || !inRegion(p, addr, size)) return false;
  if (size == 0) return true;
  return esp_partition_read(p, addr, dst, size) == ESP_OK;
}

bool Esp32PartitionFlash::program(uint32_t addr, const void* src, size_t size) {
  const esp_partition_t* p = partition();
  if (p == nullptr || !inRegion(p, addr, size)) return false;
  if (size == 0) return true;
  feedWatchdog();
  const esp_err_t rc = esp_partition_write(p, addr, src, size);
  feedWatchdog();
  return rc == ESP_OK;
}

bool Esp32PartitionFlash::eraseSector(uint32_t addr) {
  const esp_partition_t* p = partition();
  if (p == nullptr || addr % kSectorSize != 0 || !inRegion(p, addr, kSectorSize)) return false;
  // Staging overwrites the slot a still unconfirmed OTA image would roll
  // back to; an update started from the running firmware proves it works.
  if (region_ == FlashRegion::OtaStage) confirmFirmware(kFirmwareConfirmMs);
  feedWatchdog();
  const esp_err_t rc = esp_partition_erase_range(p, addr, kSectorSize);
  feedWatchdog();
  return rc == ESP_OK;
}

}  // namespace esp32
}  // namespace pocket
