#pragma once
// CrowPanel: the 800x480 RGB565 parallel panel, scanned out by ESP-IDF's
// esp_lcd RGB driver (LCD_CAM + GDMA). Device builds only; used by the
// bring-up firmware (src/bringup/) and meant as the reference for a later
// driver (docs/crowpanel.md "Display pipeline").
//
// Memory: two full frame buffers (750 KB each) in PSRAM, owned by this
// class. The caller draws into the hidden one and present()s it. The
// driver runs without a frame buffer of its own (`no_fb`): its two bounce
// buffers in internal RAM (kBounceLines lines each) are filled by the
// bounce callback from the frame buffer being shown. That callback
//   - switches to a newly presented buffer only at the start of a frame
//     (no tearing), and present() returns once it has, so the caller never
//     draws into the buffer on screen;
//   - copies the picture reversed when flipped (180 degree rotation);
//   - skips the copy while the backlight is off.
// The LCD DMA reads only internal RAM, so PSRAM load from Wi-Fi or the CPU
// cannot starve it (the drift these boards are known for); the prebuilt
// IDF also restarts the DMA on every VSYNC (CONFIG_LCD_RGB_RESTART_IN_VSYNC),
// so a late bounce refill costs one frame, never a permanently shifted
// picture.
//
// Limits:
//   - the LCD interrupt is not IRAM-safe in the prebuilt IDF
//     (CONFIG_LCD_RGB_ISR_IRAM_SAFE needs a custom sdkconfig): while the
//     flash is written it does not run, the DMA repeats the two stale
//     bounce buffers (stripes) and the picture is whole again with the
//     first frame after the flash operation;
//   - the refill copies 32 KB from PSRAM every ~0.9 ms (~35 MB/s) in an
//     interrupt on the core that created the panel; unlike the IDF's own
//     bounce path it does not preload the cache, so it may be slower
//     (not measured yet); takeMaxFillMicros() measures it.
//
// The backlight belongs to the STC8 (crowpanel_i2c.h).

#include <stddef.h>
#include <stdint.h>



namespace pocket {
namespace crowpanel {

class Stc8;

/// Native RGB565.
using Color = uint16_t;

class RgbPanel {
 public:
  explicit RgbPanel(Stc8& stc8) : stc8_(stc8) {}

  /// Allocates the frame buffers (black) and starts the scan-out. False if
  /// PSRAM or the driver failed (logged); the panel then stays dark and
  /// present() / push() do nothing.
  bool begin();
  bool running() const { return panel_ != nullptr; }
  /// Frames scanned out since begin() (bring-up statistics).
  uint32_t frames() const { return frames_; }
  /// Longest bounce refill since the last call, in microseconds, and the
  /// time one refill may take (one bounce buffer's scan-out); bring-up
  /// statistics.
  uint32_t takeMaxFillMicros();
  static uint32_t fillBudgetMicros();

  int width() const;
  int height() const;
  /// Backlight on / off; on waits for one fully refilled frame first.
  void setBacklight(bool on);
  void setBrightness(uint8_t percent);
  void setFlipped(bool flipped) { flipped_ = flipped; }
  /// Copies a rectangle into both frame buffers (clipped to the screen):
  /// for marks that must survive the next swaps.
  void push(int x, int y, int w, int h, Color* pixels);
  /// The two frame buffers (allocated on first call); false without PSRAM.
  bool frameBuffers(void*& first, void*& second);
  /// Shows `frameBuffer` (one of frameBuffers()) from the next frame on and
  /// returns once it is scanned out (at most ~100 ms).
  void present(void* frameBuffer);

 private:
  bool allocate();
  friend struct RgbPanelIsr;  // the bounce-buffer callback (rgb_panel.cpp)

  Stc8& stc8_;
  void* panel_ = nullptr;  ///< esp_lcd_panel_handle_t
  void* done_ = nullptr;   ///< SemaphoreHandle_t: a presented buffer is on screen
  Color* fb_[2] = {nullptr, nullptr};
  Color* volatile pending_ = nullptr;  ///< shown from the next frame on
  Color* volatile shown_ = nullptr;    ///< being scanned out
  volatile bool flipped_ = false;
  volatile bool dark_ = true;              ///< backlight off: skip the refill copy
  bool flippedScan_ = false;               ///< flip of the frame being scanned
  volatile uint32_t frames_ = 0;
  volatile uint32_t maxFillCycles_ = 0;
  bool failed_ = false;
};

}  // namespace crowpanel
}  // namespace pocket
