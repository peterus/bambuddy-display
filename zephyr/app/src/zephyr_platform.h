#pragma once
// The platform layer of the Zephyr track: the interfaces of the shared code
// (src/platform/platform.h, src/platform/touch.h, src/ui/panel.h,
// src/net/bambuddy_http_client.h) on standard Zephyr APIs only. Everything
// board specific (pins, controllers, the helper MCU) is in the devicetree
// and in drivers (zephyr/boards, zephyr/drivers); this file only looks up
// devices by chosen node or alias:
//
//   zephyr,display      display API        ZephyrPanel
//   alias backlight     LED API            ZephyrPanel brightness
//   (any input device)  input subsystem    ZephyrTouch
//   alias buzzer0       buzzer API         ZephyrBuzzer (Output::Buzzer)
//   alias speaker0      buzzer API         ZephyrBuzzer (Output::Speaker)
//   alias fuel-gauge0   fuel_gauge API     ZephyrBattery
//   alias rtc           RTC API            ZephyrClock wall clock
//   alias watchdog0     watchdog API       ZephyrPower
//   zephyr,state-store  retained_mem API   ZephyrStateStore
//   partitions          flash_map API      ZephyrNorFlash
//
// A missing node turns the feature off (no buzzer, no battery, ...), so the
// same code runs on native_sim and on every board.
//
// Everything is called from one thread (main);
// only ZephyrTouch is fed from the input thread (atomic snapshot), and
// ZephyrLock guards what the shell thread shares with main
// (src/app/config_service.h).

#include <stddef.h>
#include <stdint.h>

#include <zephyr/kernel.h>

#include "frame_sync.h"
#include "core/device_config.h"
#include "net/bambuddy_http_client.h"
#include "platform/platform.h"
#include "platform/tone.h"
#include "platform/touch.h"
#include "ui/panel.h"

struct device;
struct flash_area;
struct input_event;

namespace pocket {
namespace zp {

// --- Clock -------------------------------------------------------------------

class ZephyrClock : public IClock {
 public:
  void begin();
  uint32_t millis() override;
  int64_t nowEpoch() override;
  void setEpoch(int64_t epoch) override;

 private:
  /// Sets the software clock only (the RTC already has the time).
  void setLocal(int64_t epoch);

  int64_t epochAtUptimeMs_ = 0;  ///< epoch * 1000 - uptime ms; 0 = not set
};

// --- Network -----------------------------------------------------------------

/// Station on the default Wi-Fi interface (net_mgmt Wi-Fi API), DHCPv4.
/// The network comes from the device config (setCredentials(), copied).
class ZephyrWifi : public IWifi {
 public:
  WifiResult join(const WifiAp* hint, uint32_t timeoutMs) override;
  void disconnect() override;
  bool currentAp(WifiAp& out) override;
  bool isConnected() override;
  int16_t rssi() override;
  const char* ssid() override { return ssid_; }
  void setCredentials(const char* ssid, const char* password) override;
  /// Active scan of all channels (NET_REQUEST_WIFI_SCAN).
  bool scan(WifiScanList& out, uint32_t timeoutMs) override;
  void powerOff() override;
  bool localIp(char* buf, size_t size) override;

 private:
  char ssid_[kWifiSsidMax + 1] = {};
  char password_[kWifiPasswordMax + 1] = {};
};

/// One SNTP query (Zephyr SNTP client, DNS via getaddrinfo) to the
/// configured server (setServer()), then CONFIG_POCKET_NTP_FALLBACK_SERVER.
class ZephyrTimeSync : public ITimeSync {
 public:
  bool sync(uint32_t timeoutMs, int64_t& epochOut) override;
  void setServer(const char* host) override;

 private:
  char server_[kNtpServerMax + 1] = {};
};

/// ILock on a Zephyr mutex (defined with K_MUTEX_DEFINE by the owner).
class ZephyrLock : public ILock {
 public:
  explicit ZephyrLock(struct k_mutex* m) : m_(m) {}
  void lock() override { k_mutex_lock(m_, K_FOREVER); }
  void unlock() override { k_mutex_unlock(m_); }

 private:
  struct k_mutex* m_;
};

/// Plain TCP over the BSD socket API (zsock_*), non-blocking with one
/// deadline per exchange (connect() to stop()). Reads are buffered.
class ZephyrTcpConnection : public ITcpConnection {
 public:
  ~ZephyrTcpConnection() override { stop(); }
  bool linkUp() override;
  bool connect(const char* host, uint16_t port, uint32_t timeoutMs) override;
  bool write(const char* data, size_t length) override;
  bool timedOut() const override { return timedOut_; }
  void stop() override;
  int read() override;
  size_t readBytes(char* buffer, size_t length) override;

