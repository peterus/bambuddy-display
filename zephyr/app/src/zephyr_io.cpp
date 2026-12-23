// Touch, buzzer, battery and panel of the Zephyr platform layer
// (zephyr_platform.h): input subsystem, buzzer, fuel_gauge, display and LED
// APIs. Devices are found by chosen node / alias only.

#include "zephyr_platform.h"
#include "perf.h"

#include "core/charge_rate.h"

#include <string.h>

#include <zephyr/cache.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/buzzer.h>
#include <zephyr/drivers/display.h>
#include <zephyr/drivers/fuel_gauge.h>
#include <zephyr/drivers/fuel_gauge/max17043.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/drivers/led.h>
#include <zephyr/input/input.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/byteorder.h>

LOG_MODULE_REGISTER(pocket_io, LOG_LEVEL_INF);

namespace pocket {
namespace zp {

namespace {

/// nullptr-safe device_is_ready() (a function, so constant device pointers
/// do not trigger -Waddress).
bool isReady(const struct device* dev) { return dev != nullptr && device_is_ready(dev); }

#if DT_NODE_HAS_STATUS_OKAY(DT_CHOSEN(zephyr_display))
const struct device* const kDisplay = DEVICE_DT_GET(DT_CHOSEN(zephyr_display));
#else
const struct device* const kDisplay = nullptr;
#endif

#if DT_NODE_HAS_STATUS_OKAY(DT_ALIAS(backlight)) && defined(CONFIG_LED)
const struct led_dt_spec kBacklight = LED_DT_SPEC_GET(DT_ALIAS(backlight));
constexpr bool kHasBacklight = true;
#else
constexpr bool kHasBacklight = false;
#endif

#if DT_NODE_HAS_STATUS_OKAY(DT_ALIAS(buzzer0)) && defined(CONFIG_BUZZER)
const struct device* const kBuzzer = DEVICE_DT_GET(DT_ALIAS(buzzer0));
#else
const struct device* const kBuzzer = nullptr;
#endif

#if DT_NODE_HAS_STATUS_OKAY(DT_ALIAS(speaker0)) && defined(CONFIG_BUZZER)
const struct device* const kSpeaker = DEVICE_DT_GET(DT_ALIAS(speaker0));
#else
const struct device* const kSpeaker = nullptr;
#endif

#if DT_NODE_HAS_STATUS_OKAY(DT_ALIAS(fuel_gauge0)) && defined(CONFIG_FUEL_GAUGE)
const struct device* const kFuelGauge = DEVICE_DT_GET(DT_ALIAS(fuel_gauge0));
#else
const struct device* const kFuelGauge = nullptr;
#endif

// The MAX17048 driver does not expose CRATE, the gauge's charge rate and
// the only charging signal of a gauge without current sense: read directly
// (docs/zephyr.md, "Battery variant").
#if DT_NODE_HAS_STATUS_OKAY(DT_ALIAS(fuel_gauge0)) && defined(CONFIG_FUEL_GAUGE) && \
    DT_NODE_HAS_COMPAT(DT_ALIAS(fuel_gauge0), maxim_max17048)
#define POCKET_MAX17048_CRATE 1
const struct i2c_dt_spec kGaugeI2c = I2C_DT_SPEC_GET(DT_ALIAS(fuel_gauge0));
constexpr uint8_t kMax17048Crate = 0x16;  ///< CRATE register, big-endian
#endif

// The MAX17043 has no CRATE either: its driver hands out the fine state of
// charge, and the app measures the rate from it over time (App::readBattery()).
#if DT_NODE_HAS_STATUS_OKAY(DT_ALIAS(fuel_gauge0)) && defined(CONFIG_FUEL_GAUGE) && \
    (DT_NODE_HAS_COMPAT(DT_ALIAS(fuel_gauge0), maxim_max17043) ||                    \
     DT_NODE_HAS_COMPAT(DT_ALIAS(fuel_gauge0), maxim_max17044))
#define POCKET_MAX17043_SOC 1
#endif

// Latest pointer state from the input thread: x | y << 16 and the button,
// plus a "was pressed since the last read" latch so a tap shorter than one
// loop pass is not lost.
atomic_t g_touchXY = ATOMIC_INIT(0);
atomic_t g_touchDown = ATOMIC_INIT(0);
atomic_t g_touchSeen = ATOMIC_INIT(0);
// Coordinates of the report being assembled (input thread only).
uint16_t g_pendingX = 0;
uint16_t g_pendingY = 0;
bool g_pendingDown = false;
// Given by a report that changed the pointer: ends the main loop's wait
// (ZephyrTouch::waitEvent()).
K_SEM_DEFINE(g_touchEvent, 0, 1);

}  // namespace

// --- Touch -------------------------------------------------------------------

void ZephyrTouch::onEvent(struct input_event* evt, void* /*user*/) {
  switch (evt->code) {
    case INPUT_ABS_X:
      g_pendingX = static_cast<uint16_t>(evt->value);
      break;
    case INPUT_ABS_Y:
      g_pendingY = static_cast<uint16_t>(evt->value);
      break;
    case INPUT_BTN_TOUCH:
      g_pendingDown = evt->value != 0;
      break;
    default:
      break;
  }
  if (!evt->sync) return;
  const atomic_val_t xy = static_cast<atomic_val_t>(g_pendingX | (uint32_t(g_pendingY) << 16));
  const atomic_val_t down = g_pendingDown ? 1 : 0;
  // A finger held still repeats its report: only a change wakes the loop.
  const bool moved = atomic_set(&g_touchXY, xy) != xy;
  const bool changed = (atomic_set(&g_touchDown, down) != down) || moved;
  if (g_pendingDown) atomic_set(&g_touchSeen, 1);
  if (changed) {
    perf::touchReport();
    k_sem_give(&g_touchEvent);
  }
}

bool ZephyrTouch::waitEvent(int32_t timeoutMs) {
  return k_sem_take(&g_touchEvent, K_MSEC(timeoutMs)) == 0;
}

// Every pointer device feeds the one touch state (a board has one panel).
void touchEvent(struct input_event* evt, void* user) { ZephyrTouch::onEvent(evt, user); }
INPUT_CALLBACK_DEFINE(NULL, touchEvent, NULL);

void ZephyrTouch::setFlipped(bool flipped) {
  // Same orientation as the picture: a panel in direct mode cannot rotate.
  flipped_ = flipped && !(panel_ != nullptr && panel_->direct());
}

TouchSample ZephyrTouch::read() {
  perf::touchTaken();
  TouchSample s;
  const uint32_t xy = static_cast<uint32_t>(atomic_get(&g_touchXY));
  const bool seen = atomic_set(&g_touchSeen, 0) != 0;
  const bool down = atomic_get(&g_touchDown) != 0;
  s.pressed = down || seen;
  // A tap within one pass gave the wake once: this pass hands on its press,
  // the next one its release, without waiting for the loop's timeout.
  if (seen && !down) k_sem_give(&g_touchEvent);
  s.rawX = static_cast<int16_t>(xy & 0xFFFF);
  s.rawY = static_cast<int16_t>(xy >> 16);
  int16_t x = CLAMP(s.rawX, 0, width_ - 1);
  int16_t y = CLAMP(s.rawY, 0, height_ - 1);
  if (flipped_) {
    x = static_cast<int16_t>(width_ - 1 - x);
    y = static_cast<int16_t>(height_ - 1 - y);
  }
  s.point.x = x;
  s.point.y = y;
  return s;
}

// --- Buzzer ------------------------------------------------------------------

void ZephyrBuzzer::begin() {
  dev_ = out_ == Output::Speaker ? kSpeaker : kBuzzer;
  ready_ = isReady(dev_);
  // A device in the devicetree that failed to start; none at all is no
  // warning (the board has no such output).
  if (dev_ != nullptr && !ready_) {
    LOG_WRN("%s not ready", out_ == Output::Speaker ? "speaker" : "buzzer");
  }
}

void ZephyrBuzzer::set(uint16_t freqHz) {
#ifdef CONFIG_BUZZER
  if (!ready_ || freqHz == freq_) return;
  freq_ = freqHz;
  // A GPIO (active) buzzer plays its own pitch for any frequency.
  if (freqHz == 0) {
    buzzer_stop(dev_);
  } else {
    buzzer_tone(dev_, freqHz, BUZZER_DURATION_FOREVER);
  }
#else
  ARG_UNUSED(freqHz);
#endif
}

void ZephyrBuzzer::setVolume(uint8_t percent) {
#ifdef CONFIG_BUZZER
  // 0 would silence the output: the settings never offer it.
  if (!ready_ || percent == 0 || percent == volume_) return;
  volume_ = percent;
  buzzer_set_volume(dev_, percent > 100 ? 100 : percent);
#else
  ARG_UNUSED(percent);
#endif
}

void ZephyrBuzzer::play(BeepPattern p) {
  if (!ready_) return;
  seq_.start(p, k_uptime_get_32());
  update();
}

void ZephyrBuzzer::update() {
  if (!seq_.active()) return;
  set(seq_.update(k_uptime_get_32()));
  if (!seq_.active()) set(0);
}

void ZephyrBuzzer::stop() {
  seq_.stop();
  set(0);
}

// --- Battery -----------------------------------------------------------------

BatteryInfo ZephyrBattery::read() {
  BatteryInfo b;
#ifdef CONFIG_FUEL_GAUGE
  if (!isReady(kFuelGauge)) return b;
  union fuel_gauge_prop_val v;
#ifdef POCKET_MAX17043_SOC
  // One read for both: the fine charge is what the app's charging decision
  // needs, so a reading without it is no reading. Its driver reports
  // neither current nor mAh (-ENOTSUP without a bus access, so both "known"
  // flags below end up false).
  if (fuel_gauge_get_prop(kFuelGauge, FUEL_GAUGE_MAX17043_SOC_FINE, &v) != 0) return b;
  b.socQ8Known = true;
  b.socQ8 = static_cast<uint16_t>(v.custom_uint);
  b.percent = MIN(b.socQ8 >> 8, 100);
#else
  if (fuel_gauge_get_prop(kFuelGauge, FUEL_GAUGE_RELATIVE_STATE_OF_CHARGE_PCT, &v) != 0) return b;
  b.percent = MIN(v.relative_state_of_charge_pct, 100);
#endif
  b.present = true;
  if (fuel_gauge_get_prop(kFuelGauge, FUEL_GAUGE_VOLTAGE_UV, &v) == 0) {
    b.millivolts = static_cast<uint16_t>(v.voltage_uv / 1000);
  }
  // Optional on simple gauges (MAX17048: no current sense, no mAh). Only
  // -ENOTSUP says the gauge lacks it; another error is a failed read.
  int rc = fuel_gauge_get_prop(kFuelGauge, FUEL_GAUGE_CURRENT_UA, &v);
  if (rc == 0) {
    b.currentMa = static_cast<int16_t>(v.current_ua / 1000);
    b.charging = b.currentMa > 0;
  } else if (rc == -ENOTSUP) {
    b.currentKnown = false;
  }
#ifdef POCKET_MAX17048_CRATE
  uint8_t raw[2];
  if (i2c_burst_read_dt(&kGaugeI2c, kMax17048Crate, raw, sizeof raw) == 0) {
    b.rateKnown = true;
    b.rateDeciPctPerHour = max17048RateDeciPctPerHour(static_cast<int16_t>(sys_get_be16(raw)));
    charging_ = chargingFromRate(b.rateDeciPctPerHour, charging_);
  }
#endif
  rc = fuel_gauge_get_prop(kFuelGauge, FUEL_GAUGE_REMAINING_CAPACITY_UAH, &v);
  if (rc == 0) {
    b.remainingMah = static_cast<uint16_t>(v.remaining_capacity_uah / 1000);
  } else if (rc == -ENOTSUP) {
    b.mahKnown = false;
  }
  if (fuel_gauge_get_prop(kFuelGauge, FUEL_GAUGE_FULL_CHARGE_CAPACITY_UAH, &v) == 0) {
    b.fullMah = static_cast<uint16_t>(v.full_charge_capacity_uah / 1000);
  }
#ifdef POCKET_MAX17048_CRATE
  // The MAX17048 has neither current sense nor mAh. Its driver reads the
  // registers before it returns -ENOTSUP, so a failed I2C read above would
  // leave both "known" with 0: a weak mains signal and a skipped charging
  // hold. The gauge's capability decides, not single reads; a failed CRATE
  // read keeps the last charging decision.
  b.currentKnown = false;
  b.currentMa = 0;
  b.charging = charging_;
  b.mahKnown = false;
  b.remainingMah = 0;
  b.fullMah = 0;
#endif
#endif
  return b;
}

// --- Panel -------------------------------------------------------------------

ZephyrPanel::ZephyrPanel() : dev_(kDisplay) {
  if (dev_ == nullptr || !device_is_ready(dev_)) {
    LOG_ERR("no display");
    dev_ = nullptr;
    return;
  }
  struct display_capabilities caps;
  display_get_capabilities(dev_, &caps);
  width_ = caps.x_resolution;
  height_ = caps.y_resolution;
  if (caps.current_pixel_format != PIXEL_FORMAT_RGB_565 &&
      display_set_pixel_format(dev_, PIXEL_FORMAT_RGB_565) != 0) {
    swapBytes_ = caps.current_pixel_format == PIXEL_FORMAT_RGB_565X;
    if (!swapBytes_) LOG_ERR("display has no RGB565 mode");
  }
}

void ZephyrPanel::wake() {
  if (dev_ != nullptr) display_blanking_off(dev_);
}

void ZephyrPanel::sleep() {
  setBacklight(false);
  if (dev_ != nullptr) display_blanking_on(dev_);
}

void ZephyrPanel::setBacklight(bool on) {
  backlightOn_ = on;
  applyBacklight();
}

void ZephyrPanel::setBrightness(uint8_t percent) {
  brightness_ = CLAMP(percent, 1, 100);
  applyBacklight();
}

void ZephyrPanel::applyBacklight() {
#if DT_NODE_HAS_STATUS_OKAY(DT_ALIAS(backlight)) && defined(CONFIG_LED)
  if (!led_is_ready_dt(&kBacklight)) return;
  if (backlightOn_) {
    led_set_brightness_dt(&kBacklight, brightness_);
  } else {
    led_off_dt(&kBacklight);
  }
#endif
  ARG_UNUSED(kHasBacklight);
}

void ZephyrPanel::setFlipped(bool flipped) {
  if (direct_ && flipped) {
    // The setting is hidden in direct mode (GuiCaps::flip); a stored one
    // from a band-path build is ignored, by the touch as well.
    LOG_WRN("180-degree flip needs CONFIG_POCKET_PANEL_DIRECT=n, ignored");
    return;
  }
  flipped_ = flipped;
}

namespace {
/// present(): attempts of a write the driver refused (each waits up to its
/// flip timeout, 200 ms for the RGB driver), then of re-synchronising.
constexpr int kPresentTries = 5;
}  // namespace

bool ZephyrPanel::writeFrame(void* fb) {
  struct display_buffer_descriptor desc = {};
  desc.buf_size = static_cast<uint32_t>(width_) * static_cast<uint32_t>(height_) * sizeof(ui::Color);
  desc.width = static_cast<uint16_t>(width_);
  desc.height = static_cast<uint16_t>(height_);
  desc.pitch = static_cast<uint16_t>(width_);
  desc.frame_incomplete = false;
  return display_write(dev_, 0, 0, &desc, fb) == 0;
}

bool ZephyrPanel::waitHidden(void* fb) {
  // A one-row write of the back buffer onto itself copies nothing and
  // marks no frame complete, but waits until the panel has switched away
  // from it (the RGB driver blocks such a write while the back buffer is
  // still on screen).
  struct display_buffer_descriptor desc = {};
  desc.buf_size = static_cast<uint32_t>(width_) * sizeof(ui::Color);
  desc.width = static_cast<uint16_t>(width_);
  desc.height = 1;
  desc.pitch = static_cast<uint16_t>(width_);
  desc.frame_incomplete = true;
  return display_write(dev_, 0, 0, &desc, fb) == 0;
}

bool ZephyrPanel::directCapable() {
  if (probed_) return direct_;
  probed_ = true;
#ifdef CONFIG_POCKET_PANEL_DIRECT
  if (dev_ == nullptr || swapBytes_) return false;
  void* const a = display_get_framebuffer(dev_);
  if (a == nullptr) return false;
  // Present `a`, then `b`: a driver that alternates between exactly two
  // buffers hands out `a` again (a third buffer, or one only, breaks LVGL's
  // two-buffer alternation). No copies: each write is of the back buffer
  // itself. LVGL's first frame then goes into `a`, in step with the driver.
  if (!writeFrame(a)) return false;
  void* const b = display_get_framebuffer(dev_);
  if (b == nullptr || b == a) {
    LOG_INF("display has a single frame buffer, LVGL renders bands");
    return false;
  }
  if (!writeFrame(b)) return false;
  if (display_get_framebuffer(dev_) != a) {
    LOG_WRN("display does not alternate two frame buffers, LVGL renders bands");
    return false;
  }
  fb_[0] = a;
  fb_[1] = b;
  direct_ = true;
  (void)sync_.begin();  // by CPU without a DMA channel
  presented_ = true;
  flipped_ = false;
  LOG_INF("LVGL renders into the display's frame buffers");
#endif
  return direct_;
}

bool ZephyrPanel::frameBuffers(void*& first, void*& second) {
  if (!directCapable()) return false;
  first = fb_[0];
  second = fb_[1];
  return true;
}

void ZephyrPanel::present(void* frameBuffer) {
  if (!direct_) return;
  void* const next = frameBuffer == fb_[0] ? fb_[1] : fb_[0];
  if (frameBuffer != display_get_framebuffer(dev_)) {
    // Out of step with the driver: this write copies; re-synced below.
    LOG_WRN("frame buffer %p is not the display's back buffer", frameBuffer);
  }
  int tries = 0;
  while (!writeFrame(frameBuffer)) {
    if (++tries >= kPresentTries) {
      LOG_ERR("present failed %d times", tries);
      break;
    }
  }
  presented_ = true;
  // LVGL draws the next frame into `next`: that must be the driver's back
  // buffer. After a refused or copying write it is not; one more no-copy
  // present of the driver's back buffer (which holds this frame) swaps the
  // alternation back into step.
  for (int i = 0; i < kPresentTries && display_get_framebuffer(dev_) != next; ++i) {
    LOG_WRN("re-synchronising the frame buffers");
    (void)writeFrame(display_get_framebuffer(dev_));
  }
}

void ZephyrPanel::prepareFrame() {
  if (!direct_ || !presented_) return;
  // The buffer LVGL draws into next may still be on screen until the panel
  // picks up the frame just presented.
  const uint32_t t0 = perf::cycles();
  const bool hidden = waitHidden(display_get_framebuffer(dev_));
  perf::addVsyncWait(perf::cycles() - t0);
  if (hidden) {
    presented_ = false;
  } else {
    LOG_WRN("panel did not switch frame buffers in time");
  }
}

void ZephyrPanel::syncArea(void* frameBuffer, int x, int y, int w, int h) {
  if (!direct_ || (frameBuffer != fb_[0] && frameBuffer != fb_[1])) return;
  if (x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > width_ || y + h > height_) return;
  const uint32_t t0 = perf::cycles();
  const size_t pitch = static_cast<size_t>(width_) * sizeof(ui::Color);
  const size_t off = static_cast<size_t>(y) * pitch + static_cast<size_t>(x) * sizeof(ui::Color);
  const auto* src = static_cast<const uint8_t*>(frameBuffer == fb_[0] ? fb_[1] : fb_[0]);
  sync_.copy(src + off, static_cast<uint8_t*>(frameBuffer) + off, pitch,
             static_cast<size_t>(w) * sizeof(ui::Color), static_cast<size_t>(h));
  perf::addCopy(perf::cycles() - t0, static_cast<uint32_t>(w) * static_cast<uint32_t>(h));
}

void ZephyrPanel::push(int x, int y, int w, int h, ui::Color* pixels) {
  if (dev_ == nullptr || w <= 0 || h <= 0) return;
  if (direct_) {
    // Drawn outside LVGL (the camera image): into both frame buffers, so it
    // is on screen now and stays there when the buffers swap.
    if (x < 0 || y < 0 || x + w > width_ || y + h > height_) return;
    for (void* fb : fb_) {
      auto* dst = static_cast<ui::Color*>(fb) + static_cast<size_t>(y) * width_ + x;
      for (int row = 0; row < h; ++row) {
        memcpy(dst + static_cast<size_t>(row) * width_, pixels + static_cast<size_t>(row) * w,
               static_cast<size_t>(w) * sizeof(ui::Color));
      }
      // A DMA refill of the panel reads PSRAM past the data cache.
      (void)sys_cache_data_flush_range(dst, static_cast<size_t>(h) * width_ * sizeof(ui::Color));
    }
    return;
  }
  const size_t n = static_cast<size_t>(w) * static_cast<size_t>(h);
  if (flipped_) {
    // 180 degrees: the rectangle moves to the opposite corner and its
    // pixels run backwards.
    for (size_t i = 0, j = n - 1; i < j; ++i, --j) {
      const ui::Color t = pixels[i];
      pixels[i] = pixels[j];
      pixels[j] = t;
    }
    x = width_ - x - w;
    y = height_ - y - h;
  }
  if (swapBytes_) {
    for (size_t i = 0; i < n; ++i) pixels[i] = BSWAP_16(pixels[i]);
  }
  struct display_buffer_descriptor desc = {};
  desc.buf_size = static_cast<uint32_t>(n * sizeof(ui::Color));
  desc.width = static_cast<uint16_t>(w);
  desc.height = static_cast<uint16_t>(h);
  desc.pitch = static_cast<uint16_t>(w);
  display_write(dev_, static_cast<uint16_t>(x), static_cast<uint16_t>(y), &desc, pixels);
}

}  // namespace zp
}  // namespace pocket
