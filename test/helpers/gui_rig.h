#pragma once
// Host-test helper: the LVGL GUI (src/ui/gui.h) on a framebuffer panel,
// with a simulated finger and PNG output. One GuiRig at a time (LVGL is a
// singleton); the destructor shuts LVGL down so the next rig starts clean.

#include <lvgl.h>
#include <stdlib.h>
#include <string.h>
#include <unity.h>

#include <string>
#include <vector>

#include "stb_image_write.h"
#include "ui/gui.h"
#include "ui/panel.h"

namespace guitest {

using namespace pocket;
using namespace pocket::ui;

/// Panel whose pixels live in memory (RGB565, row-major).
class FramebufferPanel : public Panel {
 public:
  FramebufferPanel(int w, int h) : w_(w), h_(h), fb(static_cast<size_t>(w * h), 0) {}
  int width() const override { return w_; }
  int height() const override { return h_; }
  void wake() override { ++wakes; }
  void sleep() override { ++sleeps; backlight = false; }
  void setBacklight(bool on) override { backlight = on; }
  void setBrightness(uint8_t p) override { brightness = p; }
  void setFlipped(bool f) override { flipped = f; }
  void push(int x, int y, int w, int h, Color* px) override {
    TEST_ASSERT_TRUE(x >= 0 && y >= 0 && w > 0 && h > 0 && x + w <= w_ && y + h <= h_);
    for (int j = 0; j < h; ++j) {
      memcpy(&fb[static_cast<size_t>((y + j) * w_ + x)], px + j * w, static_cast<size_t>(w) * 2);
    }
    ++pushes;
    pushedPx += static_cast<uint64_t>(w) * static_cast<uint64_t>(h);
  }
  Color at(int x, int y) const { return fb[static_cast<size_t>(y * w_ + x)]; }

  /// Writes the framebuffer as an RGB PNG.
  bool savePng(const std::string& path) const {
    std::vector<uint8_t> rgb(static_cast<size_t>(w_ * h_ * 3));
    for (size_t i = 0; i < fb.size(); ++i) toRgb888(fb[i], rgb[i * 3], rgb[i * 3 + 1], rgb[i * 3 + 2]);
    return stbi_write_png(path.c_str(), w_, h_, 3, rgb.data(), w_ * 3) != 0;
  }

  int w_, h_;
  std::vector<Color> fb;
  unsigned pushes = 0, wakes = 0, sleeps = 0;
  uint64_t pushedPx = 0;  ///< pixels drawn so far (the render cost probe)
  bool backlight = false;
  bool flipped = false;
  uint8_t brightness = 0;
};

struct GuiRig {
  static uint32_t& clockMs() {
    static uint32_t ms = 1000;
    return ms;
  }
  static GuiRig*& current() {
    static GuiRig* r = nullptr;
    return r;
  }

  FramebufferPanel panel;
  lv_display_t* disp = nullptr;
  lv_indev_t* indev = nullptr;
  uint8_t* buf = nullptr;
  Gui* gui = nullptr;
  bool down = false;
  lv_point_t pt{0, 0};

  GuiRig(int w, int h, const GuiCaps& caps = defaultCaps()) : panel(w, h) {
    current() = this;
    // A failed assertion longjmps out of a test without running the
    // previous rig's destructor: start from a clean LVGL anyway.
    if (lv_is_initialized()) lv_deinit();
    lv_init();
    lv_tick_set_cb([]() -> uint32_t { return clockMs(); });
    disp = lv_display_create(w, h);
    const size_t bytes = static_cast<size_t>(w) * (h / 8) * 2;
    buf = static_cast<uint8_t*>(malloc(bytes));
    lv_display_set_buffers(disp, buf, nullptr, static_cast<uint32_t>(bytes),
                           LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, [](lv_display_t* d, const lv_area_t* a, uint8_t* px) {
      current()->panel.push(a->x1, a->y1, a->x2 - a->x1 + 1, a->y2 - a->y1 + 1,
                            reinterpret_cast<Color*>(px));
      lv_display_flush_ready(d);
    });
    indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_display(indev, disp);
    lv_indev_set_read_cb(indev, [](lv_indev_t*, lv_indev_data_t* data) {
      data->point = current()->pt;
      data->state = current()->down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    });
    gui = new Gui(disp, metricsFor(static_cast<int16_t>(w), static_cast<int16_t>(h), caps.density),
                  caps);
  }

