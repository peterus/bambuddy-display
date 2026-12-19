#include "ui/theme.h"

LV_FONT_DECLARE(pocket_compact_small)
LV_FONT_DECLARE(pocket_compact_body)
LV_FONT_DECLARE(pocket_compact_bold)
LV_FONT_DECLARE(pocket_compact_title)
LV_FONT_DECLARE(pocket_compact_hero)
LV_FONT_DECLARE(pocket_wide_small)
LV_FONT_DECLARE(pocket_wide_body)
LV_FONT_DECLARE(pocket_wide_bold)
LV_FONT_DECLARE(pocket_wide_title)
LV_FONT_DECLARE(pocket_wide_hero)
LV_FONT_DECLARE(pocket_wide_compact_small)
LV_FONT_DECLARE(pocket_wide_compact_body)
LV_FONT_DECLARE(pocket_wide_compact_bold)
LV_FONT_DECLARE(pocket_wide_compact_title)
LV_FONT_DECLARE(pocket_wide_compact_hero)
LV_FONT_DECLARE(pocket_wide_large_small)
LV_FONT_DECLARE(pocket_wide_large_body)
LV_FONT_DECLARE(pocket_wide_large_bold)
LV_FONT_DECLARE(pocket_wide_large_title)
LV_FONT_DECLARE(pocket_wide_large_hero)

namespace pocket {
namespace ui {

uint32_t toneHex(Tone t) {
  switch (t) {
    case Tone::Active: return palette::kBlue;
    case Tone::Ok: return palette::kGreen;
    case Tone::Warn: return palette::kAmber;
    case Tone::Error: return palette::kRed;
    case Tone::Offline:
    case Tone::Neutral: break;
  }
  return palette::kGrey;
}

namespace {

#ifdef POCKET_UI_COMPACT
constexpr bool kHaveCompact = true;
Fonts compactFonts() {
  Fonts f;
  f.small = &pocket_compact_small;
  f.body = &pocket_compact_body;
  f.bold = &pocket_compact_bold;
  f.title = &pocket_compact_title;
  f.hero = &pocket_compact_hero;
  return f;
}
#else
constexpr bool kHaveCompact = false;
#endif

#ifdef POCKET_UI_WIDE
constexpr bool kHaveWide = true;
Fonts wideFonts(UiDensity d) {
  Fonts f;
  switch (d) {
    case UiDensity::Compact:
      f.small = &pocket_wide_compact_small;
      f.body = &pocket_wide_compact_body;
      f.bold = &pocket_wide_compact_bold;
      f.title = &pocket_wide_compact_title;
      f.hero = &pocket_wide_compact_hero;
      break;
    case UiDensity::Large:
      f.small = &pocket_wide_large_small;
      f.body = &pocket_wide_large_body;
      f.bold = &pocket_wide_large_bold;
      f.title = &pocket_wide_large_title;
      f.hero = &pocket_wide_large_hero;
      break;
    default:
      f.small = &pocket_wide_small;
      f.body = &pocket_wide_body;
      f.bold = &pocket_wide_bold;
      f.title = &pocket_wide_title;
      f.hero = &pocket_wide_hero;
      break;
  }
  return f;
}
#else
constexpr bool kHaveWide = false;
#endif

/// The wide layout in `d` (fonts aside).
void wideMetrics(Metrics& m, UiDensity d) {
  m.density = d;
  switch (d) {
    case UiDensity::Compact:
      // 7" (133 dpi): 48 px = 9 mm touch targets, cards low enough for
      // three rows (six printers) on the overview, the printer page's
      // temperatures and AMS without scrolling.
      m.scalePct = 70;
      m.pad = 8;
      m.gap = 8;
      m.radius = 12;
      m.railWidth = 84;
      m.statusHeight = 52;
      m.touchMin = 48;
      m.rowHeight = 52;
      m.ring = 64;
      m.heroRing = 112;
      m.ringWidth = 7;
      m.cardColumns = 2;
      m.swatch = 28;
      break;
    case UiDensity::Large:
      m.scalePct = 120;
      m.pad = 18;
      m.gap = 14;
      m.radius = 18;
      m.railWidth = 124;
      m.statusHeight = 80;
      m.touchMin = 76;
      m.rowHeight = 84;
      m.ring = 116;
      m.heroRing = 196;
      m.ringWidth = 12;
      m.cardColumns = 1;
      m.swatch = 48;
      break;
    default:
      m.density = UiDensity::Normal;
      m.scalePct = 100;
      m.pad = 14;
      m.gap = 12;
      m.radius = 16;
      m.railWidth = 104;
      m.statusHeight = 64;
      m.touchMin = 64;
      m.rowHeight = 68;
      m.ring = 96;
      m.heroRing = 160;
      m.ringWidth = 10;
      m.cardColumns = 2;
      m.swatch = 40;
      break;
  }
}

}  // namespace

UiDensity effectiveDensity(UiDensity setting, UiDensity board) {
  if (setting != UiDensity::Auto && setting < UiDensity::Count) return setting;
  return board != UiDensity::Auto && board < UiDensity::Count ? board : UiDensity::Normal;
}

Metrics metricsFor(int16_t width, int16_t height, UiDensity density) {
  Metrics m;
  m.width = width;
  m.height = height;
  // A board links only the font sets of its resolution; a build with both
  // (host tests) picks by width.
  m.wide = kHaveWide && (width >= 640 || !kHaveCompact);
  if (m.wide) {
    const UiDensity d = effectiveDensity(density, kBoardDensity);
    wideMetrics(m, d);
#ifdef POCKET_UI_WIDE
    m.fonts = wideFonts(m.density);
#endif
  } else {
#ifdef POCKET_UI_COMPACT
    m.fonts = compactFonts();
#endif
  }
  return m;
}

void applyTheme(lv_display_t* display, const Metrics& m) {
  lv_theme_t* th = lv_theme_default_init(display, col(palette::kAccent), col(palette::kBlue),
                                         true, m.fonts.body);
  lv_display_set_theme(display, th);
  lv_obj_t* scr = lv_display_get_screen_active(display);
  lv_obj_set_style_bg_color(scr, col(palette::kBackground), 0);
}

}  // namespace ui
}  // namespace pocket
