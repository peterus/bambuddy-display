#include "app/config_service.h"

#include <string.h>

namespace pocket {

namespace {

/// Stand-in without flash: every access fails.
class NoConfigFlash : public INorFlash {
 public:
  uint32_t size() override { return 0; }
  uint32_t sectorSize() override { return 0; }
  bool read(uint32_t, void*, size_t) override { return false; }
  bool program(uint32_t, const void*, size_t) override { return false; }
  bool eraseSector(uint32_t) override { return false; }
};

NoConfigFlash g_noConfigFlash;

}  // namespace

const char* configSourceName(ConfigSource s) {
  switch (s) {
    case ConfigSource::Defaults:
      return "defaults";
    case ConfigSource::Stored:
      return "stored";
    case ConfigSource::Seeded:
      return "seeded";
  }
  return "?";
}

ConfigService::ConfigService(INorFlash* flash, ILock* lock)
    : log_(flash != nullptr ? *flash : g_noConfigFlash, kConfigFirstSector, kConfigSectors,
           kConfigSlotBytes),
      haveFlash_(flash != nullptr),
      lock_(lock),
      current_(defaultDeviceConfig()) {}

LoadResult ConfigService::begin(const DeviceConfig* seed) {
  DeviceConfig c = defaultDeviceConfig();
  // Version 1 is the first layout. A later version adds its migration
  // here: on BadVersion, load the old record with its own version and size
  // into the old struct and copy its fields over the new defaults (as
  // App::begin() does for the settings).
  const LoadResult r = haveFlash_ ? log_.loadValue(kDeviceConfigVersion, c) : LoadResult::Empty;
  ConfigSource src = ConfigSource::Defaults;
  if (r == LoadResult::Ok) {
    sanitizeConfig(c);
    src = ConfigSource::Stored;
  } else {
    c = defaultDeviceConfig();
    // Only a store without a readable record takes the seed: a record of a
    // later firmware (BadVersion / BadSize) is not overwritten by a
    // developer's build. A torn or corrupted record counts as absent
    // (FlashLog falls back to the one before it, if any).
    if (r == LoadResult::Empty && seed != nullptr) {
      DeviceConfig s = *seed;
      sanitizeConfig(s);
      if (configComplete(s)) {
        c = s;
        src = ConfigSource::Seeded;
        if (haveFlash_) log_.saveValue(kDeviceConfigVersion, c);
      }
    }
  }
  LockGuard g(lock_);
  current_ = c;
  source_ = src;
  return r;
}

DeviceConfig ConfigService::current() const {
  LockGuard g(lock_);
  return current_;
}

bool ConfigService::complete() const {
  LockGuard g(lock_);
  return configComplete(current_);
}

void ConfigService::markChanged() {
  if (++changeSeq_ == 0) changeSeq_ = 1;
}

ConfigError ConfigService::set(const char* key, const char* value) {
  const ConfigAssignment a{key, value};
  return set(&a, 1);
}

ConfigError ConfigService::set(const ConfigAssignment* list, size_t n, size_t* failed) {
  LockGuard g(lock_);
  // The candidate lives in the object, not on the caller's stack: the
  // shell thread's stack is small (2 KB).
  scratch_ = current_;
  for (size_t i = 0; i < n; ++i) {
    ConfigKey k;
    ConfigError e = ConfigError::UnknownKey;
    if (findConfigKey(list[i].key, k)) e = setConfigValue(scratch_, k, list[i].value);
    if (e != ConfigError::Ok) {
      if (failed != nullptr) *failed = i;
      return e;
    }
  }
  if (memcmp(&scratch_, &current_, sizeof scratch_) == 0) return ConfigError::Ok;
  current_ = scratch_;
  markChanged();
  return ConfigError::Ok;
}

ConfigError ConfigService::get(const char* key, bool masked, char* buf, size_t size) const {
  if (size > 0) buf[0] = '\0';
  ConfigKey k;
  if (!findConfigKey(key, k)) return ConfigError::UnknownKey;
  LockGuard g(lock_);
  configValue(current_, k, masked, buf, size);
  return ConfigError::Ok;
}

void ConfigService::reset() {
  LockGuard g(lock_);
  setDefaults(current_);  // no temporary on the shell's stack
  markChanged();
}

uint32_t ConfigService::changeSeq() const {
  LockGuard g(lock_);
  return changeSeq_;
}

bool ConfigService::savedChange(uint32_t seq, bool& ok) const {
  LockGuard g(lock_);
  ok = savedOk_;
  return savedSeq_ != 0 && static_cast<int32_t>(savedSeq_ - seq) >= 0;
}

void ConfigService::requestScan() {
  LockGuard g(lock_);
  scanRequested_ = true;
}

uint32_t ConfigService::scanSeq() const {
  LockGuard g(lock_);
  return scanSeq_;
}

bool ConfigService::scanResult(WifiScanList& out) const {
  LockGuard g(lock_);
  out = scan_;
  return scanOk_;
}

bool ConfigService::scanOk() const {
  LockGuard g(lock_);
  return scanOk_;
}

bool ConfigService::scanEntry(uint8_t i, WifiScanEntry& out) const {
  LockGuard g(lock_);
  if (i >= scan_.count) return false;
  out = scan_.items[i];
  return true;
}

bool ConfigService::takeChange(DeviceConfig& out) {
  LockGuard g(lock_);
  if (takenSeq_ == changeSeq_) return false;
  takenSeq_ = changeSeq_;
  out = current_;
  return true;
}

bool ConfigService::save(const DeviceConfig& c) {
  uint32_t seq;
  {
    LockGuard g(lock_);
    seq = takenSeq_;
  }
  // Outside the lock: a flash write takes milliseconds.
  const bool ok = haveFlash_ && log_.saveValue(kDeviceConfigVersion, c);
  LockGuard g(lock_);
  savedSeq_ = seq;
  savedOk_ = ok;
  return ok;
}

bool ConfigService::takeScanRequest() {
  LockGuard g(lock_);
  const bool r = scanRequested_;
  scanRequested_ = false;
  return r;
}

void ConfigService::publishScan(const WifiScanList& list, bool ok) {
  LockGuard g(lock_);
  scan_ = list;
  scanOk_ = ok;
  ++scanSeq_;
}

}  // namespace pocket