  ~GuiRig() {
    delete gui;
    lv_indev_delete(indev);
    lv_display_delete(disp);
    free(buf);
    lv_deinit();
    current() = nullptr;
  }

  static GuiCaps defaultCaps() {
    GuiCaps c;
    c.lightSensor = true;
    c.touchCalibration = true;
    return c;
  }

  /// Lets `ms` pass in steps of 20 ms (timers, animations, input).
  void advance(uint32_t ms) {
    for (uint32_t t = 0; t < ms; t += 20) {
      clockMs() += 20;
      lv_timer_handler();
    }
  }

  void render() { lv_refr_now(disp); }

  void read() {
    clockMs() += 20;
    lv_indev_read(indev);
  }

  void tap(int x, int y) {
    pt.x = x;
    pt.y = y;
    down = true;
    gui->setPointerDown(true);
    read();
    read();
    down = false;
    read();
    gui->setPointerDown(false);
    advance(100);
  }

  /// Finger from (x0,y0) to (x1,y1) in `steps` moves, then lifted.
  void drag(int x0, int y0, int x1, int y1, int steps = 12) {
    down = true;
    gui->setPointerDown(true);
    for (int i = 0; i <= steps; ++i) {
      pt.x = x0 + (x1 - x0) * i / steps;
      pt.y = y0 + (y1 - y0) * i / steps;
      read();
    }
    down = false;
    read();
    gui->setPointerDown(false);
    advance(600);  // scroll / snap animations
  }

  /// First object below `root` (default: everything on screen) showing
  /// exactly `text`, or null.
  static lv_obj_t* findText(lv_obj_t* root, const char* text) {
    if (root == nullptr) return nullptr;
    if (lv_obj_check_type(root, &lv_label_class) && !lv_obj_has_flag(root, LV_OBJ_FLAG_HIDDEN)) {
      const char* t = lv_label_get_text(root);
      if (t != nullptr && strcmp(t, text) == 0) return root;
    }
    const uint32_t n = lv_obj_get_child_count(root);
    for (uint32_t i = 0; i < n; ++i) {
      lv_obj_t* f = findText(lv_obj_get_child(root, static_cast<int32_t>(i)), text);
      if (f != nullptr) return f;
    }
    return nullptr;
  }

  lv_obj_t* find(const char* text) {
    lv_obj_t* o = findText(lv_layer_top(), text);
    return o != nullptr ? o : findText(lv_display_get_screen_active(disp), text);
  }

  /// Taps the centre of the object showing `text` (fails if not shown).
  void tapText(const char* text) {
    lv_obj_t* o = find(text);
    std::string msg = std::string("not on screen: ") + text;
    TEST_ASSERT_NOT_NULL_MESSAGE(o, msg.c_str());
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    tap((a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2);
  }

  /// Centre of the object of type `cls` that follows the label `text` in
  /// its row (the control of a settings row).
  lv_obj_t* controlOf(const char* text, const lv_obj_class_t* cls) {
    lv_obj_t* l = find(text);
    if (l == nullptr) return nullptr;
    // label -> text column -> row; the control sits in the row's last child.
    lv_obj_t* row = lv_obj_get_parent(lv_obj_get_parent(l));
    return findType(row, cls);
  }

  static lv_obj_t* findType(lv_obj_t* root, const lv_obj_class_t* cls) {
    if (root == nullptr) return nullptr;
    if (lv_obj_check_type(root, cls)) return root;
    const uint32_t n = lv_obj_get_child_count(root);
    for (uint32_t i = 0; i < n; ++i) {
      lv_obj_t* f = findType(lv_obj_get_child(root, static_cast<int32_t>(i)), cls);
      if (f != nullptr) return f;
    }
    return nullptr;
  }

  void tapObj(lv_obj_t* o) {
    TEST_ASSERT_NOT_NULL(o);
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    tap((a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2);
  }
};

}  // namespace guitest
