// Unit tests for the firmware update (docs/ota.md): SHA-256, versions,
// manifest parsing, URLs, the flash map, the download state machine (fake
// HTTP, simulated QSPI) and the apply algorithm (simulated app flash with
// fault injection and power loss at every step).

#include <string.h>
#include <unity.h>

#include <set>
#include <string>
#include <vector>

#include "core/ota_apply.h"
#include "core/sha256.h"
#include "fake_tcp.h"
#include "net/ota_manifest.h"
#include "net/ota_updater.h"
#include "platform/flash_log.h"
#include "platform/flash_map.h"

using namespace pocket;

void setUp() {}
void tearDown() {}

namespace {

std::string hexOf(const uint8_t* d, size_t n) {
  std::vector<char> buf(2 * n + 1);
  hexEncode(d, n, buf.data());
  return std::string(buf.data());
}

std::string sha256Hex(const std::string& s) {
  uint8_t d[kSha256Len];
  sha256(s.data(), s.size(), d);
  return hexOf(d, sizeof d);
}

/// Deterministic pseudo-random image whose first 8 bytes form a plausible
/// vector table (SP 0x20030000, reset 0x00004101).
std::string makeImage(size_t n, uint32_t seed = 1) {
  std::string s(n, '\0');
  uint32_t x = seed;
  for (size_t i = 0; i < n; ++i) {
    x = x * 1103515245u + 12345u;
    s[i] = static_cast<char>(x >> 16);
  }
  const uint8_t vt[8] = {0x00, 0x00, 0x03, 0x20, 0x01, 0x41, 0x00, 0x00};
  for (size_t i = 0; i < 8 && i < n; ++i) s[i] = static_cast<char>(vt[i]);
  return s;
}

std::string manifestJson(const std::string& image, const char* version = "0.2.0",
                         const char* url = "firmware.bin", const char* extra = "") {
  return std::string("{\"version\":\"") + version + "\",\"size\":" + std::to_string(image.size()) +
         ",\"sha256\":\"" + sha256Hex(image) + "\",\"url\":\"" + url + "\"" + extra + "}";
}

std::string httpOk(const std::string& body, bool withLength = true) {
  std::string r = "HTTP/1.1 200 OK\r\n";
  if (withLength) r += "Content-Length: " + std::to_string(body.size()) + "\r\n";
  return r + "\r\n" + body;
}

constexpr const char* kManifestUrl = "http://192.0.2.7:8080/pocket/manifest.json";

}  // namespace

// --- SHA-256 ---------------------------------------------------------------------------

