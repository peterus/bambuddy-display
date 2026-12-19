// Unit tests for src/ui/camera_image (JPEG snapshot -> PixelSink) over the
// synthetic grid fixtures in test/fixtures/camera/ (see README.md there).

#include <stdio.h>
#include <string.h>
#include <unity.h>

#include "third_party/tjpgd/tjpgdcnf.h"

#include <string>
#include <vector>

#include "fixtures.h"
#include "ui/camera_image.h"

using namespace pocket;
using namespace pocket::ui;

void setUp() {}
void tearDown() {}

namespace {

// Mirrors PALETTE / COLS / ROWS of test/fixtures/camera/gen_fixtures.py.
const uint8_t kPalette[12][3] = {
    {255, 0, 0},   {0, 255, 0},   {0, 0, 255},     {255, 255, 0},
    {0, 255, 255}, {255, 0, 255}, {255, 255, 255}, {0, 0, 0},
    {255, 128, 0}, {128, 0, 255}, {128, 128, 128}, {0, 128, 64},
};
constexpr int kCols = 4;
constexpr int kRows = 3;

constexpr int kScreenWidth = 320;
constexpr int kScreenHeight = 240;

const Rect kFull{0, 0, kScreenWidth, kScreenHeight};

constexpr Color kUnwritten = 0x1234;

/// Framebuffer sink: records every pixel and how often it was written, and
/// fails on pushes outside the screen. Scribbles over the pushed pixels
/// afterwards (allowed by the PixelSink contract) to catch reuse.
class FrameSink : public PixelSink {
 public:
  FrameSink() : fb(kScreenWidth * kScreenHeight, kUnwritten), writes(fb.size(), 0) {}

  void push(int x, int y, int w, int h, Color* pixels) override {
    ++pushes;
    TEST_ASSERT_TRUE(w > 0 && h > 0);
    TEST_ASSERT_TRUE(x >= 0 && y >= 0 && x + w <= kScreenWidth && y + h <= kScreenHeight);
    for (int j = 0; j < h; ++j) {
      for (int i = 0; i < w; ++i) {
        const size_t idx = static_cast<size_t>((y + j) * kScreenWidth + x + i);
        fb[idx] = pixels[j * w + i];
        ++writes[idx];
      }
    }
    memset(pixels, 0xA5, static_cast<size_t>(w * h) * sizeof(Color));
  }

  Color at(int x, int y) const { return fb[static_cast<size_t>(y * kScreenWidth + x)]; }
  int writesAt(int x, int y) const { return writes[static_cast<size_t>(y * kScreenWidth + x)]; }

  std::vector<Color> fb;
  std::vector<int> writes;
  int pushes = 0;
};

/// MemorySource that counts the bytes handed out.
class CountingSource : public ByteSource {
 public:
  explicit CountingSource(const std::string& data) : mem_(data.data(), data.size()) {}
  int read() override {
    const int c = mem_.read();
    if (c >= 0) ++consumed;
    return c;
  }
  size_t readBytes(char* buffer, size_t length) override {
    const size_t n = mem_.readBytes(buffer, length);
    consumed += n;
    return n;
  }
  size_t consumed = 0;

