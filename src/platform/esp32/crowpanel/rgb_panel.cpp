// CrowPanel: RGB panel scan-out (see rgb_panel.h).

#include "platform/esp32/crowpanel/rgb_panel.h"

#include <Arduino.h>
#include <esp_cpu.h>
#include <esp_heap_caps.h>
#include <esp_lcd_panel_ops.h>
#include <esp_lcd_panel_rgb.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <string.h>

#include "platform/esp32/crowpanel/crowpanel_i2c.h"
#include "platform/esp32/crowpanel/crowpanel_pins.h"

namespace pocket {
namespace crowpanel {

namespace {

constexpr size_t kPixels = static_cast<size_t>(kWidth) * kHeight;
constexpr size_t kFrameBytes = kPixels * sizeof(Color);
static_assert(kWidth % 2 == 0 && kPixels % 2 == 0, "the flipped copy moves pixel pairs");
/// GDMA bursts from the bounce buffers (Elecrow's example).
constexpr size_t kDmaBurst = 64;
/// present() waits at most this long for the switch (a frame takes
/// ~23 ms at 18 MHz).
constexpr uint32_t kPresentTimeoutMs = 100;

}  // namespace

struct RgbPanelIsr {
  /// esp_lcd_rgb_panel_bounce_buf_fill_cb_t: fills `bounce` with the
  /// `lenBytes` bytes of the picture that start at pixel `posPx` of the
  /// frame. Runs in the LCD interrupt.
  static bool fill(esp_lcd_panel_handle_t panel, void* bounce, int posPx, int lenBytes, void* ctx);
};

// Defined outside the struct: IRAM_ATTR on an inline member breaks the
// Xtensa literal placement.
bool IRAM_ATTR RgbPanelIsr::fill(esp_lcd_panel_handle_t /*panel*/, void* bounce, int posPx,
                                 int lenBytes, void* ctx) {
  RgbPanel* p = static_cast<RgbPanel*>(ctx);
  const uint32_t t0 = esp_cpu_get_cycle_count();
  BaseType_t woken = pdFALSE;
  if (posPx == 0) {
    // Frame start: the only point where the picture may change.
    p->flippedScan_ = p->flipped_;
    p->frames_ = p->frames_ + 1;
    Color* next = p->pending_;
    if (next != p->shown_) {
      p->shown_ = next;
      xSemaphoreGiveFromISR(static_cast<SemaphoreHandle_t>(p->done_), &woken);
    }
  }
  const Color* src = p->shown_;
  if (p->dark_) {
    // Backlight off: no 32 KB PSRAM copy per refill; the stale bounce
    // buffers are scanned out unseen.
    return woken == pdTRUE;
  }
  const size_t n = static_cast<size_t>(lenBytes) / sizeof(Color);
  Color* dst = static_cast<Color*>(bounce);
  if (src == nullptr) {
    memset(dst, 0, static_cast<size_t>(lenBytes));  // nothing presented yet: black
  } else if (!p->flippedScan_) {
    memcpy(dst, src + posPx, static_cast<size_t>(lenBytes));
  } else {
    // 180 degrees: pixel i of the scan is pixel (N - 1 - i) of the picture.
    // Two pixels per 32-bit word, halves swapped: posPx and the length are
    // even (the bounce buffers are whole lines of an even width), so the
    // pair (N - 2 - posPx, N - 1 - posPx) is word aligned.
    const uint32_t* s =
        reinterpret_cast<const uint32_t*>(src + (kPixels - 2 - static_cast<size_t>(posPx)));
    uint32_t* d = reinterpret_cast<uint32_t*>(dst);
    for (size_t i = 0; i < n / 2; ++i) {
      const uint32_t w = *s--;
      *d++ = (w >> 16) | (w << 16);
    }
  }
  const uint32_t cycles = esp_cpu_get_cycle_count() - t0;
  if (cycles > p->maxFillCycles_) p->maxFillCycles_ = cycles;
  return woken == pdTRUE;
}


uint32_t RgbPanel::takeMaxFillMicros() {
  const uint32_t cycles = maxFillCycles_;
  maxFillCycles_ = 0;
  return cycles / static_cast<uint32_t>(getCpuFrequencyMhz());
}

uint32_t RgbPanel::fillBudgetMicros() {
  // One bounce buffer is scanned out while the other is refilled.
  const uint32_t lineClocks = kWidth + kHsyncPulse + kHsyncBackPorch + kHsyncFrontPorch;
  return static_cast<uint32_t>(static_cast<uint64_t>(lineClocks) * kBounceLines * 1000000ull /
                               kRgbPclkHz);
}

int RgbPanel::width() const { return kWidth; }
int RgbPanel::height() const { return kHeight; }

bool RgbPanel::allocate() {
  if (fb_[0] != nullptr) return true;
  if (failed_) return false;
  for (Color*& fb : fb_) {
    fb = static_cast<Color*>(
        heap_caps_aligned_calloc(kDmaBurst, 1, kFrameBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  }
  if (fb_[0] == nullptr || fb_[1] == nullptr) {
    heap_caps_free(fb_[0]);
    heap_caps_free(fb_[1]);
    fb_[0] = fb_[1] = nullptr;
    failed_ = true;
    return false;
  }
  return true;
}

bool RgbPanel::frameBuffers(void*& first, void*& second) {
  if (!allocate()) return false;
  first = fb_[0];
  second = fb_[1];
  return true;
}

bool RgbPanel::begin() {
  if (panel_ != nullptr) return true;
  if (!allocate()) {
    Serial.println("[panel] no PSRAM for the frame buffers");
    return false;
  }
  if (done_ == nullptr) done_ = xSemaphoreCreateBinary();
  if (done_ == nullptr) return false;

  esp_lcd_rgb_panel_config_t c = {};
  c.clk_src = LCD_CLK_SRC_DEFAULT;
  c.timings.pclk_hz = kRgbPclkHz;
  c.timings.h_res = kWidth;
  c.timings.v_res = kHeight;
  c.timings.hsync_pulse_width = kHsyncPulse;
  c.timings.hsync_back_porch = kHsyncBackPorch;
  c.timings.hsync_front_porch = kHsyncFrontPorch;
  c.timings.vsync_pulse_width = kVsyncPulse;
  c.timings.vsync_back_porch = kVsyncBackPorch;
  c.timings.vsync_front_porch = kVsyncFrontPorch;
  c.timings.flags.hsync_idle_low = 0;  // active low
  c.timings.flags.vsync_idle_low = 0;
  c.timings.flags.pclk_active_neg = kPclkActiveNeg ? 1 : 0;
  c.timings.flags.pclk_idle_high = kPclkIdleHigh ? 1 : 0;
  c.data_width = 16;
  c.bits_per_pixel = 16;
  c.num_fbs = 0;
  c.bounce_buffer_size_px = static_cast<size_t>(kWidth) * kBounceLines;
  c.dma_burst_size = kDmaBurst;
  c.hsync_gpio_num = kRgbHsync;
  c.vsync_gpio_num = kRgbVsync;
  c.de_gpio_num = kRgbDe;
  c.pclk_gpio_num = kRgbPclk;
  c.disp_gpio_num = -1;
  for (int i = 0; i < 16; ++i) c.data_gpio_nums[i] = kRgbData[i];
  // Our own frame buffers: the driver fills its bounce buffers through
  // RgbPanelIsr::fill() instead of reading a buffer of its own.
  c.flags.no_fb = 1;

  esp_lcd_panel_handle_t h = nullptr;
  esp_err_t err = esp_lcd_new_rgb_panel(&c, &h);
  if (err == ESP_OK) {
    esp_lcd_rgb_panel_event_callbacks_t cbs = {};
    cbs.on_bounce_empty = RgbPanelIsr::fill;
    err = esp_lcd_rgb_panel_register_event_callbacks(h, &cbs, this);
  }
  if (err == ESP_OK) err = esp_lcd_panel_reset(h);
  if (err == ESP_OK) err = esp_lcd_panel_init(h);  // starts the scan-out
  if (err != ESP_OK) {
    Serial.printf("[panel] esp_lcd RGB setup failed: %s\n", esp_err_to_name(err));
    if (h != nullptr) esp_lcd_panel_del(h);
    failed_ = true;
    return false;
  }
  panel_ = h;
  Serial.printf("[panel] %dx%d RGB565, PCLK %lu Hz, bounce 2 x %d lines, frame buffers in PSRAM\n",
                kWidth, kHeight, static_cast<unsigned long>(kRgbPclkHz), kBounceLines);
  return true;
}

void RgbPanel::setBacklight(bool on) {
  // Dark: the refill skips its PSRAM copy (nobody sees the picture). On:
  // copying resumes, and the backlight comes up only after one whole frame
  // was refilled (the stale bounce buffers are never visible).
  if (on && dark_ && running()) {
    dark_ = false;
    const uint32_t start = frames_;
    for (uint32_t t0 = ::millis(); frames_ - start < 2 && ::millis() - t0 < 100;) delay(1);
  }
  stc8_.setBacklight(on && running());
  // Off: the copy stops only once the backlight is off (the stale bounce
  // buffers must not show on a lit panel).
  dark_ = !on;
}

void RgbPanel::setBrightness(uint8_t percent) { stc8_.setBrightness(percent); }

void RgbPanel::push(int x, int y, int w, int h, Color* pixels) {
  if (fb_[0] == nullptr || w <= 0 || h <= 0) return;
  // Clip to the screen (the PixelSink contract keeps it inside, but a stray
  // rectangle must not write past a buffer).
  const int stride = w;  // of the source rectangle
  int sx = 0, sy = 0;
  if (x < 0) { sx = -x; w += x; x = 0; }
  if (y < 0) { sy = -y; h += y; y = 0; }
  if (x + w > kWidth) w = kWidth - x;
  if (y + h > kHeight) h = kHeight - y;
  if (w <= 0 || h <= 0) return;
  for (Color* fb : fb_) {
    for (int j = 0; j < h; ++j) {
      memcpy(fb + static_cast<size_t>(y + j) * kWidth + x,
             pixels + static_cast<size_t>(j + sy) * stride + sx,
             static_cast<size_t>(w) * sizeof(Color));
    }
  }
}

void RgbPanel::present(void* frameBuffer) {
  if (panel_ == nullptr) return;
  Color* fb = static_cast<Color*>(frameBuffer);
  if (fb != fb_[0] && fb != fb_[1]) return;
  SemaphoreHandle_t done = static_cast<SemaphoreHandle_t>(done_);
  // Request first, then drop stale notifications (e.g. from a present()
  // that timed out); every later one belongs to a switch after this point.
  pending_ = fb;
  xSemaphoreTake(done, 0);
  // A token only says "some switch happened": wait until it is ours.
  const TickType_t start = xTaskGetTickCount();
  const TickType_t limit = pdMS_TO_TICKS(kPresentTimeoutMs);
  while (shown_ != fb) {
    const TickType_t waited = xTaskGetTickCount() - start;
    if (waited >= limit || xSemaphoreTake(done, limit - waited) != pdTRUE) {
      // The scan-out stalled (e.g. a long flash erase held the LCD
      // interrupt off). Drawing on is the lesser evil: if the stall is over,
      // the frame in progress may still read the other buffer and one frame
      // can tear; blocking the loop for longer would cost more.
      if (shown_ != fb) Serial.println("[panel] present: no frame start within 100 ms");
      return;
    }
  }
}

}  // namespace crowpanel
}  // namespace pocket
