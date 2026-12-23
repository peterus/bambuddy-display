#pragma once
// Board abstraction: small interfaces the app talks to, so the state machine
// in src/app/ is unit tested on the host with fakes (test/helpers/
// fake_platform.h) and only the Zephyr layer (zephyr/app/src/) knows the
// hardware.
//
// All calls are made from the single main thread; nothing here is
// thread-safe or reentrant. The exception is ILock, which guards the few
// objects another thread (the serial shell) shares with the app
// (app/config_service.h).

#include <stddef.h>
#include <stdint.h>

#include "core/motion.h"

namespace pocket {

// --- Clock -----------------------------------------------------------------

class IClock {
 public:
  virtual ~IClock() = default;
  /// Monotonic milliseconds since boot (wraps after ~49 days; compare with
  /// unsigned subtraction).
  virtual uint32_t millis() = 0;
  /// Wall clock (UTC seconds) if it has been set since power-on, else 0.
  virtual int64_t nowEpoch() = 0;
  /// Sets the wall clock (from SNTP).
  virtual void setEpoch(int64_t epoch) = 0;
};

// --- Network ---------------------------------------------------------------

enum class WifiResult : uint8_t {
  Connected = 0,
  NoSsid,       ///< network not found
  AuthFailed,   ///< wrong password
  Timeout,      ///< no connection within the timeout
  NoModule,     ///< Wi-Fi co-processor did not respond
  NotConfigured,  ///< no network or server configured (nothing was tried)
};

const char* wifiResultName(WifiResult r);

/// Access point of a Wi-Fi association: what the fast reconnect needs to
/// skip the full scan (see platform/wifi_join.h). Only the channel: the
/// fast join scans that one channel for the SSID, so any access point of the
/// network on it is accepted (no BSSID pinning).
struct WifiAp {
  uint8_t channel = 0;  ///< 0 = unknown
};

enum class WifiSecurity : uint8_t {
  Open = 0,
  Wep,
  WpaPsk,    ///< WPA / WPA2 personal
  Wpa3Sae,   ///< WPA3 personal (or WPA2/WPA3 mixed)
  Enterprise,
  Other,
};

const char* wifiSecurityName(WifiSecurity s);

/// One network seen by IWifi::scan().
struct WifiScanEntry {
  char ssid[33] = {};
  int8_t rssi = -127;  ///< dBm
  uint8_t channel = 0;
  WifiSecurity security = WifiSecurity::Other;
};

constexpr uint8_t kWifiScanMax = 16;

/// Result of a scan: one entry per SSID (its strongest access point),
/// strongest first, hidden networks left out.
struct WifiScanList {
  uint8_t count = 0;
  WifiScanEntry items[kWifiScanMax];

