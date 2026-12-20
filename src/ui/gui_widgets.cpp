#include "ui/gui_widgets.h"

#include <string.h>

#include "ui/icons.h"

namespace pocket {
namespace ui {

lv_obj_t* box(lv_obj_t* parent) {
  lv_obj_t* o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_set_size(o, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
  // Taps fall through to the card / button below.
  lv_obj_add_flag(o, LV_OBJ_FLAG_EVENT_BUBBLE);
  return o;
}

namespace {

lv_obj_t* flexBox(lv_obj_t* parent, lv_flex_flow_t flow, int16_t gap) {
  lv_obj_t* o = box(parent);
  lv_obj_set_flex_flow(o, flow);
  lv_obj_set_style_pad_gap(o, gap, 0);
  return o;
}

}  // namespace

lv_obj_t* hbox(lv_obj_t* parent, int16_t gap) {
  lv_obj_t* o = flexBox(parent, LV_FLEX_FLOW_ROW, gap);
  lv_obj_set_flex_align(o, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  return o;
}

lv_obj_t* vbox(lv_obj_t* parent, int16_t gap) {
  return flexBox(parent, LV_FLEX_FLOW_COLUMN, gap);
}

namespace {

/// The look every card shares, so a card carries one style reference
/// instead of a block of local properties (fewer, smaller heap blocks per
/// page rebuild).
lv_style_t g_cardStyle;
bool g_stylesInit = false;

}  // namespace

void initStyles(const Metrics& m) {
  if (g_stylesInit) {
    lv_style_reset(&g_cardStyle);
  }
  lv_style_init(&g_cardStyle);
  lv_style_set_width(&g_cardStyle, lv_pct(100));
  lv_style_set_height(&g_cardStyle, LV_SIZE_CONTENT);
  lv_style_set_bg_color(&g_cardStyle, col(palette::kSurface));
  lv_style_set_bg_opa(&g_cardStyle, LV_OPA_COVER);
  lv_style_set_radius(&g_cardStyle, m.radius);
  lv_style_set_pad_all(&g_cardStyle, m.pad);
  lv_style_set_pad_row(&g_cardStyle, m.gap / 2);
  lv_style_set_pad_column(&g_cardStyle, m.gap / 2);
  lv_style_set_layout(&g_cardStyle, LV_LAYOUT_FLEX);
  lv_style_set_flex_flow(&g_cardStyle, LV_FLEX_FLOW_COLUMN);
  g_stylesInit = true;
}

lv_obj_t* card(lv_obj_t* parent, const Metrics& /*m*/, uint32_t bgHex) {
  lv_obj_t* o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_add_style(o, &g_cardStyle, 0);
  if (bgHex != palette::kSurface) lv_obj_set_style_bg_color(o, col(bgHex), 0);
  lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(o, LV_OBJ_FLAG_EVENT_BUBBLE);
  return o;
}

lv_obj_t* label(lv_obj_t* parent, const lv_font_t* font, uint32_t colorHex, const char* text) {
  lv_obj_t* l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, col(colorHex), 0);
  lv_label_set_text(l, text != nullptr ? text : "");
  lv_obj_add_flag(l, LV_OBJ_FLAG_EVENT_BUBBLE);
  return l;
}

namespace {

/// Frees the full text setText() keeps for a shortened label.
void freeFullText(lv_event_t* e) {
  lv_obj_t* o = static_cast<lv_obj_t*>(lv_event_get_target(e));
  lv_free(lv_obj_get_user_data(o));
  lv_obj_set_user_data(o, nullptr);
}

}  // namespace

lv_obj_t* labelDots(lv_obj_t* parent, const lv_font_t* font, uint32_t colorHex, const char* text) {
  lv_obj_t* l = label(parent, font, colorHex, text);
  lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
  lv_obj_add_event_cb(l, freeFullText, LV_EVENT_DELETE, nullptr);  // setText()'s copy
  // One line: a label of content height would wrap instead of shortening.
  lv_obj_set_height(l, lv_font_get_line_height(font));
  return l;
}

lv_obj_t* badge(lv_obj_t* parent, const Metrics& m, const char* text, uint32_t bgHex) {
  lv_obj_t* l = label(parent, m.fonts.small, palette::kOnColor, text);
  lv_obj_set_style_bg_color(l, col(bgHex), 0);
  lv_obj_set_style_bg_opa(l, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(l, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_pad_hor(l, m.dim(12), 0);
  lv_obj_set_style_pad_ver(l, m.dim(4), 0);
  return l;
}

namespace {

int32_t ringValue(float percent) {
  const int32_t v = percent < 0 ? 0 : static_cast<int32_t>(percent * 10.0f + 0.5f);
  return v > 1000 ? 1000 : v;
}

}  // namespace

lv_obj_t* ring(lv_obj_t* parent, int16_t size, int16_t width, float percent, uint32_t colorHex) {
  lv_obj_t* a = lv_arc_create(parent);
  lv_obj_set_size(a, size, size);
  lv_arc_set_rotation(a, 270);
  lv_arc_set_bg_angles(a, 0, 360);
  lv_arc_set_range(a, 0, 1000);
  lv_arc_set_value(a, ringValue(percent));
  lv_obj_remove_style(a, nullptr, LV_PART_KNOB);
  lv_obj_remove_flag(a, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(a, LV_OBJ_FLAG_EVENT_BUBBLE);
  lv_obj_set_style_arc_width(a, width, LV_PART_MAIN);
  lv_obj_set_style_arc_width(a, width, LV_PART_INDICATOR);
  lv_obj_set_style_arc_color(a, col(palette::kSurfaceHigh), LV_PART_MAIN);
  lv_obj_set_style_arc_color(a, col(colorHex), LV_PART_INDICATOR);
  lv_obj_set_style_arc_rounded(a, true, LV_PART_INDICATOR);
  lv_obj_set_style_pad_all(a, 0, 0);
  return a;
}

lv_obj_t* bar(lv_obj_t* parent, int16_t height, float percent, uint32_t colorHex) {
  lv_obj_t* b = lv_bar_create(parent);
  lv_obj_set_size(b, lv_pct(100), height);
  lv_bar_set_range(b, 0, 1000);
  lv_bar_set_value(b, ringValue(percent), LV_ANIM_OFF);
  lv_obj_set_style_bg_color(b, col(palette::kSurfaceHigh), LV_PART_MAIN);
  lv_obj_set_style_bg_color(b, col(colorHex), LV_PART_INDICATOR);
  lv_obj_add_flag(b, LV_OBJ_FLAG_EVENT_BUBBLE);
  return b;
}

lv_obj_t* button(lv_obj_t* parent, const Metrics& m, const char* icon, const char* text,
                 lv_event_cb_t cb, void* userData, uint32_t bgHex, uint32_t fgHex) {
  lv_obj_t* b = lv_button_create(parent);
  lv_obj_set_height(b, m.touchMin);
  lv_obj_set_style_bg_color(b, col(bgHex), 0);
  lv_obj_set_style_radius(b, m.touchMin / 2, 0);
  lv_obj_set_style_shadow_width(b, 0, 0);
  lv_obj_set_style_pad_hor(b, m.pad * 2, 0);
  lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_gap(b, m.gap, 0);
  if (icon != nullptr) label(b, m.fonts.body, fgHex, icon);
  if (text != nullptr) label(b, m.fonts.bold, fgHex, text);
  if (cb != nullptr) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, userData);
  return b;
}

lv_obj_t* iconButton(lv_obj_t* parent, const Metrics& m, const char* icon, lv_event_cb_t cb,
                     void* userData, uint32_t fgHex) {
  lv_obj_t* b = lv_button_create(parent);
  lv_obj_set_size(b, m.touchMin, m.touchMin);
  lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
  lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_PRESSED);
  lv_obj_set_style_bg_color(b, col(palette::kSurfaceHigh), LV_STATE_PRESSED);
  lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_shadow_width(b, 0, 0);
  lv_obj_set_style_pad_all(b, 0, 0);
  lv_obj_t* l = label(b, m.fonts.title, fgHex, icon);
  lv_obj_center(l);
  if (cb != nullptr) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, userData);
  return b;
}

lv_obj_t* dot(lv_obj_t* parent, int16_t size, uint32_t fillHex, uint32_t borderHex,
              int16_t border) {
  lv_obj_t* o = box(parent);
  lv_obj_set_size(o, size, size);
  lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(o, col(fillHex), 0);
  lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
  if (border > 0) {
    lv_obj_set_style_border_width(o, border, 0);
    lv_obj_set_style_border_color(o, col(borderHex), 0);
  }
  return o;
}

lv_obj_t* caption(lv_obj_t* parent, const Metrics& m, const char* text) {
  lv_obj_t* l = label(parent, m.fonts.small, palette::kTextFaint, text);
  lv_obj_set_style_pad_top(l, m.gap / 2, 0);
  lv_obj_set_style_text_letter_space(l, 1, 0);
  return l;
}

lv_obj_t* emptyState(lv_obj_t* parent, const Metrics& m, const char* icon, const char* title,
                     const char* sub) {
  lv_obj_t* c = vbox(parent, m.gap);
  lv_obj_set_width(c, lv_pct(100));
  lv_obj_set_flex_align(c, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_top(c, m.dim(60), 0);
  label(c, m.fonts.hero, palette::kTextFaint, icon);
  label(c, m.fonts.bold, palette::kText, title);
  if (sub != nullptr) {
    lv_obj_t* s = label(c, m.fonts.small, palette::kTextDim, sub);
    lv_obj_set_width(s, lv_pct(90));
    lv_obj_set_style_text_align(s, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(s, LV_LABEL_LONG_WRAP);
  }
  return c;
}

void pageLayout(lv_obj_t* page, const Metrics& m) {
  lv_obj_set_style_pad_all(page, m.pad, 0);
  lv_obj_set_style_pad_bottom(page, m.pad * 2, 0);
  lv_obj_set_flex_flow(page, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_gap(page, m.gap, 0);
  lv_obj_set_scroll_dir(page, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(page, LV_SCROLLBAR_MODE_ACTIVE);
}

void setText(lv_obj_t* label, const char* text) {
  if (text == nullptr) text = "";
  if (lv_label_get_long_mode(label) != LV_LABEL_LONG_DOT) {
    const char* now = lv_label_get_text(label);
    if (now == nullptr || strcmp(now, text) != 0) lv_label_set_text(label, text);
    return;
  }
  // A shortened label holds "…" in its own text: keep the full text (in the
  // user data, which no other code uses on labels) to compare against.
  // labelDots() registered freeFullText() for it.
  char* full = static_cast<char*>(lv_obj_get_user_data(label));
  if (full != nullptr && strcmp(full, text) == 0) return;
  lv_free(full);
  lv_obj_set_user_data(label, lv_strdup(text));  // nullptr if out of memory: no shortcut
  lv_label_set_text(label, text);
}

void setTextColor(lv_obj_t* o, uint32_t hex) {
  const lv_color_t c = col(hex);
  if (!lv_color_eq(lv_obj_get_style_text_color(o, LV_PART_MAIN), c)) {
    lv_obj_set_style_text_color(o, c, 0);
  }
}

void setFont(lv_obj_t* o, const lv_font_t* font) {
  if (lv_obj_get_style_text_font(o, LV_PART_MAIN) != font) lv_obj_set_style_text_font(o, font, 0);
}

void setBgColor(lv_obj_t* o, uint32_t hex) {
  const lv_color_t c = col(hex);
  if (!lv_color_eq(lv_obj_get_style_bg_color(o, LV_PART_MAIN), c)) lv_obj_set_style_bg_color(o, c, 0);
}

void setBorder(lv_obj_t* o, uint32_t hex, int32_t width) {
  const lv_color_t c = col(hex);
  if (!lv_color_eq(lv_obj_get_style_border_color(o, LV_PART_MAIN), c)) {
    lv_obj_set_style_border_color(o, c, 0);
  }
  if (lv_obj_get_style_border_width(o, LV_PART_MAIN) != width) {
    lv_obj_set_style_border_width(o, width, 0);
  }
}

void setWidth(lv_obj_t* o, int32_t width) {
  if (lv_obj_get_style_width(o, LV_PART_MAIN) != width) lv_obj_set_width(o, width);
}

void setHidden(lv_obj_t* o, bool hidden) {
  if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN) == hidden) return;
  if (hidden) {
    lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
  }
}

void setRing(lv_obj_t* arc, float percent, uint32_t colorHex) {
  const int32_t v = ringValue(percent);
  if (lv_arc_get_value(arc) != v) lv_arc_set_value(arc, v);
  const lv_color_t c = col(colorHex);
  if (!lv_color_eq(lv_obj_get_style_arc_color(arc, LV_PART_INDICATOR), c)) {
    lv_obj_set_style_arc_color(arc, c, LV_PART_INDICATOR);
  }
}

void setBar(lv_obj_t* bar, float percent, uint32_t colorHex) {
  const int32_t v = ringValue(percent);
  if (lv_bar_get_value(bar) != v) lv_bar_set_value(bar, v, LV_ANIM_OFF);
  const lv_color_t c = col(colorHex);
  if (!lv_color_eq(lv_obj_get_style_bg_color(bar, LV_PART_INDICATOR), c)) {
    lv_obj_set_style_bg_color(bar, c, LV_PART_INDICATOR);
  }
}

// --- Settings rows ---------------------------------------------------------------------

/// A row of a settings group: icon, title (+ value line), right-side slot.
/// Returns the row; `slot` receives the container for the control.
lv_obj_t* settingRow(lv_obj_t* parent, const Metrics& m, const char* ic, const char* title,
                     const char* sub, lv_obj_t** slot) {
  lv_obj_t* row = box(parent);
  lv_obj_set_width(row, lv_pct(100));
  lv_obj_set_style_min_height(row, m.rowHeight, 0);
  lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_hor(row, m.pad, 0);
  lv_obj_set_style_pad_gap(row, m.gap * 2, 0);
  if (ic != nullptr) {
    lv_obj_t* i = label(row, m.fonts.body, palette::kAccent, ic);
    lv_obj_set_width(i, m.dim(30));
  }
  lv_obj_t* text = vbox(row, 0);
  lv_obj_set_flex_grow(text, 1);
  lv_obj_t* t = label(text, m.fonts.body, palette::kText, title);
  lv_obj_set_width(t, lv_pct(100));
  lv_label_set_long_mode(t, LV_LABEL_LONG_WRAP);
  if (sub != nullptr && sub[0] != '\0') {
    lv_obj_t* s = labelDots(text, m.fonts.small, palette::kTextDim, sub);
    lv_obj_set_width(s, lv_pct(100));
  }
  if (slot != nullptr) *slot = hbox(row, m.gap);
  return row;
}

/// Group card without padding; rows are separated by hairlines.
lv_obj_t* group(lv_obj_t* parent, const Metrics& m) {
  lv_obj_t* g = card(parent, m);
  lv_obj_set_style_pad_all(g, 0, 0);
  lv_obj_set_style_pad_gap(g, 0, 0);
  return g;
}

void divider(lv_obj_t* parent) {
  lv_obj_t* d = box(parent);
  lv_obj_set_size(d, lv_pct(100), 1);
  lv_obj_set_style_bg_color(d, col(palette::kBorder), 0);
  lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
}

/// Tappable navigation row with a chevron.
lv_obj_t* navRow(lv_obj_t* parent, const Metrics& m, const char* ic, const char* title,
                 const char* value, lv_event_cb_t cb, void* ud, uint32_t titleHex) {
  lv_obj_t* slot = nullptr;
  lv_obj_t* row = settingRow(parent, m, ic, title, nullptr, &slot);
  lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_remove_flag(row, LV_OBJ_FLAG_EVENT_BUBBLE);
  lv_obj_set_style_bg_color(row, col(palette::kSurfaceHigh), LV_STATE_PRESSED);
  lv_obj_set_style_bg_opa(row, LV_OPA_COVER, LV_STATE_PRESSED);
  lv_obj_set_style_radius(row, m.radius, 0);
  if (titleHex != palette::kText) {
    lv_obj_t* text = lv_obj_get_child(row, 1);
    lv_obj_set_style_text_color(lv_obj_get_child(text, 0), col(titleHex), 0);
  }
  if (value != nullptr && value[0] != '\0') {
    label(slot, m.fonts.small, palette::kTextDim, value);
  }
  label(slot, m.fonts.body, palette::kTextFaint, icon::kRight);
  lv_obj_add_event_cb(row, cb, LV_EVENT_CLICKED, ud);
  return row;
}

}  // namespace ui
}  // namespace pocket
