// The data pages of the main screen: Übersicht, Drucker, Warteschlange,
// Heute. Rebuilt from UiData whenever it changes (Gui::rebuildPage()).

#include <string.h>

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

/// Progress ring with the percentage inside; `big`: the printer page's on a
/// wide panel (thicker stroke, room for "42 %").
lv_obj_t* percentRing(lv_obj_t* parent, const Metrics& m, int16_t size, bool big, float percent,
                      uint32_t toneHexValue, const lv_font_t* font) {
  lv_obj_t* r = ring(parent, size, big ? m.ringWidth * 2 : m.ringWidth, percent, toneHexValue);
  char buf[12];
  formatPercent(percent, buf, sizeof buf);
  // "100 %" is too wide for the big ring's hero font.
  if (big && percent >= 99.5f) font = m.fonts.title;
  // "42 %" -> "42%" inside a small ring.
  if (!big) {
    char* sp = strchr(buf, ' ');
    if (sp != nullptr) memmove(sp, sp + 1, strlen(sp));
  }
  lv_obj_t* l = label(r, font, palette::kText, buf);
  lv_obj_center(l);
  return r;
}

/// Width of a content column for `columns` cards side by side.
int32_t columnWidth(const Metrics& m, int16_t columns) {
  const int32_t content = m.width - m.railWidth - 2 * m.pad;
  if (columns <= 1) return content;
  return (content - (columns - 1) * m.gap) / columns;
}

uint32_t timeColor(bool stale) { return stale ? palette::kTextFaint : palette::kText; }

}  // namespace

// --- Übersicht ----------------------------------------------------------------------

void Gui::buildOverview(lv_obj_t* page) {
  const UiData& d = data_;
  const size_t unack = d.unacknowledgedAlerts();
  if (unack > 0) {
    lv_obj_t* b = tapCard(page, m_, onAlertBanner, nullptr);
    lv_obj_set_style_bg_color(b, col(palette::kAmber), 0);
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(b, m_.gap, 0);
    lv_obj_set_style_pad_ver(b, m_.dim(6, 12), 0);
    label(b, m_.fonts.body, palette::kOnColor, icon::kBell);
    char buf[48];
    fmt(buf, sizeof buf, "%u neue Meldung%s", static_cast<unsigned>(unack), unack == 1 ? "" : "en");
    lv_obj_t* t = label(b, m_.fonts.bold, palette::kOnColor, buf);
    lv_obj_set_flex_grow(t, 1);
    label(b, m_.fonts.body, palette::kOnColor, icon::kRight);
  }
  if (d.poll == nullptr) {
    emptyState(page, m_, icon::kData, "Noch keine Daten", "Warte auf die erste Abfrage …");
    return;
  }
  if (d.printerCount() == 0) {
    emptyState(page, m_, icon::kPrinter, "Keine Drucker",
               "In Bambuddy ist kein Drucker eingerichtet.");
    return;
  }
  const bool stale = dataStale(d);
  lv_obj_t* grid = box(page);
  lv_obj_set_width(grid, lv_pct(100));
  lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
  lv_obj_set_style_pad_gap(grid, m_.gap, 0);
  const int32_t w = columnWidth(m_, m_.cardColumns);
  char buf[96];
  for (uint8_t i = 0; i < d.printerCount(); ++i) {
    const PrinterStatus& s = d.poll->printers[i];
    const uint32_t tone = toneHex(printerTone(s));
    lv_obj_t* c = tapCard(grid, m_, onPrinterCard, toUd(i));
    lv_obj_set_width(c, w);
    lv_obj_set_style_border_side(c, LV_BORDER_SIDE_LEFT, 0);
    lv_obj_set_style_border_width(c, m_.dim(3, 5), 0);
    lv_obj_set_style_border_color(c, col(tone), 0);

    lv_obj_t* head = hbox(c, m_.gap);
    lv_obj_set_width(head, lv_pct(100));
    lv_obj_t* name = labelDots(head, m_.fonts.bold, palette::kText,
                               s.name[0] != '\0' ? s.name : "Drucker");
    lv_obj_set_flex_grow(name, 1);
    badge(head, m_, printerStateLabel(s), tone);

    lv_obj_t* body = hbox(c, m_.gap * 2);
    lv_obj_set_width(body, lv_pct(100));
    const bool progress = showsProgress(s);
    percentRing(body, m_, m_.ring, false, progress ? s.progress : -1.0f, tone,
                m_.wide ? m_.fonts.bold : m_.fonts.small);
    lv_obj_t* info = vbox(body, m_.dim(1, 4));
    lv_obj_set_flex_grow(info, 1);
    if (!s.available) {
      label(info, m_.fonts.small, palette::kTextDim, "Status nicht abrufbar");
    } else if (!s.connected) {
      label(info, m_.fonts.small, palette::kTextDim, "Nicht mit Bambuddy verbunden");
    } else if (progress && s.jobName[0] != '\0') {
      char name2[kFileNameLen];
      lv_obj_t* job = labelDots(info, m_.fonts.body, palette::kText,
                                displayName(s.jobName, name2, sizeof name2));
      lv_obj_set_width(job, lv_pct(100));
      remainingText(s, buf, sizeof buf);
      if (buf[0] != '\0') label(info, m_.fonts.bold, timeColor(stale), buf);
      etaText(d, s, d.poll->epoch, buf, sizeof buf);
      if (buf[0] != '\0') {
        label(info, m_.fonts.small, s.state == PrintState::Pause ? palette::kAmber : palette::kTextDim,
              buf);
      }
    } else {
      label(info, m_.fonts.body, palette::kTextDim, "Kein aktiver Druck");
    }
  }
}