void test_sha256_known_vectors() {
  TEST_ASSERT_EQUAL_STRING("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855",
                           sha256Hex("").c_str());
  TEST_ASSERT_EQUAL_STRING("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
                           sha256Hex("abc").c_str());
  TEST_ASSERT_EQUAL_STRING(
      "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1",
      sha256Hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq").c_str());
  // One million 'a', fed in odd-sized pieces (exercises the block buffer).
  Sha256 s;
  const std::string chunk(997, 'a');
  size_t left = 1000000;
  while (left > 0) {
    const size_t n = left < chunk.size() ? left : chunk.size();
    s.update(chunk.data(), n);
    left -= n;
  }
  uint8_t d[kSha256Len];
  s.finish(d);
  TEST_ASSERT_EQUAL_STRING("cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0",
                           hexOf(d, sizeof d).c_str());
}

void test_sha256_padding_boundaries() {
  // Lengths around the 56-byte padding limit and the 64-byte block.
  struct {
    size_t n;
    const char* hex;
  } v[] = {
      {55, "9f4390f8d30c2dd92ec9f095b65e2b9ae9b0a925a5258e241c9f1e910f734318"},
      {56, "b35439a4ac6f0948b6d6f9e3c6af0f5f590ce20f1bde7090ef7970686ec6738a"},
      {63, "7d3e74a05d7db15bce4ad9ec0658ea98e3f06eeecf16b4c6fff2da457ddc2f34"},
      {64, "ffe054fe7ae0cb6dc65c3af9b61d5209f439851db43d0ba5997337df154668eb"},
      {65, "635361c48bb9eab14198e76ea8ab7f1a41685d6ad62aa9146d301d4f17eb0ae0"},
  };
  for (const auto& c : v) {
    TEST_ASSERT_EQUAL_STRING(c.hex, sha256Hex(std::string(c.n, 'a')).c_str());
  }
}

void test_digest_equal() {
  uint8_t a[kSha256Len] = {}, b[kSha256Len] = {};
  TEST_ASSERT_TRUE(digestEqual(a, b));
  b[31] = 1;
  TEST_ASSERT_FALSE(digestEqual(a, b));
}

// --- Versions -------------------------------------------------------------------------------

void test_version_parse() {
  FwVersion v;
  TEST_ASSERT_TRUE(parseVersion("0.1.0", v));
  TEST_ASSERT_EQUAL(1, v.minor);
  TEST_ASSERT_TRUE(parseVersion("65535.0.12", v));
  TEST_ASSERT_EQUAL(65535, v.major);
  TEST_ASSERT_EQUAL(12, v.patch);
  const char* bad[] = {"", "1", "1.2", "1.2.3.4", "1.2.x", "v1.2.3", "1.2.3-rc1", " 1.2.3",
                       "1.2.3 ", "-1.2.3", "65536.0.0", "1..3", "1.2.", "000001.0.0"};
  for (const char* s : bad) TEST_ASSERT_FALSE_MESSAGE(parseVersion(s, v), s);
  TEST_ASSERT_FALSE(parseVersion(nullptr, v));
}

void test_version_compare() {
  FwVersion a, b;
  parseVersion("0.1.0", a);
  parseVersion("0.2.0", b);
  TEST_ASSERT_TRUE(compareVersions(a, b) < 0);
  TEST_ASSERT_TRUE(compareVersions(b, a) > 0);
  TEST_ASSERT_EQUAL(0, compareVersions(a, a));
  parseVersion("0.10.0", b);
  parseVersion("0.9.99", a);
  TEST_ASSERT_TRUE(compareVersions(b, a) > 0);  // numeric, not lexical
  parseVersion("1.0.0", a);
  TEST_ASSERT_TRUE(compareVersions(a, b) > 0);

  OtaManifest m;
  parseVersion("0.2.0", m.parsed);
  TEST_ASSERT_TRUE(otaIsNewer(m, "0.1.9"));
  TEST_ASSERT_FALSE(otaIsNewer(m, "0.2.0"));  // same: nothing to do
  TEST_ASSERT_FALSE(otaIsNewer(m, "0.3.0"));  // no downgrade
  TEST_ASSERT_TRUE(otaIsNewer(m, "garbage"));
}

// --- Manifest -------------------------------------------------------------------------------

void test_manifest_parse_ok() {
  const std::string img = makeImage(1000);
  const std::string json = manifestJson(img, "1.2.3", "fw.bin", ",\"sig\":\"30450221AbCd\",\"x\":[1,2]");
  OtaManifest m;
  TEST_ASSERT_EQUAL(ManifestResult::Ok, parseManifest(json.data(), json.size(), 600000, m));
  TEST_ASSERT_EQUAL_STRING("1.2.3", m.version);
  TEST_ASSERT_EQUAL(3, m.parsed.patch);
  TEST_ASSERT_EQUAL_UINT32(1000, m.size);
  TEST_ASSERT_EQUAL_STRING(sha256Hex(img).c_str(), hexOf(m.sha256, kSha256Len).c_str());
  TEST_ASSERT_EQUAL_STRING("fw.bin", m.url);
  TEST_ASSERT_EQUAL(6, m.sigLen);
  TEST_ASSERT_EQUAL_HEX8(0x30, m.sig[0]);
  TEST_ASSERT_EQUAL_HEX8(0xCD, m.sig[5]);
}

void test_manifest_rejects() {
  const std::string img = makeImage(1000);
  const std::string hash = sha256Hex(img);
  struct Case {
    std::string json;
    ManifestResult want;
  };
  const Case cases[] = {
      {"", ManifestResult::InvalidJson},
      {"[1]", ManifestResult::InvalidJson},
      {"{\"version\":\"1.0.0\"", ManifestResult::InvalidJson},
      {"{\"size\":1000,\"sha256\":\"" + hash + "\",\"url\":\"a\"}", ManifestResult::Missing},
      {"{\"version\":\"1.0.0\",\"size\":\"1000\",\"sha256\":\"" + hash + "\",\"url\":\"a\"}",
       ManifestResult::Missing},
      {"{\"version\":\"1.0.0\",\"size\":-5,\"sha256\":\"" + hash + "\",\"url\":\"a\"}",
       ManifestResult::Missing},
      {"{\"version\":\"1.0.0\",\"size\":1.5,\"sha256\":\"" + hash + "\",\"url\":\"a\"}",
       ManifestResult::Missing},
      {"{\"version\":1,\"size\":1000,\"sha256\":\"" + hash + "\",\"url\":\"a\"}",
       ManifestResult::Missing},
      {"{\"version\":\"1.0\",\"size\":1000,\"sha256\":\"" + hash + "\",\"url\":\"a\"}",
       ManifestResult::BadVersion},
      {"{\"version\":\"1.0.0\",\"size\":0,\"sha256\":\"" + hash + "\",\"url\":\"a\"}",
       ManifestResult::BadSize},
      {"{\"version\":\"1.0.0\",\"size\":7,\"sha256\":\"" + hash + "\",\"url\":\"a\"}",
       ManifestResult::BadSize},
      {"{\"version\":\"1.0.0\",\"size\":600001,\"sha256\":\"" + hash + "\",\"url\":\"a\"}",
       ManifestResult::BadSize},
      {"{\"version\":\"1.0.0\",\"size\":1000,\"sha256\":\"abc\",\"url\":\"a\"}", ManifestResult::BadHash},
      {"{\"version\":\"1.0.0\",\"size\":1000,\"sha256\":\"" + hash + "00\",\"url\":\"a\"}",
       ManifestResult::BadHash},
      {"{\"version\":\"1.0.0\",\"size\":1000,\"sha256\":\"" + hash.substr(0, 63) + "g\",\"url\":\"a\"}",
       ManifestResult::BadHash},
      {"{\"version\":\"1.0.0\",\"size\":1000,\"sha256\":\"" + hash + "\",\"url\":\"\"}", ManifestResult::BadUrl},
      {"{\"version\":\"1.0.0\",\"size\":1000,\"sha256\":\"" + hash + "\",\"url\":\"a b\"}",
       ManifestResult::BadUrl},
      {"{\"version\":\"1.0.0\",\"size\":1000,\"sha256\":\"" + hash + "\",\"url\":\"a?x=1\"}",
       ManifestResult::BadUrl},
      {"{\"version\":\"1.0.0\",\"size\":1000,\"sha256\":\"" + hash + "\",\"url\":\"" +
           std::string(200, 'a') + "\"}",
       ManifestResult::BadUrl},
      {"{\"version\":\"1.0.0\",\"size\":1000,\"sha256\":\"" + hash + "\",\"url\":\"a\",\"sig\":\"xyz\"}",
       ManifestResult::BadSignature},
      {"{\"version\":\"1.0.0\",\"size\":1000,\"sha256\":\"" + hash + "\",\"url\":\"a\",\"sig\":\"\"}",
       ManifestResult::BadSignature},
      {"{\"version\":\"1.0.0\",\"size\":1000,\"sha256\":\"" + hash + "\",\"url\":\"a\",\"sig\":7}",
       ManifestResult::BadSignature},
      {"{\"version\":\"1.0.0\",\"size\":1000,\"sha256\":\"" + hash + "\",\"url\":\"a\",\"sig\":\"" +
           std::string(2 * (kOtaMaxSigLen + 1), 'a') + "\"}",
       ManifestResult::BadSignature},
  };
  for (const Case& c : cases) {
    OtaManifest m;
    m.size = 99;
    TEST_ASSERT_EQUAL_MESSAGE(static_cast<int>(c.want),
                              static_cast<int>(parseManifest(c.json.data(), c.json.size(), 600000, m)),
                              c.json.c_str());
    TEST_ASSERT_EQUAL_UINT32(0, m.size);  // reset on failure
  }
}

void test_hex_decode() {
  uint8_t out[4];
  size_t n = 99;
  TEST_ASSERT_TRUE(hexDecode("00fFa1", out, sizeof out, n));
  TEST_ASSERT_EQUAL(3, n);
  TEST_ASSERT_EQUAL_HEX8(0xFF, out[1]);
  TEST_ASSERT_TRUE(hexDecode("", out, sizeof out, n));
  TEST_ASSERT_EQUAL(0, n);
  TEST_ASSERT_FALSE(hexDecode("abc", out, sizeof out, n));
  TEST_ASSERT_FALSE(hexDecode("0011223344", out, sizeof out, n));  // 5 > 4
  TEST_ASSERT_FALSE(hexDecode("zz", out, sizeof out, n));
  TEST_ASSERT_FALSE(hexDecode(nullptr, out, sizeof out, n));
}

// --- URLs -------------------------------------------------------------------------------------

void test_parse_http_url() {
  HttpTarget t;
  TEST_ASSERT_TRUE(parseHttpUrl("http://192.0.2.7:8080/pocket/m.json", t));
  TEST_ASSERT_EQUAL_STRING("192.0.2.7", t.host.host);
  TEST_ASSERT_EQUAL(8080, t.host.port);
  TEST_ASSERT_EQUAL_STRING("", t.host.basePath);
  TEST_ASSERT_EQUAL_STRING("/pocket/m.json", t.path);
  TEST_ASSERT_TRUE(parseHttpUrl("http://h/x", t));
  TEST_ASSERT_EQUAL(80, t.host.port);
  TEST_ASSERT_FALSE(parseHttpUrl("http://h", t));  // no path
  TEST_ASSERT_FALSE(parseHttpUrl("https://h/x", t));
  TEST_ASSERT_FALSE(parseHttpUrl("http://h:99999/x", t));
  TEST_ASSERT_FALSE(parseHttpUrl("http://user@h/x", t));
  TEST_ASSERT_FALSE(parseHttpUrl("http://h/x?y", t));
  TEST_ASSERT_FALSE(parseHttpUrl("http://h/x y", t));
  TEST_ASSERT_FALSE(parseHttpUrl("http://h/x\r\nEvil: 1", t));
  TEST_ASSERT_FALSE(parseHttpUrl(nullptr, t));
}

void test_resolve_image_url() {
  char out[kOtaUrlLen];
  TEST_ASSERT_TRUE(resolveImageUrl(kManifestUrl, "firmware-0.2.0.bin", out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("http://192.0.2.7:8080/pocket/firmware-0.2.0.bin", out);
  TEST_ASSERT_TRUE(resolveImageUrl(kManifestUrl, "sub/fw.bin", out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("http://192.0.2.7:8080/pocket/sub/fw.bin", out);
  TEST_ASSERT_TRUE(resolveImageUrl(kManifestUrl, "/other/fw.bin", out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("http://192.0.2.7:8080/other/fw.bin", out);
  TEST_ASSERT_TRUE(resolveImageUrl(kManifestUrl, "http://192.0.2.9/fw.bin", out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("http://192.0.2.9/fw.bin", out);
  TEST_ASSERT_TRUE(resolveImageUrl("http://h/m.json", "fw.bin", out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("http://h/fw.bin", out);

  const char* bad[] = {"",           "../fw.bin", "a/../../fw.bin", "./fw.bin", "https://h/fw.bin",
                       "ftp://h/fw", "//h/fw.bin", "fw.bin?x",      "a b",      "a\\b",
                       "http://h"};
  for (const char* r : bad) {
    TEST_ASSERT_FALSE_MESSAGE(resolveImageUrl(kManifestUrl, r, out, sizeof out), r);
    TEST_ASSERT_EQUAL_STRING("", out);
  }
  TEST_ASSERT_FALSE(resolveImageUrl("https://h/m.json", "fw.bin", out, sizeof out));
  TEST_ASSERT_FALSE(resolveImageUrl(kManifestUrl, "fw.bin", out, 20));  // too small
  TEST_ASSERT_FALSE(resolveImageUrl(nullptr, "fw.bin", out, sizeof out));
}

// --- Signature message, vector table, power -----------------------------------------------

void test_signed_message() {
  OtaManifest m;
  strcpy(m.version, "0.2.0");
  m.size = 1234;
  for (size_t i = 0; i < kSha256Len; ++i) m.sha256[i] = static_cast<uint8_t>(i);
  char buf[160];
  const size_t n = otaSignedMessage(m, buf, sizeof buf);
  const char* want =
      "bambuddy-pocket-ota\n0.2.0\n1234\n"
      "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f\n";
  TEST_ASSERT_EQUAL_STRING(want, buf);
  TEST_ASSERT_EQUAL(strlen(want), n);
  TEST_ASSERT_EQUAL(0, otaSignedMessage(m, buf, 20));
}

void test_image_looks_bootable() {
  const uint32_t app0 = flash_map::kApp.start, app1 = flash_map::kApp.end();
  const uint32_t ram0 = 0x20000000, ram1 = 0x20030000;
  uint8_t vt[8] = {0x00, 0x00, 0x03, 0x20, 0x01, 0x41, 0x00, 0x00};  // SP top of RAM, reset 0x4101
  TEST_ASSERT_TRUE(imageLooksBootable(vt, app0, app1, ram0, ram1));
  uint8_t erased[8];
  memset(erased, 0xFF, sizeof erased);
  TEST_ASSERT_FALSE(imageLooksBootable(erased, app0, app1, ram0, ram1));
  uint8_t noThumb[8] = {0x00, 0x00, 0x03, 0x20, 0x00, 0x41, 0x00, 0x00};
  TEST_ASSERT_FALSE(imageLooksBootable(noThumb, app0, app1, ram0, ram1));
  uint8_t intoBoot[8] = {0x00, 0x00, 0x03, 0x20, 0x01, 0x20, 0x00, 0x00};  // 0x2001 < 0x4000
  TEST_ASSERT_FALSE(imageLooksBootable(intoBoot, app0, app1, ram0, ram1));
  uint8_t spFlash[8] = {0x00, 0x40, 0x00, 0x00, 0x01, 0x41, 0x00, 0x00};
  TEST_ASSERT_FALSE(imageLooksBootable(spFlash, app0, app1, ram0, ram1));
  TEST_ASSERT_FALSE(imageLooksBootable(nullptr, app0, app1, ram0, ram1));
}

void test_power_policy() {
  TEST_ASSERT_TRUE(otaPowerOk(true, 30, false, 30));
  TEST_ASSERT_FALSE(otaPowerOk(true, 29, false, 30));
  TEST_ASSERT_TRUE(otaPowerOk(true, 5, true, 30));   // external power
  TEST_ASSERT_TRUE(otaPowerOk(false, 0, false, 30));  // no battery: USB powered
}

// --- Flash map ------------------------------------------------------------------------------

void test_flash_map() {
  using namespace flash_map;
  TEST_ASSERT_FALSE(overlaps(kSettings, kOtaStage));
  TEST_ASSERT_FALSE(overlaps(kApp, kBootloader));
  TEST_ASSERT_TRUE(contains(kQspi, kOtaStage));
  TEST_ASSERT_TRUE(contains(kQspi, kSettings));
  TEST_ASSERT_TRUE(contains(kInternal, kApp));
  TEST_ASSERT_EQUAL_HEX32(0x4000, kApp.start);
  TEST_ASSERT_EQUAL_UINT32(507904, kMaxImageSize);  // the linker's app length
  TEST_ASSERT_TRUE(kOtaStage.size >= kMaxImageSize);
  TEST_ASSERT_EQUAL_HEX32(0x3F0000, kSettings.start);  // where the settings always were
  TEST_ASSERT_EQUAL(0u, kApp.start % kInternalBlock);
  // The helpers themselves.
  TEST_ASSERT_TRUE(overlaps(Range{0, 10}, Range{9, 1}));
  TEST_ASSERT_FALSE(overlaps(Range{0, 10}, Range{10, 1}));
  TEST_ASSERT_FALSE(overlaps(Range{0, 10}, Range{5, 0}));
  TEST_ASSERT_TRUE(contains(Range{0, 10}, Range{0, 10}));
  TEST_ASSERT_FALSE(contains(Range{0, 10}, Range{1, 10}));
  TEST_ASSERT_FALSE(contains(Range{10, 10}, Range{5, 2}));
  TEST_ASSERT_FALSE(contains(Range{0, 10}, Range{0xFFFFFFF0u, 0x20}));  // no wrap-around
  TEST_ASSERT_FALSE(aligned(Range{0, 10}, 0));
}

// --- Download state machine -----------------------------------------------------------------

namespace {

struct FakeVerifier : ISignatureVerifier {
  bool result = true;
  std::string message;
  std::string sig;
  int calls = 0;
  bool verify(const uint8_t* m, size_t n, const uint8_t* s, size_t sn) override {
    ++calls;
    message.assign(reinterpret_cast<const char*>(m), n);
    sig.assign(reinterpret_cast<const char*>(s), sn);
    return result;
  }
};

struct FakeInstaller : IOtaInstaller {
  int calls = 0;
  OtaError result = OtaError::None;
  OtaError install(const OtaManifest&) override {
    ++calls;
    return result;
  }
};

struct RecordingProgress : IOtaProgress {
  std::vector<uint32_t> done;
  uint32_t total = 0;
  void onProgress(uint32_t d, uint32_t t) override {
    done.push_back(d);
    total = t;
  }
};

/// MemoryNorFlash that can corrupt reads (read-back check).
struct CorruptingFlash : MemoryNorFlash {
  using MemoryNorFlash::MemoryNorFlash;
  bool corruptReads = false;
  bool read(uint32_t addr, void* dst, size_t n) override {
    if (!MemoryNorFlash::read(addr, dst, n)) return false;
    if (corruptReads && n > 0) static_cast<uint8_t*>(dst)[0] ^= 1;
    return true;
  }
};

struct OtaFixture {
  FakeTcpConnection tcp;
  std::vector<uint8_t> mem = std::vector<uint8_t>(64 * 1024);
  CorruptingFlash stage{mem.data(), 64 * 1024, 4096};
  FakeInstaller installer;
  OtaUpdater ota{tcp, stage, kManifestUrl, nullptr, &installer, unsignedCfg()};

  static OtaConfig unsignedCfg() {
    OtaConfig c;
    c.allowUnsigned = true;
    return c;
  }

  OtaManifest manifestFor(const std::string& image) {
    const std::string json = manifestJson(image);
    OtaManifest m;
    TEST_ASSERT_EQUAL(ManifestResult::Ok, parseManifest(json.data(), json.size(), 600000, m));
    return m;
  }
};

}  // namespace

void test_check_fetches_manifest_without_api_key() {
  OtaFixture f;
  const std::string img = makeImage(10000);
  f.tcp.response = httpOk(manifestJson(img));
  OtaManifest m;
  TEST_ASSERT_EQUAL(OtaError::None, f.ota.check(m));
  TEST_ASSERT_EQUAL_STRING("0.2.0", m.version);
  TEST_ASSERT_EQUAL_STRING("192.0.2.7", f.tcp.host.c_str());
  TEST_ASSERT_EQUAL(8080, f.tcp.port);
  TEST_ASSERT_EQUAL(config::kHttpTimeoutMs, f.tcp.timeoutMs);
  TEST_ASSERT_EQUAL(0u, f.tcp.sent.find("GET /pocket/manifest.json HTTP/1.0\r\n"));
  TEST_ASSERT_EQUAL(std::string::npos, f.tcp.sent.find("X-API-Key"));
  TEST_ASSERT_FALSE(f.tcp.open);  // closed again
}

void test_check_errors() {
  OtaFixture f;
  OtaManifest m;
  f.tcp.link = false;
  TEST_ASSERT_EQUAL(OtaError::WifiDown, f.ota.check(m));
  f.tcp.link = true;
  f.tcp.connectOk = false;
  TEST_ASSERT_EQUAL(OtaError::Unreachable, f.ota.check(m));
  f.tcp.connectOk = true;
  f.tcp.response = "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n";
  TEST_ASSERT_EQUAL(OtaError::HttpStatus, f.ota.check(m));
  TEST_ASSERT_EQUAL(404, f.ota.lastHttpStatus());
  f.tcp.response = httpOk("not json");
  TEST_ASSERT_EQUAL(OtaError::BadManifest, f.ota.check(m));
  f.tcp.response = "HTTP/1.1 200 OK\r\nContent-Length: 5000\r\n\r\n{}";
  TEST_ASSERT_EQUAL(OtaError::BadManifest, f.ota.check(m));  // over the cap
  // Over the cap without Content-Length.
  const std::string img = makeImage(100);
  f.tcp.response = httpOk(manifestJson(img, "0.2.0", "fw.bin", (",\"pad\":\"" + std::string(2000, 'x') + "\"").c_str()), false);
  TEST_ASSERT_EQUAL(OtaError::BadManifest, f.ota.check(m));
  // Image URL that cannot be resolved.
  f.tcp.response = httpOk(manifestJson(img, "0.2.0", "../fw.bin"));
  TEST_ASSERT_EQUAL(OtaError::BadManifest, f.ota.check(m));
  f.tcp.response = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n";
  TEST_ASSERT_EQUAL(OtaError::BadManifest, f.ota.check(m));

  FakeTcpConnection tcp;
  OtaUpdater none(tcp, f.stage, nullptr, nullptr, nullptr);
  TEST_ASSERT_FALSE(none.configured());
  TEST_ASSERT_EQUAL(OtaError::NotConfigured, none.check(m));
  OtaUpdater empty(tcp, f.stage, "", nullptr, nullptr);
  TEST_ASSERT_EQUAL(OtaError::NotConfigured, empty.check(m));
  OtaUpdater https(tcp, f.stage, "https://h/m.json", nullptr, nullptr, OtaFixture::unsignedCfg());
  TEST_ASSERT_EQUAL(OtaError::NotConfigured, https.check(m));
  // A URL but neither a verifier nor the explicit opt-in: not configured.
  OtaUpdater unsignedDefault(tcp, f.stage, kManifestUrl, nullptr, nullptr);
  TEST_ASSERT_FALSE(unsignedDefault.configured());
  TEST_ASSERT_EQUAL(OtaError::NotConfigured, unsignedDefault.check(m));
  TEST_ASSERT_EQUAL(OtaError::NotConfigured, unsignedDefault.download(m, nullptr));
  TEST_ASSERT_EQUAL(0u, tcp.connects);
}

void test_check_signature() {
  OtaFixture f;
  FakeVerifier verifier;
  OtaUpdater ota(f.tcp, f.stage, kManifestUrl, &verifier, &f.installer);
  const std::string img = makeImage(500);
  OtaManifest m;
  f.tcp.response = httpOk(manifestJson(img));  // unsigned
  TEST_ASSERT_EQUAL(OtaError::BadSignature, ota.check(m));
  TEST_ASSERT_EQUAL(0, verifier.calls);

  f.tcp.response = httpOk(manifestJson(img, "0.2.0", "firmware.bin", ",\"sig\":\"0a0b\""));
  verifier.result = false;
  TEST_ASSERT_EQUAL(OtaError::BadSignature, ota.check(m));
  TEST_ASSERT_EQUAL_STRING("", m.version);
  verifier.result = true;
  TEST_ASSERT_EQUAL(OtaError::None, ota.check(m));
  TEST_ASSERT_EQUAL_STRING(
      ("bambuddy-pocket-ota\n0.2.0\n500\n" + sha256Hex(img) + "\n").c_str(), verifier.message.c_str());
  TEST_ASSERT_EQUAL(2u, verifier.sig.size());
  TEST_ASSERT_EQUAL_HEX8(0x0b, verifier.sig[1]);
}

void test_download_stages_and_installs() {
  OtaFixture f;
  const std::string img = makeImage(10000);  // not a multiple of the sector size
  const OtaManifest m = f.manifestFor(img);
  f.tcp.response = httpOk(img);
  RecordingProgress progress;
  TEST_ASSERT_EQUAL(OtaError::None, f.ota.download(m, &progress));
  TEST_ASSERT_EQUAL(0, memcmp(f.mem.data(), img.data(), img.size()));
  TEST_ASSERT_EQUAL_HEX8(0xFF, f.mem[img.size()]);  // nothing beyond the image
  TEST_ASSERT_EQUAL(0u, f.tcp.sent.find("GET /pocket/firmware.bin HTTP/1.0\r\n"));
  TEST_ASSERT_NOT_EQUAL(std::string::npos, f.tcp.sent.find("Accept: application/octet-stream\r\n"));
  TEST_ASSERT_EQUAL(std::string::npos, f.tcp.sent.find("X-API-Key"));
  TEST_ASSERT_EQUAL(config::kOtaDownloadTimeoutMs, f.tcp.timeoutMs);
  TEST_ASSERT_EQUAL(3u, f.stage.erases);  // 10000 bytes = 3 sectors
  TEST_ASSERT_EQUAL_UINT32(10000, progress.total);
  TEST_ASSERT_EQUAL(4u, progress.done.size());
  TEST_ASSERT_EQUAL_UINT32(0, progress.done.front());
  TEST_ASSERT_EQUAL_UINT32(10000, progress.done.back());

  TEST_ASSERT_EQUAL(OtaError::None, f.ota.install(m));
  TEST_ASSERT_EQUAL(1, f.installer.calls);
  f.installer.result = OtaError::InstallFailed;
  TEST_ASSERT_EQUAL(OtaError::InstallFailed, f.ota.install(m));
}

void test_download_requires_content_length() {
  OtaFixture f;
  const std::string img = makeImage(5000);
  const OtaManifest m = f.manifestFor(img);
  f.tcp.response = httpOk(img, false);
  TEST_ASSERT_EQUAL(OtaError::SizeMismatch, f.ota.download(m, nullptr));
  TEST_ASSERT_EQUAL(0u, f.stage.programs);
  TEST_ASSERT_EQUAL(OtaError::NotStaged, f.ota.install(m));
}

void test_download_early_end_and_deadline() {
  OtaFixture f;
  const std::string img = makeImage(9000);
  const OtaManifest m = f.manifestFor(img);
  // Correct Content-Length, but the server closes after 6000 bytes.
  f.tcp.response = "HTTP/1.1 200 OK\r\nContent-Length: 9000\r\n\r\n" + img.substr(0, 6000);
  TEST_ASSERT_EQUAL(OtaError::SizeMismatch, f.ota.download(m, nullptr));
  // The deadline mid-body: unreachable, not a size problem.
  f.tcp.response = httpOk(img);
  f.tcp.timeoutAfter = 6000;
  TEST_ASSERT_EQUAL(OtaError::Unreachable, f.ota.download(m, nullptr));
  f.tcp.timeoutAfter = -1;
  TEST_ASSERT_EQUAL(OtaError::NotStaged, f.ota.install(m));

  // Wi-Fi gone mid-body: the link reports down once the bytes stop.
  struct DroppingTcp : FakeTcpConnection {
    bool linkUp() override { return delivered < 200; }
  } tcp;
  tcp.response = "HTTP/1.1 200 OK\r\nContent-Length: 9000\r\n\r\n" + img.substr(0, 1000);
  OtaUpdater ota(tcp, f.stage, kManifestUrl, nullptr, nullptr, OtaFixture::unsignedCfg());
  TEST_ASSERT_EQUAL(OtaError::WifiDown, ota.download(m, nullptr));
}

void test_download_rechecks_signature() {
  OtaFixture f;
  FakeVerifier verifier;
  OtaUpdater ota(f.tcp, f.stage, kManifestUrl, &verifier, &f.installer);
  const std::string img = makeImage(500);
  OtaManifest m = f.manifestFor(img);  // unsigned, not from check()
  f.tcp.response = httpOk(img);
  TEST_ASSERT_EQUAL(OtaError::BadSignature, ota.download(m, nullptr));
  TEST_ASSERT_EQUAL(0u, f.tcp.connects);
  m.sig[0] = 1;
  m.sigLen = 1;
  verifier.result = false;
  TEST_ASSERT_EQUAL(OtaError::BadSignature, ota.download(m, nullptr));
  verifier.result = true;
  TEST_ASSERT_EQUAL(OtaError::None, ota.download(m, nullptr));
}

void test_check_timeout_is_unreachable() {
  OtaFixture f;
  f.tcp.response = httpOk(manifestJson(makeImage(100)));
  f.tcp.timeoutAfter = 60;  // head arrives, the body does not
  OtaManifest m;
  TEST_ASSERT_EQUAL(OtaError::Unreachable, f.ota.check(m));
}

void test_download_rejects() {
  OtaFixture f;
  const std::string img = makeImage(9000);
  const OtaManifest m = f.manifestFor(img);

  f.tcp.response = httpOk(img + "XY");  // Content-Length != size
  TEST_ASSERT_EQUAL(OtaError::SizeMismatch, f.ota.download(m, nullptr));
  TEST_ASSERT_EQUAL(0u, f.stage.programs);  // rejected before writing


  std::string bad = img;
  bad[8000] ^= 0x40;
  f.tcp.response = httpOk(bad);
  TEST_ASSERT_EQUAL(OtaError::HashMismatch, f.ota.download(m, nullptr));
  TEST_ASSERT_EQUAL(OtaError::NotStaged, f.ota.install(m));
  TEST_ASSERT_EQUAL(0, f.installer.calls);

  f.tcp.response = "HTTP/1.1 500 Oops\r\nContent-Length: 0\r\n\r\n";
  TEST_ASSERT_EQUAL(OtaError::HttpStatus, f.ota.download(m, nullptr));
  TEST_ASSERT_EQUAL(500, f.ota.lastHttpStatus());

  f.tcp.response = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n";
  TEST_ASSERT_EQUAL(OtaError::SizeMismatch, f.ota.download(m, nullptr));

  f.tcp.link = false;
  TEST_ASSERT_EQUAL(OtaError::WifiDown, f.ota.download(m, nullptr));
  f.tcp.link = true;

  // Read-back of the staged copy differs (flash fault).
  f.tcp.response = httpOk(img);
  f.stage.corruptReads = true;
  TEST_ASSERT_EQUAL(OtaError::FlashError, f.ota.download(m, nullptr));
  f.stage.corruptReads = false;

  // Program failure.
  f.stage.failAtProgram = f.stage.programs + 2;
  TEST_ASSERT_EQUAL(OtaError::FlashError, f.ota.download(m, nullptr));
  f.stage.revive();
  TEST_ASSERT_EQUAL(OtaError::NotStaged, f.ota.install(m));

  // Recovers on the next attempt.
  f.tcp.response = httpOk(img);
  TEST_ASSERT_EQUAL(OtaError::None, f.ota.download(m, nullptr));
  // install() checks it is the same manifest that was staged.
  OtaManifest other = m;
  other.sha256[0] ^= 1;
  TEST_ASSERT_EQUAL(OtaError::NotStaged, f.ota.install(other));
  other = m;
  other.size -= 1;
  TEST_ASSERT_EQUAL(OtaError::NotStaged, f.ota.install(other));
}

void test_download_size_limits() {
  OtaFixture f;
  OtaManifest m = f.manifestFor(makeImage(100));
  m.size = 70 * 1024;  // larger than the 64 KB stage
  f.tcp.response = httpOk(std::string(m.size, 'x'));
  TEST_ASSERT_EQUAL(OtaError::TooLarge, f.ota.download(m, nullptr));
  TEST_ASSERT_EQUAL(0u, f.tcp.connects);
  m.size = flash_map::kMaxImageSize + 1;
  TEST_ASSERT_EQUAL(OtaError::TooLarge, f.ota.download(m, nullptr));

  // A broken stage flash (size 0).
  FakeTcpConnection tcp;
  uint8_t none[1];
  MemoryNorFlash empty(none, 0, 4096);
  OtaUpdater ota(tcp, empty, kManifestUrl, nullptr, nullptr, OtaFixture::unsignedCfg());
  m = f.manifestFor(makeImage(100));
  TEST_ASSERT_EQUAL(OtaError::FlashError, ota.download(m, nullptr));
  TEST_ASSERT_EQUAL(OtaError::NotStaged, ota.install(m));
}

// --- Apply algorithm --------------------------------------------------------------------------

namespace {

constexpr uint32_t kSimBlock = 512;
constexpr uint32_t kSimMax = 8 * kSimBlock;

/// Simulated app flash + staged source, NOR semantics, fault injection.
struct SimPort {
  std::vector<uint8_t> flash = std::vector<uint8_t>(kSimMax, 0xA5);  // "old firmware"
  std::string src;
  long dieAfter = -1;  ///< operations before a "power loss" (-1 = never)
  long ops = 0;
  bool dead = false;
  std::set<uint32_t> badBlocks;  ///< writes there always flip a bit
  int flakyWrites = 0;           ///< the next N quad writes flip a bit
  int erases = 0, quads = 0, feeds = 0;
  uint32_t lastQuad = 0;
  bool outOfRange = false;

  bool step() {
    if (dead) return false;
    if (dieAfter >= 0 && ops >= dieAfter) {
      dead = true;
      return false;
    }
    ++ops;
    return true;
  }
  void eraseBlock(uint32_t off) {
    if (off % kSimBlock != 0 || off >= kSimMax) outOfRange = true;
    if (!step()) return;
    ++erases;
    memset(flash.data() + off, 0xFF, kSimBlock);
  }
  void writeQuad(uint32_t off, const uint32_t q[4]) {
    if (off % 16 != 0 || off + 16 > kSimMax) outOfRange = true;
    if (!step()) return;
    ++quads;
    lastQuad = off;
    uint8_t bytes[16];
    memcpy(bytes, q, 16);  // host is little endian like the SAMD51
    if (badBlocks.count(off / kSimBlock) != 0 || flakyWrites > 0) {
      bytes[3] ^= 0x10;
      if (flakyWrites > 0) --flakyWrites;
    }
    for (int i = 0; i < 16; ++i) flash[off + i] &= bytes[i];
  }
  uint32_t flashWord(uint32_t off) {
    uint32_t w;
    memcpy(&w, flash.data() + off, 4);
    return w;
  }
  uint32_t sourceWord(uint32_t off) {
    // Past the image the staging flash holds stale bytes (0x5A).
    uint8_t b[4];
    for (uint32_t i = 0; i < 4; ++i) b[i] = off + i < src.size() ? static_cast<uint8_t>(src[off + i]) : 0x5A;
    uint32_t w;
    memcpy(&w, b, 4);
    return w;
  }
  void feed() { ++feeds; }

  bool imageComplete() const {
    if (memcmp(flash.data(), src.data(), src.size()) != 0) return false;
    // Padding up to the next quad word is erased, not the stale source bytes.
    for (size_t i = src.size(); i < ((src.size() + 15) & ~size_t{15}); ++i) {
      if (flash[i] != 0xFF) return false;
    }
    return true;
  }
  bool vectorErased() const {
    for (int i = 0; i < 8; ++i) {
      if (flash[i] != 0xFF) return false;
    }
    return true;
  }
};

}  // namespace

void test_apply_copies_image() {
  SimPort p;
  p.src = makeImage(3 * kSimBlock + 37);  // partial last block and word
  TEST_ASSERT_EQUAL(ApplyResult::Ok, applyImage<kSimBlock>(p, p.src.size(), kSimMax, 3));
  TEST_ASSERT_TRUE(p.imageComplete());
  TEST_ASSERT_EQUAL(0u, p.lastQuad);  // vector table written last
  TEST_ASSERT_EQUAL(5, p.erases);     // block 0 up front + 4 blocks
  TEST_ASSERT_FALSE(p.outOfRange);
  TEST_ASSERT_TRUE(p.feeds > 0);
  // Blocks past the image keep the old content (never touched).
  TEST_ASSERT_EQUAL_HEX8(0xA5, p.flash[4 * kSimBlock]);
}

void test_apply_exact_blocks_and_tiny() {
  SimPort p;
  p.src = makeImage(kSimMax);
  TEST_ASSERT_EQUAL(ApplyResult::Ok, applyImage<kSimBlock>(p, p.src.size(), kSimMax, 3));
  TEST_ASSERT_TRUE(p.imageComplete());
  SimPort t;
  t.src = makeImage(9);
  TEST_ASSERT_EQUAL(ApplyResult::Ok, applyImage<kSimBlock>(t, t.src.size(), kSimMax, 3));
  TEST_ASSERT_TRUE(t.imageComplete());
}

void test_apply_bad_size_touches_nothing() {
  SimPort p;
  p.src = makeImage(100);
  TEST_ASSERT_EQUAL(ApplyResult::BadSize, applyImage<kSimBlock>(p, 0, kSimMax, 3));
  TEST_ASSERT_EQUAL(ApplyResult::BadSize, applyImage<kSimBlock>(p, kSimMax + 1, kSimMax, 3));
  TEST_ASSERT_EQUAL(ApplyResult::BadSize, applyImage<kSimBlock>(p, 100, kSimMax, 0));
  TEST_ASSERT_EQUAL(0, p.ops);
}

void test_apply_retries_flaky_writes() {
  SimPort p;
  p.src = makeImage(3 * kSimBlock);
  p.flakyWrites = 2;  // first pass of block 1 fails, second passes
  TEST_ASSERT_EQUAL(ApplyResult::Ok, applyImage<kSimBlock>(p, p.src.size(), kSimMax, 3));
  TEST_ASSERT_TRUE(p.imageComplete());
  TEST_ASSERT_EQUAL(5, p.erases);  // block 0, block 1 twice, block 2, block 0
}

void test_apply_bad_block_leaves_bootloader() {
  SimPort p;
  p.src = makeImage(3 * kSimBlock);
  p.badBlocks.insert(2);
  TEST_ASSERT_EQUAL(ApplyResult::BlockFailed, applyImage<kSimBlock>(p, p.src.size(), kSimMax, 3));
  TEST_ASSERT_TRUE(p.vectorErased());
  // Block 0 itself broken: still ends erased.
  SimPort q;
  q.src = makeImage(3 * kSimBlock);
  q.badBlocks.insert(0);
  TEST_ASSERT_EQUAL(ApplyResult::BlockFailed, applyImage<kSimBlock>(q, q.src.size(), kSimMax, 3));
  TEST_ASSERT_TRUE(q.vectorErased());
}

void test_apply_power_loss_at_every_step() {
  // Count the operations of a clean run, then cut the power after each one:
  // the old firmware untouched, the image complete or the vector table
  // erased (the bootloader stays in charge) — never a startable
  // half-written image.
  SimPort clean;
  clean.src = makeImage(3 * kSimBlock + 100);
  applyImage<kSimBlock>(clean, clean.src.size(), kSimMax, 3);
  TEST_ASSERT_TRUE(clean.imageComplete());
  for (long k = 0; k <= clean.ops; ++k) {
    SimPort p;
    p.src = clean.src;
    p.dieAfter = k;
    applyImage<kSimBlock>(p, p.src.size(), kSimMax, 3);
    const bool untouched = std::vector<uint8_t>(kSimMax, 0xA5) == p.flash;
    const bool ok = untouched || p.imageComplete() || p.vectorErased();
    if (!ok) {
      char msg[48];
      snprintf(msg, sizeof msg, "power loss after %ld ops", k);
      TEST_FAIL_MESSAGE(msg);
    }
    if (k == clean.ops) TEST_ASSERT_TRUE(p.imageComplete());
  }
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_sha256_known_vectors);
  RUN_TEST(test_sha256_padding_boundaries);
  RUN_TEST(test_digest_equal);
  RUN_TEST(test_version_parse);
  RUN_TEST(test_version_compare);
  RUN_TEST(test_manifest_parse_ok);
  RUN_TEST(test_manifest_rejects);
  RUN_TEST(test_hex_decode);
  RUN_TEST(test_parse_http_url);
  RUN_TEST(test_resolve_image_url);
  RUN_TEST(test_signed_message);
  RUN_TEST(test_image_looks_bootable);
  RUN_TEST(test_power_policy);
  RUN_TEST(test_flash_map);
  RUN_TEST(test_check_fetches_manifest_without_api_key);
  RUN_TEST(test_check_errors);
  RUN_TEST(test_check_signature);
  RUN_TEST(test_download_stages_and_installs);
  RUN_TEST(test_download_requires_content_length);
  RUN_TEST(test_download_early_end_and_deadline);
  RUN_TEST(test_download_rechecks_signature);
  RUN_TEST(test_check_timeout_is_unreachable);
  RUN_TEST(test_download_rejects);
  RUN_TEST(test_download_size_limits);
  RUN_TEST(test_apply_copies_image);
  RUN_TEST(test_apply_exact_blocks_and_tiny);
  RUN_TEST(test_apply_bad_size_touches_nothing);
  RUN_TEST(test_apply_retries_flaky_writes);
  RUN_TEST(test_apply_bad_block_leaves_bootloader);
  RUN_TEST(test_apply_power_loss_at_every_step);
  return UNITY_END();
}
