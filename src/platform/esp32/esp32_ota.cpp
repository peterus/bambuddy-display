// ESP32: activating a staged firmware image (docs/cyd.md, "Firmware
// update") and the optional ECDSA signature check.
//
// OtaUpdater downloads the image straight into the inactive app slot (the
// staging INorFlash is Esp32PartitionFlash(FlashRegion::OtaStage)). Nothing
// has to be copied afterwards: the IDF's otadata selects the slot the
// bootloader starts. Power-loss behaviour is therefore simple: until
// esp_ota_set_boot_partition() has written otadata, the old firmware stays
// the boot slot; that call validates the new image (header, segments,
// checksum and the appended SHA-256) before switching.

#include <Arduino.h>
#include <esp_image_format.h>
#include <esp_ota_ops.h>
#include <esp_partition.h>
#include <string.h>

#include "core/sha256.h"
#include "platform/esp32/esp32_board.h"

#include "mbedtls/pk.h"

namespace pocket {
namespace esp32 {

namespace {

/// SHA-256 of the first `size` bytes of `p`, read back from flash.
bool partitionHash(const esp_partition_t* p, uint32_t size, uint8_t out[kSha256Len]) {
  Sha256 hash;
  uint8_t buf[1024];
  for (uint32_t off = 0; off < size; off += sizeof buf) {
    const uint32_t n = size - off < sizeof buf ? size - off : static_cast<uint32_t>(sizeof buf);
    if (esp_partition_read(p, off, buf, n) != ESP_OK) return false;
    hash.update(buf, n);
    if (off % 65536 == 0) feedWatchdog();
  }
  hash.finish(out);
  return true;
}

}  // namespace

OtaError Esp32OtaInstaller::install(const OtaManifest& m) {
  const esp_partition_t* slot = esp_ota_get_next_update_partition(nullptr);
  if (slot == nullptr) return OtaError::InstallFailed;
  if (m.size < kOtaMinImageSize || m.size > kMaxImageSize || m.size > slot->size) {
    return OtaError::TooLarge;
  }
  feedWatchdog();

  // The staged bytes as the bootloader will read them. Deliberately repeats
  // OtaUpdater's read-back check: the IOtaInstaller contract is that the
  // installer re-verifies the image itself right before it commits (as the
  // Wio's does through its own read path); ~1 MB costs well under a second.
  uint8_t digest[kSha256Len];
  if (!partitionHash(slot, m.size, digest)) return OtaError::FlashError;
  if (!digestEqual(digest, m.sha256)) return OtaError::HashMismatch;

  // An image for this chip (a Wio image or another chip's build is refused
  // here, before the IDF's full check).
  esp_image_header_t header;
  if (esp_partition_read(slot, 0, &header, sizeof header) != ESP_OK) return OtaError::FlashError;
  if (header.magic != ESP_IMAGE_HEADER_MAGIC || header.chip_id != CONFIG_IDF_FIRMWARE_CHIP_ID) {
    return OtaError::NotBootable;
  }

  feedWatchdog();
  const esp_err_t rc = esp_ota_set_boot_partition(slot);
  feedWatchdog();
  if (rc == ESP_ERR_OTA_VALIDATE_FAILED) return OtaError::NotBootable;
  if (rc != ESP_OK) return OtaError::InstallFailed;
  delay(100);  // let the serial log drain
  esp_restart();
  return OtaError::InstallFailed;  // not reached
}

bool Esp32SignatureVerifier::verify(const uint8_t* message, size_t length, const uint8_t* sig,
                                    size_t sigLength) {
  if (pem_ == nullptr || *pem_ == '\0' || sig == nullptr || sigLength == 0) return false;
  uint8_t hash[kSha256Len];
  sha256(message, length, hash);
  mbedtls_pk_context pk;
  mbedtls_pk_init(&pk);
  bool ok = false;
  // The PEM parser needs the terminating NUL in the length.
  if (mbedtls_pk_parse_public_key(&pk, reinterpret_cast<const unsigned char*>(pem_),
                                  strlen(pem_) + 1) == 0 &&
      mbedtls_pk_get_type(&pk) == MBEDTLS_PK_ECKEY &&
      mbedtls_pk_ec(pk)->grp.id == MBEDTLS_ECP_DP_SECP256R1) {
    ok = mbedtls_pk_verify(&pk, MBEDTLS_MD_SHA256, hash, sizeof hash, sig, sigLength) == 0;
  }
  mbedtls_pk_free(&pk);
  return ok;
}

}  // namespace esp32
}  // namespace pocket
