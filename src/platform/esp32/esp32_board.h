#pragma once
// ESP32 implementations of the platform interfaces, shared by every ESP32
// board (Arduino core 2.x / ESP-IDF 4.4). Board specifics (pins, display,
// touch) live in a board directory next to this one, e.g. esp32/cyd/.
//
// Only compiled for the ESP32 envs (`native` and `wio` exclude
// src/platform/esp32/). In short (docs/cyd.md):
//   - sleep = deep sleep with a timer and, optionally, one RTC GPIO (ext0)
//     as wake sources; the chip boots from scratch on wake, like the Wio
//     after its STANDBY reset. Pins listed in SleepConfig are held at their
//     level through deep sleep;
//   - the wall clock is the IDF system time (kept through deep sleep and
//     software resets by the RTC timer), valid once set since power-on;
//   - persistent state lives in RTC slow memory (RTC_NOINIT: survives deep
//     sleep and resets, not power loss);
//   - settings, power log and OTA staging are raw flash partitions
//     (partitions_esp32_4MB.csv) behind INorFlash; the OTA image is staged
//     straight into the inactive app slot and activated with
//     esp_ota_set_boot_partition().

#include <WiFi.h>
#include <WiFiUdp.h>
#include <stdint.h>

#include "net/bambuddy_http_client.h"
#include "net/ota_updater.h"
#include "platform/platform.h"
#include "platform/tone.h"

#include <esp_partition.h>

namespace pocket {
namespace esp32 {

/// Feeds the task watchdog (no-op before Esp32Power::begin()).
void feedWatchdog();

/// Watchdog period. Every blocking driver call must stay well below it. Longer
/// than the Wio's 16 s: a DNS lookup of the Arduino core blocks for up to
/// 15 s (lwIP timeout) without a chance to feed it, plus up to 16 s more if
/// another lookup were still in flight (not the case with the single loop
/// task, but the margin is cheap on a mains device).
constexpr uint32_t kWatchdogSec = 45;

/// Confirms a freshly installed OTA image (cancels the IDF's rollback) once
/// it has run for kFirmwareConfirmMs, or before the first deep sleep (the
/// ESP32 boards build with CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE: an image
/// that resets before that, e.g. a crash or watchdog in setup(), is rolled
/// back by the bootloader). Call every loop pass; cheap after the first time.
void confirmFirmware(uint32_t nowMs);
constexpr uint32_t kFirmwareConfirmMs = 30000;

// --- Power, clock, persistence ------------------------------------------------

/// Board wiring the sleep code needs.
struct SleepConfig {
  /// RTC GPIO that wakes from deep sleep (ext0), -1 = timer only.
  int8_t wakePin = -1;
  /// Level of wakePin that wakes (0 = low, e.g. a touch controller's IRQ).
  uint8_t wakeLevel = 0;
  /// Pins driven low / high and held through deep sleep (backlight, LEDs,
  /// speaker). Up to kMaxHeldPins each; -1 = unused.
  static constexpr uint8_t kMaxHeldPins = 8;
  int8_t holdLow[kMaxHeldPins] = {-1, -1, -1, -1, -1, -1, -1, -1};
  int8_t holdHigh[kMaxHeldPins] = {-1, -1, -1, -1, -1, -1, -1, -1};
};

class Esp32Power : public IPower {
 public:
  explicit Esp32Power(const SleepConfig& cfg) : cfg_(cfg) {}
  /// Reads the reset / wake cause, releases the pins held through deep
  /// sleep (driven to their sleep level first, so nothing flashes) and
  /// starts the watchdog. Call first in setup().
  void begin();

  WakeCause wakeCause() override { return cause_; }
  /// Never returns: deep sleep, the chip boots from scratch on wake.
  void sleep(uint32_t seconds) override;
  /// No accelerometer on the ESP32 boards so far: kept, never armed.
  void setMotionWake(const MotionWake& m) override { motion_ = m; }
  void feedWatchdog() override { esp32::feedWatchdog(); }
  /// The ESP32 talks to USB through a UART bridge: no host detection.
  bool usbHostActive() override { return false; }

 private:
  SleepConfig cfg_;
  WakeCause cause_ = WakeCause::PowerOn;
  MotionWake motion_;
};

/// Wall clock on the IDF system time; validity lives in RTC memory.
class Esp32Clock : public IClock {
 public:
  uint32_t millis() override;
  int64_t nowEpoch() override;
  void setEpoch(int64_t epoch) override;
};

/// IStateStore in RTC slow memory (after the clock marker).
class Esp32RtcStore : public IStateStore {
 public:
  size_t capacity() const override;
  bool read(size_t offset, void* dst, size_t size) override;
  bool write(size_t offset, const void* src, size_t size) override;
};

/// Bytes of Esp32RtcStore (the persisted app state must fit).
constexpr size_t kRtcStoreBytes = 6912;

// --- Network --------------------------------------------------------------------

/// Static IPv4 configuration (as uint32_t of IPAddress; ip == 0: DHCP).
struct StaticIp {
  uint32_t ip = 0;
  uint32_t gateway = 0;
  uint32_t subnet = 0;
  uint32_t dns = 0;
};

class Esp32Wifi : public IWifi {
 public:
  Esp32Wifi(const char* ssid, const char* password) : ssid_(ssid), password_(password) {}
  /// Skip DHCP (call before the first join()).
  void setStaticIp(const StaticIp& cfg) { staticIp_ = cfg; }
  WifiResult join(const WifiAp* hint, uint32_t timeoutMs) override;
  void disconnect() override;
  bool currentAp(WifiAp& out) override;
  bool isConnected() override;
  int16_t rssi() override;
  const char* ssid() override { return ssid_; }
  void powerOff() override;
  bool localIp(char* buf, size_t size) override;
  /// ESP-IDF version (the radio firmware is part of it).
  const char* radioFirmware() override;