 private:
  MemorySource mem_;
};

ParseResult decode(CameraImage& img, const std::string& jpeg, size_t* consumed = nullptr) {
  CountingSource src(jpeg);
  const ParseResult r = img.consume(src);
  if (consumed != nullptr) *consumed = src.consumed;
  return r;
}

/// Distance (source pixels) from `v` to the nearest cell boundary of an axis
/// of `size` pixels split into `cells`.
int boundaryDistance(int v, int size, int cells) {
  int best = size;
  for (int c = 1; c < cells; ++c) {
    const int b = c * size / cells;
    const int d = v < b ? b - v : v - b;
    if (d < best) best = d;
  }
  return best;
}

/// Checks every image pixel was written exactly once, the letterbox is black
/// and written once, nothing outside `viewport` was touched, and the colours
/// away from cell edges match the grid at the chosen scale and crop.
void checkFrame(const CameraImage& img, const FrameSink& sink, const Rect& viewport) {
  const Rect& ir = img.imageRect();
  const int s = img.scaleShift();
  const int srcW = img.sourceWidth();
  const int srcH = img.sourceHeight();
  const int margin = 16 + (1 << s);
  int checked = 0;
  for (int y = 0; y < kScreenHeight; ++y) {
    for (int x = 0; x < kScreenWidth; ++x) {
      const bool inView = x >= viewport.x && x < viewport.right() && y >= viewport.y &&
                          y < viewport.bottom();
      const bool inImage = x >= ir.x && x < ir.right() && y >= ir.y && y < ir.bottom();
      char msg[64];
      snprintf(msg, sizeof msg, "pixel (%d, %d)", x, y);
      if (!inView) {
        TEST_ASSERT_EQUAL_MESSAGE(0, sink.writesAt(x, y), msg);
        continue;
      }
      TEST_ASSERT_EQUAL_MESSAGE(1, sink.writesAt(x, y), msg);
      if (!inImage) {
        TEST_ASSERT_EQUAL_HEX16_MESSAGE(0, sink.at(x, y), msg);
        continue;
      }
      // Source pixel block shown at (x, y).
      const int sx = (x - ir.x + img.cropX()) << s;
      const int sy = (y - ir.y + img.cropY()) << s;
      if (boundaryDistance(sx, srcW, kCols) < margin || boundaryDistance(sy, srcH, kRows) < margin) {
        continue;
      }
      if ((x + y) % 3 != 0) continue;  // a sample is plenty
      const uint8_t* want = kPalette[(sy * kRows / srcH) * kCols + sx * kCols / srcW];
      uint8_t r, g, b;
      toRgb888(sink.at(x, y), r, g, b);
      const int dr = r - want[0], dg = g - want[1], db = b - want[2];
      snprintf(msg, sizeof msg, "pixel (%d, %d) = %u,%u,%u", x, y, r, g, b);
      TEST_ASSERT_TRUE_MESSAGE(dr * dr < 40 * 40 && dg * dg < 40 * 40 && db * db < 40 * 40, msg);
      ++checked;
    }
  }
  TEST_ASSERT_TRUE(checked > 500);
}

/// Overwrites the dimensions in the SOF0 segment.
void patchSize(std::string& jpeg, uint16_t width, uint16_t height) {
  const size_t p = jpeg.find("\xFF\xC0");
  TEST_ASSERT_NOT_EQUAL(std::string::npos, p);
  jpeg[p + 5] = static_cast<char>(height >> 8);
  jpeg[p + 6] = static_cast<char>(height & 0xFF);
  jpeg[p + 7] = static_cast<char>(width >> 8);
  jpeg[p + 8] = static_cast<char>(width & 0xFF);
}

}  // namespace

void test_choose_scale() {
  TEST_ASSERT_EQUAL_UINT8(0, CameraImage::chooseScale(160, 320));
  TEST_ASSERT_EQUAL_UINT8(0, CameraImage::chooseScale(320, 320));
  TEST_ASSERT_EQUAL_UINT8(0, CameraImage::chooseScale(639, 320));
  TEST_ASSERT_EQUAL_UINT8(1, CameraImage::chooseScale(640, 320));
  TEST_ASSERT_EQUAL_UINT8(1, CameraImage::chooseScale(1279, 320));
  TEST_ASSERT_EQUAL_UINT8(2, CameraImage::chooseScale(1280, 320));
  TEST_ASSERT_EQUAL_UINT8(2, CameraImage::chooseScale(1920, 320));
  TEST_ASSERT_EQUAL_UINT8(3, CameraImage::chooseScale(2560, 320));
  TEST_ASSERT_EQUAL_UINT8(3, CameraImage::chooseScale(4096, 320));
}

void test_640x480_half_scale_fills_screen() {
  FrameSink sink;
  CameraImage img(sink, kFull);
  TEST_ASSERT_EQUAL(ParseResult::Ok, decode(img, loadFixture("camera/grid_640x480.jpg")));
  TEST_ASSERT_EQUAL(640, img.sourceWidth());
  TEST_ASSERT_EQUAL(480, img.sourceHeight());
  TEST_ASSERT_EQUAL_UINT8(1, img.scaleShift());
  TEST_ASSERT_EQUAL(0, img.cropX());
  TEST_ASSERT_EQUAL(0, img.cropY());
  TEST_ASSERT_EQUAL(0, img.imageRect().x);
  TEST_ASSERT_EQUAL(0, img.imageRect().y);
  TEST_ASSERT_EQUAL(320, img.imageRect().w);
  TEST_ASSERT_EQUAL(240, img.imageRect().h);
  TEST_ASSERT_TRUE(img.poolUsed() > 0 && img.poolUsed() <= kCameraWorkPoolBytes);
  char msg[64];
  snprintf(msg, sizeof msg, "TJpgDec work pool used: %u bytes",
           static_cast<unsigned>(img.poolUsed()));
  TEST_MESSAGE(msg);
  checkFrame(img, sink, kFull);
}