  /// Adds one access point: merged with an entry of the same SSID (the
  /// stronger one is kept), inserted by RSSI; when full, the weakest entry
  /// drops out. Empty SSIDs are ignored.
  void add(const WifiScanEntry& e);
};

class IWifi {
 public:
  virtual ~IWifi() = default;
  /// Powers the radio up if needed and makes one attempt to join the
  /// configured network. With `hint`, only that channel / access point is
  /// tried (fast reconnect); without, the network is searched for. Returns
  /// Connected at once if already connected. Blocks for at most `timeoutMs`
  /// plus one blocking driver call.
  virtual WifiResult join(const WifiAp* hint, uint32_t timeoutMs) = 0;
  /// Abandons a failed or half-finished attempt before the next one.
  virtual void disconnect() = 0;
  /// Access point of the current connection; false if not connected or
  /// unknown.
  virtual bool currentAp(WifiAp& out) = 0;
  virtual bool isConnected() = 0;
  /// RSSI in dBm while connected, 0 otherwise.
  virtual int16_t rssi() = 0;
  /// Configured SSID (for the connection screen).
  virtual const char* ssid() = 0;
  /// Network to join from now on (copied; "" = none). Does not disconnect:
  /// the caller drops an old connection itself.
  virtual void setCredentials(const char* /*ssid*/, const char* /*password*/) {}
  /// Lists the networks in range within `timeoutMs` (blocking). False if
  /// the radio cannot scan; `out` is reset first.
  virtual bool scan(WifiScanList& out, uint32_t /*timeoutMs*/) {
    out = WifiScanList{};
    return false;
  }
  /// Disconnects and powers the radio down (before sleep).
  virtual void powerOff() = 0;
  /// Dotted IPv4 address while connected; false (and "") otherwise.
  virtual bool localIp(char* buf, size_t size) {
    if (size > 0) buf[0] = '\0';
    return false;
  }
  /// Firmware version of the Wi-Fi co-processor, "" if unknown. May ask the
  /// co-processor once (after a successful join) and cache the answer: the
  /// app calls it only while the display is on.
  virtual const char* radioFirmware() { return ""; }
};

class ITimeSync {
 public:
  virtual ~ITimeSync() = default;
  /// SNTP time within `timeoutMs` (a platform may retry within it).
  /// Returns true and the UTC time on success.
  virtual bool sync(uint32_t timeoutMs, int64_t& epochOut) = 0;
  /// Server to ask from now on (copied; "" = only the platform's fallback).
  virtual void setServer(const char* /*host*/) {}
};

/// A listening TCP socket on the LAN with at most one accepted connection
/// at a time, all calls non-blocking (polled from the main loop). Used by
/// the phone setup server (app/phone_setup.h) only while its screen is up.
class ITcpListener {
 public:
  virtual ~ITcpListener() = default;
  /// Listens on `port` (IPv4, any interface: the station is the only one).
  /// False on error.
  virtual bool open(uint16_t port) = 0;
  /// Stops listening; closes the connection too.
  virtual void close() = 0;
  /// Stops listening but keeps the open connection.
  virtual void stopListening() = 0;
  /// Takes the next waiting connection; false if none waits or one is
  /// still open.
  virtual bool accept() = 0;
  /// Reads up to `size` bytes of the open connection: > 0 bytes read, 0
  /// nothing yet, -1 the peer closed it or an error.
  virtual int read(void* buf, size_t size) = 0;
  /// Queues up to `size` bytes: bytes taken (0: send buffer full, try
  /// later), -1 error.
  virtual int write(const void* data, size_t size) = 0;
  /// Closes the open connection (queued bytes are still sent).
  virtual void drop() = 0;
};

/// Cryptographically secure random bytes (a hardware RNG).
class IRandom {
 public:
  virtual ~IRandom() = default;
  /// False if no secure source is available.
  virtual bool fill(void* buf, size_t size) = 0;
};

// --- Power -----------------------------------------------------------------

/// Why the firmware is running right now.
enum class WakeCause : uint8_t {
  PowerOn = 0,  ///< cold start, reset button, brown-out, flashing
  Timer,        ///< scheduled RTC wake
  Button,       ///< a button woke the device
  Watchdog,     ///< watchdog reset (a hang was recovered)
  Motion,       ///< the accelerometer saw the device being picked up
};

const char* wakeCauseName(WakeCause c);

class IPower {
 public:
  virtual ~IPower() = default;
  /// Cause of the current boot or of the return from the last sleep().
  virtual WakeCause wakeCause() = 0;
  /// Sleeps for `seconds` (display and radio must already be off) or until a
  /// button is pressed (or the device is moved, see setMotionWake()). Either
  /// returns after the wake (wakeCause() updated) or does not return at all
  /// because the implementation resets the MCU on wake; the app handles both
  /// the same way (persist state before calling).
  virtual void sleep(uint32_t seconds) = 0;
  /// Wake by motion for the following sleep() calls (off until set). When
  /// the detector cannot be set up, sleep() silently keeps keys + timer.
  virtual void setMotionWake(const MotionWake& m) = 0;
  /// Keeps the watchdog from resetting the MCU during long work.
  virtual void feedWatchdog() = 0;
  /// True while a USB host talks to the device (start-of-frame packets
  /// arrive): one of the external-power signals (core/power_source.h). A
  /// charger without data lines does not count. Blocks for at most ~2 ms.
  virtual bool usbHostActive() = 0;
};

// --- Persistence -----------------------------------------------------------

/// Byte store that survives sleep and MCU reset (not necessarily power loss).
/// Integrity checking (magic/version/CRC) is done by persist.h on top.
class IStateStore {
 public:
  virtual ~IStateStore() = default;
  virtual size_t capacity() const = 0;
  /// Copies bytes [offset, offset + size); false if out of range.
  virtual bool read(size_t offset, void* dst, size_t size) = 0;
  virtual bool write(size_t offset, const void* src, size_t size) = 0;
};

// --- Buzzer ----------------------------------------------------------------

enum class BeepPattern : uint8_t {
  Short,    ///< one short beep (pre-finish, feedback)
  Done,     ///< friendly rising two-tone (print finished)
  Problem,  ///< three short urgent beeps (failure, pause, HMS, offline, server)
};

class IBuzzer {
 public:
  virtual ~IBuzzer() = default;
  /// Starts a pattern (replacing one in progress). Non-blocking.
  virtual void play(BeepPattern p) = 0;
  /// Advances the pattern; call every loop pass.
  virtual void update() = 0;
  virtual bool busy() = 0;
  virtual void stop() = 0;
  /// Output level in percent (1..100; 0 would silence it). Only outputs
  /// with an adjustable level (the speaker) implement it; the default
  /// ignores it.
  virtual void setVolume(uint8_t /*percent*/) {}
};

// --- Battery ---------------------------------------------------------------

struct BatteryInfo {
  bool present = false;     ///< false: no battery chassis / fuel gauge (USB only)
  uint8_t percent = 0;      ///< state of charge 0..100
  uint16_t millivolts = 0;
  int16_t currentMa = 0;    ///< average current, > 0 charging, < 0 discharging
  /// false: the gauge has no current sense (MAX17048); currentMa is 0 and
  /// means nothing.
  bool currentKnown = true;
  int16_t standbyMa = 0;    ///< fuel gauge StandbyCurrent (diagnostics, power log)
  /// Change of the state of charge in 0.1 %/h (> 0 charging), from gauges
  /// that report it (MAX17048 CRATE), or measured by the app from socQ8
  /// (MAX17043, core/charge_rate.h); valid when rateKnown.
  int16_t rateDeciPctPerHour = 0;
  bool rateKnown = false;
  bool charging = false;
  /// State of charge in 1/256 %, valid when socQ8Known: from gauges with
  /// neither current sense nor a charge rate (MAX17043). The app derives the
  /// rate and the charging decision from it over time.
  uint16_t socQ8 = 0;
  bool socQ8Known = false;
  uint16_t remainingMah = 0;  ///< fuel gauge RemainingCapacity (0 = unknown)
  /// false: the gauge reports no capacity at all (MAX17048), only percent.
  bool mahKnown = true;
  uint16_t fullMah = 0;       ///< fuel gauge FullChargeCapacity (0 = unknown)
};

class IBattery {
 public:
  virtual ~IBattery() = default;
  virtual BatteryInfo read() = 0;
};

// --- Ambient light -----------------------------------------------------------

class IAmbientLight {
 public:
  virtual ~IAmbientLight() = default;
  /// Raw light level 0..1023 (brighter = larger), or -1 if unavailable.
  virtual int16_t read() = 0;
};

// --- Non-volatile flash ----------------------------------------------------------

/// A region of NOR flash that survives power loss and reflashing (settings,
/// learned values). NOR semantics: erase sets a whole sector to 0xFF,
/// program can only clear bits. Addresses are relative to the region.
/// Integrity and wear spreading are handled by platform/flash_log.h.
class INorFlash {
 public:
  virtual ~INorFlash() = default;
  /// Region size in bytes (a multiple of sectorSize()); 0 if unavailable.
  virtual uint32_t size() = 0;
  virtual uint32_t sectorSize() = 0;
  virtual bool read(uint32_t addr, void* dst, size_t size) = 0;
  /// Programs bytes into erased flash (may span pages).
  virtual bool program(uint32_t addr, const void* src, size_t size) = 0;
  /// Erases the sector starting at `addr` (sector aligned).
  virtual bool eraseSector(uint32_t addr) = 0;
};

// --- Locking -------------------------------------------------------------------

/// Mutual exclusion between the app thread and another one (the serial
/// shell). Not recursive.
class ILock {
 public:
  virtual ~ILock() = default;
  virtual void lock() = 0;
  virtual void unlock() = 0;
};

/// Holds `lock` (may be null: no locking, single-threaded hosts) for a scope.
class LockGuard {
 public:
  explicit LockGuard(ILock* lock) : lock_(lock) {
    if (lock_ != nullptr) lock_->lock();
  }
  ~LockGuard() {
    if (lock_ != nullptr) lock_->unlock();
  }
  LockGuard(const LockGuard&) = delete;
  LockGuard& operator=(const LockGuard&) = delete;

 private:
  ILock* lock_;
};

}  // namespace pocket
