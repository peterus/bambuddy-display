#include "ui/camera_image.h"

#include <stdlib.h>
#include <string.h>

#include "third_party/tjpgd/tjpgd.h"

namespace pocket {
namespace ui {

static_assert(JD_FORMAT == 1, "CameraImage expects RGB565 output (tjpgdcnf.h)");
static_assert(JD_USE_SCALE == 1, "CameraImage needs TJpgDec's descaling (tjpgdcnf.h)");
static_assert(sizeof(Color) == sizeof(uint16_t), "RGB565 pixels are 16 bit");

namespace {

inline int imin(int a, int b) { return a < b ? a : b; }
inline int imax(int a, int b) { return a > b ? a : b; }

/// Pixels of the black line used for the letterbox bars (stack).
constexpr int kBarPixels = 160;

/// Frees the work pool on every exit path.
class PoolGuard {
 public:
  explicit PoolGuard(void* p) : p_(p) {}
  ~PoolGuard() { free(p_); }
  PoolGuard(const PoolGuard&) = delete;
  PoolGuard& operator=(const PoolGuard&) = delete;

 private:
  void* p_;
};

ParseResult mapError(JRESULT r) {
  switch (r) {
    case JDR_OK:
    case JDR_INTR:
      return ParseResult::Ok;
    case JDR_MEM1:
    case JDR_MEM2:
      return ParseResult::NoMemory;
    default:  // JDR_INP (truncated), JDR_PAR, JDR_FMT1..3 (broken/unsupported)
      return ParseResult::InvalidJson;
  }
}

}  // namespace

/// TJpgDec callbacks (C function pointers); `jd->device` is the CameraImage.
struct CameraImageAccess {
  /// Input: reads `n` bytes into `buf`, or skips them if `buf` is null.
  static size_t input(JDEC* jd, uint8_t* buf, size_t n) {
    CameraImage& self = *static_cast<CameraImage*>(jd->device);
    ByteSource& in = *self.in_;
    size_t replayed = 0;
    while (replayed < n && self.headPos_ < self.headLen_) {
      const uint8_t b = self.head_[self.headPos_++];
      if (buf != nullptr) buf[replayed] = b;
      ++replayed;
    }
    if (replayed > 0) {
      if (replayed == n) return n;
      return replayed + input(jd, buf != nullptr ? buf + replayed : nullptr, n - replayed);
    }
    if (buf == nullptr) {
      // Skipped segments (EXIF, thumbnails) can be large: discard in blocks.
      char scratch[64];
      size_t skipped = 0;
      while (skipped < n) {
        const size_t want = n - skipped < sizeof scratch ? n - skipped : sizeof scratch;
        const size_t r = in.readBytes(scratch, want);
        if (r == 0) break;
        skipped += r;
      }
      return skipped;
    }
    size_t got = 0;
    while (got < n) {
      const size_t r = in.readBytes(reinterpret_cast<char*>(buf) + got, n - got);
      if (r == 0) break;
      got += r;
    }
    return got;
  }

