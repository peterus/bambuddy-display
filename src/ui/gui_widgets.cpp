#include "ui/gui_widgets.h"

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

lv_obj_t* labelDots(lv_obj_t* parent, const lv_font_t* font, uint32_t colorHex, const char* text) {
  lv_obj_t* l = label(parent, font, colorHex, text);
  lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
  // One line: a label of content height would wrap instead of shortening.
  lv_obj_set_height(l, lv_font_get_line_height(font));
  return l;
}

lv_obj_t* badge(lv_obj_t* parent, const Metrics& m, const char* text, uint32_t bgHex) {
  lv_obj_t* l = label(parent, m.fonts.small, palette::kOnColor, text);
  lv_obj_set_style_bg_color(l, col(bgHex), 0);
  lv_obj_set_style_bg_opa(l, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(l, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_pad_hor(l, m.dim(7, 12), 0);
  lv_obj_set_style_pad_ver(l, m.dim(2, 4), 0);
  return l;
}

lv_obj_t* ring(lv_obj_t* parent, int16_t size, int16_t width, float percent, uint32_t colorHex) {
  lv_obj_t* a = lv_arc_create(parent);
  lv_obj_set_size(a, size, size);
  lv_arc_set_rotation(a, 270);
  lv_arc_set_bg_angles(a, 0, 360);
  lv_arc_set_range(a, 0, 1000);
  int32_t v = percent < 0 ? 0 : static_cast<int32_t>(percent * 10.0f + 0.5f);
  if (v > 1000) v = 1000;
  lv_arc_set_value(a, v);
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
  int32_t v = percent < 0 ? 0 : static_cast<int32_t>(percent * 10.0f + 0.5f);
  if (v > 1000) v = 1000;
  lv_bar_set_value(b, v, LV_ANIM_OFF);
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
  lv_obj_set_style_pad_top(c, m.dim(20, 60), 0);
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

}  // namespace ui
}  // namespace pocket
