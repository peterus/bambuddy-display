// Copies rectangles between the two direct-mode frame buffers: LVGL's buffer
// sync (ZephyrPanel::syncArea()). By GDMA when the devicetree gives the app a
// memory-to-memory channel (zephyr,user: frame-sync-dma = <&controller>,
// frame-sync-channel = <n>; CONFIG_POCKET_PANEL_SYNC_DMA), else by CPU.
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The DMA moves PSRAM in aligned 64-byte blocks (the burst length on the
// ESP32-S3, also its data cache line). Each row of a rectangle splits into a
// head and a tail the CPU copies and the aligned middle the DMA copies;
// middles that run on in memory (whole rows) merge into one block. The
// calling thread waits for the DMA: the copy is complete when copy()
// returns, before LVGL draws the frame.

#pragma once

#include <stddef.h>
#include <stdint.h>

struct dma_block_config;
struct device;

namespace pocket::zp {

/// One row of a rectangle: `head` bytes by CPU, then `mid` bytes by DMA
/// (aligned start and length, possibly 0), then `tail` bytes by CPU.
struct RowSplit {
  size_t head = 0;
  size_t mid = 0;
  size_t tail = 0;
};

/// Splits `len` bytes at address `addr` into an `align`-aligned middle and
/// the bytes before and after it (all head when no aligned block fits).
RowSplit splitRow(uintptr_t addr, size_t len, size_t align);

class FrameSync {
 public:
  static constexpr size_t kAlign = 64;
  /// Largest DMA block: one GDMA descriptor (4095 bytes) of whole blocks.
  static constexpr size_t kMaxBlock = 4032;

  /// Takes the devicetree's channel and checks it with a test copy; false
  /// (every copy by CPU) without a channel or when the test fails.
  bool begin();
  /// The DMA copies (begin() succeeded and no copy failed since).
  bool dma() const { return dev_ != nullptr; }

  /// Copies `rows` rows of `bytes` bytes, `pitch` apart, from `src` to `dst`
  /// (the same place in two frame buffers). Returns when done.
  void copy(const uint8_t* src, uint8_t* dst, size_t pitch, size_t bytes, size_t rows);

  /// From the DMA driver's callback (interrupt).
  void onDone(uint32_t channel, int status);

 private:
  /// Starts the DMA on the `n` blocks set up; false on an error.
  bool start(size_t n);
  /// Waits until the DMA started is done; false on an error or timeout.
  bool wait();
  /// After a DMA error: the CPU copies from now on.
  void fail(int err);

  const struct device* dev_ = nullptr;
  uint32_t channel_ = 0;
  struct dma_block_config* blocks_ = nullptr;
  size_t maxBlocks_ = 0;
  volatile int status_ = 0;
};

}  // namespace pocket::zp
