#pragma once
// OTA update manifest, version numbers and URLs (docs/ota.md).
//
// The manifest is a small JSON object served next to the firmware image:
//   {"version": "0.2.0", "size": 265432, "sha256": "<64 hex>",
//    "url": "firmware-0.2.0.bin", "sig": "<hex DER ECDSA P-256>"}
// `sig` is optional here; whether it is required is up to the updater
// (net/ota_updater.h). Everything is validated while parsing: a manifest
// that parses Ok has a valid version, a size within the app region, a
// digest and an http URL (relative ones resolved by resolveImageUrl()).

#include <stddef.h>
#include <stdint.h>

#include "core/json_parse.h"
#include "core/sha256.h"
#include "net/http.h"

namespace pocket {

/// MAJOR.MINOR.PATCH, each 0..65535.
struct FwVersion {
  uint16_t major = 0;
  uint16_t minor = 0;
  uint16_t patch = 0;
};

/// Parses "1.2.3" (exactly three numeric parts, no sign, no suffix, no
/// leading/trailing junk). False for anything else.
bool parseVersion(const char* s, FwVersion& out);
/// < 0 if a < b, 0 if equal, > 0 if a > b.
int compareVersions(const FwVersion& a, const FwVersion& b);

constexpr size_t kOtaVersionLen = 16;   ///< "65535.65535.65535" fits in 18; 15 chars max accepted
constexpr size_t kOtaUrlLen = 160;
constexpr size_t kOtaMaxSigLen = 80;    ///< DER ECDSA P-256 is at most 72 bytes
/// Smallest image accepted: the vector table's stack pointer + reset vector.
constexpr uint32_t kOtaMinImageSize = 8;

struct OtaManifest {
  char version[kOtaVersionLen] = {};
  FwVersion parsed;
  uint32_t size = 0;
  uint8_t sha256[kSha256Len] = {};
  /// Image reference as given in the manifest (absolute or relative).
  char url[kOtaUrlLen] = {};
  uint8_t sig[kOtaMaxSigLen] = {};
  uint8_t sigLen = 0;  ///< 0 = unsigned
};

enum class ManifestResult : uint8_t {
  Ok = 0,
  InvalidJson,  ///< not JSON / not an object / truncated
  Missing,      ///< a required field is missing or has the wrong type
  BadVersion,
  BadSize,      ///< 0 / < kOtaMinImageSize / > maxSize
  BadHash,      ///< not 64 hex digits
  BadUrl,       ///< empty, too long, unsafe characters, "..", query
  BadSignature, ///< `sig` present but not even hex / too long
};

const char* manifestResultName(ManifestResult r);

/// Parses and validates a manifest; `maxSize` is the largest image allowed.
/// On anything but Ok, `out` is reset.
ManifestResult parseManifest(ByteSource& in, uint32_t maxSize, OtaManifest& out);
ManifestResult parseManifest(const char* json, size_t length, uint32_t maxSize, OtaManifest& out);

/// Decodes exactly 2 * n hex digits (either case) into `out[n]`; `maxLen`
/// bounds n. False on odd length, a non-hex digit or too many digits.
bool hexDecode(const char* hex, uint8_t* out, size_t maxLen, size_t& n);
/// Lower-case hex of `n` bytes into `out` (2n + 1 bytes).
void hexEncode(const uint8_t* in, size_t n, char* out);

/// Host + port and the request path of an absolute http URL.
struct HttpTarget {
  UrlParts host;  ///< basePath always ""
  char path[kOtaUrlLen] = {};  ///< starts with '/'
};

/// Splits "http://host[:port]/path". The path is required, must be header
/// safe and free of '?' and '#'.
bool parseHttpUrl(const char* url, HttpTarget& out);

/// Resolves the manifest's `ref` against the manifest URL: an absolute
/// "http://…" is taken as is, "/x" is relative to the host, anything else
/// to the manifest's directory. Rejects ".." segments, backslashes, other
/// schemes, queries and over-long results. Writes the absolute URL.
bool resolveImageUrl(const char* manifestUrl, const char* ref, char* out, size_t size);

/// The message the optional signature covers:
///   "bambuddy-pocket-ota\n<version>\n<size>\n<sha256 hex>\n"
/// Returns its length, 0 if `size` is too small.
size_t otaSignedMessage(const OtaManifest& m, char* buf, size_t size);

/// True if the first words of an image look like a Cortex-M vector table
/// that the bootloader will start: the initial stack pointer inside RAM
/// (end inclusive, 4-aligned), the reset vector (Thumb bit set) inside the
/// app region.
bool imageLooksBootable(const uint8_t* first8, uint32_t appStart, uint32_t appEnd,
                        uint32_t ramStart, uint32_t ramEnd);

/// Update allowed with this power situation: on external power, without a
/// battery (USB powered), or with at least `minPercent` charge.
bool otaPowerOk(bool batteryPresent, uint8_t percent, bool external, uint8_t minPercent);

}  // namespace pocket
