#pragma once
// The widgets of the Übersicht and Drucker pages that take new data in
// place (Gui::fillOverview(), Gui::fillPrinter()). A page is built once per
// shape — the number of printers, HMS errors, AMS units and trays — and
// every value, colour and optional line is filled in, shown or hidden on
// later updates; only a new shape rebuilds it. An update thus redraws just
// the widgets whose value changed, and a page switch after new data builds
// nothing.

#include <lvgl.h>
#include <stdint.h>
#include <string.h>

#include <initializer_list>

#include "core/model.h"

namespace pocket {
namespace ui {

/// The shape a page was built for (empty: not built for in-place updates).
/// A fixed array: it is computed on every update, without heap allocations.
struct PageShape {
  /// Drucker: 4 entries + one per AMS unit (at most 4) + external spools.
  static constexpr uint8_t kMax = 4 + kMaxAmsUnits + 1;
  uint8_t n = 0;
  uint8_t v[kMax] = {};

  PageShape() = default;
  PageShape(std::initializer_list<uint8_t> list) {
    for (uint8_t x : list) push_back(x);
  }
  void push_back(uint8_t x) {
    if (n < kMax) v[n++] = x;
  }
  bool empty() const { return n == 0; }
  uint8_t operator[](size_t i) const { return i < n ? v[i] : 0; }
  bool operator==(const PageShape& o) const { return n == o.n && memcmp(v, o.v, n) == 0; }
};

/// A progress ring with its percentage label.
struct RingView {
  lv_obj_t* arc = nullptr;
  lv_obj_t* text = nullptr;
};

/// A progress bar with its percentage label.
struct ProgressView {
  lv_obj_t* bar = nullptr;
  lv_obj_t* text = nullptr;
};

struct OverviewView {
  PageShape shape;
  lv_obj_t* bannerText = nullptr;
  struct Card {
    lv_obj_t* card = nullptr;
    lv_obj_t* name = nullptr;
    lv_obj_t* badge = nullptr;
    ProgressView progress;
    lv_obj_t* note = nullptr;  ///< no job: why
    lv_obj_t* job = nullptr;
    lv_obj_t* remaining = nullptr;
    lv_obj_t* eta = nullptr;
  };
  Card cards[kMaxPrinters];
};

/// An AMS tray or external spool: colour swatch, material, remaining.
struct TrayView {
  lv_obj_t* swatch = nullptr;
  lv_obj_t* material = nullptr;
  lv_obj_t* remain = nullptr;  ///< remaining %, or "leer"
};

struct PrinterView {
  PageShape shape;
  struct Chip {
    lv_obj_t* button = nullptr;
    lv_obj_t* name = nullptr;
    lv_obj_t* dot = nullptr;
  };
  Chip chips[kMaxPrinters];
  lv_obj_t* chipRow = nullptr;  ///< in the head, or the body (Gui::placeChips())
  RingView ring;
  lv_obj_t* state = nullptr;
  lv_obj_t* door = nullptr;
  lv_obj_t* job = nullptr;  ///< job name, or why there is none
  lv_obj_t* remaining = nullptr;
  lv_obj_t* eta = nullptr;
  lv_obj_t* result = nullptr;  ///< finished / cancelled
  lv_obj_t* layers = nullptr;
  lv_obj_t* stage = nullptr;
  lv_obj_t* tempCaption = nullptr;
  lv_obj_t* tempRow = nullptr;
  struct Tile {
    lv_obj_t* tile = nullptr;
    lv_obj_t* value = nullptr;
    lv_obj_t* target = nullptr;
  };
  Tile tiles[3];  ///< nozzle, bed, chamber
  struct Hms {
    lv_obj_t* card = nullptr;
    lv_obj_t* code = nullptr;
    lv_obj_t* text = nullptr;
  };
  Hms hms[kMaxHmsErrors];
  lv_obj_t* hmsMore = nullptr;
  struct Unit {
    lv_obj_t* name = nullptr;
    lv_obj_t* humidity = nullptr;
    lv_obj_t* temp = nullptr;
    TrayView trays[kAmsSlots];
  };
  Unit units[kMaxAmsUnits];
  TrayView external[kMaxExternalSpools];
  lv_obj_t* camera = nullptr;
};

}  // namespace ui
}  // namespace pocket
