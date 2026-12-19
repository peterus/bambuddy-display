#pragma once
// RGB565 colours and alpha blending.

#include <stdint.h>

namespace pocket {
namespace ui {

using Color = uint16_t;  ///< RGB565, native byte order

constexpr Color rgb(uint8_t r, uint8_t g, uint8_t b) {
  return static_cast<Color>(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

/// Blends `fg` over `bg` with coverage `alpha` (0 = bg, 255 = fg).
inline Color blend(Color bg, Color fg, uint8_t alpha) {
  if (alpha == 0) return bg;
  if (alpha == 255) return fg;
  // Work on 5/6/5 channels with 8-bit alpha (rounded).
  uint32_t a = alpha, ia = 255u - alpha;
  uint32_t r = (((fg >> 11) & 0x1F) * a + ((bg >> 11) & 0x1F) * ia + 127) / 255;
  uint32_t g = (((fg >> 5) & 0x3F) * a + ((bg >> 5) & 0x3F) * ia + 127) / 255;
  uint32_t b = ((fg & 0x1F) * a + (bg & 0x1F) * ia + 127) / 255;
  return static_cast<Color>((r << 11) | (g << 5) | b);
}

/// Converts RGB565 to 8-bit RGB (for PNG output).
inline void toRgb888(Color c, uint8_t& r, uint8_t& g, uint8_t& b) {
  uint8_t r5 = (c >> 11) & 0x1F, g6 = (c >> 5) & 0x3F, b5 = c & 0x1F;
  r = static_cast<uint8_t>((r5 << 3) | (r5 >> 2));
  g = static_cast<uint8_t>((g6 << 2) | (g6 >> 4));
  b = static_cast<uint8_t>((b5 << 3) | (b5 >> 2));
}

}  // namespace ui
}  // namespace pocket
