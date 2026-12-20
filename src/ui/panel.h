#pragma once
// The physical display as the GUI drives it: ZephyrPanel (the CrowPanel's RGB
// parallel panel) on the device, a framebuffer in host tests; the GUI only
// sees this interface and the panel's size.

#include <stdint.h>

#include "ui/color.h"

namespace pocket {
namespace ui {

struct Rect {
  int x = 0;
  int y = 0;
  int w = 0;
  int h = 0;
  int right() const { return x + w; }
  int bottom() const { return y + h; }
  bool empty() const { return w <= 0 || h <= 0; }
};

/// Receives finished screen rectangles (native-order RGB565, row-major).
/// The sink may modify the pixels in place (e.g. byte-swap them for the
/// panel).
class PixelSink {
 public:
  virtual ~PixelSink() = default;
  virtual void push(int x, int y, int w, int h, Color* pixels) = 0;
};

class Panel : public PixelSink {
 public:
  /// Size of the landscape picture in pixels.
  virtual int width() const = 0;
  virtual int height() const = 0;
  /// Brings the panel out of sleep (initialising it on first use). Leaves
  /// the backlight off, so stale panel memory is never visible.
  virtual void wake() = 0;
  /// Backlight off, then the panel controller to sleep.
  virtual void sleep() = 0;
  virtual void setBacklight(bool on) = 0;
  /// Backlight level in percent (1..100) used whenever the backlight is on.
  virtual void setBrightness(uint8_t /*percent*/) {}
  /// Rotates the picture by 180 degrees; the next frame is drawn rotated.
  virtual void setFlipped(bool /*flipped*/) {}

  // Panels scanned out of memory (RGB) hand out two full-screen frame
  // buffers; LVGL then renders straight into them (direct mode) and present()
  // shows each finished frame. push() still draws into both (the camera
  // image). Panels without (the default) get bands through push() instead.

  /// The two frame buffers (width x height native RGB565 each), or false.
  virtual bool frameBuffers(void*& /*first*/, void*& /*second*/) { return false; }
  /// Shows `frameBuffer` (one of frameBuffers()). The panel may go on
  /// scanning out the other one until prepareFrame().
  virtual void present(void* /*frameBuffer*/) {}
  /// Called before LVGL draws the next frame: returns once the panel no
  /// longer scans out the buffer that frame goes into.
  virtual void prepareFrame() {}
  /// The panel brings the frame being drawn up to date itself (LVGL's
  /// buffer sync, syncArea()); otherwise LVGL copies with the CPU.
  virtual bool syncsAreas() const { return false; }
  /// Copies the rectangle from the other frame buffer (the last frame) into
  /// `frameBuffer` (the one LVGL draws into next); done when it returns.
  virtual void syncArea(void* /*frameBuffer*/, int /*x*/, int /*y*/, int /*w*/, int /*h*/) {}
};

}  // namespace ui
}  // namespace pocket
