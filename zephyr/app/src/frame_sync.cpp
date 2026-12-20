// Frame buffer copies by GDMA (frame_sync.h).
// SPDX-License-Identifier: AGPL-3.0-or-later

#include "frame_sync.h"

#include <stdlib.h>
#include <string.h>

#include <zephyr/cache.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/dma.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/util.h>
#ifdef CONFIG_SHARED_MULTI_HEAP
#include <zephyr/multi_heap/shared_multi_heap.h>
#endif

LOG_MODULE_REGISTER(pocket_sync, LOG_LEVEL_INF);

#define POCKET_SYNC_NODE DT_PATH(zephyr_user)
#if defined(CONFIG_POCKET_PANEL_SYNC_DMA) && DT_NODE_HAS_PROP(POCKET_SYNC_NODE, frame_sync_dma)
#define POCKET_SYNC_DMA 1
#endif

namespace pocket::zp {

RowSplit splitRow(uintptr_t addr, size_t len, size_t align) {
  RowSplit s;
  const uintptr_t end = addr + len;
  const uintptr_t midStart = (addr + align - 1) / align * align;
  const uintptr_t midEnd = end / align * align;
  if (midStart >= midEnd) {
    s.head = len;
    return s;
  }
  s.head = midStart - addr;
  s.mid = midEnd - midStart;
  s.tail = end - midEnd;
  return s;
}

#ifdef POCKET_SYNC_DMA

namespace {

/// Blocks per DMA run (rows of a narrow rectangle, or pairs of whole rows).
constexpr size_t kBlocks = 32;
constexpr int kTimeoutMs = 100;

K_SEM_DEFINE(g_done, 0, 1);

void dmaDone(const struct device* /*dev*/, void* user, uint32_t channel, int status) {
  static_cast<FrameSync*>(user)->onDone(channel, status);
}

/// Memory the CPU only reads to set up a run: PSRAM where there is some
/// (internal RAM is scarce).
void* allocBlocks(size_t bytes) {
#ifdef CONFIG_SHARED_MULTI_HEAP
  void* p = shared_multi_heap_alloc(SMH_REG_ATTR_EXTERNAL, bytes);
  if (p != nullptr) return p;
#endif
  return malloc(bytes);
}

void* allocTest(size_t bytes) {
#ifdef CONFIG_SHARED_MULTI_HEAP
  // Where the frame buffers are: PSRAM, past the data cache.
  return shared_multi_heap_aligned_alloc(SMH_REG_ATTR_EXTERNAL, FrameSync::kAlign, bytes);
#else
  return aligned_alloc(FrameSync::kAlign, bytes);
#endif
}

void freeTest(void* p) {
#ifdef CONFIG_SHARED_MULTI_HEAP
  shared_multi_heap_free(p);
#else
  free(p);
#endif
}

}  // namespace

void FrameSync::onDone(uint32_t channel, int status) {
  // A memory-to-memory pair reports on both halves (the GDMA), the end of
  // the copy on the receiving one: the channel set up.
  if (channel != channel_ || status == DMA_STATUS_BLOCK) return;
  status_ = status;
  k_sem_give(&g_done);
}

bool FrameSync::begin() {
  const struct device* dev = DEVICE_DT_GET(DT_PHANDLE(POCKET_SYNC_NODE, frame_sync_dma));
  if (!device_is_ready(dev)) {
    LOG_WRN("frame sync DMA not ready, the CPU copies");
    return false;
  }
  if (blocks_ == nullptr) {
    blocks_ = static_cast<struct dma_block_config*>(allocBlocks(kBlocks * sizeof *blocks_));
    if (blocks_ == nullptr) return false;
  }
  maxBlocks_ = kBlocks;
  channel_ = DT_PROP(POCKET_SYNC_NODE, frame_sync_channel);
  dev_ = dev;

  // A test copy of a rectangle with unaligned edges, as LVGL asks for: the
  // DMA path must leave the same bytes as the CPU, and nothing else.
  constexpr size_t kPitch = 1600, kRows = 6, kX = 70, kBytes = 1342;
  constexpr size_t kSize = kPitch * kRows;
  auto* src = static_cast<uint8_t*>(allocTest(kSize));
  auto* dst = static_cast<uint8_t*>(allocTest(kSize));
  bool ok = src != nullptr && dst != nullptr;
  if (ok) {
    for (size_t i = 0; i < kSize; ++i) src[i] = static_cast<uint8_t>(i * 7 + 3);
    memset(dst, 0xEE, kSize);
    (void)sys_cache_data_flush_range(src, kSize);
    (void)sys_cache_data_flush_range(dst, kSize);
    copy(src + kPitch + kX, dst + kPitch + kX, kPitch, kBytes, kRows - 2);
    for (size_t i = 0; ok && i < kSize; ++i) {
      const size_t row = i / kPitch, col = i % kPitch;
      const bool in = row >= 1 && row < kRows - 1 && col >= kX && col < kX + kBytes;
      ok = dst[i] == (in ? src[i] : 0xEE);
    }
    ok = ok && dev_ != nullptr;  // no DMA error on the way
  }
  if (src != nullptr) freeTest(src);
  if (dst != nullptr) freeTest(dst);
  if (!ok) {
    LOG_ERR("frame sync DMA test copy failed, the CPU copies");
    dev_ = nullptr;
    return false;
  }
  LOG_INF("frame buffer sync by DMA (channel %u)", static_cast<unsigned>(channel_));
  return true;
}

bool FrameSync::start(size_t n) {
  // The DMA writes PSRAM past the data cache: lines of the destination
  // still dirty in it would land on the copy when evicted. (The driver
  // writes the source back first and drops the destination lines after.)
  auto* lo = reinterpret_cast<uint8_t*>(static_cast<uintptr_t>(blocks_[0].dest_address));
  auto* hi = reinterpret_cast<uint8_t*>(static_cast<uintptr_t>(blocks_[n - 1].dest_address)) +
             blocks_[n - 1].block_size;
  (void)sys_cache_data_flush_and_invd_range(lo, static_cast<size_t>(hi - lo));
  for (size_t i = 0; i < n; ++i) blocks_[i].next_block = i + 1 < n ? &blocks_[i + 1] : nullptr;
  struct dma_config cfg = {};
  cfg.channel_direction = MEMORY_TO_MEMORY;
  cfg.channel_priority = 0;  // the panel's refills come first
  cfg.source_burst_length = kAlign;
  cfg.dest_burst_length = kAlign;
  cfg.source_data_size = 4;
  cfg.dest_data_size = 4;
  cfg.block_count = static_cast<uint32_t>(n);
  cfg.head_block = &blocks_[0];
  cfg.dma_callback = dmaDone;
  cfg.user_data = this;
  k_sem_reset(&g_done);
  status_ = 0;
  int ret = dma_config(dev_, channel_, &cfg);
  if (ret == 0) ret = dma_start(dev_, channel_);
  if (ret != 0) fail(ret);
  return ret == 0;
}

bool FrameSync::wait() {
  int ret = k_sem_take(&g_done, K_MSEC(kTimeoutMs)) == 0 ? status_ : -ETIMEDOUT;
  if (ret != 0) fail(ret);
  return ret == 0;
}

void FrameSync::fail(int err) {
  (void)dma_stop(dev_, channel_);
  LOG_ERR("frame sync DMA failed (%d), the CPU copies from now on", err);
  dev_ = nullptr;
}

void FrameSync::copy(const uint8_t* src, uint8_t* dst, size_t pitch, size_t bytes, size_t rows) {
  // The aligned middle of a row, or none: then the whole row by CPU. Both
  // buffers must share the alignment (same offsets in aligned buffers).
  auto split = [&](size_t row) {
    const size_t off = row * pitch;
    const uintptr_t d = reinterpret_cast<uintptr_t>(dst + off);
    if (reinterpret_cast<uintptr_t>(src + off) % kAlign != d % kAlign) return RowSplit{bytes, 0, 0};
    return splitRow(d, bytes, kAlign);
  };
  size_t row = 0;
  while (row < rows) {
    if (dev_ == nullptr) {
      for (; row < rows; ++row) memcpy(dst + row * pitch, src + row * pitch, bytes);
      return;
    }
    // The middles of the next rows as DMA blocks, merging those that run
    // on (whole rows); a row never spans two runs.
    const size_t first = row;
    size_t n = 0;
    for (; row < rows; ++row) {
      const RowSplit s = split(row);
      if (s.mid == 0) continue;
      if (n + (s.mid + kMaxBlock - 1) / kMaxBlock > maxBlocks_) break;
      const uintptr_t d = reinterpret_cast<uintptr_t>(dst + row * pitch + s.head);
      const uintptr_t a = reinterpret_cast<uintptr_t>(src + row * pitch + s.head);
      size_t done = 0;
      if (n > 0) {
        struct dma_block_config& b = blocks_[n - 1];
        if (b.dest_address + b.block_size == d && b.source_address + b.block_size == a) {
          done = MIN(s.mid, kMaxBlock - b.block_size);
          b.block_size += static_cast<uint32_t>(done);
        }
      }
      while (done < s.mid) {
        const size_t len = MIN(s.mid - done, kMaxBlock);
        blocks_[n] = {};
        using Addr = decltype(blocks_[n].dest_address);
        blocks_[n].source_address = static_cast<Addr>(a + done);
        blocks_[n].dest_address = static_cast<Addr>(d + done);
        blocks_[n].block_size = static_cast<uint32_t>(len);
        ++n;
        done += len;
      }
    }
    const bool started = n > 0 && start(n);
    // Meanwhile the CPU: heads and tails (other cache lines than the
    // middles), whole rows without a DMA part.
    for (size_t r = first; r < row; ++r) {
      const RowSplit s = split(r);
      uint8_t* d = dst + r * pitch;
      const uint8_t* a = src + r * pitch;
      if (!started || s.mid == 0) {
        memcpy(d, a, bytes);
        continue;
      }
      memcpy(d, a, s.head);
      memcpy(d + s.head + s.mid, a + s.head + s.mid, s.tail);
    }
    if (started && !wait()) {
      for (size_t r = first; r < row; ++r) memcpy(dst + r * pitch, src + r * pitch, bytes);
    }
  }
}

#else  // !POCKET_SYNC_DMA

void FrameSync::onDone(uint32_t, int) {}

bool FrameSync::begin() { return false; }

void FrameSync::copy(const uint8_t* src, uint8_t* dst, size_t pitch, size_t bytes, size_t rows) {
  for (size_t row = 0; row < rows; ++row) memcpy(dst + row * pitch, src + row * pitch, bytes);
}

#endif  // POCKET_SYNC_DMA

}  // namespace pocket::zp
