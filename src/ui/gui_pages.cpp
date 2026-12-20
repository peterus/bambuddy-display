// The data pages of the main screen: Übersicht, Drucker, Warteschlange,
// Heute. Übersicht and Drucker are built once per shape and filled in place
// (ui/page_views.h); the others are rebuilt from UiData whenever it changes
// (Gui::rebuildPage()).

#include <string.h>

#include <type_traits>

#include "core/time_util.h"
#include "ui/format.h"
#include "ui/gui.h"
#include "ui/gui_widgets.h"
#include "ui/icons.h"

namespace pocket {
namespace ui {

namespace {

void* toUd(intptr_t v) { return reinterpret_cast<void*>(v); }

void onPrinterCard(lv_event_t* e) {
  Gui* g = Gui::instance();
  if (g != nullptr) g->openPrinter(static_cast<uint8_t>(reinterpret_cast<intptr_t>(lv_event_get_user_data(e))));
}

void onAlertBanner(lv_event_t* /*e*/) {
  Gui* g = Gui::instance();
  if (g != nullptr) g->showAlerts(g->data());
}

void onCamera(lv_event_t* /*e*/) {
  if (Gui::instance() != nullptr) Gui::instance()->openCamera();
}

/// A card that reacts to taps (pressed feedback) and calls `cb`.
lv_obj_t* tapCard(lv_obj_t* parent, const Metrics& m, lv_event_cb_t cb, void* ud) {
  lv_obj_t* c = card(parent, m);
  lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_remove_flag(c, LV_OBJ_FLAG_EVENT_BUBBLE);
  lv_obj_set_style_bg_color(c, col(palette::kSurfaceHigh), LV_STATE_PRESSED);
  lv_obj_add_event_cb(c, cb, LV_EVENT_CLICKED, ud);
  return c;
}

/// The printer page's progress ring with the percentage inside, filled by
/// fillRing(). The only anti-aliased arc left on a scrolling page: one
/// widget at the top, the page's focus (docs/zephyr.md, "Scrolling").
RingView makeRing(lv_obj_t* parent, const Metrics& m) {
  RingView r;
  r.arc = ring(parent, m.heroRing, m.ringWidth * 2, -1.0f, palette::kGrey);
  r.text = label(r.arc, m.fonts.hero, palette::kText, "");
  lv_obj_center(r.text);
  return r;
}

void fillRing(const RingView& r, const Metrics& m, float percent, uint32_t toneHexValue) {
  setRing(r.arc, percent, toneHexValue);
  char buf[12];
  formatPercent(percent, buf, sizeof buf);
  // "100 %" is too wide for the hero font.
  setFont(r.text, percent >= 99.5f ? m.fonts.title : m.fonts.hero);
  setText(r.text, buf);
}

/// An overview card's progress bar with the percentage beside it, filled
/// by fillProgress(). A bar, not a ring: the cards scroll, and a bar's
/// straight edges cost a fraction of an anti-aliased arc per frame.
ProgressView makeProgress(lv_obj_t* parent, const Metrics& m) {
  ProgressView p;
  lv_obj_t* row = hbox(parent, m.gap);
  lv_obj_set_width(row, lv_pct(100));
  p.bar = bar(row, m.progressBar, -1.0f, palette::kGrey);
  lv_obj_set_style_bg_opa(p.bar, LV_OPA_COVER, LV_PART_MAIN);  // the track, as the ring's
  lv_obj_set_width(p.bar, 0);
  lv_obj_set_flex_grow(p.bar, 1);
  p.text = label(row, m.fonts.bold, palette::kText, "");
  return p;
}

void fillProgress(const ProgressView& p, float percent, uint32_t toneHexValue) {
  setBar(p.bar, percent, toneHexValue);
  char buf[12];
  formatPercent(percent, buf, sizeof buf);
  setText(p.text, buf);
}

/// A tray cell (swatch, material, remaining / "leer"), filled by fillTray().
TrayView makeTray(lv_obj_t* parent, const Metrics& m) {
  TrayView t;
  lv_obj_t* cell = vbox(parent, 2);
  lv_obj_set_flex_align(cell, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_width(cell, m.swatch + m.dim(40));
  t.swatch = dot(cell, m.swatch, palette::kGrey, palette::kBorder, 1);
  t.material = labelDots(cell, m.fonts.small, palette::kTextDim, "");
  lv_obj_set_width(t.material, lv_pct(100));
  lv_obj_set_style_text_align(t.material, LV_TEXT_ALIGN_CENTER, 0);
  t.remain = label(cell, m.fonts.small, palette::kTextFaint, "");
  return t;
}

void fillTray(const TrayView& t, const AmsTray& tr, bool active) {
  setHidden(t.material, !tr.loaded);
  setHidden(t.remain, tr.loaded && tr.remainPct < 0);
  if (!tr.loaded) {
    setText(t.remain, "leer");
    setBgColor(t.swatch, palette::kSurface);
    setBorder(t.swatch, palette::kBorder, 2);
    return;
  }
  setBgColor(t.swatch, tr.hasColor ? tr.colorRgb : palette::kGrey);
  setBorder(t.swatch, active ? palette::kText : palette::kBorder, active ? 3 : 1);
  setText(t.material, tr.material[0] != '\0' ? tr.material : "?");
  setTextColor(t.material, active ? palette::kText : palette::kTextDim);
  if (tr.remainPct >= 0) {
    char buf[12];
    fmt(buf, sizeof buf, "%d %%", static_cast<int>(tr.remainPct));
    setText(t.remain, buf);
  }
}

/// Width of a content column for `columns` cards side by side.
int32_t columnWidth(const Metrics& m, int16_t columns) {
  const int32_t content = m.width - m.railWidth - 2 * m.pad;
  if (columns <= 1) return content;
  return (content - (columns - 1) * m.gap) / columns;
}

uint32_t timeColor(bool stale) { return stale ? palette::kTextFaint : palette::kText; }

}  // namespace

// --- In place ---------------------------------------------------------------------

namespace {

/// FNV-1a, 64 bit.
struct Fingerprint {
  uint64_t h = 0xcbf29ce484222325ull;
  void add(const void* p, size_t n) {
    const uint8_t* b = static_cast<const uint8_t*>(p);
    for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 0x100000001b3ull;
  }
  /// Scalars only: a struct's padding bytes are not part of its value.
  template <typename T>
  void add(T v) {
    static_assert(std::is_scalar<T>::value, "add the fields of a struct");
    add(&v, sizeof v);
  }
  void addText(const char* s) { add(s, s != nullptr ? strlen(s) + 1 : 0); }
};

}  // namespace

uint64_t Gui::pageInputs(Tab t) const {
  const UiData& d = data_;
  Fingerprint f;
  f.add(t);
  // Times on these pages: "--:--" without a valid clock, a date unless today.
  f.add(d.clockValid());
  f.add(d.tz.utcOffsetMin);
  f.add(d.tz.euDst);
  if (d.clockValid()) {
    const CivilTime today = toLocal(d.now, d.tz);
    f.add(today.year);
    f.add(today.month);
    f.add(today.day);
  }
  switch (t) {
    case Tab::Queue:
      f.add(d.queue != nullptr);
      if (d.queue != nullptr) {
        const QueueSnapshot& q = *d.queue;
        f.add(q.count);
        f.add(q.pendingTotal);
        f.add(q.printingTotal);
        for (uint8_t i = 0; i < q.count && i < kMaxQueueItems; ++i) {
          const QueueItem& it = q.items[i];
          f.addText(it.name);
          f.addText(it.printerName);
          f.add(it.printTimeSec);
          f.add(it.manualStart);
          f.add(it.scheduledEpoch);
          f.addText(it.waitingReason);
        }
      }
      break;
    case Tab::Today:
      f.add(d.history != nullptr);
      if (d.history != nullptr) {
        const HistorySnapshot& h = *d.history;
        f.add(h.count);
        f.add(h.total);
        f.add(h.completed);
        f.add(h.failed);
        f.add(h.cancelled);
        for (uint8_t i = 0; i < h.count && i < kMaxHistoryItems; ++i) {
          const HistoryItem& it = h.items[i];
          f.addText(it.name);
          f.addText(it.printerName);
          f.add(it.result);
          f.add(it.endEpoch);
          f.add(it.durationSec);
        }
      }
      break;
    case Tab::Settings: {
      const Settings& s = settings();
      f.add(s.autoBrightness);
      f.add(s.brightness);
      f.add(s.beepEnabled);
      f.add(s.quietEnabled);
      f.add(s.quietStartMin);
      f.add(s.quietEndMin);
      f.add(s.pollIntervalMin);
      f.add(d.unacknowledgedAlerts());
      f.add(d.alertCount());
      f.addText(d.ota.announced);
      f.addText(d.info.firmware);
      f.add(config_ != nullptr);
      f.addText(d.wifi.ssid);
      f.addText(d.connection.server);
      break;
    }
    default:
      break;
  }
  return f.h;
}

bool Gui::fillInPlace(Tab t) {
  const size_t i = static_cast<size_t>(t);
  if (t == Tab::Overview) {
    if (overview_.shape.empty() || !(overview_.shape == overviewShape())) return false;
    fillOverview();
    return true;
  }
  if (t == Tab::Printer) {
    if (printer_.shape.empty() || !(printer_.shape == printerShape())) return false;
    fillPrinter();
    placeChips();  // a new name may make them wrap, or fit again
    return true;
  }
  const uint64_t inputs = pageInputs(t);
  if ((inputsValid_ & (1u << i)) != 0 && inputs_[i] == inputs) return true;  // nothing new
  // Rebuilt by the caller from these inputs.
  inputs_[i] = inputs;
  inputsValid_ = static_cast<uint8_t>(inputsValid_ | (1u << i));
  return false;
}

// --- Übersicht ----------------------------------------------------------------------

PageShape Gui::overviewShape() const {
  const UiData& d = data_;
  return {static_cast<uint8_t>(d.unacknowledgedAlerts() > 0 ? 1 : 0),
          static_cast<uint8_t>(d.poll == nullptr ? 0xFF : d.printerCount())};
}

void Gui::buildOverview(lv_obj_t* head, lv_obj_t* page) {
  const UiData& d = data_;
  OverviewView& v = overview_;
  v = OverviewView{};
  if (d.unacknowledgedAlerts() > 0) {
    lv_obj_t* b = tapCard(head, m_, onAlertBanner, nullptr);
    lv_obj_set_style_bg_color(b, col(palette::kAmber), 0);
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(b, m_.gap, 0);
    lv_obj_set_style_pad_ver(b, m_.dim(12), 0);
    label(b, m_.fonts.body, palette::kOnColor, icon::kBell);
    v.bannerText = label(b, m_.fonts.bold, palette::kOnColor, "");
    lv_obj_set_flex_grow(v.bannerText, 1);
    label(b, m_.fonts.body, palette::kOnColor, icon::kRight);
  }
  v.shape = overviewShape();
  if (d.poll == nullptr) {
    emptyState(page, m_, icon::kData, "Noch keine Daten", "Warte auf die erste Abfrage …");
  } else if (d.printerCount() == 0) {
    emptyState(page, m_, icon::kPrinter, "Keine Drucker",
               "In Bambuddy ist kein Drucker eingerichtet.");
  } else {
    lv_obj_t* grid = box(page);
    lv_obj_set_width(grid, lv_pct(100));
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_gap(grid, m_.gap, 0);
    const int32_t w = columnWidth(m_, m_.cardColumns);
    for (uint8_t i = 0; i < d.printerCount(); ++i) {
      OverviewView::Card& c = v.cards[i];
      c.card = tapCard(grid, m_, onPrinterCard, toUd(i));
      lv_obj_set_width(c.card, w);
      lv_obj_set_style_border_side(c.card, LV_BORDER_SIDE_LEFT, 0);

      lv_obj_t* head = hbox(c.card, m_.gap);
      lv_obj_set_width(head, lv_pct(100));
      c.name = labelDots(head, m_.fonts.bold, palette::kText, "");
      lv_obj_set_flex_grow(c.name, 1);
      c.badge = badge(head, m_, "", palette::kGrey);

      lv_obj_t* info = vbox(c.card, m_.dim(4));
      lv_obj_set_width(info, lv_pct(100));
      c.note = label(info, m_.fonts.small, palette::kTextDim, "");
      c.job = labelDots(info, m_.fonts.body, palette::kText, "");
      lv_obj_set_width(c.job, lv_pct(100));
      c.remaining = label(info, m_.fonts.bold, palette::kText, "");
      c.eta = label(info, m_.fonts.small, palette::kTextDim, "");
      c.progress = makeProgress(c.card, m_);
    }
  }
  fillOverview();
}

void Gui::fillOverview() {
  const UiData& d = data_;
  OverviewView& v = overview_;
  char buf[96];
  if (v.bannerText != nullptr) {
    const size_t unack = d.unacknowledgedAlerts();
    fmt(buf, sizeof buf, "%u neue Meldung%s", static_cast<unsigned>(unack), unack == 1 ? "" : "en");
    setText(v.bannerText, buf);
  }
  if (d.poll == nullptr) return;
  const bool stale = dataStale(d);
  for (uint8_t i = 0; i < d.printerCount(); ++i) {
    const PrinterStatus& s = d.poll->printers[i];
    const OverviewView::Card& c = v.cards[i];
    const uint32_t tone = toneHex(printerTone(s));
    setBorder(c.card, tone, m_.dim(5));
    setText(c.name, s.name[0] != '\0' ? s.name : "Drucker");
    setText(c.badge, printerStateLabel(s));
    setBgColor(c.badge, tone);
    const bool progress = showsProgress(s);
    fillProgress(c.progress, progress ? s.progress : -1.0f, tone);

    const bool job = s.available && s.connected && progress && s.jobName[0] != '\0';
    setHidden(c.note, job);
    setHidden(c.job, !job);
    if (!s.available) {
      setText(c.note, "Status nicht abrufbar");
      setFont(c.note, m_.fonts.small);
    } else if (!s.connected) {
      setText(c.note, "Nicht mit Bambuddy verbunden");
      setFont(c.note, m_.fonts.small);
    } else if (!job) {
      setText(c.note, "Kein aktiver Druck");
      setFont(c.note, m_.fonts.body);
    }
    buf[0] = '\0';
    if (job) {
      char name[kFileNameLen];
      setText(c.job, displayName(s.jobName, name, sizeof name));
      remainingText(s, buf, sizeof buf);
    }
    setHidden(c.remaining, buf[0] == '\0');
    setText(c.remaining, buf);
    setTextColor(c.remaining, timeColor(stale));
    buf[0] = '\0';
    if (job) etaText(d, s, d.poll->epoch, buf, sizeof buf);
    setHidden(c.eta, buf[0] == '\0');
    setText(c.eta, buf);
    setTextColor(c.eta, s.state == PrintState::Pause ? palette::kAmber : palette::kTextDim);
  }
}

// --- Drucker ------------------------------------------------------------------------

PageShape Gui::printerShape() const {
  const UiData& d = data_;
  if (d.poll == nullptr || d.printerCount() == 0) {
    return {0xFF, static_cast<uint8_t>(d.poll == nullptr ? 1 : 0)};
  }
  const uint8_t idx = nav_.printer < d.printerCount() ? nav_.printer : 0;
  const PrinterStatus& s = d.poll->printers[idx];
  PageShape shape = {static_cast<uint8_t>(d.printerCount()), static_cast<uint8_t>(s.available)};
  if (!s.available) return shape;
  shape.push_back(s.connected && s.hmsCount > 0
                      ? static_cast<uint8_t>(s.hmsCount < kMaxHmsErrors ? s.hmsCount : kMaxHmsErrors)
                      : 0);
  const AmsInfo* ams = d.amsOf(idx);
  if (s.connected && ams != nullptr && (ams->unitCount > 0 || ams->externalCount > 0)) {
    const uint8_t units = ams->unitCount < kMaxAmsUnits ? ams->unitCount : kMaxAmsUnits;
    shape.push_back(units);
    for (uint8_t u = 0; u < units; ++u) {
      const uint8_t n = ams->units[u].trayCount;
      shape.push_back(n < kAmsSlots ? n : kAmsSlots);
    }
    shape.push_back(ams->externalCount < kMaxExternalSpools ? ams->externalCount
                                                            : kMaxExternalSpools);
  } else {
    shape.push_back(0xFF);  // no filament section
  }
  return shape;
}

void Gui::buildPrinter(lv_obj_t* head, lv_obj_t* page) {
  const UiData& d = data_;
  PrinterView& v = printer_;
  v = PrinterView{};
  v.shape = printerShape();
  if (d.poll == nullptr || d.printerCount() == 0) {
    emptyState(page, m_, icon::kPrinter, d.poll == nullptr ? "Noch keine Daten" : "Keine Drucker",
               nullptr);
    return;
  }
  const uint8_t idx = nav_.printer < d.printerCount() ? nav_.printer : 0;
  const PrinterStatus& s = d.poll->printers[idx];

  if (d.printerCount() > 1) {
    lv_obj_t* chips = hbox(head, m_.gap);
    v.chipRow = chips;
    lv_obj_set_width(chips, lv_pct(100));
    lv_obj_set_flex_flow(chips, LV_FLEX_FLOW_ROW_WRAP);
    for (uint8_t i = 0; i < d.printerCount(); ++i) {
      PrinterView::Chip& chip = v.chips[i];
      chip.button = button(chips, m_, nullptr, "", onPrinterCard, toUd(i));
      chip.name = lv_obj_get_child(chip.button, 0);
      lv_obj_set_style_pad_hor(chip.button, m_.pad + 4, 0);
      chip.dot = dot(chip.button, m_.dim(12), palette::kGrey, 0, 0);
      lv_obj_move_to_index(chip.dot, 0);
    }
  }

  if (!s.available) {
    emptyState(page, m_, icon::kWarning, "Status nicht abrufbar",
               "Bambuddy hat für diesen Drucker keine Daten geliefert.");
    fillPrinter();
    placeChips();
    return;
  }

  // Two columns: temperatures + errors | filament + camera
  // (Groß: one, its text needs the width). Kompakt puts the hero into the
  // left one: temperatures and two AMS units fit on the screen.
  const bool twoColumns = m_.density != UiDensity::Large;
  const bool heroInColumn = twoColumns && m_.density == UiDensity::Compact;
  lv_obj_t* colA = page;
  lv_obj_t* colB = page;
  auto columns = [&] {
    if (!twoColumns) return;
    lv_obj_t* cols = hbox(page, m_.gap);
    lv_obj_set_width(cols, lv_pct(100));
    lv_obj_set_flex_align(cols, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    const int32_t w = columnWidth(m_, 2);
    colA = vbox(cols, m_.gap);
    lv_obj_set_width(colA, w);
    colB = vbox(cols, m_.gap);
    lv_obj_set_width(colB, w);
  };
  if (heroInColumn) columns();

  // Hero: ring + state, job, times (full width; Kompakt: left column).
  lv_obj_t* hero = card(heroInColumn ? colA : page, m_);
  lv_obj_t* hrow = hbox(hero, m_.gap * 2);
  lv_obj_set_width(hrow, lv_pct(100));
  v.ring = makeRing(hrow, m_);
  lv_obj_t* info = vbox(hrow, m_.dim(6));
  lv_obj_set_flex_grow(info, 1);
  lv_obj_t* badges = hbox(info, m_.gap);
  v.state = badge(badges, m_, "", palette::kGrey);
  v.door = badge(badges, m_, "Tür offen", palette::kAmber);
  // The job name, or why there is none.
  v.job = label(info, m_.fonts.bold, palette::kText, "");
  lv_obj_set_width(v.job, lv_pct(100));
  lv_label_set_long_mode(v.job, LV_LABEL_LONG_WRAP);
  v.remaining = label(info, m_.fonts.body, palette::kText, "");
  v.eta = label(info, m_.fonts.body, palette::kTextDim, "");
  v.result = label(info, m_.fonts.small, palette::kGreen, "");
  v.layers = label(info, m_.fonts.small, palette::kTextDim, "");
  v.stage = label(hero, m_.fonts.small, palette::kTextDim, "");
  lv_obj_set_width(v.stage, lv_pct(100));
  lv_label_set_long_mode(v.stage, LV_LABEL_LONG_WRAP);
  // Later: pause / resume / stop with a confirmation dialog. The row exists
  // so the layout is ready; nothing writes to Bambuddy today.
  lv_obj_t* actions = hbox(hero, m_.gap);
  lv_obj_add_flag(actions, LV_OBJ_FLAG_HIDDEN);

  if (!heroInColumn) columns();

  // Temperatures.
  v.tempCaption = caption(colA, m_, "TEMPERATUREN");
  v.tempRow = hbox(colA, m_.gap);
  lv_obj_set_width(v.tempRow, lv_pct(100));
  const char* const tileNames[] = {"Düse", "Bett", "Kammer"};
  char buf[64];
  for (size_t i = 0; i < 3; ++i) {
    PrinterView::Tile& t = v.tiles[i];
    t.tile = card(v.tempRow, m_);
    lv_obj_set_style_pad_gap(t.tile, 0, 0);
    fmt(buf, sizeof buf, "%s %s", icon::kTemp, tileNames[i]);
    label(t.tile, m_.fonts.small, palette::kTextDim, buf);
    // Current value big, the target below (a tile is narrow).
    t.value = label(t.tile, m_.fonts.bold, palette::kText, "");
    t.target = label(t.tile, m_.fonts.small, palette::kAmber, "");
  }

  // HMS errors.
  const uint8_t hmsCount = v.shape[2];
  if (hmsCount > 0) {
    caption(colA, m_, "MELDUNGEN DES DRUCKERS");
    for (uint8_t i = 0; i < hmsCount; ++i) {
      PrinterView::Hms& h = v.hms[i];
      h.card = card(colA, m_);
      lv_obj_set_style_border_side(h.card, LV_BORDER_SIDE_LEFT, 0);
      h.code = label(h.card, m_.fonts.bold, palette::kText, "");
      h.text = label(h.card, m_.fonts.small, palette::kText, "");
      lv_obj_set_width(h.text, lv_pct(100));
      lv_label_set_long_mode(h.text, LV_LABEL_LONG_WRAP);
    }
    v.hmsMore = label(colA, m_.fonts.small, palette::kTextDim, "");
  }

  // AMS / filament.
  if (v.shape[3] != 0xFF) {
    caption(colB, m_, "FILAMENT");
    for (uint8_t u = 0; u < v.shape[3]; ++u) {
      PrinterView::Unit& unit = v.units[u];
      lv_obj_t* c = card(colB, m_);
      lv_obj_t* head = hbox(c, m_.gap);
      lv_obj_set_width(head, lv_pct(100));
      unit.name = label(head, m_.fonts.bold, palette::kText, "");
      lv_obj_set_flex_grow(unit.name, 1);
      unit.humidity = label(head, m_.fonts.small, palette::kTextDim, "");
      unit.temp = label(head, m_.fonts.small, palette::kTextDim, "");
      lv_obj_t* trays = hbox(c, m_.gap);
      lv_obj_set_width(trays, lv_pct(100));
      lv_obj_set_flex_align(trays, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_START,
                            LV_FLEX_ALIGN_START);
      for (uint8_t t = 0; t < v.shape[4 + u]; ++t) unit.trays[t] = makeTray(trays, m_);
    }
    const uint8_t external = v.shape[4 + v.shape[3]];
    if (external > 0) {
      lv_obj_t* c = card(colB, m_);
      label(c, m_.fonts.bold, palette::kText, "Externe Spule");
      lv_obj_t* trays = hbox(c, m_.gap);
      for (uint8_t t = 0; t < external; ++t) v.external[t] = makeTray(trays, m_);
    }
  }
  // Camera snapshot.
  v.camera = button(colB, m_, icon::kCamera, "Kamerabild", onCamera, nullptr);
  lv_obj_set_width(v.camera, lv_pct(100));

  fillPrinter();
  placeChips();
}

void Gui::placeChips() {
  lv_obj_t* chips = printer_.chipRow;
  if (chips == nullptr) return;
  // Pinned while they fit one row; two rows (Groß, four printers, long
  // names) would take a third of the body for good: then they scroll with
  // the page. Head and body are equally wide inside.
  lv_obj_t* head = heads_[static_cast<size_t>(Tab::Printer)];
  lv_obj_t* page = pages_[static_cast<size_t>(Tab::Printer)];
  lv_obj_update_layout(chips);
  const bool fits = lv_obj_get_height(chips) <= m_.touchMin;
  lv_obj_t* parent = fits ? head : page;
  if (lv_obj_get_parent(chips) == parent) return;
  lv_obj_set_parent(chips, parent);
  lv_obj_move_to_index(chips, 0);
  showHead(Tab::Printer);
}

void Gui::fillPrinter() {
  const UiData& d = data_;
  const PrinterView& v = printer_;
  if (d.poll == nullptr || d.printerCount() == 0) return;
  const uint8_t idx = nav_.printer < d.printerCount() ? nav_.printer : 0;
  const PrinterStatus& s = d.poll->printers[idx];
  char buf[128];

  if (d.printerCount() > 1) {
    for (uint8_t i = 0; i < d.printerCount(); ++i) {
      const PrinterStatus& p = d.poll->printers[i];
      const PrinterView::Chip& chip = v.chips[i];
      const bool sel = i == idx;
      setBgColor(chip.button, sel ? palette::kAccent : palette::kSurface);
      setText(chip.name, p.name[0] != '\0' ? p.name : "Drucker");
      setTextColor(chip.name, sel ? palette::kOnColor : palette::kText);
      setBgColor(chip.dot, toneHex(printerTone(p)));
    }
  }
  if (!s.available) return;

  const uint32_t tone = toneHex(printerTone(s));
  const bool stale = dataStale(d);
  const bool progress = showsProgress(s);
  fillRing(v.ring, m_, progress ? s.progress : -1.0f, tone);
  setText(v.state, printerStateLabel(s));
  setBgColor(v.state, tone);
  setHidden(v.door, !(s.connected && s.doorOpen));

  const bool job = s.connected && progress && s.jobName[0] != '\0';
  setFont(v.job, job ? m_.fonts.bold : m_.fonts.body);
  setTextColor(v.job, job ? palette::kText : palette::kTextDim);
  buf[0] = '\0';
  if (job) {
    char name[kFileNameLen];
    setText(v.job, displayName(s.jobName, name, sizeof name));
    remainingText(s, buf, sizeof buf);
  } else {
    setText(v.job, s.connected ? "Kein aktiver Druck" : "Nicht mit Bambuddy verbunden");
  }
  setHidden(v.remaining, buf[0] == '\0');
  setText(v.remaining, buf);
  setTextColor(v.remaining, timeColor(stale));
  buf[0] = '\0';
  if (job) etaText(d, s, d.poll->epoch, buf, sizeof buf);
  setHidden(v.eta, buf[0] == '\0');
  setText(v.eta, buf);
  setTextColor(v.eta, s.state == PrintState::Pause ? palette::kAmber : palette::kTextDim);
  const bool finished = job && s.state == PrintState::Finish;
  const bool failed = job && s.state == PrintState::Failed;
  setHidden(v.result, !finished && !failed);
  setText(v.result, failed ? "Druck abgebrochen" : "Druck abgeschlossen");
  setTextColor(v.result, failed ? palette::kRed : palette::kGreen);
  setHidden(v.layers, !(job && s.totalLayers > 0));
  if (job && s.totalLayers > 0) {
    fmt(buf, sizeof buf, "%s Schicht %ld / %ld", icon::kLayers, static_cast<long>(s.layerNum),
        static_cast<long>(s.totalLayers));
    setText(v.layers, buf);
  }
  const bool stage = s.connected && isPrintActive(s.state) && s.stageName[0] != '\0';
  setHidden(v.stage, !stage);
  if (stage) {
    setText(v.stage, s.stageName);
    setTextColor(v.stage, s.state == PrintState::Pause ? palette::kAmber : palette::kTextDim);
  }

  // Temperatures.
  setHidden(v.tempCaption, !s.connected);
  setHidden(v.tempRow, !s.connected);
  if (s.connected) {
    const Temperatures& t = s.temps;
    const int16_t n = t.hasChamber ? 3 : 2;
    const int32_t tw = columnWidth(m_, m_.density != UiDensity::Large ? 2 : 1);
    const int32_t tileW = (tw - (n - 1) * m_.gap) / n;
    const float values[][2] = {{t.nozzle, t.nozzleTarget},
                               {t.bed, t.bedTarget},
                               {t.chamber, t.chamberTarget}};
    for (int16_t i = 0; i < 3; ++i) {
      const PrinterView::Tile& tile = v.tiles[i];
      setHidden(tile.tile, i >= n);
      if (i >= n) continue;
      setWidth(tile.tile, tileW);
      const float target = values[i][1];
      formatTemp(values[i][0], 0, buf, sizeof buf);
      setText(tile.value, buf);
      setTextColor(tile.value, target > 0 ? palette::kText : palette::kTextDim);
      setHidden(tile.target, target <= 0);
      if (target > 0) {
        fmt(buf, sizeof buf, "%s %d°", icon::kNext, static_cast<int>(target + 0.5f));
        setText(tile.target, buf);
      }
    }
  }

  // HMS errors (the shape holds their number).
  const uint8_t hmsCount = v.shape[2];
  for (uint8_t i = 0; i < hmsCount; ++i) {
    const HmsError& e = s.hms[i];
    const PrinterView::Hms& h = v.hms[i];
    const uint32_t ht = toneHex(hmsTone(e.severity));
    setBorder(h.card, ht, m_.dim(5));
    char code[24];
    formatHmsCode(e, code, sizeof code);
    fmt(buf, sizeof buf, "%s %s", hmsSeverityLabel(e.severity), code);
    setText(h.code, buf);
    setTextColor(h.code, ht);
    const bool known = e.description[0] != '\0';
    setText(h.text, known ? e.description : "Keine Beschreibung");
    setTextColor(h.text, known ? palette::kText : palette::kTextFaint);
  }
  if (v.hmsMore != nullptr) {
    setHidden(v.hmsMore, s.hmsDropped == 0);
    fmt(buf, sizeof buf, "+ %u weitere", static_cast<unsigned>(s.hmsDropped));
    setText(v.hmsMore, buf);
  }

  // AMS / filament.
  const AmsInfo* ams = d.amsOf(idx);
  if (v.shape[3] != 0xFF && ams != nullptr) {
    for (uint8_t u = 0; u < v.shape[3]; ++u) {
      const AmsUnit& unit = ams->units[u];
      const PrinterView::Unit& uv = v.units[u];
      amsUnitName(unit, buf, sizeof buf);
      setText(uv.name, buf);
      setHidden(uv.humidity, unit.humidityPct < 0);
      if (unit.humidityPct >= 0) {
        fmt(buf, sizeof buf, "%d %% rF", static_cast<int>(unit.humidityPct));
        setText(uv.humidity, buf);
      }
      setHidden(uv.temp, !unit.hasTemp);
      if (unit.hasTemp) {
        fmt(buf, sizeof buf, "%d°", static_cast<int>(unit.tempC + 0.5f));
        setText(uv.temp, buf);
      }
      for (uint8_t t = 0; t < v.shape[4 + u]; ++t) {
        fillTray(uv.trays[t], unit.trays[t], amsGlobalTray(unit, t) == ams->trayNow);
      }
    }
    const uint8_t external = v.shape[4 + v.shape[3]];
    for (uint8_t t = 0; t < external; ++t) {
      fillTray(v.external[t], ams->external[t], ams->external[t].id == ams->trayNow);
    }
  }

  setHidden(v.camera, !s.connected);
}

// --- Warteschlange ------------------------------------------------------------------

void Gui::buildQueue(lv_obj_t* head, lv_obj_t* page) {
  const UiData& d = data_;
  if (d.queue == nullptr) {
    emptyState(page, m_, icon::kQueue, "Warteschlange unbekannt",
               "Wird mit der nächsten Abfrage geladen.");
    return;
  }
  const QueueSnapshot& q = *d.queue;
  char buf[96];
  if (q.count == 0) {
    emptyState(page, m_, icon::kOk, "Warteschlange leer",
               q.printingTotal > 0 ? "Nichts wartet – es wird gerade gedruckt." : nullptr);
    return;
  }
  fmt(buf, sizeof buf, "%u WARTEND", static_cast<unsigned>(q.pendingTotal));
  if (q.printingTotal > 0) {
    const size_t n = strlen(buf);
    fmt(buf + n, sizeof buf - n, " · %u IM DRUCK", static_cast<unsigned>(q.printingTotal));
  }
  caption(head, m_, buf);
  for (uint8_t i = 0; i < q.count && i < kMaxQueueItems; ++i) {
    const QueueItem& it = q.items[i];
    lv_obj_t* c = card(page, m_);
    if (i == 0) {
      lv_obj_set_style_border_width(c, 2, 0);
      lv_obj_set_style_border_color(c, col(palette::kAccent), 0);
      fmt(buf, sizeof buf, "%s  ALS NÄCHSTES", icon::kNext);
      label(c, m_.fonts.small, palette::kAccent, buf);
    }
    char name[kFileNameLen];
    lv_obj_t* nm = label(c, m_.fonts.bold, palette::kText, displayName(it.name, name, sizeof name));
    lv_obj_set_width(nm, lv_pct(100));
    lv_label_set_long_mode(nm, LV_LABEL_LONG_WRAP);
    lv_obj_t* meta = hbox(c, m_.gap * 2);
    lv_obj_set_width(meta, lv_pct(100));
    lv_obj_set_flex_flow(meta, LV_FLEX_FLOW_ROW_WRAP);
    fmt(buf, sizeof buf, "%s %s", icon::kPrinter,
        it.printerName[0] != '\0' ? it.printerName : "beliebiger Drucker");
    label(meta, m_.fonts.small, palette::kTextDim, buf);
    if (it.printTimeSec > 0) {
      char dur[16];
      formatDurationMin(static_cast<int32_t>(it.printTimeSec / 60), dur, sizeof dur);
      fmt(buf, sizeof buf, "%s %s", icon::kClock, dur);
      label(meta, m_.fonts.small, palette::kTextDim, buf);
    }
    queueReason(d, it, buf, sizeof buf);
    if (buf[0] != '\0') label(c, m_.fonts.small, palette::kAmber, buf);
    // Later: start / reorder with a confirmation dialog (hidden today).
    lv_obj_t* actions = hbox(c, m_.gap);
    lv_obj_add_flag(actions, LV_OBJ_FLAG_HIDDEN);
  }
  if (q.pendingTotal > q.count) {
    fmt(buf, sizeof buf, "+ %u weitere in Bambuddy", static_cast<unsigned>(q.pendingTotal - q.count));
    label(page, m_.fonts.small, palette::kTextDim, buf);
  }
}

// --- Heute -------------------------------------------------------------------------------

void Gui::buildToday(lv_obj_t* head, lv_obj_t* page) {
  const UiData& d = data_;
  if (d.history == nullptr) {
    emptyState(page, m_, icon::kToday, "Heute unbekannt",
               d.clockValid() ? "Wird mit der nächsten Abfrage geladen." : "Uhrzeit noch unbekannt.");
    return;
  }
  const HistorySnapshot& h = *d.history;
  char buf[96];
  lv_obj_t* sum = hbox(head, m_.gap);
  struct Chip {
    const char* icon;
    uint16_t n;
    uint32_t hex;
  };
  const Chip chips[] = {{icon::kOk, h.completed, palette::kGreen},
                        {icon::kFailed, h.failed, palette::kRed},
                        {icon::kStop, h.cancelled, palette::kAmber}};
  for (const Chip& ch : chips) {
    fmt(buf, sizeof buf, "%s %u", ch.icon, static_cast<unsigned>(ch.n));
    lv_obj_t* l = label(sum, m_.fonts.bold, ch.n > 0 ? ch.hex : palette::kTextFaint, buf);
    lv_obj_set_style_bg_color(l, col(palette::kSurface), 0);
    lv_obj_set_style_bg_opa(l, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(l, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_pad_hor(l, m_.pad + 2, 0);
    lv_obj_set_style_pad_ver(l, m_.dim(6), 0);
  }
  if (h.count == 0) {
    emptyState(page, m_, icon::kToday, "Heute noch nichts gedruckt", nullptr);
    return;
  }
  for (uint8_t i = 0; i < h.count && i < kMaxHistoryItems; ++i) {
    const HistoryItem& it = h.items[i];
    const uint32_t tone = toneHex(printResultTone(it.result));
    lv_obj_t* c = card(page, m_);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(c, m_.gap * 2, 0);
    const char* ic = it.result == PrintResult::Completed ? icon::kOk
                     : it.result == PrintResult::Failed  ? icon::kFailed
                                                         : icon::kStop;
    label(c, m_.fonts.title, tone, ic);
    lv_obj_t* text = vbox(c, 1);
    lv_obj_set_flex_grow(text, 1);
    char name[kFileNameLen];
    lv_obj_t* nm = labelDots(text, m_.fonts.bold, palette::kText,
                             displayName(it.name, name, sizeof name));
    lv_obj_set_width(nm, lv_pct(100));
    char when[24], dur[16];
    clockText(d, it.endEpoch, when, sizeof when);
    if (it.durationSec > 0) {
      formatDurationMin(static_cast<int32_t>(it.durationSec / 60), dur, sizeof dur);
    } else {
      fmt(dur, sizeof dur, "–");
    }
    fmt(buf, sizeof buf, "%s · %s · %s · %s",
        it.printerName[0] != '\0' ? it.printerName : "?", printResultLabel(it.result), when, dur);
    lv_obj_t* meta = labelDots(text, m_.fonts.small, palette::kTextDim, buf);
    lv_obj_set_width(meta, lv_pct(100));
  }
  if (h.total > h.count) {
    fmt(buf, sizeof buf, "+ %u weitere", static_cast<unsigned>(h.total - h.count));
    label(page, m_.fonts.small, palette::kTextDim, buf);
  }
}

}  // namespace ui
}  // namespace pocket
