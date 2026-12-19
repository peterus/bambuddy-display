#pragma once
// CameraImage — streams a camera snapshot (JPEG) onto the screen.
//
// The JPEG is decoded with ChaN's TJpgDec (src/third_party/tjpgd/) straight
// from the ByteSource of the HTTP body: no JPEG buffer and no framebuffer.
// TJpgDec hands out the image one MCU block (at most 16x16 pixels) at a time;
// each block is clipped to the visible window and pushed to a PixelSink in
// screen coordinates.
//
// Layout inside the viewport (the full screen in the GUI):
//   - scale: the largest of 1/1, 1/2, 1/4, 1/8 whose scaled width is still
//     >= the viewport width (1280x720 -> 1/4 = 320x180, 1920x1080 -> 1/4 =
//     480x270, 640x480 -> 1/2 = 320x240); narrower images stay at 1/1,
//   - a scaled image larger than the viewport is centre-cropped,
//   - a smaller one is centred and the rest of the viewport is filled black
//     (letterbox bars, pushed before the image).
// Decoding stops as soon as the last visible row is out, so the rest of the
// body is not even read.
//
// Memory: one malloc of kCameraWorkPoolBytes per consume() (TJpgDec's work
// pool: input buffer, Huffman/quantisation tables, MCU buffers), freed before
// it returns; plus ~0.5 KB of stack.
//
// Results (pocket::ParseResult, see ISnapshotSink):
//   Ok           decoded (or stopped early after the last visible row)
//   InvalidJson  not a JPEG TJpgDec can decode: garbage, progressive or
//                otherwise unsupported JPEG, truncated stream
//   TooLarge     width or height above kCameraMaxDimension
//   NoMemory     the work pool could not be allocated (or the JPEG needs
//                more tables than it holds)
// On errors after the header (truncated data) part of the image may already
// be on the screen; the caller draws whatever replaces it.

#include <stddef.h>
#include <stdint.h>

#include "core/json_parse.h"
#include "net/bambuddy_client.h"
#include "ui/panel.h"

namespace pocket {
namespace ui {

/// TJpgDec work pool: tables + MCU buffers (worst case ~4.0 KB for a
/// baseline JPEG with 4 quantisation tables, 2+2 Huffman tables and 4:2:0
/// MCUs) plus the JD_SZBUF input buffer (4 KB, raised from 512 B: every
/// refill cost several eRPC round trips on the former Wio port, which made a P2S frame
/// miss the request deadline halfway).
constexpr size_t kCameraWorkPoolBytes = 4096 + 4096 + 7168;  // + JD_FASTDECODE 2 LUTs
/// Larger images are rejected (TooLarge) before decoding.
constexpr int kCameraMaxDimension = 4096;

class CameraImage : public ISnapshotSink {
 public:
  /// Draws into `viewport` (screen coordinates, copied) through `sink`
  /// (kept by reference: it must outlive the object).
  CameraImage(PixelSink& sink, const Rect& viewport);

  /// Changes the viewport for the next consume().
  void setViewport(const Rect& viewport) { viewport_ = viewport; }

  ParseResult consume(ByteSource& body) override;

  // Diagnostics of the most recent consume() (0 before the header is read).
  int sourceWidth() const { return srcW_; }
  int sourceHeight() const { return srcH_; }
  /// Chosen scale as a shift: the image is shown at 1 / (1 << scaleShift()).
  uint8_t scaleShift() const { return scale_; }
  int scaledWidth() const { return srcW_ >> scale_; }
  int scaledHeight() const { return srcH_ >> scale_; }
  /// Top-left of the visible part in scaled image coordinates (centre crop).
  int cropX() const { return cropX_; }
  int cropY() const { return cropY_; }
  /// Screen rectangle covered by the image (the rest of the viewport is
  /// letterbox).
  const Rect& imageRect() const { return image_; }
  /// Work pool bytes TJpgDec used for the headers of the last image.
  size_t poolUsed() const { return poolUsed_; }
  /// True if decoding stopped after the last visible row (rest not read).
  bool stoppedEarly() const { return stoppedEarly_; }

  /// Scale shift (0..3) for an image `width` pixels wide shown in a
  /// viewport `viewWidth` wide (see the layout rules above).
  static uint8_t chooseScale(int width, int viewWidth);

 private:
  void layout();
  void drawLetterbox();
  void fillBlack(int x, int y, int w, int h);
  /// Pushes one decoded block (scaled image coordinates, inclusive bounds).
  /// Returns false once the last visible row is done (stops the decoder).
  bool output(uint16_t* pixels, int left, int top, int right, int bottom);

  friend struct CameraImageAccess;  // TJpgDec callbacks (camera_image.cpp)

  PixelSink& sink_;
  Rect viewport_;
  ByteSource* in_ = nullptr;
  /// The first body bytes, read to check the JPEG signature, replayed to
  /// TJpgDec before the rest of the stream.
  uint8_t head_[2] = {};
  uint8_t headLen_ = 0;
  uint8_t headPos_ = 0;
  int srcW_ = 0;
  int srcH_ = 0;
  uint8_t scale_ = 0;
  int cropX_ = 0;
  int cropY_ = 0;
  Rect image_;
  size_t poolUsed_ = 0;
  bool stoppedEarly_ = false;
};

}  // namespace ui
}  // namespace pocket