void test_1280x720_letterbox_top_bottom() {
  FrameSink sink;
  CameraImage img(sink, kFull);
  TEST_ASSERT_EQUAL(ParseResult::Ok, decode(img, loadFixture("camera/grid_1280x720.jpg")));
  TEST_ASSERT_EQUAL_UINT8(2, img.scaleShift());
  TEST_ASSERT_EQUAL(320, img.scaledWidth());
  TEST_ASSERT_EQUAL(180, img.scaledHeight());
  TEST_ASSERT_EQUAL(0, img.imageRect().x);
  TEST_ASSERT_EQUAL(30, img.imageRect().y);
  TEST_ASSERT_EQUAL(320, img.imageRect().w);
  TEST_ASSERT_EQUAL(180, img.imageRect().h);
  checkFrame(img, sink, kFull);
  TEST_ASSERT_EQUAL_HEX16(0, sink.at(0, 0));
  TEST_ASSERT_EQUAL_HEX16(0, sink.at(319, 29));
  TEST_ASSERT_EQUAL_HEX16(0, sink.at(160, 210));
  TEST_ASSERT_EQUAL_HEX16(0, sink.at(319, 239));
}

void test_1920x1080_centre_crop_and_early_stop() {
  FrameSink sink;
  CameraImage img(sink, kFull);
  const std::string jpeg = loadFixture("camera/grid_1920x1080.jpg");
  size_t consumed = 0;
  TEST_ASSERT_EQUAL(ParseResult::Ok, decode(img, jpeg, &consumed));
  TEST_ASSERT_EQUAL_UINT8(2, img.scaleShift());
  TEST_ASSERT_EQUAL(480, img.scaledWidth());
  TEST_ASSERT_EQUAL(270, img.scaledHeight());
  TEST_ASSERT_EQUAL(80, img.cropX());
  TEST_ASSERT_EQUAL(15, img.cropY());
  TEST_ASSERT_EQUAL(0, img.imageRect().x);
  TEST_ASSERT_EQUAL(0, img.imageRect().y);
  checkFrame(img, sink, kFull);
  // Rows below the visible window were never decoded.
  TEST_ASSERT_TRUE(img.stoppedEarly());
  TEST_ASSERT_TRUE(consumed < jpeg.size());
}

void test_narrow_image_letterboxed_all_sides() {
  FrameSink sink;
  CameraImage img(sink, kFull);
  TEST_ASSERT_EQUAL(ParseResult::Ok, decode(img, loadFixture("camera/grid_160x120.jpg")));
  TEST_ASSERT_EQUAL_UINT8(0, img.scaleShift());
  TEST_ASSERT_EQUAL(80, img.imageRect().x);
  TEST_ASSERT_EQUAL(60, img.imageRect().y);
  TEST_ASSERT_EQUAL(160, img.imageRect().w);
  TEST_ASSERT_EQUAL(120, img.imageRect().h);
  TEST_ASSERT_FALSE(img.stoppedEarly());
  checkFrame(img, sink, kFull);
  TEST_ASSERT_EQUAL_HEX16(0, sink.at(79, 100));
  TEST_ASSERT_EQUAL_HEX16(0, sink.at(240, 100));
}

void test_viewport_below_header() {
  FrameSink sink;
  const Rect view{0, 40, kScreenWidth, 200};
  CameraImage img(sink, view);
  TEST_ASSERT_EQUAL(ParseResult::Ok, decode(img, loadFixture("camera/grid_640x480.jpg")));
  TEST_ASSERT_EQUAL_UINT8(1, img.scaleShift());
  TEST_ASSERT_EQUAL(0, img.cropX());
  TEST_ASSERT_EQUAL(20, img.cropY());
  TEST_ASSERT_EQUAL(40, img.imageRect().y);
  TEST_ASSERT_EQUAL(200, img.imageRect().h);
  checkFrame(img, sink, view);
}

void test_progressive_is_invalid() {
  FrameSink sink;
  CameraImage img(sink, kFull);
  TEST_ASSERT_EQUAL(ParseResult::InvalidJson,
                    decode(img, loadFixture("camera/grid_640x480_progressive.jpg")));
  TEST_ASSERT_EQUAL(0, sink.pushes);
}

