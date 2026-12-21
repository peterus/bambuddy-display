#pragma once
// Small widget factories shared by the GUI pages (src/ui/gui*.cpp). They
// set local styles only where a widget differs from the theme; sizes come
// from the Metrics so both resolutions use the same code.

#include <lvgl.h>
#include <stdint.h>

#include "ui/theme.h"

namespace pocket {
namespace ui {

/// (Re)initialises the shared styles for `m`; once per Gui, before any
/// widget is made.
void initStyles(const Metrics& m);
/// Transparent container without padding, scrolling or click handling.
lv_obj_t* box(lv_obj_t* parent);
/// Flex row / column container (transparent), children `gap` apart.
lv_obj_t* hbox(lv_obj_t* parent, int16_t gap);
lv_obj_t* vbox(lv_obj_t* parent, int16_t gap);
/// Rounded surface card with padding, full width of its parent.
lv_obj_t* card(lv_obj_t* parent, const Metrics& m, uint32_t bgHex = palette::kSurface);
/// Label in `font` and `colorHex`.
lv_obj_t* label(lv_obj_t* parent, const lv_font_t* font, uint32_t colorHex, const char* text);
/// One-line label that shortens with "…" to its width (set the width
/// afterwards).
lv_obj_t* labelDots(lv_obj_t* parent, const lv_font_t* font, uint32_t colorHex, const char* text);
/// Pill with dark text on `bgHex`.
lv_obj_t* badge(lv_obj_t* parent, const Metrics& m, const char* text, uint32_t bgHex);
/// Progress ring (non-interactive arc); percent < 0 draws only the track.
lv_obj_t* ring(lv_obj_t* parent, int16_t size, int16_t width, float percent, uint32_t colorHex);
/// Thin horizontal progress bar.
lv_obj_t* bar(lv_obj_t* parent, int16_t height, float percent, uint32_t colorHex);
/// Button with an icon and/or text; `cb` gets `userData`.
lv_obj_t* button(lv_obj_t* parent, const Metrics& m, const char* icon, const char* text,
                 lv_event_cb_t cb, void* userData, uint32_t bgHex = palette::kSurfaceHigh,
                 uint32_t fgHex = palette::kText);
/// Round flat icon button of size m.touchMin.
lv_obj_t* iconButton(lv_obj_t* parent, const Metrics& m, const char* icon, lv_event_cb_t cb,
                     void* userData, uint32_t fgHex = palette::kText);
/// Filled circle (colour swatch); `ringHex` draws an outline.
lv_obj_t* dot(lv_obj_t* parent, int16_t size, uint32_t fillHex, uint32_t borderHex,
              int16_t border);
/// Section caption above a group of cards ("TEMPERATUREN").
lv_obj_t* caption(lv_obj_t* parent, const Metrics& m, const char* text);
/// Centred hint for an empty page: icon, title, sub-line.
lv_obj_t* emptyState(lv_obj_t* parent, const Metrics& m, const char* icon, const char* title,
                     const char* sub);
/// Vertical scrolling page body with padding and a flex column.
void pageLayout(lv_obj_t* page, const Metrics& m);

/// Modal dialog on the top layer: a dimmed backdrop (returned, delete it
/// to close) with a centred card; `body` receives the card.
lv_obj_t* dialog(const Metrics& m, lv_obj_t** body);
/// The button row at the bottom of a dialog card.
lv_obj_t* dialogButtons(lv_obj_t* body, const Metrics& m);

// Rows of the settings pages (grouped in a card, hairlines between).

/// A row of a settings group: icon, title (+ value line), right-side slot.
/// Returns the row; `slot` receives the container for the control.
lv_obj_t* settingRow(lv_obj_t* parent, const Metrics& m, const char* ic, const char* title,
                     const char* sub, lv_obj_t** slot);
/// Group card without padding; rows are separated by hairlines.
lv_obj_t* group(lv_obj_t* parent, const Metrics& m);
void divider(lv_obj_t* parent);
/// Tappable navigation row with a chevron.
lv_obj_t* navRow(lv_obj_t* parent, const Metrics& m, const char* ic, const char* title,
                 const char* value, lv_event_cb_t cb, void* ud, uint32_t titleHex = palette::kText);

// In-place updates (Gui::fillOverview(), fillPrinter()): each setter
// changes the widget only if the value differs, so an unchanged value
// costs no redraw.
void setText(lv_obj_t* label, const char* text);
void setTextColor(lv_obj_t* o, uint32_t hex);
void setFont(lv_obj_t* o, const lv_font_t* font);
void setBgColor(lv_obj_t* o, uint32_t hex);
void setBorder(lv_obj_t* o, uint32_t hex, int32_t width);
void setWidth(lv_obj_t* o, int32_t width);
void setHidden(lv_obj_t* o, bool hidden);
/// A ring()'s value (percent < 0: track only) and colour.
void setRing(lv_obj_t* arc, float percent, uint32_t colorHex);
/// A bar()'s value (percent < 0: track only) and colour.
void setBar(lv_obj_t* bar, float percent, uint32_t colorHex);

}  // namespace ui
}  // namespace pocket