 private:
  const char* ssid_;
  const char* password_;
  StaticIp staticIp_;
  bool started_ = false;  ///< station mode (and static IP) set up
};

class Esp32TimeSync : public ITimeSync {
 public:
  explicit Esp32TimeSync(const char* server) : server_(server) {}
  bool sync(uint32_t timeoutMs, int64_t& epochOut) override;

 private:
  const char* server_;
};

/// ITcpConnection over WiFiClient with a whole-request deadline.
class Esp32TcpConnection : public ITcpConnection {
 public:
  bool linkUp() override;
  bool connect(const char* host, uint16_t port, uint32_t timeoutMs) override;
  bool write(const char* data, size_t length) override;
  int read() override;
  size_t readBytes(char* buffer, size_t length) override;
  bool timedOut() const override { return timedOut_; }
  void stop() override;

 private:
  bool expired();
  /// Waits for data; false at end of stream or deadline.
  bool waitForData();

  WiFiClient client_;
  uint32_t start_ = 0;
  uint32_t timeoutMs_ = 0;
  bool timedOut_ = false;
};

// --- I/O -------------------------------------------------------------------------

/// Backlight on an LEDC channel (PWM below 100 %).
class LedcBacklight {
 public:
  LedcBacklight(uint8_t pin, uint8_t channel) : pin_(pin), channel_(channel) {}
  void set(bool on);
  /// Percent, clamped to 1..100; applied at once if on.
  void setLevel(uint8_t percent);

 private:
  void apply();
  uint8_t pin_;
  uint8_t channel_;
  uint8_t level_ = 100;
  bool on_ = false;
  bool attached_ = false;
};

/// Square-wave beeper on an LEDC channel (a piezo or a speaker amplifier).
/// The channel must not share its LEDC timer with another user: tones
/// change the timer frequency.
class LedcBuzzer : public IBuzzer {
 public:
  LedcBuzzer(uint8_t pin, uint8_t channel) : pin_(pin), channel_(channel) {}
  void begin();
  void play(BeepPattern p) override;
  void update() override;
  bool busy() override { return seq_.active(); }
  void stop() override;

 private:
  uint8_t pin_;
  uint8_t channel_;
  ToneSequencer seq_;
  uint16_t current_ = 0;
};

/// Light sensor on an ADC pin, scaled to 0..1023 (brighter = larger).
class AnalogLight : public IAmbientLight {
 public:
  /// `inverted`: the reading falls with more light (an LDR to ground).
  AnalogLight(uint8_t pin, bool inverted) : pin_(pin), inverted_(inverted) {}
  int16_t read() override;

 private:
  uint8_t pin_;
  bool inverted_;
  bool configured_ = false;
};

/// No battery on the board: always "not present" (the app then treats the
/// device as running from external power, core/power_source.h).
class NoBattery : public IBattery {
 public:
  BatteryInfo read() override { return BatteryInfo{}; }
};

// --- Flash ------------------------------------------------------------------------

/// The flash regions the app uses (partitions_esp32_4MB.csv).
enum class FlashRegion : uint8_t {
  Settings,  ///< data partition "pocket_cfg": settings + learned values
  PowerLog,  ///< data partition "pocket_log": wake / sleep records
  OtaStage,  ///< the inactive app slot (esp_ota_get_next_update_partition)
};

/// INorFlash over a flash partition (esp_partition_*), found on first use.
class Esp32PartitionFlash : public INorFlash {
 public:
  explicit Esp32PartitionFlash(FlashRegion region) : region_(region) {}
  uint32_t size() override;
  uint32_t sectorSize() override { return kSectorSize; }
  bool read(uint32_t addr, void* dst, size_t size) override;
  bool program(uint32_t addr, const void* src, size_t size) override;
  bool eraseSector(uint32_t addr) override;

  static constexpr uint32_t kSectorSize = 4096;

 private:
  const esp_partition_t* partition();
  bool inRegion(const esp_partition_t* p, uint32_t addr, size_t size) const;

  FlashRegion region_;
  const esp_partition_t* part_ = nullptr;
  bool looked_ = false;
};

/// Largest firmware image (= one app slot of partitions_esp32_4MB.csv).
constexpr uint32_t kMaxImageSize = 0x1C0000;

// --- Firmware update -----------------------------------------------------------

/// Activates the image staged in the inactive app slot: hashes it read back
/// from flash, checks the image header, lets the IDF validate it while
/// switching the boot slot (esp_ota_set_boot_partition()) and restarts.
/// Returns only on failure; the running firmware stays in charge then.
class Esp32OtaInstaller : public IOtaInstaller {
 public:
  OtaError install(const OtaManifest& m) override;
};

/// ECDSA P-256 signature check (mbedtls of the IDF) with a PEM public key.
class Esp32SignatureVerifier : public ISignatureVerifier {
 public:
  explicit Esp32SignatureVerifier(const char* publicKeyPem) : pem_(publicKeyPem) {}
  bool verify(const uint8_t* message, size_t length, const uint8_t* sig,
              size_t sigLength) override;

 private:
  const char* pem_;
};

/// 8-bit capable heap: free bytes, largest free block, lowest free since
/// boot.
void heapStats(uint32_t& freeBytes, uint32_t& largest, uint32_t& minFree);

}  // namespace esp32
}  // namespace pocket