void test_garbage_and_empty_are_invalid() {
  FrameSink sink;
  CameraImage img(sink, kFull);
  TEST_ASSERT_EQUAL(ParseResult::InvalidJson, decode(img, ""));
  TEST_ASSERT_EQUAL(ParseResult::InvalidJson, decode(img, "{\"detail\":\"Not Found\"}"));
  std::string noise(4096, '\0');
  for (size_t i = 0; i < noise.size(); ++i) noise[i] = static_cast<char>((i * 7919u) >> 3);
  TEST_ASSERT_EQUAL(ParseResult::InvalidJson, decode(img, noise));
  // A JPEG start marker followed by junk.
  TEST_ASSERT_EQUAL(ParseResult::InvalidJson, decode(img, std::string("\xFF\xD8\xFF") + noise));
  TEST_ASSERT_EQUAL(0, sink.pushes);
  // A non-JPEG body fails after its first two bytes instead of being
  // scanned for a start marker up to the cap.
  size_t consumed = 0;
  TEST_ASSERT_EQUAL(ParseResult::InvalidJson,
                    decode(img, "<html>" + std::string(100000, 'x'), &consumed));
  TEST_ASSERT_EQUAL_UINT(2, consumed);
  TEST_ASSERT_EQUAL(ParseResult::InvalidJson, decode(img, "\xFF"));
}

void test_truncated_is_invalid() {
  const std::string jpeg = loadFixture("camera/grid_640x480.jpg");
  FrameSink sink;
  CameraImage img(sink, kFull);
  // Cut inside the headers: nothing drawn.
  TEST_ASSERT_EQUAL(ParseResult::InvalidJson, decode(img, jpeg.substr(0, 200)));
  TEST_ASSERT_EQUAL(0, sink.pushes);
  // Cut inside the scan: the top is drawn, then the stream ends.
  TEST_ASSERT_EQUAL(ParseResult::InvalidJson, decode(img, jpeg.substr(0, jpeg.size() / 2)));
  TEST_ASSERT_TRUE(sink.pushes > 0);
}

void test_oversized_dimensions_rejected() {
  FrameSink sink;
  CameraImage img(sink, kFull);
  std::string jpeg = loadFixture("camera/grid_640x480.jpg");
  patchSize(jpeg, 4097, 480);
  TEST_ASSERT_EQUAL(ParseResult::TooLarge, decode(img, jpeg));
  TEST_ASSERT_EQUAL(4097, img.sourceWidth());
  patchSize(jpeg, 640, 60000);
  TEST_ASSERT_EQUAL(ParseResult::TooLarge, decode(img, jpeg));
  TEST_ASSERT_EQUAL(0, sink.pushes);
}

void test_flat_image_scaled_to_nothing_skips_decoding() {
  // 2560x4 at 1/8 is 320x0: only the black bars are drawn and the scan data
  // is not read at all.
  FrameSink sink;
  CameraImage img(sink, kFull);
  std::string jpeg = loadFixture("camera/grid_640x480.jpg");
  patchSize(jpeg, 2560, 4);
  size_t consumed = 0;
  TEST_ASSERT_EQUAL(ParseResult::Ok, decode(img, jpeg, &consumed));
  TEST_ASSERT_EQUAL_UINT8(3, img.scaleShift());
  TEST_ASSERT_TRUE(img.imageRect().empty());
  // At most one JD_SZBUF refill (header parsing reads ahead), never the
  // whole stream.
  TEST_ASSERT_LESS_OR_EQUAL(static_cast<size_t>(JD_SZBUF), consumed);
  TEST_ASSERT_LESS_THAN(jpeg.size(), consumed);
}

void test_reusable_after_error() {
  FrameSink sink;
  CameraImage img(sink, kFull);
  TEST_ASSERT_EQUAL(ParseResult::InvalidJson, decode(img, "garbage"));
  TEST_ASSERT_EQUAL(0, img.sourceWidth());
  TEST_ASSERT_EQUAL(ParseResult::Ok, decode(img, loadFixture("camera/grid_640x480.jpg")));
  checkFrame(img, sink, kFull);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_choose_scale);
  RUN_TEST(test_640x480_half_scale_fills_screen);
  RUN_TEST(test_1280x720_letterbox_top_bottom);
  RUN_TEST(test_1920x1080_centre_crop_and_early_stop);
  RUN_TEST(test_narrow_image_letterboxed_all_sides);
  RUN_TEST(test_viewport_below_header);
  RUN_TEST(test_progressive_is_invalid);
  RUN_TEST(test_garbage_and_empty_are_invalid);
  RUN_TEST(test_truncated_is_invalid);
  RUN_TEST(test_oversized_dimensions_rejected);
  RUN_TEST(test_flat_image_scaled_to_nothing_skips_decoding);
  RUN_TEST(test_reusable_after_error);
  return UNITY_END();
}
