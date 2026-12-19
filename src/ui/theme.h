#pragma once
// Look of the GUI: colours, fonts and the layout metrics derived from the
// panel size. One code path for every board: the CYD (320x240) gets the
// compact metrics, panels from 640 px width (CrowPanel 800x480) the wide
// ones — larger fonts and touch targets, overview cards side by side, the
// printer page in two columns, labels in the navigation rail.
//
// The wide layout comes in three densities (UiDensity, "Anzeigegröße"):
// the same 800x480 pixels are 133 dpi on the 7" and 187 dpi on the 5", so
// the 7" defaults to Kompakt (body 17 px, low cards, 48 px = 9 mm touch
// targets), the 5" to Normal; Groß is for reading from afar. Each
// density has its own font set; the 800x480 builds link all three.

#include <lvgl.h>
#include <stdint.h>

#include "core/settings.h"
#include "ui/format.h"

/// The board's own density (the "Auto" of the setting): a build sets
/// -D POCKET_UI_DENSITY=Compact|Normal|Large (platformio.ini; Zephyr:
/// Kconfig POCKET_UI_DENSITY_*, set per board in zephyr/app/boards/).
#ifndef POCKET_UI_DENSITY
#define POCKET_UI_DENSITY Normal
#endif

namespace pocket {
namespace ui {

namespace palette {
constexpr uint32_t kBackground = 0x0E1116;
constexpr uint32_t kRail = 0x080A0D;
constexpr uint32_t kSurface = 0x1A1F27;
constexpr uint32_t kSurfaceHigh = 0x262D37;
constexpr uint32_t kBorder = 0x323A46;
constexpr uint32_t kText = 0xEDF0F4;
constexpr uint32_t kTextDim = 0xA2ABB7;
constexpr uint32_t kTextFaint = 0x6B7583;
constexpr uint32_t kAccent = 0x1DB954;  ///< controls, active rail item
constexpr uint32_t kBlue = 0x409CFF;    ///< printing / progress
constexpr uint32_t kGreen = 0x30D158;   ///< ok / finished
constexpr uint32_t kAmber = 0xFFB31E;   ///< paused / warning / stale
constexpr uint32_t kRed = 0xFF453A;     ///< failed / error
constexpr uint32_t kGrey = 0x7A8494;    ///< idle / offline
constexpr uint32_t kOnColor = 0x0A0C10; ///< text on a coloured badge
}  // namespace palette

inline lv_color_t col(uint32_t hex) { return lv_color_hex(hex); }

constexpr UiDensity kBoardDensity = UiDensity::POCKET_UI_DENSITY;
static_assert(kBoardDensity != UiDensity::Auto && kBoardDensity < UiDensity::Count,
              "POCKET_UI_DENSITY must be Compact, Normal or Large");

/// The density `setting` asks for, Auto replaced by `board`'s.
UiDensity effectiveDensity(UiDensity setting, UiDensity board);

/// Colour of a printer / alert tone (strings_de.h).
uint32_t toneHex(Tone t);

struct Fonts {
  const lv_font_t* small = nullptr;  ///< captions
  const lv_font_t* body = nullptr;   ///< text + icons
  const lv_font_t* bold = nullptr;   ///< names, values
  const lv_font_t* title = nullptr;  ///< titles + icons
  const lv_font_t* hero = nullptr;   ///< big digits + icons
};

struct Metrics {
  int16_t width = 320;
  int16_t height = 240;
  bool wide = false;
  /// Density of the wide layout (the 320x240 one has a single size).
  UiDensity density = UiDensity::Normal;
  int16_t scalePct = 100;    ///< wide sizes relative to Normal (dim())
  int16_t pad = 8;           ///< outer padding of pages and cards
  int16_t gap = 6;           ///< between cards / rows
  int16_t radius = 10;       ///< card corners
  int16_t railWidth = 56;    ///< navigation rail
  int16_t statusHeight = 40; ///< status bar of the main screen
  int16_t touchMin = 40;     ///< smallest touch target
  int16_t rowHeight = 44;    ///< settings rows
  int16_t ring = 58;         ///< progress ring of an overview card
  int16_t heroRing = 96;     ///< progress ring of the printer page
  int16_t ringWidth = 6;     ///< arc stroke
  int16_t cardColumns = 1;   ///< overview cards per row
  int16_t swatch = 22;       ///< AMS colour swatch
  Fonts fonts;

  /// A size without a field of its own: `cydPx` in the 320x240 layout,
  /// `widePx` (Normal) scaled to the density in the wide one.
  int16_t dim(int16_t cydPx, int16_t widePx) const {
    return wide ? static_cast<int16_t>((widePx * scalePct + 50) / 100) : cydPx;
  }
};

/// Metrics for a `width` x `height` landscape panel. Wide from 640 px, in
/// `density` (Auto = kBoardDensity).
Metrics metricsFor(int16_t width, int16_t height, UiDensity density = UiDensity::Auto);

/// Applies the dark theme to `display` (LVGL default theme + our fonts).
void applyTheme(lv_display_t* display, const Metrics& m);

}  // namespace ui
}  // namespace pocket