// --- Drucker ------------------------------------------------------------------------

void Gui::buildPrinter(lv_obj_t* page) {
  const UiData& d = data_;
  if (d.poll == nullptr || d.printerCount() == 0) {
    emptyState(page, m_, icon::kPrinter, d.poll == nullptr ? "Noch keine Daten" : "Keine Drucker",
               nullptr);
    return;
  }
  const uint8_t idx = nav_.printer < d.printerCount() ? nav_.printer : 0;
  const PrinterStatus& s = d.poll->printers[idx];
  const uint32_t tone = toneHex(printerTone(s));
  const bool stale = dataStale(d);
  char buf[128];

  if (d.printerCount() > 1) {
    lv_obj_t* chips = hbox(page, m_.gap);
    lv_obj_set_width(chips, lv_pct(100));
    lv_obj_set_flex_flow(chips, LV_FLEX_FLOW_ROW_WRAP);
    for (uint8_t i = 0; i < d.printerCount(); ++i) {
      const PrinterStatus& p = d.poll->printers[i];
      const bool sel = i == idx;
      lv_obj_t* b = button(chips, m_, nullptr, p.name[0] != '\0' ? p.name : "Drucker",
                           onPrinterCard, toUd(i), sel ? palette::kAccent : palette::kSurface,
                           sel ? palette::kOnColor : palette::kText);
      lv_obj_set_style_pad_hor(b, m_.pad + 4, 0);
      lv_obj_t* d0 = dot(b, m_.dim(8, 12), toneHex(printerTone(p)), 0, 0);
      lv_obj_move_to_index(d0, 0);
    }
  }

  if (!s.available) {
    emptyState(page, m_, icon::kWarning, "Status nicht abrufbar",
               "Bambuddy hat für diesen Drucker keine Daten geliefert.");
    return;
  }

  // Two columns on wide panels: temperatures + errors | filament + camera
  // (Groß: one, its text needs the width). Kompakt puts the hero into the
  // left one: temperatures and two AMS units fit on the screen.
  const bool twoColumns = m_.wide && m_.density != UiDensity::Large;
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
  const bool progress = showsProgress(s);
  percentRing(hrow, m_, m_.heroRing, m_.wide, progress ? s.progress : -1.0f, tone,
              m_.wide ? m_.fonts.hero : m_.fonts.title);
  lv_obj_t* info = vbox(hrow, m_.dim(2, 6));
  lv_obj_set_flex_grow(info, 1);
  lv_obj_t* badges = hbox(info, m_.gap);
  badge(badges, m_, printerStateLabel(s), tone);
  if (s.connected && s.doorOpen) badge(badges, m_, "Tür offen", palette::kAmber);
  if (!s.connected) {
    lv_obj_t* t = label(info, m_.fonts.body, palette::kTextDim, "Nicht mit Bambuddy verbunden");
    lv_obj_set_width(t, lv_pct(100));
    lv_label_set_long_mode(t, LV_LABEL_LONG_WRAP);
  } else if (progress && s.jobName[0] != '\0') {
    char name[kFileNameLen];
    lv_obj_t* job = label(info, m_.fonts.bold, palette::kText,
                          displayName(s.jobName, name, sizeof name));
    lv_obj_set_width(job, lv_pct(100));
    lv_label_set_long_mode(job, LV_LABEL_LONG_WRAP);
    remainingText(s, buf, sizeof buf);
    if (buf[0] != '\0') label(info, m_.fonts.body, timeColor(stale), buf);
    etaText(d, s, d.poll->epoch, buf, sizeof buf);
    if (buf[0] != '\0') {
      label(info, m_.fonts.body, s.state == PrintState::Pause ? palette::kAmber : palette::kTextDim,
            buf);
    }
    if (s.state == PrintState::Finish) label(info, m_.fonts.small, palette::kGreen, "Druck abgeschlossen");
    if (s.state == PrintState::Failed) label(info, m_.fonts.small, palette::kRed, "Druck abgebrochen");
    if (s.totalLayers > 0) {
      fmt(buf, sizeof buf, "%s Schicht %ld / %ld", icon::kLayers, static_cast<long>(s.layerNum),
          static_cast<long>(s.totalLayers));
      label(info, m_.fonts.small, palette::kTextDim, buf);
    }
  } else {
    label(info, m_.fonts.body, palette::kTextDim, "Kein aktiver Druck");
  }
  if (s.connected && isPrintActive(s.state) && s.stageName[0] != '\0') {
    lv_obj_t* st = label(hero, m_.fonts.small,
                         s.state == PrintState::Pause ? palette::kAmber : palette::kTextDim,
                         s.stageName);
    lv_obj_set_width(st, lv_pct(100));
    lv_label_set_long_mode(st, LV_LABEL_LONG_WRAP);
  }
  // Later: pause / resume / stop with a confirmation dialog. The row exists
  // so the layout is ready; nothing writes to Bambuddy today.
  lv_obj_t* actions = hbox(hero, m_.gap);
  lv_obj_add_flag(actions, LV_OBJ_FLAG_HIDDEN);

  if (!heroInColumn) columns();

  // Temperatures.
  if (s.connected) {
    const Temperatures& t = s.temps;
    caption(colA, m_, "TEMPERATUREN");
    lv_obj_t* tiles = hbox(colA, m_.gap);
    lv_obj_set_width(tiles, lv_pct(100));
    const int16_t n = t.hasChamber ? 3 : 2;
    const int32_t tw = columnWidth(m_, twoColumns ? 2 : 1);
    const int32_t tileW = (tw - (n - 1) * m_.gap) / n;
    struct TempTile {
      const char* name;
      float v, target;
    };
    const TempTile list[] = {{"Düse", t.nozzle, t.nozzleTarget},
                             {"Bett", t.bed, t.bedTarget},
                             {"Kammer", t.chamber, t.chamberTarget}};
    for (int16_t i = 0; i < n; ++i) {
      lv_obj_t* tile = card(tiles, m_);
      lv_obj_set_width(tile, tileW);
      lv_obj_set_style_pad_gap(tile, 0, 0);
      fmt(buf, sizeof buf, "%s %s", icon::kTemp, list[i].name);
      label(tile, m_.fonts.small, palette::kTextDim, buf);
      // Current value big, the target below (a tile is narrow on small panels).
      formatTemp(list[i].v, 0, buf, sizeof buf);
      label(tile, m_.fonts.bold, list[i].target > 0 ? palette::kText : palette::kTextDim, buf);
      if (list[i].target > 0) {
        fmt(buf, sizeof buf, "%s %d°", icon::kNext, static_cast<int>(list[i].target + 0.5f));
        label(tile, m_.fonts.small, palette::kAmber, buf);
      }
    }
  }

  // HMS errors.
  if (s.connected && s.hmsCount > 0) {
    caption(colA, m_, "MELDUNGEN DES DRUCKERS");
    for (uint8_t i = 0; i < s.hmsCount && i < kMaxHmsErrors; ++i) {
      const HmsError& e = s.hms[i];
      const uint32_t ht = toneHex(hmsTone(e.severity));
      lv_obj_t* c = card(colA, m_);
      lv_obj_set_style_border_side(c, LV_BORDER_SIDE_LEFT, 0);
      lv_obj_set_style_border_width(c, m_.dim(3, 5), 0);
      lv_obj_set_style_border_color(c, col(ht), 0);
      char code[24];
      formatHmsCode(e, code, sizeof code);
      fmt(buf, sizeof buf, "%s %s", hmsSeverityLabel(e.severity), code);
      label(c, m_.fonts.bold, ht, buf);
      lv_obj_t* desc = label(c, m_.fonts.small,
                             e.description[0] != '\0' ? palette::kText : palette::kTextFaint,
                             e.description[0] != '\0' ? e.description : "Keine Beschreibung");
      lv_obj_set_width(desc, lv_pct(100));
      lv_label_set_long_mode(desc, LV_LABEL_LONG_WRAP);
    }
    if (s.hmsDropped > 0) {
      fmt(buf, sizeof buf, "+ %u weitere", static_cast<unsigned>(s.hmsDropped));
      label(colA, m_.fonts.small, palette::kTextDim, buf);
    }
  }

  // AMS / filament.
  const AmsInfo* ams = d.amsOf(idx);
  if (s.connected && ams != nullptr && (ams->unitCount > 0 || ams->externalCount > 0)) {
    caption(colB, m_, "FILAMENT");
    auto trayCell = [&](lv_obj_t* parent, const AmsTray& tr, bool active) {
      lv_obj_t* cell = vbox(parent, 2);
      lv_obj_set_flex_align(cell, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
      lv_obj_set_width(cell, m_.swatch + m_.dim(22, 40));
      if (tr.loaded) {
        dot(cell, m_.swatch, tr.hasColor ? tr.colorRgb : palette::kGrey,
            active ? palette::kText : palette::kBorder, active ? 3 : 1);
        lv_obj_t* mat = labelDots(cell, m_.fonts.small, active ? palette::kText : palette::kTextDim,
                                  tr.material[0] != '\0' ? tr.material : "?");
        lv_obj_set_width(mat, lv_pct(100));
        lv_obj_set_style_text_align(mat, LV_TEXT_ALIGN_CENTER, 0);
        if (tr.remainPct >= 0) {
          fmt(buf, sizeof buf, "%d %%", static_cast<int>(tr.remainPct));
          label(cell, m_.fonts.small, palette::kTextFaint, buf);
        }
      } else {
        lv_obj_t* empty = dot(cell, m_.swatch, palette::kSurface, palette::kBorder, 2);
        (void)empty;
        label(cell, m_.fonts.small, palette::kTextFaint, "leer");
      }
    };
    for (uint8_t u = 0; u < ams->unitCount && u < kMaxAmsUnits; ++u) {
      const AmsUnit& unit = ams->units[u];
      lv_obj_t* c = card(colB, m_);
      lv_obj_t* head = hbox(c, m_.gap);
      lv_obj_set_width(head, lv_pct(100));
      amsUnitName(unit, buf, sizeof buf);
      lv_obj_t* nm = label(head, m_.fonts.bold, palette::kText, buf);
      lv_obj_set_flex_grow(nm, 1);
      if (unit.humidityPct >= 0) {
        fmt(buf, sizeof buf, "%d %% rF", static_cast<int>(unit.humidityPct));
        label(head, m_.fonts.small, palette::kTextDim, buf);
      }
      if (unit.hasTemp) {
        fmt(buf, sizeof buf, "%d°", static_cast<int>(unit.tempC + 0.5f));
        label(head, m_.fonts.small, palette::kTextDim, buf);
      }
      lv_obj_t* trays = hbox(c, m_.gap);
      lv_obj_set_width(trays, lv_pct(100));
      lv_obj_set_flex_align(trays, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_START,
                            LV_FLEX_ALIGN_START);
      for (uint8_t t = 0; t < unit.trayCount && t < kAmsSlots; ++t) {
        trayCell(trays, unit.trays[t], amsGlobalTray(unit, t) == ams->trayNow);
      }
    }
    if (ams->externalCount > 0) {
      lv_obj_t* c = card(colB, m_);
      label(c, m_.fonts.bold, palette::kText, "Externe Spule");
      lv_obj_t* trays = hbox(c, m_.gap);
      for (uint8_t t = 0; t < ams->externalCount && t < kMaxExternalSpools; ++t) {
        trayCell(trays, ams->external[t], ams->external[t].id == ams->trayNow);
      }
    }
  }

  // Camera snapshot.
  if (s.connected) {
    lv_obj_t* cam = button(colB, m_, icon::kCamera, "Kamerabild", onCamera, nullptr);
    lv_obj_set_width(cam, lv_pct(100));
  }
}

// --- Warteschlange ------------------------------------------------------------------

void Gui::buildQueue(lv_obj_t* page) {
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
  caption(page, m_, buf);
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

void Gui::buildToday(lv_obj_t* page) {
  const UiData& d = data_;
  if (d.history == nullptr) {
    emptyState(page, m_, icon::kToday, "Heute unbekannt",
               d.clockValid() ? "Wird mit der nächsten Abfrage geladen." : "Uhrzeit noch unbekannt.");
    return;
  }
  const HistorySnapshot& h = *d.history;
  char buf[96];
  lv_obj_t* sum = hbox(page, m_.gap);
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
    lv_obj_set_style_pad_ver(l, m_.dim(3, 6), 0);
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
