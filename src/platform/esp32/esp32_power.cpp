// ESP32: deep sleep / wake cause, task watchdog, wall clock and the RTC
// memory state store.

#include <Arduino.h>
#include <driver/gpio.h>
#include <driver/rtc_io.h>
#include <esp32-hal-matrix.h>
#include <esp_attr.h>
#include <esp_heap_caps.h>
#include <esp_ota_ops.h>
#include <esp_sleep.h>
#include <esp_system.h>
#include <esp_task_wdt.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

#include "platform/esp32/esp32_board.h"
#include "platform/persist.h"

namespace pocket {
namespace esp32 {

namespace {

// --- RTC memory layout -------------------------------------------------------------

constexpr size_t kMarkerReserve = 64;
constexpr uint32_t kMarkerMagic = 0x434C4B45;  // "CLKE"

/// Clock validity, kept next to the state store. A power-on clears RTC
/// memory to garbage, which the CRC rejects.
struct ClockMarker {
  uint32_t magic;
  uint8_t clockValid;
  uint8_t reserved[3];
  uint32_t crc;  ///< CRC-32 of the bytes before it
};
static_assert(sizeof(ClockMarker) <= kMarkerReserve, "clock marker too large");

RTC_NOINIT_ATTR uint8_t g_rtc[kMarkerReserve + kRtcStoreBytes];

/// The system time is only trusted after this (2020-01-01): a reset that
/// lost the RTC time counts from 1970 again.
constexpr time_t kMinValidEpoch = 1577836800;

bool g_watchdog = false;

uint32_t markerCrc(const ClockMarker& m) { return crc32(&m, offsetof(ClockMarker, crc)); }

ClockMarker loadMarker() {
  ClockMarker m;
  memcpy(&m, g_rtc, sizeof m);
  if (m.magic != kMarkerMagic || m.crc != markerCrc(m)) {
    memset(&m, 0, sizeof m);
    m.magic = kMarkerMagic;
  }
  return m;
}

void storeMarker(ClockMarker m) {
  m.magic = kMarkerMagic;
  m.crc = markerCrc(m);
  memcpy(g_rtc, &m, sizeof m);
}

bool validPin(int8_t pin) { return pin >= 0 && GPIO_IS_VALID_OUTPUT_GPIO(pin); }

/// Drives `pin` to `level` as a plain GPIO (detached from LEDC / SPI) and
/// holds it through deep sleep.
void holdPin(int8_t pin, uint8_t level) {
  if (!validPin(pin)) return;
  pinMatrixOutDetach(static_cast<uint8_t>(pin), false, false);
  pinMode(pin, OUTPUT);
  digitalWrite(pin, level);
  gpio_hold_en(static_cast<gpio_num_t>(pin));
}

/// Releases a pin held through deep sleep at the level it was held at: the
/// output latch is written while the pad is still latched, so the pin does
/// not float until the board code drives it.
void releasePin(int8_t pin, uint8_t level) {
  if (!validPin(pin)) return;
  pinMode(pin, OUTPUT);
  digitalWrite(pin, level);
  gpio_hold_dis(static_cast<gpio_num_t>(pin));
}

bool g_firmwareConfirmed = false;

}  // namespace

// --- Free functions ----------------------------------------------------------------

void feedWatchdog() {
  if (g_watchdog) esp_task_wdt_reset();
}

void heapStats(uint32_t& freeBytes, uint32_t& largest, uint32_t& minFree) {
  freeBytes = static_cast<uint32_t>(heap_caps_get_free_size(MALLOC_CAP_8BIT));
  largest = static_cast<uint32_t>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
  minFree = static_cast<uint32_t>(heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT));
}

void confirmFirmware(uint32_t nowMs) {
  if (g_firmwareConfirmed || nowMs < kFirmwareConfirmMs) return;
  g_firmwareConfirmed = true;
  // Only an image fresh from OTA (PENDING_VERIFY) needs it; a USB-flashed
  // one (state UNDEFINED) would otherwise cost an otadata write per boot.
  esp_ota_img_states_t state;
  if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK &&
      state == ESP_OTA_IMG_PENDING_VERIFY) {
    esp_ota_mark_app_valid_cancel_rollback();
  }
}

// --- Esp32Power --------------------------------------------------------------------

