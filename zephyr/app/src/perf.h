// Frame timing log for tuning the display path (CONFIG_POCKET_PERF_LOG).
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Once per second one line on the console:
//
//   [perf] fps=F refr=avg/max sync=avg copy=avg render=avg flush=avg
//          vsync=avg ms px=max% cpx=max% loop=max ms idle=I% heap=free/largest
//
//   fps     LVGL refreshes that drew something
//   refr    LV_EVENT_REFR_START..REFR_READY per frame (layout, buffer sync,
//           render, flush); vsync wait not included
//   sync    REFR_START..RENDER_START: layout and, in direct mode, LVGL's
//           copy of last frame's dirty areas into the other buffer
//   copy    the part of sync spent copying the last frame's changes
//           (ZephyrPanel::syncArea(), by DMA or CPU)
//   render  RENDER_START..RENDER_READY minus flush: drawing
//   flush   flush callback (band write, or the direct-mode present)
//   vsync   ZephyrPanel::prepareFrame(): waiting until the buffer to draw
//           into is off screen
//   px      largest frame: flushed pixels in % of the screen
//   cpx     largest copy of a frame in % of the screen
//   loop    longest main-loop pass (input latency)
//   idle    CPU idle in the last second
//
// Without the option every call is an empty inline function.

#pragma once

#include <stdint.h>

// LVGL's own forward declaration (lv_types.h): the platform tests build
// without LVGL.
typedef struct _lv_display_t lv_display_t;

namespace pocket::zp::perf {

#ifdef CONFIG_POCKET_PERF_LOG
/// Hooks the display's refresh events.
void attach(lv_display_t* display);
/// Time spent waiting for the panel to release a frame buffer.
void addVsyncWait(uint32_t cycles);
/// One copy of the buffer sync: its time and its pixels.
void addCopy(uint32_t cycles, uint32_t pixels);
/// Once per main-loop pass; prints the line once per second.
void loopPass();
uint32_t cycles();
#else
inline void attach(lv_display_t*) {}
inline void addVsyncWait(uint32_t) {}
inline void addCopy(uint32_t, uint32_t) {}
inline void loopPass() {}
inline uint32_t cycles() { return 0; }
#endif

}  // namespace pocket::zp::perf
