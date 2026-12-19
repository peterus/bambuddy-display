#pragma once
// Firmware update over Wi-Fi: manifest check, download into the QSPI
// staging region, verification and hand-over to the installer
// (docs/ota.md).
//
// Hardware independent: HTTP over ITcpConnection (net/bambuddy_http_client.h),
// the staging region as INorFlash, the signature check and the final copy
// into the MCU flash behind small interfaces (the Wio implementations are in
// src/platform/wio/wio_ota.cpp; host tests use fakes).
//
//   check()     GET manifest (plain HTTP, no API key, body cap
//               kOtaManifestCap), parse + validate; with a signature
//               verifier the manifest must carry a valid `sig`.
//   download()  re-checks the signature, then GET image → staging region,
//               sector by sector (erase, program, hash); Content-Length is
//               required and must equal the manifest's size; then the SHA-256 of the received bytes and of the
//               staged copy read back must match the manifest.
//   install()   only after a successful download() of the same manifest;
//               the installer re-verifies through its own read path and
//               copies (on the device it does not return on success).

#include <stddef.h>
#include <stdint.h>

#include "config.h"
#include "net/bambuddy_http_client.h"
#include "net/ota_manifest.h"
#include "platform/flash_map.h"
#include "platform/platform.h"

namespace pocket {

enum class OtaError : uint8_t {
  None = 0,
  NotConfigured,  ///< no manifest URL in the build
  WifiDown,
  Unreachable,    ///< connect / send / head failed or the deadline expired
  HttpStatus,     ///< non-2xx (see lastHttpStatus())
  BadManifest,    ///< unparsable or invalid manifest / image URL
  BadSignature,   ///< signature required but missing or wrong
  TooLarge,       ///< image larger than the staging / app region
  SizeMismatch,   ///< Content-Length or the received bytes != manifest size
  HashMismatch,   ///< SHA-256 of the received image != manifest
  FlashError,     ///< staging flash failed (erase / program / read-back)
  NotStaged,      ///< install() without a matching download()
  NotBootable,    ///< the image's vector table is implausible
  LowBattery,     ///< refused: battery below kOtaMinBatteryPercent
  InstallFailed,  ///< the installer gave up (device stays / ends in bootloader)
};

const char* otaErrorName(OtaError e);

/// Where the update flow of the settings menu stands (shown by the view).
enum class OtaPhase : uint8_t {
  Idle = 0,     ///< nothing started in this wake
  Checking,     ///< manifest request running
  UpToDate,     ///< manifest fine, not newer (`version` = its version)
  Available,    ///< newer version `version` (`size` bytes); PRESS installs
  Downloading,  ///< `percent` of the image staged
  Installing,   ///< verified; copying into the MCU flash, then reset
  Failed,       ///< `error` (+ `httpStatus` for HttpStatus)
};

const char* otaPhaseName(OtaPhase p);

struct OtaStatus {
  OtaPhase phase = OtaPhase::Idle;
  OtaError error = OtaError::None;
  int16_t httpStatus = 0;
  char version[kOtaVersionLen] = {};  ///< version of the manifest
  uint32_t size = 0;                  ///< image bytes
  uint8_t percent = 0;                ///< Downloading: 0..100
  /// Newer version found by the daily check on external power ("" = none).
  char announced[kOtaVersionLen] = {};
};

/// Progress callback of download() (bytes done of total).
class IOtaProgress {
 public:
  virtual ~IOtaProgress() = default;
  virtual void onProgress(uint32_t done, uint32_t total) = 0;
};

/// Verifies `sig` over `message` with the compiled-in public key.
class ISignatureVerifier {
 public:
  virtual ~ISignatureVerifier() = default;
  virtual bool verify(const uint8_t* message, size_t length, const uint8_t* sig,
                      size_t sigLength) = 0;
};

/// Copies the staged image into the MCU flash and resets. Returns only on
/// failure (host fakes may return None to simulate success).
class IOtaInstaller {
 public:
  virtual ~IOtaInstaller() = default;
  virtual OtaError install(const OtaManifest& m) = 0;
};

/// What the app needs (fakes in the app tests).
class IOtaService {
 public:
  virtual ~IOtaService() = default;
  virtual bool configured() = 0;
  virtual OtaError check(OtaManifest& out) = 0;
  virtual OtaError download(const OtaManifest& m, IOtaProgress* progress) = 0;
  virtual OtaError install(const OtaManifest& m) = 0;
  /// HTTP status of the last request that ended in HttpStatus.
  virtual int16_t lastHttpStatus() { return 0; }
};

/// True if `m` is strictly newer than `current` (an unparsable current
/// version counts as 0.0.0).
bool otaIsNewer(const OtaManifest& m, const char* current);

constexpr size_t kOtaManifestCap = 1024;

struct OtaConfig {
  uint32_t requestTimeoutMs = config::kHttpTimeoutMs;
  uint32_t downloadTimeoutMs = config::kOtaDownloadTimeoutMs;
  /// Largest image (and minimum staging size).
  uint32_t maxImageSize = flash_map::kMaxImageSize;
  /// Accept manifests without a signature check when no verifier is given
  /// (SHA-256 only: integrity, not authenticity). Off by default: without
  /// a verifier and without this opt-in the updater is not configured.
  bool allowUnsigned = false;
};

class OtaUpdater : public IOtaService {
 public:
  /// `manifestUrl` (nullptr / "" = not configured) is not copied.
  /// `verifier` nullptr: not configured, unless OtaConfig::allowUnsigned
  /// (then SHA-256 only).
  /// `installer` nullptr: install() fails with InstallFailed.
  OtaUpdater(ITcpConnection& tcp, INorFlash& stage, const char* manifestUrl,
             ISignatureVerifier* verifier, IOtaInstaller* installer,
             const OtaConfig& cfg = OtaConfig{});

  bool configured() override;
  OtaError check(OtaManifest& out) override;
  OtaError download(const OtaManifest& m, IOtaProgress* progress) override;
  OtaError install(const OtaManifest& m) override;
  int16_t lastHttpStatus() override { return httpStatus_; }

  /// Size of the staging buffer = largest supported sector.
  static constexpr size_t kBufferSize = 4096;

 private:
  /// Sends a plain GET and reads the head; on Ok the body follows on tcp_.
  OtaError open(const HttpTarget& target, uint32_t timeoutMs, const char* accept, HttpHead& head);
  OtaError stage(const OtaManifest& m, IOtaProgress* progress);
  bool stagedHashMatches(const OtaManifest& m);
  /// True without a verifier (allowUnsigned), else the signature is valid.
  bool signatureOk(const OtaManifest& m);

  ITcpConnection& tcp_;
  INorFlash& stage_;
  const char* manifestUrl_;
  ISignatureVerifier* verifier_;
  IOtaInstaller* installer_;
  OtaConfig cfg_;
  int16_t httpStatus_ = 0;
  bool staged_ = false;
  uint8_t stagedHash_[kSha256Len] = {};
  uint32_t stagedSize_ = 0;
  uint8_t buf_[kBufferSize];
};

}  // namespace pocket