void Esp32Power::begin() {
  // Pins held through the last deep sleep stay latched until released.
  gpio_deep_sleep_hold_dis();
  for (int8_t pin : cfg_.holdLow) releasePin(pin, LOW);
  for (int8_t pin : cfg_.holdHigh) releasePin(pin, HIGH);

  ClockMarker m = loadMarker();
  switch (esp_reset_reason()) {
    case ESP_RST_DEEPSLEEP:
      switch (esp_sleep_get_wakeup_cause()) {
        case ESP_SLEEP_WAKEUP_TIMER:
          cause_ = WakeCause::Timer;
          break;
        case ESP_SLEEP_WAKEUP_EXT0:
        case ESP_SLEEP_WAKEUP_EXT1:
          cause_ = WakeCause::Button;
          break;
        default:
          cause_ = WakeCause::Timer;  // spurious: a background wake is harmless
          break;
      }
      break;
    case ESP_RST_TASK_WDT:
    case ESP_RST_INT_WDT:
    case ESP_RST_WDT:
      cause_ = WakeCause::Watchdog;
      break;
    case ESP_RST_POWERON:
    case ESP_RST_BROWNOUT:
      cause_ = WakeCause::PowerOn;
      m.clockValid = 0;  // RTC memory and time did not survive
      break;
    default:
      cause_ = WakeCause::PowerOn;  // reset button (EN), panic, esp_restart()
      break;
  }
  storeMarker(m);

  // Task watchdog on the Arduino loop task (setup() and loop() run in it).
  // esp_task_wdt_init() reconfigures the already running TWDT in IDF 4.4.
  esp_task_wdt_init(kWatchdogSec, true);
  g_watchdog = esp_task_wdt_add(nullptr) == ESP_OK;
}

void Esp32Power::sleep(uint32_t seconds) {
  if (seconds < 2) seconds = 2;
  // Wait (bounded) until the wake pin is released, so lifting the finger
  // that sent the device to sleep does not wake it again.
  if (cfg_.wakePin >= 0) {
    const uint32_t start = ::millis();
    pinMode(cfg_.wakePin, INPUT);
    while (digitalRead(cfg_.wakePin) == cfg_.wakeLevel && ::millis() - start < 2000) {
      feedWatchdog();
      delay(10);
    }
  }
  // Reaching sleep proves the firmware runs: a deep-sleep wake would
  // otherwise count as a failed first boot and roll an OTA image back.
  confirmFirmware(kFirmwareConfirmMs);
  for (int8_t pin : cfg_.holdLow) holdPin(pin, LOW);
  for (int8_t pin : cfg_.holdHigh) holdPin(pin, HIGH);
  gpio_deep_sleep_hold_en();
  Serial.flush();

  // The state store and the clock marker live in RTC slow memory (the IDF
  // keeps it powered when it holds data anyway; make it explicit).
  esp_sleep_pd_config(ESP_PD_DOMAIN_RTC_SLOW_MEM, ESP_PD_OPTION_ON);
  esp_sleep_enable_timer_wakeup(static_cast<uint64_t>(seconds) * 1000000ull);
  if (cfg_.wakePin >= 0 && rtc_gpio_is_valid_gpio(static_cast<gpio_num_t>(cfg_.wakePin))) {
    esp_sleep_enable_ext0_wakeup(static_cast<gpio_num_t>(cfg_.wakePin), cfg_.wakeLevel);
  }
  esp_deep_sleep_start();
}

// --- Esp32Clock --------------------------------------------------------------------

uint32_t Esp32Clock::millis() { return ::millis(); }

int64_t Esp32Clock::nowEpoch() {
  if (loadMarker().clockValid == 0) return 0;
  const time_t now = time(nullptr);
  return now < kMinValidEpoch ? 0 : static_cast<int64_t>(now);
}

void Esp32Clock::setEpoch(int64_t epoch) {
  timeval tv;
  tv.tv_sec = static_cast<time_t>(epoch);
  tv.tv_usec = 0;
  settimeofday(&tv, nullptr);
  ClockMarker m = loadMarker();
  m.clockValid = 1;
  storeMarker(m);
}

// --- Esp32RtcStore -----------------------------------------------------------------

size_t Esp32RtcStore::capacity() const { return kRtcStoreBytes; }

bool Esp32RtcStore::read(size_t offset, void* dst, size_t size) {
  if (offset > capacity() || size > capacity() - offset) return false;
  memcpy(dst, g_rtc + kMarkerReserve + offset, size);
  return true;
}

bool Esp32RtcStore::write(size_t offset, const void* src, size_t size) {
  if (offset > capacity() || size > capacity() - offset) return false;
  memcpy(g_rtc + kMarkerReserve + offset, src, size);
  return true;
}

}  // namespace esp32
}  // namespace pocket

// The Arduino core (esp32-hal-misc.c) marks every image valid before setup()
// unless this returns true; confirmFirmware() does it once the image proved
// itself.
extern "C" bool verifyRollbackLater() { return true; }
