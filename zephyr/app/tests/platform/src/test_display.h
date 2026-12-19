// Recording display of the platform tests (test_display.c).
// SPDX-License-Identifier: AGPL-3.0-or-later

#ifndef POCKET_TEST_DISPLAY_H_
#define POCKET_TEST_DISPLAY_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <zephyr/device.h>
#include <zephyr/drivers/display.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TEST_DISPLAY_BUF_PIXELS 1024

struct test_display_record {
  unsigned int writes;          ///< display_write calls
  uint16_t x;                   ///< of the last write
  uint16_t y;
  struct display_buffer_descriptor desc;
  uint16_t pixels[TEST_DISPLAY_BUF_PIXELS];  ///< copy of the last buffer
  size_t copied;                ///< pixels copied (buffer may be larger)
  unsigned int blankingOn;      ///< display_blanking_on calls
  unsigned int blankingOff;     ///< display_blanking_off calls
  bool blanked;
  unsigned int setFormatCalls;
  // frame-buffers only
  unsigned int presents;        ///< complete writes (buffer swaps)
  unsigned int copies;          ///< writes whose source was not the back buffer
  unsigned int waits;           ///< writes that waited for the panel to switch
  unsigned int timeouts;        ///< writes refused with -ETIMEDOUT
  const void* lastSrc;          ///< source of the last write
};

/// Frame-buffer state like the RGB driver with two buffers: the panel scans
/// out `front`; `back` is drawn into; a complete write hands `back` over
/// (`pending`) and makes the old front the back buffer, which a following
/// write may only touch after the switch (VSYNC). With auto VSYNC (the
/// default) such a write performs the switch at once; without, it fails
/// with -ETIMEDOUT like the driver after its flip timeout.
void test_display_set_auto_vsync(const struct device* dev, bool on);
/// Back to the driver's start state: buffer 0 on the panel, 1 the back
/// buffer, nothing pending, auto VSYNC.
void test_display_reset_frame_buffers(const struct device* dev);
/// Performs a pending switch (the panel's frame start).
void test_display_vsync(const struct device* dev);
/// Index (0/1) of the buffer on the panel.
int test_display_front(const struct device* dev);

/// Frame buffer `i` (0/1) of a test display with frame-buffers, or NULL.
uint16_t* test_display_fb(const struct device* dev, int i);

/// The record of a test display (clear with test_display_reset()).
const struct test_display_record* test_display_get(const struct device* dev);
void test_display_reset(const struct device* dev);

#ifdef __cplusplus
}
#endif

#endif  // POCKET_TEST_DISPLAY_H_
