#include "net/ota_updater.h"

#include <string.h>

namespace pocket {

namespace {

constexpr const char* kAcceptBinary = "application/octet-stream";
/// Request line + headers without API key: path (kOtaUrlLen) + host + ~150.
constexpr size_t kRequestBufLen = 400;

class StopGuard {
 public:
  explicit StopGuard(ITcpConnection& tcp) : tcp_(tcp) {}
  ~StopGuard() { tcp_.stop(); }
  StopGuard(const StopGuard&) = delete;
  StopGuard& operator=(const StopGuard&) = delete;

 private:
  ITcpConnection& tcp_;
};

}  // namespace

const char* otaErrorName(OtaError e) {
  switch (e) {
    case OtaError::None: return "ok";
    case OtaError::NotConfigured: return "not-configured";
    case OtaError::WifiDown: return "wifi-down";
    case OtaError::Unreachable: return "unreachable";
    case OtaError::HttpStatus: return "http-status";
    case OtaError::BadManifest: return "bad-manifest";
    case OtaError::BadSignature: return "bad-signature";
    case OtaError::TooLarge: return "too-large";
    case OtaError::SizeMismatch: return "size-mismatch";
    case OtaError::HashMismatch: return "hash-mismatch";
    case OtaError::FlashError: return "flash-error";
    case OtaError::NotStaged: return "not-staged";
    case OtaError::NotBootable: return "not-bootable";
    case OtaError::LowBattery: return "low-battery";
    case OtaError::InstallFailed: return "install-failed";
  }
  return "?";
}

const char* otaPhaseName(OtaPhase p) {
  switch (p) {
    case OtaPhase::Idle: return "idle";
    case OtaPhase::Checking: return "checking";
    case OtaPhase::UpToDate: return "up-to-date";
    case OtaPhase::Available: return "available";
    case OtaPhase::Downloading: return "downloading";
    case OtaPhase::Installing: return "installing";
    case OtaPhase::Failed: return "failed";
  }
  return "?";
}

bool otaIsNewer(const OtaManifest& m, const char* current) {
  FwVersion cur;
  parseVersion(current, cur);  // unparsable: 0.0.0
  return compareVersions(m.parsed, cur) > 0;
}

OtaUpdater::OtaUpdater(ITcpConnection& tcp, INorFlash& stage, const char* manifestUrl,
                       ISignatureVerifier* verifier, IOtaInstaller* installer,
                       const OtaConfig& cfg)
    : tcp_(tcp),
      stage_(stage),
      manifestUrl_(manifestUrl),
      verifier_(verifier),
      installer_(installer),
      cfg_(cfg) {}

bool OtaUpdater::configured() {
  return manifestUrl_ != nullptr && *manifestUrl_ != '\0' &&
         (verifier_ != nullptr || cfg_.allowUnsigned);
}

OtaError OtaUpdater::open(const HttpTarget& target, uint32_t timeoutMs, const char* accept,
                          HttpHead& head) {
  httpStatus_ = 0;
  if (!tcp_.linkUp()) return OtaError::WifiDown;
  char request[kRequestBufLen];
  const size_t len = buildPlainGetRequest(request, sizeof request, target.host, target.path, accept);
  if (len == 0) return OtaError::BadManifest;
  if (!tcp_.connect(target.host.host, target.host.port, timeoutMs)) return OtaError::Unreachable;
  if (!tcp_.write(request, len)) return OtaError::Unreachable;
  if (readResponseHead(tcp_, head) != HeadResult::Ok) return OtaError::Unreachable;
  if (head.status < 200 || head.status > 299) {
    httpStatus_ = head.status;
    return OtaError::HttpStatus;
  }
  return OtaError::None;
}

OtaError OtaUpdater::check(OtaManifest& out) {
  out = OtaManifest{};
  if (!configured()) return OtaError::NotConfigured;
  HttpTarget target;
  if (!parseHttpUrl(manifestUrl_, target)) return OtaError::NotConfigured;

  StopGuard guard(tcp_);
  HttpHead head;
  const OtaError e = open(target, cfg_.requestTimeoutMs, kAcceptJson, head);
  if (e != OtaError::None) return e;
  if (head.chunked) return OtaError::BadManifest;
  if (head.contentLength > static_cast<int32_t>(kOtaManifestCap)) return OtaError::BadManifest;
  BodySource body(tcp_, head.contentLength, kOtaManifestCap);
  OtaManifest m;
  if (parseManifest(body, cfg_.maxImageSize, m) != ManifestResult::Ok || body.exceeded()) {
    if (tcp_.timedOut()) return OtaError::Unreachable;
    if (!tcp_.linkUp()) return OtaError::WifiDown;
    return OtaError::BadManifest;
  }
  char url[kOtaUrlLen];
  if (!resolveImageUrl(manifestUrl_, m.url, url, sizeof url)) return OtaError::BadManifest;
  if (!signatureOk(m)) return OtaError::BadSignature;
  out = m;
  return OtaError::None;
}

bool OtaUpdater::signatureOk(const OtaManifest& m) {
  if (verifier_ == nullptr) return true;  // only reachable with allowUnsigned
  if (m.sigLen == 0) return false;
  char msg[128];
  const size_t n = otaSignedMessage(m, msg, sizeof msg);
  return n != 0 && verifier_->verify(reinterpret_cast<const uint8_t*>(msg), n, m.sig, m.sigLen);
}

OtaError OtaUpdater::download(const OtaManifest& m, IOtaProgress* progress) {
  staged_ = false;
  if (!configured()) return OtaError::NotConfigured;
  // Again here, not only in check(): a manifest that did not come from
  // check() must not get around the signature.
  if (!signatureOk(m)) return OtaError::BadSignature;
  const OtaError e = stage(m, progress);
  if (e != OtaError::None) return e;
  if (!stagedHashMatches(m)) return OtaError::FlashError;
  memcpy(stagedHash_, m.sha256, sizeof stagedHash_);
  stagedSize_ = m.size;
  staged_ = true;
  return OtaError::None;
}

OtaError OtaUpdater::stage(const OtaManifest& m, IOtaProgress* progress) {
  if (m.size < kOtaMinImageSize || m.size > cfg_.maxImageSize) return OtaError::TooLarge;
  const uint32_t sector = stage_.sectorSize();
  if (stage_.size() == 0 || sector == 0 || sector > kBufferSize || kBufferSize % sector != 0) {
    return OtaError::FlashError;
  }
  if (m.size > stage_.size()) return OtaError::TooLarge;
  char url[kOtaUrlLen];
  HttpTarget target;
  if (!resolveImageUrl(manifestUrl_, m.url, url, sizeof url) || !parseHttpUrl(url, target)) {
    return OtaError::BadManifest;
  }

  StopGuard guard(tcp_);
  HttpHead head;
  const OtaError e = open(target, cfg_.downloadTimeoutMs, kAcceptBinary, head);
  if (e != OtaError::None) return e;
  // Content-Length is required and must match: a static file server always
  // sends it, and without it the end of the body could only be seen at the
  // close (or the deadline).
  if (head.chunked || head.contentLength < 0 ||
      static_cast<uint32_t>(head.contentLength) != m.size) {
    return OtaError::SizeMismatch;
  }

  BodySource body(tcp_, head.contentLength, m.size);
  Sha256 hash;
  uint32_t done = 0;
  if (progress != nullptr) progress->onProgress(0, m.size);
  while (done < m.size) {
    // One sector per round: fill it completely (or up to the end).
    uint32_t want = m.size - done;
    if (want > sector) want = sector;
    uint32_t got = 0;
    while (got < want) {
      const size_t n = body.readBytes(reinterpret_cast<char*>(buf_) + got, want - got);
      if (n == 0) break;
      got += static_cast<uint32_t>(n);
    }
    if (got != want) {
      // Say why the body ended early.
      if (tcp_.timedOut()) return OtaError::Unreachable;
      if (!tcp_.linkUp()) return OtaError::WifiDown;
      return OtaError::SizeMismatch;  // the server closed early
    }
    if (!stage_.eraseSector(done) || !stage_.program(done, buf_, got)) return OtaError::FlashError;
    hash.update(buf_, got);
    done += got;
    if (progress != nullptr) progress->onProgress(done, m.size);
  }
  uint8_t digest[kSha256Len];
  hash.finish(digest);
  if (!digestEqual(digest, m.sha256)) return OtaError::HashMismatch;
  return OtaError::None;
}

bool OtaUpdater::stagedHashMatches(const OtaManifest& m) {
  Sha256 hash;
  for (uint32_t off = 0; off < m.size;) {
    uint32_t n = m.size - off;
    if (n > kBufferSize) n = kBufferSize;
    if (!stage_.read(off, buf_, n)) return false;
    hash.update(buf_, n);
    off += n;
  }
  uint8_t digest[kSha256Len];
  hash.finish(digest);
  return digestEqual(digest, m.sha256);
}

OtaError OtaUpdater::install(const OtaManifest& m) {
  if (!staged_ || stagedSize_ != m.size || !digestEqual(stagedHash_, m.sha256)) {
    return OtaError::NotStaged;
  }
  if (installer_ == nullptr) return OtaError::InstallFailed;
  return installer_->install(m);
}

}  // namespace pocket