  static int output(JDEC* jd, void* bitmap, JRECT* rect) {
    CameraImage& self = *static_cast<CameraImage*>(jd->device);
    return self.output(static_cast<uint16_t*>(bitmap), rect->left, rect->top, rect->right,
                       rect->bottom)
               ? 1
               : 0;
  }
};

CameraImage::CameraImage(PixelSink& sink, const Rect& viewport)
    : sink_(sink), viewport_(viewport) {}

uint8_t CameraImage::chooseScale(int width, int viewWidth) {
  uint8_t s = 0;
  while (s < 3 && (width >> (s + 1)) >= viewWidth) ++s;
  return s;
}

void CameraImage::layout() {
  scale_ = chooseScale(srcW_, viewport_.w);
  const int sw = scaledWidth();
  const int sh = scaledHeight();
  // Larger than the viewport: crop the centre. Smaller: centre it.
  cropX_ = sw > viewport_.w ? (sw - viewport_.w) / 2 : 0;
  cropY_ = sh > viewport_.h ? (sh - viewport_.h) / 2 : 0;
  image_.w = imin(sw, viewport_.w);
  image_.h = imin(sh, viewport_.h);
  image_.x = viewport_.x + (viewport_.w - image_.w) / 2;
  image_.y = viewport_.y + (viewport_.h - image_.h) / 2;
}

void CameraImage::fillBlack(int x, int y, int w, int h) {
  if (w <= 0 || h <= 0) return;
  Color line[kBarPixels];
  // As many full rows per push as fit the line buffer; a row wider than it
  // goes out in pieces.
  for (int cx = x; cx < x + w; cx += kBarPixels) {
    const int cw = imin(kBarPixels, x + w - cx);
    const int rowsPerPush = imax(1, kBarPixels / cw);
    for (int cy = y; cy < y + h; cy += rowsPerPush) {
      const int ch = imin(rowsPerPush, y + h - cy);
      memset(line, 0, sizeof line);  // the sink may have modified it in place
      sink_.push(cx, cy, cw, ch, line);
    }
  }
}

void CameraImage::drawLetterbox() {
  const Rect& v = viewport_;
  fillBlack(v.x, v.y, v.w, image_.y - v.y);                                 // top
  fillBlack(v.x, image_.bottom(), v.w, v.bottom() - image_.bottom());      // bottom
  fillBlack(v.x, image_.y, image_.x - v.x, image_.h);                       // left
  fillBlack(image_.right(), image_.y, v.right() - image_.right(), image_.h);  // right
}

bool CameraImage::output(uint16_t* pixels, int left, int top, int right, int bottom) {
  // Visible window in scaled image coordinates (inclusive).
  const int visRight = cropX_ + image_.w - 1;
  const int visBottom = cropY_ + image_.h - 1;
  if (top > visBottom) {
    stoppedEarly_ = true;
    return false;
  }

  const int l = imax(left, cropX_);
  const int t = imax(top, cropY_);
  const int r = imin(right, visRight);
  const int b = imin(bottom, visBottom);
  if (l <= r && t <= b) {
    const int blockW = right - left + 1;
    const int w = r - l + 1;
    const int h = b - t + 1;
    // Compact the visible part to the front of the block, row by row. The
    // destination never lies after the source, so moving forward is safe.
    uint16_t* dst = pixels;
    const uint16_t* src = pixels + (t - top) * blockW + (l - left);
    if (dst != src || w != blockW) {
      for (int y = 0; y < h; ++y) {
        memmove(dst, src, static_cast<size_t>(w) * sizeof(uint16_t));
        dst += w;
        src += blockW;
      }
    }
    sink_.push(image_.x + (l - cropX_), image_.y + (t - cropY_), w, h, pixels);
  }

  // The block that ends the last visible MCU row: nothing more to show.
  if (bottom >= visBottom && right >= scaledWidth() - 1) {
    stoppedEarly_ = bottom < scaledHeight() - 1;
    return false;
  }
  return true;
}

ParseResult CameraImage::consume(ByteSource& body) {
  srcW_ = srcH_ = 0;
  scale_ = 0;
  cropX_ = cropY_ = 0;
  image_ = Rect{};
  poolUsed_ = 0;
  stoppedEarly_ = false;
  if (viewport_.empty()) return ParseResult::Ok;

  void* pool = malloc(kCameraWorkPoolBytes);
  if (pool == nullptr) return ParseResult::NoMemory;
  PoolGuard guard(pool);

  // TJpgDec scans the whole stream for the SOI marker: a body that is not
  // a JPEG (an HTML error page with status 200) would be read up to the
  // byte cap or the deadline. Every JPEG starts with FF D8.
  headLen_ = headPos_ = 0;
  for (; headLen_ < 2; ++headLen_) {
    const int c = body.read();
    if (c < 0) return ParseResult::InvalidJson;
    head_[headLen_] = static_cast<uint8_t>(c);
  }
  if (head_[0] != 0xFF || head_[1] != 0xD8) return ParseResult::InvalidJson;
  in_ = &body;
  JDEC jd;
  JRESULT rc = jd_prepare(&jd, &CameraImageAccess::input, pool, kCameraWorkPoolBytes, this);
  if (rc != JDR_OK) {
    in_ = nullptr;
    return mapError(rc);
  }
  poolUsed_ = kCameraWorkPoolBytes - jd.sz_pool;
  srcW_ = jd.width;
  srcH_ = jd.height;
  if (srcW_ > kCameraMaxDimension || srcH_ > kCameraMaxDimension) {
    in_ = nullptr;
    return ParseResult::TooLarge;
  }

  layout();
  drawLetterbox();
  if (image_.empty()) {
    // Scaled to nothing (e.g. 4096x1 at 1/8): the bars are all there is.
    in_ = nullptr;
    return ParseResult::Ok;
  }
  rc = jd_decomp(&jd, &CameraImageAccess::output, scale_);
  in_ = nullptr;
  return mapError(rc);
}

}  // namespace ui
}  // namespace pocket
