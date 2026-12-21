// Frame timing log (perf.h).
// SPDX-License-Identifier: AGPL-3.0-or-later

#include "perf.h"

#ifdef CONFIG_POCKET_PERF_LOG

#include <stdio.h>

#include <lvgl.h>

#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>
#ifdef CONFIG_ESP_SPIRAM
#include <zephyr/multi_heap/shared_multi_heap.h>
#endif

#include "zephyr_platform.h"

#ifdef CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ
#define CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ_OR_0 CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ
#else
#define CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ_OR_0 0
#endif

namespace pocket::zp::perf {

namespace {

/// Sums over the current one-second window, in hardware cycles.
struct Window {
  uint32_t frames = 0;
  uint64_t refr = 0;
  uint32_t refrMax = 0;
  uint64_t sync = 0;
  uint64_t copy = 0;
  uint64_t render = 0;
  uint64_t flush = 0;
  uint64_t vsync = 0;
  uint32_t pxMax = 0;
  uint32_t cpxMax = 0;
  uint32_t loopMax = 0;
};

Window g_win;
uint32_t g_screenPx = 1;
// Within the frame being refreshed.
uint32_t g_refrStart = 0;
uint32_t g_renderStart = 0;
uint32_t g_flushStart = 0;
uint32_t g_frameFlush = 0;
uint32_t g_framePx = 0;
uint32_t g_frameCopy = 0;    ///< cycles
uint32_t g_frameCopyPx = 0;
// Window bookkeeping.
uint32_t g_windowStart = 0;
uint32_t g_lastPass = 0;
k_thread_runtime_stats_t g_cpuLast = {};

uint32_t us(uint64_t cyc) { return static_cast<uint32_t>(k_cyc_to_us_floor64(cyc)); }

/// "a.b" milliseconds of a cycle count.
void fmtMs(char* out, size_t n, uint64_t cyc) {
  const uint32_t u = us(cyc);
  snprintf(out, n, "%u.%u", static_cast<unsigned>(u / 1000), static_cast<unsigned>(u % 1000 / 100));
}

void onEvent(lv_event_t* e) {
  const uint32_t now = k_cycle_get_32();
  switch (lv_event_get_code(e)) {
    case LV_EVENT_REFR_START:
      g_refrStart = now;
      g_renderStart = 0;
      g_frameFlush = 0;
      g_framePx = 0;
      g_frameCopy = 0;
      g_frameCopyPx = 0;
      break;
    case LV_EVENT_RENDER_START:
      g_renderStart = now;
      g_win.sync += now - g_refrStart;
      break;
    case LV_EVENT_FLUSH_START: {
      g_flushStart = now;
      const auto* a = static_cast<const lv_area_t*>(lv_event_get_param(e));
      if (a != nullptr) g_framePx += static_cast<uint32_t>(lv_area_get_size(a));
      break;
    }
    case LV_EVENT_FLUSH_FINISH:
      g_frameFlush += now - g_flushStart;
      break;
    case LV_EVENT_RENDER_READY:
      if (g_renderStart != 0) {
        const uint32_t r = now - g_renderStart;
        g_win.render += r > g_frameFlush ? r - g_frameFlush : 0;
      }
      break;
    case LV_EVENT_REFR_READY: {
      if (g_framePx == 0) break;  // nothing was drawn
      const uint32_t r = now - g_refrStart;
      ++g_win.frames;
      g_win.refr += r;
      if (r > g_win.refrMax) g_win.refrMax = r;
      g_win.flush += g_frameFlush;
      g_win.copy += g_frameCopy;
      if (g_framePx > g_win.pxMax) g_win.pxMax = g_framePx;
      if (g_frameCopyPx > g_win.cpxMax) g_win.cpxMax = g_frameCopyPx;
      break;
    }
    default:
      break;
  }
}

void printWindow(uint32_t windowCyc) {
  const Window w = g_win;
  g_win = Window{};
  const uint32_t n = w.frames > 0 ? w.frames : 1;
  char refr[12], refrMax[12], sync[12], copy[12], render[12], flush[12], vsync[12], loop[12];
  fmtMs(refr, sizeof refr, w.refr / n);
  fmtMs(refrMax, sizeof refrMax, w.refrMax);
  fmtMs(sync, sizeof sync, w.sync / n);
  fmtMs(copy, sizeof copy, w.copy / n);
  fmtMs(render, sizeof render, w.render / n);
  fmtMs(flush, sizeof flush, w.flush / n);
  fmtMs(vsync, sizeof vsync, w.vsync / n);
  fmtMs(loop, sizeof loop, w.loopMax);

  unsigned idle = 0;
#ifdef CONFIG_SCHED_THREAD_USAGE_ALL
  k_thread_runtime_stats_t cpu;
  if (k_thread_runtime_stats_cpu_get(0, &cpu) == 0) {
    const uint64_t all = cpu.execution_cycles - g_cpuLast.execution_cycles;
    const uint64_t idl = cpu.idle_cycles - g_cpuLast.idle_cycles;
    if (all > 0) idle = static_cast<unsigned>(idl * 100 / all);
    g_cpuLast = cpu;
  }
#endif
  uint32_t freeB = 0, largest = 0, minFree = 0;
  heapStats(freeB, largest, minFree);
  // Frames per second over the real window length (a long pass stretches it).
  const uint32_t winUs = us(windowCyc) > 0 ? us(windowCyc) : 1;
  const unsigned fps = static_cast<unsigned>((static_cast<uint64_t>(w.frames) * 1000000u + winUs / 2) / winUs);
  printk("[perf] fps=%u refr=%s/%s sync=%s copy=%s render=%s flush=%s vsync=%s ms px=%u%% cpx=%u%% "
         "loop=%s ms idle=%u%% heap=%u/%u\n",
         fps, refr, refrMax, sync, copy, render, flush, vsync,
         static_cast<unsigned>(static_cast<uint64_t>(w.pxMax) * 100 / g_screenPx),
         static_cast<unsigned>(static_cast<uint64_t>(w.cpxMax) * 100 / g_screenPx), loop, idle,
         static_cast<unsigned>(freeB), static_cast<unsigned>(largest));
}

#ifdef CONFIG_ESP_SPIRAM
/// MB/s of `bytes` moved in `cyc` cycles.
unsigned mbps(size_t bytes, uint32_t cyc) {
  const uint32_t u = us(cyc);
  return u > 0 ? static_cast<unsigned>(static_cast<uint64_t>(bytes) / u) : 0;
}

/// PSRAM bandwidth as the app sees it, with the panel running: larger than
/// the data cache, so every access goes to the chip.
void benchmarkPsram() {
  constexpr size_t kSize = 256 * 1024;
  constexpr size_t kChunk = 2 * 1024;
  auto* a = static_cast<uint8_t*>(shared_multi_heap_aligned_alloc(SMH_REG_ATTR_EXTERNAL, 64, kSize));
  auto* b = static_cast<uint8_t*>(shared_multi_heap_aligned_alloc(SMH_REG_ATTR_EXTERNAL, 64, kSize));
  static uint8_t internal[kChunk];
  if (a == nullptr || b == nullptr) {
    printk("[perf] PSRAM benchmark: no memory\n");
  } else {
    memset(internal, 0x5a, sizeof internal);
    uint32_t t = k_cycle_get_32();
    memset(a, 0xa5, kSize);
    const unsigned fill = mbps(kSize, k_cycle_get_32() - t);
    t = k_cycle_get_32();
    memcpy(b, a, kSize);
    const unsigned copy = mbps(kSize, k_cycle_get_32() - t);
    t = k_cycle_get_32();
    for (size_t off = 0; off < kSize; off += kChunk) memcpy(a + off, internal, kChunk);
    const unsigned toPsram = mbps(kSize, k_cycle_get_32() - t);
    t = k_cycle_get_32();
    volatile uint32_t sum = 0;
    for (size_t off = 0; off < kSize; off += 4) sum += *reinterpret_cast<const uint32_t*>(b + off);
    const unsigned read = mbps(kSize, k_cycle_get_32() - t);
    printk("[perf] PSRAM %u MHz %s: memset %u, memcpy psram->psram %u, internal->psram %u, "
           "read %u MB/s\n",
           static_cast<unsigned>(CONFIG_SPIRAM_SPEED),
           IS_ENABLED(CONFIG_SPIRAM_MODE_OCT) ? "octal" : "quad", fill, copy, toPsram, read);
  }
  if (a != nullptr) shared_multi_heap_free(a);
  if (b != nullptr) shared_multi_heap_free(b);
}
#endif

}  // namespace

void attach(lv_display_t* display) {
  if (display == nullptr) return;
  g_screenPx = static_cast<uint32_t>(lv_display_get_horizontal_resolution(display)) *
               static_cast<uint32_t>(lv_display_get_vertical_resolution(display));
  if (g_screenPx == 0) g_screenPx = 1;
  // Registered after LvglView's own REFR_START handler (which waits for the
  // frame buffer): refr starts once that wait is over, see addVsyncWait().
  lv_display_add_event_cb(display, onEvent, LV_EVENT_ALL, nullptr);
  g_windowStart = g_lastPass = k_cycle_get_32();
#ifdef CONFIG_SCHED_THREAD_USAGE_ALL
  (void)k_thread_runtime_stats_cpu_get(0, &g_cpuLast);
#endif
  printk("[perf] CPU %u MHz, cycle counter %u Hz\n",
         static_cast<unsigned>(CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ_OR_0),
         static_cast<unsigned>(sys_clock_hw_cycles_per_sec()));
#ifdef CONFIG_ESP_SPIRAM
  benchmarkPsram();
#endif
  printk("[perf] frame timing log on (%ux%u)\n", static_cast<unsigned>(lv_display_get_horizontal_resolution(display)),
         static_cast<unsigned>(lv_display_get_vertical_resolution(display)));
}

void addVsyncWait(uint32_t cyc) { g_win.vsync += cyc; }

void addCopy(uint32_t cyc, uint32_t px) {
  g_frameCopy += cyc;
  g_frameCopyPx += px;
}

uint32_t cycles() { return k_cycle_get_32(); }

void loopPass() {
  const uint32_t now = k_cycle_get_32();
  const uint32_t pass = now - g_lastPass;
  g_lastPass = now;
  if (pass > g_win.loopMax) g_win.loopMax = pass;
  const uint32_t window = now - g_windowStart;
  if (k_cyc_to_ms_floor32(window) >= 1000) {
    g_windowStart = now;
    printWindow(window);
  }
}

}  // namespace pocket::zp::perf

#endif  // CONFIG_POCKET_PERF_LOG
