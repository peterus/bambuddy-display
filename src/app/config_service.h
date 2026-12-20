#pragma once
// The device configuration (core/device_config.h) at run time: its flash
// record and the hand-over between the thread that edits it (the serial
// shell; later also the GUI on the app thread) and the app thread that
// applies it.
//
// Flash: one FlashLog record (platform/flash_log.h) in sectors
// kConfigFirstSector.. of the settings flash, behind the settings and the
// learned values (sectors 0..3, app.h), in slots of kConfigSlotBytes. Like
// those it is power-loss safe: a save never touches the slot of the current
// record. Version history and migration: see begin().
//
// Threads: set() / get() / reset() / current() and the scan request may be
// called from any thread; they only touch this object, under the ILock.
// The app thread picks a change up with takeChange() in App::loop(), saves
// it (save(), the only flash access after begin()) and applies it to the
// network objects; nothing else ever touches the Wi-Fi driver, the HTTP
// client or LVGL from another thread. Wi-Fi scans run the same way: a
// request from the shell, the scan on the app thread, the result back here.
//
// Seeding: begin(seed) saves `seed` (include/secrets.h of a developer
// build) only into a store that holds no readable record. A stored config is
// never overwritten by it; reset() stores the defaults as a record, so a
// reset device stays empty after the next boot too.

#include <stddef.h>
#include <stdint.h>

#include "core/device_config.h"
#include "platform/flash_log.h"
#include "platform/persist.h"
#include "platform/platform.h"

namespace pocket {

/// Flash layout (see app.h for sectors 0..3): sectors 4 and 5.
constexpr uint8_t kConfigFirstSector = 4;
constexpr uint8_t kConfigSectors = 2;
/// Room for growth: a record of a later version may be larger, while the
/// slot size must stay the same for old records to stay readable.
constexpr uint16_t kConfigSlotBytes = 1024;
static_assert(sizeof(DeviceConfig) + sizeof(FlashSlotHeader) <= kConfigSlotBytes,
              "DeviceConfig outgrew its flash slot: every save would fail");

/// How begin() got the configuration.
enum class ConfigSource : uint8_t {
  Defaults = 0,  ///< nothing stored (or unreadable): empty network and server
  Stored,        ///< the flash record
  Seeded,        ///< the build's seed, saved as the first record
};

const char* configSourceName(ConfigSource s);

/// One key and its new value, for ConfigService::set() of several keys.
struct ConfigAssignment {
  const char* key;
  const char* value;
};

class ConfigService {
 public:
  /// `flash` null: the configuration lives in RAM only (save() fails).
  /// `lock` null: single-threaded use (host tests).
  explicit ConfigService(INorFlash* flash, ILock* lock = nullptr);

  // --- Boot (app thread, before the shell runs) -------------------------------

  /// Loads the stored record (version kDeviceConfigVersion; an older
  /// version would be migrated here — there is none yet) and checks it
  /// field by field (sanitizeConfig()). If the store holds no record at
  /// all and `seed` is given and complete, the seed is saved and used.
  /// Returns the load result of the store.
  LoadResult begin(const DeviceConfig* seed = nullptr);
  ConfigSource source() const { return source_; }

  // --- Any thread ----------------------------------------------------------------

  /// Copy of the configuration, pending changes included.
  DeviceConfig current() const;
  /// configComplete() of current() (without the copy).
  bool complete() const;
  /// Validates and stores `value` for `key`; the app applies and saves it
  /// on its next loop pass. An unchanged value counts as Ok, no change.
  ConfigError set(const char* key, const char* value);
  /// Several keys at once, all or nothing (a Wi-Fi network and its
  /// password): on an error nothing is changed and `failed` (if given)
  /// receives the index of the rejected entry.
  ConfigError set(const ConfigAssignment* list, size_t n, size_t* failed = nullptr);
  /// Value of `key` (masked: secrets as configValue() masks them).
  ConfigError get(const char* key, bool masked, char* buf, size_t size) const;
  /// Back to defaultDeviceConfig() (stored as such, see the header).
  void reset();
  /// Number of the latest change (0 = none since boot). The app reports
  /// when it saved it: savedChange().
  uint32_t changeSeq() const;
  /// True once the app has saved change `seq` (or a later one); `ok` =
  /// the flash write succeeded.
  bool savedChange(uint32_t seq, bool& ok) const;

  /// Asks the app thread for a Wi-Fi scan; scanSeq() counts finished ones.
  void requestScan();
  uint32_t scanSeq() const;
  /// The last scan's result (false: the radio could not scan).
  bool scanResult(WifiScanList& out) const;
  /// One entry of it (false past the end), without copying the list.
  bool scanEntry(uint8_t i, WifiScanEntry& out) const;
  /// The radio could scan (the return value of scanResult()).
  bool scanOk() const;

  // --- App thread ----------------------------------------------------------------

  /// A change since the last call: copies it to `out`.
  bool takeChange(DeviceConfig& out);
  /// Writes `c` to flash (call after takeChange()) and records the result
  /// for savedChange().
  bool save(const DeviceConfig& c);
  /// A scan was requested (clears the request).
  bool takeScanRequest();
  void publishScan(const WifiScanList& list, bool ok);

 private:
  void markChanged();  ///< lock held

  FlashLog log_;
  bool haveFlash_;
  ILock* lock_;
  ConfigSource source_ = ConfigSource::Defaults;
  DeviceConfig current_;
  DeviceConfig scratch_;  ///< set()'s candidate (lock held)
  uint32_t changeSeq_ = 0;  ///< bumped by every change
  uint32_t takenSeq_ = 0;   ///< change handed to the app by takeChange()
  uint32_t savedSeq_ = 0;   ///< change the app saved (save())
  bool savedOk_ = false;
  bool scanRequested_ = false;
  uint32_t scanSeq_ = 0;
  bool scanOk_ = false;
  WifiScanList scan_;
};

}  // namespace pocket
