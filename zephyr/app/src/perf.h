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
// And, in a second with touch input, one line on the touch latency:
//
//   [touch] n=N in>app=avg/max app>frame=avg/max in>frame=avg/max ms
//
//   n          touch reports that changed the pointer (press, move,
//              release) and were followed by a frame
//   in>app     report from the driver (input thread) until the main loop
//              takes it (ZephyrTouch::read())
//   app>frame  until the end of the first frame drawn after that
//              (REFR_READY, the frame presented)
//   in>frame   the sum: driver report to frame presented
//
// Not included: the controller's own scan and the driver's poll period
// before the report, and the panel showing the presented frame (in direct
// mode at its next vsync, up to one panel frame). Several reports taken in
// one pass count once, from the oldest. A report with nothing left to
// draw 20 ms after it was taken changed nothing on screen and is not
// counted.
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
/// A touch report changed the pointer (input thread).
void touchReport();
/// The main loop took the touch state (ZephyrTouch::read()).
void touchTaken();
#else
inline void attach(lv_display_t*) {}
inline void addVsyncWait(uint32_t) {}
inline void addCopy(uint32_t, uint32_t) {}
inline void loopPass() {}
inline uint32_t cycles() { return 0; }
inline void touchReport() {}
inline void touchTaken() {}
#endif

}  // namespace pocket::zp::perf
