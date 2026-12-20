// Clock, power, persistence and heap of the Zephyr platform layer
// (zephyr_platform.h).

#include "zephyr_platform.h"

#include <string.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/hwinfo.h>
#include <zephyr/drivers/retained_mem.h>
#include <zephyr/drivers/rtc.h>
#include <zephyr/drivers/watchdog.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/sys/timeutil.h>

#if defined(CONFIG_SYS_HEAP_RUNTIME_STATS) && defined(CONFIG_COMMON_LIBC_MALLOC)
#include <zephyr/sys/mem_stats.h>
// lib/libc/common (not exported as a public header).
extern "C" int malloc_runtime_stats_get(struct sys_memory_stats* stats);
#define POCKET_HEAP_STATS 1
#endif

LOG_MODULE_REGISTER(pocket_platform, LOG_LEVEL_INF);

namespace pocket {
namespace zp {

namespace {

/// nullptr-safe device_is_ready() (a function, so constant device pointers
/// do not trigger -Waddress).
bool isReady(const struct device* dev) { return dev != nullptr && device_is_ready(dev); }

#if DT_NODE_HAS_STATUS_OKAY(DT_ALIAS(rtc)) && defined(CONFIG_RTC)
const struct device* const kRtc = DEVICE_DT_GET(DT_ALIAS(rtc));
#else
const struct device* const kRtc = nullptr;
#endif

#if DT_NODE_HAS_STATUS_OKAY(DT_ALIAS(watchdog0)) && defined(CONFIG_WATCHDOG)
const struct device* const kWatchdog = DEVICE_DT_GET(DT_ALIAS(watchdog0));
#else
const struct device* const kWatchdog = nullptr;
#endif

#if DT_NODE_HAS_STATUS_OKAY(DT_CHOSEN(zephyr_state_store)) && defined(CONFIG_RETAINED_MEM)
const struct device* const kStateStore = DEVICE_DT_GET(DT_CHOSEN(zephyr_state_store));
#else
const struct device* const kStateStore = nullptr;
#endif

/// Watchdog period.
constexpr uint32_t kWatchdogMs = 45 * 1000;

#if DT_NODE_HAS_STATUS_OKAY(DT_CHOSEN(zephyr_state_store)) && defined(CONFIG_RETAINED_MEM)
// The retained_mem device is the store; no RAM copy needed.
uint8_t g_ramStore[1];
#else
/// Fallback state store (native_sim): survives nothing but keeps the app
/// working. PersistentState + header is about 6.6 KB.
uint8_t g_ramStore[8 * 1024];
#endif

}  // namespace

// --- Clock -------------------------------------------------------------------

void ZephyrClock::begin() {
  // A battery-backed RTC keeps the wall clock across power loss.
  if (!isReady(kRtc)) return;
#ifdef CONFIG_RTC
  struct rtc_time t;
  if (rtc_get_time(kRtc, &t) != 0) return;
  const int64_t epoch = timeutil_timegm64(rtc_time_to_tm(&t));
  // An RTC that lost power reads its reset value (year 2000 or so).
  if (epoch > 1735689600) setLocal(epoch);
#endif
}

uint32_t ZephyrClock::millis() { return k_uptime_get_32(); }

int64_t ZephyrClock::nowEpoch() {
  if (epochAtUptimeMs_ == 0) return 0;
  return (epochAtUptimeMs_ + k_uptime_get()) / 1000;
}

void ZephyrClock::setLocal(int64_t epoch) {
  epochAtUptimeMs_ = epoch * 1000 - k_uptime_get();
}

void ZephyrClock::setEpoch(int64_t epoch) {
  setLocal(epoch);
#ifdef CONFIG_RTC
  if (!isReady(kRtc)) return;
  const time_t t = static_cast<time_t>(epoch);
  struct tm tm;
  if (gmtime_r(&t, &tm) == nullptr) return;
  struct rtc_time rt = {};
  rt.tm_sec = tm.tm_sec;
  rt.tm_min = tm.tm_min;
  rt.tm_hour = tm.tm_hour;
  rt.tm_mday = tm.tm_mday;
  rt.tm_mon = tm.tm_mon;
  rt.tm_year = tm.tm_year;
  rt.tm_wday = tm.tm_wday;
  rt.tm_yday = tm.tm_yday;
  rt.tm_isdst = -1;
  if (rtc_set_time(kRtc, &rt) != 0) LOG_WRN("rtc_set_time failed");
#endif
}

// --- Power -------------------------------------------------------------------

void ZephyrPower::begin() {
  uint32_t cause = 0;
  if (hwinfo_get_reset_cause(&cause) == 0) {
    if (cause & RESET_WATCHDOG) {
      cause_ = WakeCause::Watchdog;
    } else if (cause & RESET_LOW_POWER_WAKE) {
#ifdef CONFIG_POCKET_DEEP_SLEEP
      cause_ = deepSleepWakeCause();
#else
      cause_ = WakeCause::Timer;
#endif
    } else {
      cause_ = WakeCause::PowerOn;
    }
    hwinfo_clear_reset_cause();
  }
#ifdef CONFIG_WATCHDOG
  if (isReady(kWatchdog)) {
    struct wdt_timeout_cfg cfg = {};
    cfg.window.min = 0;
    cfg.window.max = kWatchdogMs;
    cfg.flags = WDT_FLAG_RESET_SOC;
    wdtChannel_ = wdt_install_timeout(kWatchdog, &cfg);
    if (wdtChannel_ < 0 || wdt_setup(kWatchdog, WDT_OPT_PAUSE_HALTED_BY_DBG) != 0) {
      LOG_WRN("watchdog not started");
      wdtChannel_ = -1;
    }
  }
#endif
}

void ZephyrPower::sleep(uint32_t seconds) {
#ifdef CONFIG_POCKET_DEEP_SLEEP
  deepSleep(seconds);
#else
  // Mains boards: the app sleeps only when a board without a fuel gauge
  // is forced to the battery rules (mains mode off).
  awakeWait(seconds);
#endif
}

void ZephyrPower::awakeWait(uint32_t seconds) {
  // Waiting in slices keeps the watchdog fed.
  const int64_t end = k_uptime_get() + static_cast<int64_t>(seconds) * 1000;
  while (k_uptime_get() < end) {
    feedWatchdog();
    k_msleep(1000);
  }
  cause_ = WakeCause::Timer;
}

void ZephyrPower::stopWatchdog() {
#ifdef CONFIG_WATCHDOG
  if (wdtChannel_ >= 0 && wdt_disable(kWatchdog) == 0) wdtChannel_ = -1;
#endif
}

void ZephyrPower::feedWatchdog() {
#ifdef CONFIG_WATCHDOG
  if (wdtChannel_ >= 0) wdt_feed(kWatchdog, wdtChannel_);
#endif
}

// --- Persistence ---------------------------------------------------------------

ZephyrStateStore::ZephyrStateStore() : dev_(kStateStore) {}

const struct device* ZephyrStateStore::device() const {
  // Checked on use: static constructors may run before device init.
  return dev_ != nullptr && device_is_ready(dev_) ? dev_ : nullptr;
}

size_t ZephyrStateStore::capacity() const {
#ifdef CONFIG_RETAINED_MEM
  if (device() != nullptr) return static_cast<size_t>(retained_mem_size(dev_));
#endif
  return sizeof g_ramStore;
}

bool ZephyrStateStore::read(size_t offset, void* dst, size_t size) {
  if (offset > capacity() || size > capacity() - offset) return false;
#ifdef CONFIG_RETAINED_MEM
  if (device() != nullptr) return retained_mem_read(dev_, offset, static_cast<uint8_t*>(dst), size) == 0;
#endif
  memcpy(dst, g_ramStore + offset, size);
  return true;
}

bool ZephyrStateStore::write(size_t offset, const void* src, size_t size) {
  if (offset > capacity() || size > capacity() - offset) return false;
#ifdef CONFIG_RETAINED_MEM
  if (device() != nullptr) {
    return retained_mem_write(dev_, offset, static_cast<const uint8_t*>(src), size) == 0;
  }
#endif
  memcpy(g_ramStore + offset, src, size);
  return true;
}

ZephyrNorFlash::ZephyrNorFlash(int areaId) : areaId_(areaId) {}

bool ZephyrNorFlash::open() {
  if (fa_ != nullptr) return true;
  if (areaId_ < 0) return false;
  if (flash_area_open(static_cast<uint8_t>(areaId_), &fa_) != 0) {
    fa_ = nullptr;
    return false;
  }
  struct flash_sector sector;
  uint32_t count = 1;
  // -ENOMEM only says there are more sectors than the one requested.
  const int rc = flash_area_get_sectors(areaId_, &count, &sector);
  if ((rc != 0 && rc != -ENOMEM) || count == 0) {
    flash_area_close(fa_);
    fa_ = nullptr;
    return false;
  }
  sectorSize_ = static_cast<uint32_t>(sector.fs_size);
  return true;
}

uint32_t ZephyrNorFlash::size() {
  if (!open()) return 0;
  return static_cast<uint32_t>(fa_->fa_size) / sectorSize_ * sectorSize_;
}

uint32_t ZephyrNorFlash::sectorSize() { return open() ? sectorSize_ : 0; }

bool ZephyrNorFlash::read(uint32_t addr, void* dst, size_t size) {
  return open() && flash_area_read(fa_, addr, dst, size) == 0;
}

bool ZephyrNorFlash::program(uint32_t addr, const void* src, size_t size) {
  return open() && flash_area_write(fa_, addr, src, size) == 0;
}

bool ZephyrNorFlash::eraseSector(uint32_t addr) {
  return open() && addr % sectorSize_ == 0 && flash_area_erase(fa_, addr, sectorSize_) == 0;
}

// --- Heap --------------------------------------------------------------------

void heapStats(uint32_t& freeBytes, uint32_t& largest, uint32_t& minFree) {
  freeBytes = largest = minFree = 0;
#ifdef POCKET_HEAP_STATS
  struct sys_memory_stats s;
  if (malloc_runtime_stats_get(&s) == 0) {
    freeBytes = static_cast<uint32_t>(s.free_bytes);
    // sys_heap has no cheap largest-block query; the free total is an
    // upper bound.
    largest = freeBytes;
    minFree = static_cast<uint32_t>(s.free_bytes + s.allocated_bytes - s.max_allocated_bytes);
  }
#endif
}

}  // namespace zp
}  // namespace pocket