 private:
  /// Refills buf_; false on EOF, error or timeout.
  bool fill();
  bool waitFor(short events);

  int fd_ = -1;
  int64_t deadline_ = 0;  ///< k_uptime_get() deadline of the exchange
  bool timedOut_ = false;
  uint8_t buf_[512];
  size_t len_ = 0;
  size_t pos_ = 0;
};

/// The phone setup server's socket (app/phone_setup.h): IPv4 on all
/// interfaces, everything non-blocking, one accepted connection at a time.
class ZephyrTcpListener : public ITcpListener {
 public:
  ~ZephyrTcpListener() override { close(); }
  bool open(uint16_t port) override;
  void close() override;
  void stopListening() override;
  bool accept() override;
  int read(void* buf, size_t size) override;
  int write(const void* data, size_t size) override;
  void drop() override;

 private:
  int listenFd_ = -1;
  int connFd_ = -1;
};

/// sys_csrand_get() (the ESP32's hardware RNG); false without a CSPRNG.
class ZephyrRandom : public IRandom {
 public:
  bool fill(void* buf, size_t size) override;
};

// --- Power -------------------------------------------------------------------

class ZephyrPower : public IPower {
 public:
  /// Reads the reset cause (hwinfo) and starts the watchdog.
  void begin();
  WakeCause wakeCause() override { return cause_; }
  /// CONFIG_POCKET_DEEP_SLEEP (battery boards): ESP32-S3 deep sleep with
  /// timer and touch wake; does not return (the chip restarts). Otherwise
  /// (mains boards, native_sim) it waits awake with the display off.
  void sleep(uint32_t seconds) override;
  void setMotionWake(const MotionWake& /*m*/) override {}
  void feedWatchdog() override;
  /// Disarms the watchdog (the app gives up, e.g. without a display).
  void stopWatchdog();
  bool usbHostActive() override { return false; }

 private:
  /// Waits `seconds` with the watchdog fed; then a timer wake.
  void awakeWait(uint32_t seconds);
#ifdef CONFIG_POCKET_DEEP_SLEEP
  // zephyr_sleep.cpp; returns only if the timer wake could not be set.
  void deepSleep(uint32_t seconds);
  /// Timer or touch (Button) after a wake from deep sleep.
  static WakeCause deepSleepWakeCause();
#endif

  WakeCause cause_ = WakeCause::PowerOn;
  int wdtChannel_ = -1;
};

// --- Persistence ---------------------------------------------------------------

/// App state across resets: a retained_mem device (chosen
/// zephyr,state-store), else plain RAM (lost on reset).
class ZephyrStateStore : public IStateStore {
 public:
  ZephyrStateStore();
  size_t capacity() const override;
  bool read(size_t offset, void* dst, size_t size) override;
  bool write(size_t offset, const void* src, size_t size) override;

 private:
  const struct device* device() const;

  const struct device* dev_;
};

/// A fixed flash partition through the flash_map API.
class ZephyrNorFlash : public INorFlash {
 public:
  /// `areaId` from PARTITION_ID(), or -1 (no flash: size() is 0).
  explicit ZephyrNorFlash(int areaId);
  uint32_t size() override;
  uint32_t sectorSize() override;
  bool read(uint32_t addr, void* dst, size_t size) override;
  bool program(uint32_t addr, const void* src, size_t size) override;
  bool eraseSector(uint32_t addr) override;

 private:
  bool open();

  int areaId_;
  const struct flash_area* fa_ = nullptr;
  uint32_t sectorSize_ = 0;
};

// --- Input / output ------------------------------------------------------------

/// Pointer input from the input subsystem (any device reporting
/// INPUT_ABS_X/Y + INPUT_BTN_TOUCH, e.g. goodix,gt911). Capacitive panels
/// report pixels, so there is no calibration.
class ZephyrPanel;

class ZephyrTouch : public ITouch {
 public:
  /// `panel`: the picture the touches belong to; they are only flipped when
  /// the panel flips its picture too (not in direct mode).
  ZephyrTouch(int16_t width, int16_t height, const ZephyrPanel* panel = nullptr)
      : width_(width), height_(height), panel_(panel) {}
  TouchSample read() override;
  void setFlipped(bool flipped) override;

  /// From the input thread.
  static void onEvent(struct input_event* evt, void* user);
  /// Waits up to `timeoutMs` for a report that changed the pointer (press,
  /// move, release) since the last wait; true if one came. The main loop
  /// sleeps on it, so a touch is handled at once, not after its sleep.
  static bool waitEvent(int32_t timeoutMs);

