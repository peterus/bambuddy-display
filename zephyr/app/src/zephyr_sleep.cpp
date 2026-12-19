// Deep sleep of the battery boards (CONFIG_POCKET_DEEP_SLEEP,
// docs/zephyr.md "Deep sleep"): ESP32-S3 deep sleep with a timer wake and a
// touch wake on the GT911's INT line. The chip restarts on wake; the app
// state survives in the retained RAM (RTC slow memory), the wall clock in
// the board's RTC.
//
// Zephyr has no portable timer wake: sys_poweroff() plus
// esp_sleep_enable_timer_wakeup() from the HAL, as in Zephyr's
// samples/boards/espressif/deep_sleep. The touch wake is the GPIO API's
// GPIO_INT_WAKEUP flag, which the ESP32 GPIO driver turns into an ext1 wake
// (RTC GPIO, wake on high).

#include "zephyr_platform.h"

#ifdef CONFIG_POCKET_DEEP_SLEEP

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/poweroff.h>

#include <esp_sleep.h>

#include "platform/gt911_config.h"

LOG_MODULE_REGISTER(pocket_sleep, LOG_LEVEL_INF);

namespace pocket {
namespace zp {

namespace {

#define POCKET_TOUCH_NODE DT_CHOSEN(zephyr_touch)

#if DT_NODE_HAS_STATUS_OKAY(POCKET_TOUCH_NODE) && \
    DT_NODE_HAS_COMPAT(POCKET_TOUCH_NODE, goodix_gt911) && \
    DT_NODE_HAS_PROP(POCKET_TOUCH_NODE, irq_gpios)
#define POCKET_TOUCH_WAKE 1
const struct i2c_dt_spec kTouchI2c = I2C_DT_SPEC_GET(POCKET_TOUCH_NODE);
const struct gpio_dt_spec kTouchInt = GPIO_DT_SPEC_GET(POCKET_TOUCH_NODE, irq_gpios);
#endif

/// How long a finger still on the panel may delay the sleep (it would
/// wake the device at once).
constexpr int64_t kReleaseWaitMs = 2000;
/// The controller restarts its scan after a new configuration.
constexpr int32_t kConfigSettleMs = 100;

#ifdef POCKET_TOUCH_WAKE
/// Sets the GT911's INT trigger to "high level" if it is not yet
/// (src/platform/gt911_config.h). False if the controller did not answer.
bool setLevelTrigger() {
  uint8_t msg[2 + kGt911ConfigBlock];
  uint8_t* const block = msg + 2;
  sys_put_be16(kGt911ConfigReg, msg);
  if (i2c_write_read_dt(&kTouchI2c, msg, 2, block, kGt911ConfigBlock) != 0) return false;
  if (!gt911SetIntTrigger(block, kGt911IntHighLevel)) {
    // Already set (the usual case), or a block that fails the checksum:
    // not written back.
    return gt911ConfigValid(block);
  }
  if (i2c_write_dt(&kTouchI2c, msg, sizeof msg) != 0) return false;
  LOG_INF("touch INT set to high level");
  k_msleep(kConfigSettleMs);
  return true;
}
#endif

/// Arms the touch wake. False (timer wake only) without a GT911 with an
/// INT line, if the controller does not answer, or if INT stays high
/// (a finger on the panel, or a stuck line) for kReleaseWaitMs.
bool armTouchWake(ZephyrPower& power) {
#ifdef POCKET_TOUCH_WAKE
  if (!i2c_is_ready_dt(&kTouchI2c) || !gpio_is_ready_dt(&kTouchInt)) return false;
  if (!setLevelTrigger()) {
    LOG_WRN("touch controller not answering: timer wake only");
    return false;
  }
  const int64_t end = k_uptime_get() + kReleaseWaitMs;
  while (gpio_pin_get_dt(&kTouchInt) != 0) {
    if (k_uptime_get() >= end) {
      LOG_WRN("touch INT still high: timer wake only");
      return false;
    }
    power.feedWatchdog();
    k_msleep(20);
  }
  // The board pulls INT down as well; the internal pull-down keeps the pin
  // defined should that ever be missing.
  return gpio_pin_configure_dt(&kTouchInt, GPIO_INPUT | GPIO_PULL_DOWN | GPIO_INT_WAKEUP) == 0;
#else
  ARG_UNUSED(power);
  return false;
#endif
}

}  // namespace

void ZephyrPower::deepSleep(uint32_t seconds) {
  feedWatchdog();
  if (seconds == 0) seconds = 1;
  if (esp_sleep_enable_timer_wakeup(static_cast<uint64_t>(seconds) * 1000000u) != ESP_OK) {
    // Without the timer only a touch could end the sleep: stay awake.
    LOG_ERR("timer wake not set (%us): waiting awake", static_cast<unsigned>(seconds));
    awakeWait(seconds);
    return;
  }
  const bool touch = armTouchWake(*this);
  printk("deep sleep %us, wake on timer%s\n", static_cast<unsigned>(seconds),
         touch ? " or touch" : "");
  // Flush the deferred log, and give the UART FIFO time to drain (128
  // bytes at 115200 baud take 11 ms) before the chip powers down.
  LOG_PANIC();
  k_busy_wait(15 * 1000);
  // The watchdog (a TIMG timer) powers down with the digital domain; the
  // next boot starts it again.
  sys_poweroff();
}

WakeCause ZephyrPower::deepSleepWakeCause() {
  const uint32_t causes = esp_sleep_get_wakeup_causes();
  if (causes & BIT(ESP_SLEEP_WAKEUP_EXT1)) return WakeCause::Button;
  // Timer, or an unknown source: a background wake.
  return WakeCause::Timer;
}

}  // namespace zp
}  // namespace pocket

#endif  // CONFIG_POCKET_DEEP_SLEEP
