#include "ui/keyboard.h"

#include <string.h>

#include "ui/gui_widgets.h"
#include "ui/icons.h"

namespace pocket {
namespace ui {

namespace {

constexpr const char* kSymbolsKey = "?123";
constexpr const char* kLettersKey = "ABC";
constexpr const char* kOkKey = "OK";
constexpr const char* kSpace = " ";

// Five rows each: digits, three letter rows (the bottom one with shift
// and backspace), then layer switch, the characters of addresses, space
// and OK.
#define POCKET_KEYS_BOTTOM "@", "/", ":", kSpace, ".", kOkKey, ""

const char* const kLower[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "ß", "\n",
    "q", "w", "e", "r", "t", "z", "u", "i", "o", "p", "ü", "\n",
    "a", "s", "d", "f", "g", "h", "j", "k", "l", "ö", "ä", "\n",
    icon::kShift, "y", "x", "c", "v", "b", "n", "m", "-", "_", icon::kBackspace, "\n",
    kSymbolsKey, POCKET_KEYS_BOTTOM};

const char* const kUpper[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "ß", "\n",
    "Q", "W", "E", "R", "T", "Z", "U", "I", "O", "P", "Ü", "\n",
    "A", "S", "D", "F", "G", "H", "J", "K", "L", "Ö", "Ä", "\n",
    icon::kShift, "Y", "X", "C", "V", "B", "N", "M", "-", "_", icon::kBackspace, "\n",
    kSymbolsKey, POCKET_KEYS_BOTTOM};

/// Caps lock: the shift key shows a lock.
const char* const kCaps[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "ß", "\n",
    "Q", "W", "E", "R", "T", "Z", "U", "I", "O", "P", "Ü", "\n",
    "A", "S", "D", "F", "G", "H", "J", "K", "L", "Ö", "Ä", "\n",
    icon::kLock, "Y", "X", "C", "V", "B", "N", "M", "-", "_", icon::kBackspace, "\n",
    kSymbolsKey, POCKET_KEYS_BOTTOM};

/// Every printable ASCII character that is no letter or digit.
const char* const kSymbols[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "\n",
    "!", "\"", "#", "$", "%", "&", "'", "(", ")", "*", "+", "\n",
    ",", "-", ".", "/", ":", ";", "<", "=", ">", "?", "@", "\n",
    "[", "\\", "]", "^", "_", "`", "{", "|", "}", "~", icon::kBackspace, "\n",
    kLettersKey, POCKET_KEYS_BOTTOM};

#undef POCKET_KEYS_BOTTOM

/// The label of button `id` in `map` (rows skipped), or null.
const char* labelIn(const char* const* map, uint16_t id) {
  uint16_t n = 0;
  for (; (*map)[0] != '\0'; ++map) {
    if (strcmp(*map, "\n") == 0) continue;
    if (n++ == id) return *map;
  }
  return nullptr;
}

KeyKind kindOf(const char* label) {
  if (label == nullptr) return KeyKind::None;
  if (strcmp(label, icon::kShift) == 0 || strcmp(label, icon::kLock) == 0) return KeyKind::Shift;
  if (strcmp(label, icon::kBackspace) == 0) return KeyKind::Backspace;
  if (strcmp(label, kSymbolsKey) == 0) return KeyKind::Symbols;
  if (strcmp(label, kLettersKey) == 0) return KeyKind::Letters;
  if (strcmp(label, kOkKey) == 0) return KeyKind::Ok;
  return KeyKind::Text;
}

}  // namespace

// --- KeyboardModel -------------------------------------------------------------------

const char* const* KeyboardModel::map() const {
  switch (layer_) {
    case KeyLayer::Upper: return caps_ ? kCaps : kUpper;
    case KeyLayer::Symbols: return kSymbols;
    case KeyLayer::Lower: break;
  }
  return kLower;
}

uint16_t KeyboardModel::buttonCount() const {
  uint16_t n = 0;
  for (const char* const* m = map(); (*m)[0] != '\0'; ++m) {
    if (strcmp(*m, "\n") != 0) ++n;
  }
  return n;
}

const char* KeyboardModel::label(uint16_t id) const { return labelIn(map(), id); }

uint8_t KeyboardModel::width(uint16_t id) const {
  const char* l = label(id);
  switch (kindOf(l)) {
    case KeyKind::Shift:
    case KeyKind::Backspace:
    case KeyKind::Symbols:
    case KeyKind::Letters: return 3;
    case KeyKind::Ok: return 4;
    case KeyKind::Text: return strcmp(l, kSpace) == 0 ? 8 : 2;
    case KeyKind::None: break;
  }
  return 2;
}

KeyPress KeyboardModel::press(uint16_t id) {
  KeyPress p;
  const char* l = label(id);
  p.kind = kindOf(l);
  switch (p.kind) {
    case KeyKind::Text:
      p.text = l;
      // A single shift ends with the letter (a key that differs between
      // lower and upper case); digits and symbols keep it.
      if (shiftOnce()) {
        const char* lower = labelIn(kLower, id);
        if (lower != nullptr && strcmp(lower, l) != 0) layer_ = KeyLayer::Lower;
      }
      break;
    case KeyKind::Shift:
      if (layer_ == KeyLayer::Lower) {
        layer_ = KeyLayer::Upper;
      } else if (!caps_) {
        caps_ = true;
      } else {
        caps_ = false;
        layer_ = KeyLayer::Lower;
      }
      break;
    case KeyKind::Symbols: layer_ = KeyLayer::Symbols; break;
    case KeyKind::Letters: layer_ = caps_ ? KeyLayer::Upper : KeyLayer::Lower; break;
    case KeyKind::Backspace:
    case KeyKind::Ok:
    case KeyKind::None: break;
  }
  return p;
}

void KeyboardModel::reset() {
  layer_ = KeyLayer::Lower;
  caps_ = false;
}

bool fitsBytes(size_t len, const char* add, size_t maxBytes) {
  const size_t n = add != nullptr ? strlen(add) : 0;
  return len <= maxBytes && n <= maxBytes - len;
}

// --- TextEntry -------------------------------------------------------------------------

namespace {

TextEntry* entryOf(lv_event_t* e) { return static_cast<TextEntry*>(lv_event_get_user_data(e)); }

void onKeys(lv_event_t* e) {
  lv_obj_t* kb = static_cast<lv_obj_t*>(lv_event_get_target(e));
  const uint32_t id = lv_buttonmatrix_get_selected_button(kb);
  if (id != LV_BUTTONMATRIX_BUTTON_NONE) entryOf(e)->onKey(static_cast<uint16_t>(id));
}

void onCancel(lv_event_t* e) { entryOf(e)->finish(false); }
void onOk(lv_event_t* e) { entryOf(e)->finish(true); }

void onEye(lv_event_t* e) {
  TextEntry* t = entryOf(e);
  t->setRevealed(!t->revealed());
}

/// Layer switches are applied after the key's event: the button matrix
/// still works with its old map while it reports the press.
void applyLayerAsync(void* self) {
  TextEntry* t = static_cast<TextEntry*>(self);
  if (t->isOpen()) t->onKey(UINT16_MAX);
}

void reapAsync(void* self) { static_cast<TextEntry*>(self)->reap(); }

}  // namespace

TextEntry::~TextEntry() { discard(); }

void TextEntry::open(const Metrics& m, const EntryOptions& o, DoneFn done, void* ctx) {
  close();
  model_.reset();
  maxBytes_ = o.maxBytes;
  secret_ = o.secret;
  revealed_ = false;
  hint_ = o.hint;
  errorShown_ = false;
  done_ = done;
  ctx_ = ctx;

  root_ = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(root_);
  lv_obj_set_size(root_, lv_pct(100), lv_pct(100));
  lv_obj_set_style_bg_color(root_, col(palette::kBackground), 0);
  lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, 0);
  lv_obj_add_flag(root_, LV_OBJ_FLAG_CLICKABLE);  // nothing below takes a tap
  lv_obj_remove_flag(root_, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_flex_flow(root_, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_all(root_, m.pad / 2, 0);
  lv_obj_set_style_pad_gap(root_, m.gap / 2, 0);

  lv_obj_t* head = hbox(root_, m.gap);
  lv_obj_set_width(head, lv_pct(100));
  lv_obj_t* t = labelDots(head, m.fonts.title, palette::kText, o.title);
  lv_obj_set_flex_grow(t, 1);
  button(head, m, nullptr, "Abbrechen", onCancel, this);
  button(head, m, icon::kCheck, "OK", onOk, this, palette::kAccent, palette::kOnColor);

  lv_obj_t* row = hbox(root_, m.gap);
  lv_obj_set_width(row, lv_pct(100));
  field_ = lv_textarea_create(row);
  lv_textarea_set_one_line(field_, true);
  lv_obj_set_flex_grow(field_, 1);
  lv_obj_set_style_text_font(field_, m.fonts.title, 0);
  lv_obj_set_style_bg_color(field_, col(palette::kSurface), 0);
  lv_obj_set_style_border_color(field_, col(palette::kAccent), 0);
  lv_obj_set_style_border_width(field_, 2, 0);
  lv_obj_set_style_radius(field_, m.radius / 2, 0);
  if (secret_) {
    lv_textarea_set_password_mode(field_, true);
    lv_textarea_set_password_show_time(field_, 0);  // never a character in clear
  }
  lv_textarea_set_text(field_, o.initial != nullptr ? o.initial : "");
  // The cursor shows where the keys type.
  lv_obj_add_state(field_, LV_STATE_FOCUSED);
  if (secret_) {
    eye_ = iconButton(row, m, icon::kEye, onEye, this, palette::kTextDim);
  }

  error_ = label(root_, m.fonts.small, palette::kTextDim, o.hint != nullptr ? o.hint : "");
  lv_obj_set_width(error_, lv_pct(100));
  lv_label_set_long_mode(error_, LV_LABEL_LONG_DOT);
  if (o.hint == nullptr) lv_obj_add_flag(error_, LV_OBJ_FLAG_HIDDEN);

  keys_ = lv_buttonmatrix_create(root_);
  lv_obj_set_width(keys_, lv_pct(100));
  lv_obj_set_flex_grow(keys_, 1);
  lv_obj_set_style_text_font(keys_, m.fonts.title, LV_PART_ITEMS);
  lv_obj_set_style_bg_color(keys_, col(palette::kBackground), 0);
  lv_obj_set_style_border_width(keys_, 0, 0);
  lv_obj_set_style_pad_all(keys_, 0, 0);
  lv_obj_set_style_pad_gap(keys_, m.dim(8), 0);
  lv_obj_set_style_radius(keys_, m.radius / 2, LV_PART_ITEMS);
  lv_obj_set_style_bg_color(keys_, col(palette::kSurfaceHigh), LV_PART_ITEMS);
  lv_obj_set_style_text_color(keys_, col(palette::kText), LV_PART_ITEMS);
  lv_obj_set_style_bg_color(keys_, col(palette::kAccent), LV_PART_ITEMS | LV_STATE_CHECKED);
  lv_obj_set_style_text_color(keys_, col(palette::kOnColor), LV_PART_ITEMS | LV_STATE_CHECKED);
  lv_obj_set_style_bg_color(keys_, col(palette::kSurface), LV_PART_ITEMS | LV_STATE_PRESSED);
  lv_obj_add_event_cb(keys_, onKeys, LV_EVENT_VALUE_CHANGED, this);
  applyLayer();
}

void TextEntry::close() {
  lv_async_call_cancel(applyLayerAsync, this);
  if (root_ == nullptr) return;
  lv_obj_add_flag(root_, LV_OBJ_FLAG_HIDDEN);
  // Possibly inside an event of one of its widgets: deleted after it.
  if (dying_ != nullptr) {
    lv_obj_delete(dying_);  // closed before, not reaped yet
  } else {
    lv_async_call(reapAsync, this);
  }
  dying_ = root_;
  root_ = field_ = error_ = keys_ = eye_ = nullptr;
}

void TextEntry::reap() {
  if (dying_ != nullptr) lv_obj_delete(dying_);
  dying_ = nullptr;
}

void TextEntry::discard() {
  lv_async_call_cancel(applyLayerAsync, this);
  lv_async_call_cancel(reapAsync, this);
  if (root_ != nullptr) lv_obj_delete(root_);
  root_ = field_ = error_ = keys_ = eye_ = nullptr;
  reap();
}

void TextEntry::applyLayer() {
  if (keys_ == nullptr) return;
  lv_buttonmatrix_set_map(keys_, model_.map());
  // set_map() keeps the controls of a map with as many buttons: a released
  // shift must not stay highlighted.
  lv_buttonmatrix_clear_button_ctrl_all(keys_, LV_BUTTONMATRIX_CTRL_CHECKED);
  for (uint16_t i = 0; i < model_.buttonCount(); ++i) {
    lv_buttonmatrix_set_button_width(keys_, i, model_.width(i));
    const KeyKind k = kindOf(model_.label(i));
    if (k != KeyKind::Text && k != KeyKind::Backspace) {
      // A held layer key or OK does not repeat; OK acts on release.
      lv_buttonmatrix_set_button_ctrl(keys_, i, LV_BUTTONMATRIX_CTRL_NO_REPEAT);
    }
    if (k == KeyKind::Ok) lv_buttonmatrix_set_button_ctrl(keys_, i, LV_BUTTONMATRIX_CTRL_CLICK_TRIG);
    if (k == KeyKind::Shift && model_.layer() == KeyLayer::Upper) {
      lv_buttonmatrix_set_button_ctrl(keys_, i, LV_BUTTONMATRIX_CTRL_CHECKED);
    }
  }
}

void TextEntry::onKey(uint16_t id) {
  if (root_ == nullptr) return;
  if (id == UINT16_MAX) {  // the deferred layer switch
    applyLayer();
    return;
  }
  const KeyLayer layer = model_.layer();
  const bool caps = model_.capsLock();
  const KeyPress p = model_.press(id);
  if (model_.layer() != layer || model_.capsLock() != caps) {
    lv_async_call_cancel(applyLayerAsync, this);
    lv_async_call(applyLayerAsync, this);
  }
  switch (p.kind) {
    case KeyKind::Text: {
      const char* cur = lv_textarea_get_text(field_);
      if (fitsBytes(strlen(cur), p.text, maxBytes_)) {
        lv_textarea_add_text(field_, p.text);
        showError(nullptr);
      } else {
        showError("Maximale Länge erreicht");
      }
      break;
    }
    case KeyKind::Backspace:
      lv_textarea_delete_char(field_);
      showError(nullptr);
      break;
    case KeyKind::Ok: finish(true); break;
    case KeyKind::Shift:
    case KeyKind::Symbols:
    case KeyKind::Letters:
    case KeyKind::None: break;
  }
}

void TextEntry::finish(bool ok) {
  if (root_ == nullptr) return;
  DoneFn done = done_;
  void* ctx = ctx_;
  // The handler may close (or reopen) the entry: nothing of it is used
  // after this call.
  if (done != nullptr) done(ctx, ok, lv_textarea_get_text(field_));
}

void TextEntry::showError(const char* text) {
  if (error_ == nullptr) return;
  if (text == nullptr) {
    if (!errorShown_) return;
    errorShown_ = false;
    lv_label_set_text(error_, hint_ != nullptr ? hint_ : "");
    setTextColor(error_, palette::kTextDim);
    setHidden(error_, hint_ == nullptr);
    return;
  }
  errorShown_ = true;
  lv_label_set_text(error_, text);
  setTextColor(error_, palette::kRed);
  setHidden(error_, false);
}

const char* TextEntry::text() const { return field_ != nullptr ? lv_textarea_get_text(field_) : ""; }

void TextEntry::setRevealed(bool on) {
  if (!secret_ || field_ == nullptr) return;
  revealed_ = on;
  lv_textarea_set_password_mode(field_, !on);
  if (eye_ != nullptr) {
    lv_obj_t* l = lv_obj_get_child(eye_, 0);
    if (l != nullptr) lv_label_set_text(l, on ? icon::kEyeSlash : icon::kEye);
  }
}

}  // namespace ui
}  // namespace pocket