 private:
  int16_t width_;
  int16_t height_;
  const ZephyrPanel* panel_;
  bool flipped_ = false;
};

/// The shared beep patterns (platform/tone.h) on the buzzer API: the buzzer
/// (alias buzzer0; on the CrowPanel a gpio-buzzer on a line of the helper
/// MCU, which plays its own pitch and ignores the volume) or the speaker
/// (alias speaker0; the I2S speaker of the CrowPanel, pitch and volume).
class ZephyrBuzzer : public IBuzzer {
 public:
  enum class Output : uint8_t { Buzzer, Speaker };

  explicit ZephyrBuzzer(Output out = Output::Buzzer) : out_(out) {}
  void begin();
  /// The device is there and ready (else every call is a no-op).
  bool ready() const { return ready_; }
  void play(BeepPattern p) override;
  void update() override;
  bool busy() override { return seq_.active(); }
  void stop() override;
  /// buzzer_set_volume(), only when it changed.
  void setVolume(uint8_t percent) override;

 private:
  void set(uint16_t freqHz);

  Output out_;
  const struct device* dev_ = nullptr;
  ToneSequencer seq_;
  uint16_t freq_ = 0;    ///< what the buzzer plays now, 0 = silent
  uint8_t volume_ = 0;   ///< last level set, 0 = none yet (driver default)
  bool ready_ = false;
};

/// Fuel gauge (alias fuel-gauge0) through the fuel_gauge API. A MAX17048
/// has no current sense: charging comes from its charge rate (CRATE, read
/// over I2C; core/charge_rate.h). A MAX17043 has no rate either: read()
/// hands over the fine state of charge, the app measures the rate.
class ZephyrBattery : public IBattery {
 public:
  BatteryInfo read() override;

 private:
  bool charging_ = false;  ///< last charge-rate decision (hysteresis)
};

/// The panel behind chosen zephyr,display (display API), backlight via the
/// LED API (alias backlight).
///
/// Direct mode (CONFIG_POCKET_PANEL_DIRECT): a driver that keeps two frame
/// buffers and shows the back one after a complete display_write() (the
/// ESP32-S3 RGB driver with two frame buffers) lends them to LVGL through
/// frameBuffers(): LVGL renders into the hidden one, present() shows it with
/// a no-copy write. Only display_get_framebuffer() and display_write() are
/// used. The 180-degree flip needs the band path (the RGB driver cannot
/// rotate): in direct mode the app hides the setting (GuiCaps::flip) and
/// the panel and the touch both ignore it.
class ZephyrPanel : public ui::Panel {
 public:
  ZephyrPanel();
  int width() const override { return width_; }
  int height() const override { return height_; }
  void wake() override;
  void sleep() override;
  void setBacklight(bool on) override;
  void setBrightness(uint8_t percent) override;
  void setFlipped(bool flipped) override;
  void push(int x, int y, int w, int h, ui::Color* pixels) override;
  bool frameBuffers(void*& first, void*& second) override;
  void present(void* frameBuffer) override;
  void prepareFrame() override;
  bool syncsAreas() const override { return direct_; }
  /// syncArea() copies by DMA (CONFIG_POCKET_PANEL_SYNC_DMA, a channel).
  bool syncByDma() const { return sync_.dma(); }
  void syncArea(void* frameBuffer, int x, int y, int w, int h) override;

  bool ready() const { return dev_ != nullptr; }
  /// Direct mode is available (CONFIG_POCKET_PANEL_DIRECT, a driver with
  /// two frame buffers, native RGB565): frameBuffers() succeeds. Probes the
  /// driver on the first call (shows its back buffer once). Without direct
  /// mode the panel can rotate (band path), with it not.
  bool directCapable();
  /// LVGL renders into the driver's frame buffers (frameBuffers() succeeded).
  bool direct() const { return direct_; }

 private:
  void applyBacklight();
  /// Writes and shows the whole frame `fb` (no copy when it is the driver's
  /// back buffer). False if the driver refused (flip timeout).
  bool writeFrame(void* fb);
  /// Returns once the panel no longer scans out `fb`; false on timeout.
  bool waitHidden(void* fb);

  const struct device* dev_;
  void* fb_[2] = {nullptr, nullptr};  ///< direct mode: the driver's frame buffers
  FrameSync sync_;                    ///< direct mode: syncArea()'s copies
  bool direct_ = false;
  bool probed_ = false;     ///< directCapable() ran
  bool presented_ = false;  ///< a frame was shown since the last prepareFrame()
  int width_ = 0;
  int height_ = 0;
  bool flipped_ = false;
  bool swapBytes_ = false;  ///< the display only takes big-endian RGB565
  bool backlightOn_ = false;
  uint8_t brightness_ = 100;
};

/// Heap figures for the info page (libc heap).
void heapStats(uint32_t& freeBytes, uint32_t& largest, uint32_t& minFree);

}  // namespace zp
}  // namespace pocket
