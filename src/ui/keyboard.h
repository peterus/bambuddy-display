#pragma once
// On-screen keyboard: a German layout (QWERTZ with ä ö ü ß) for the
// device configuration (Wi-Fi, server URL, API key, NTP server, time
// zone), and the text entry overlay that holds it.
//
// KeyboardModel is the layout and its state without LVGL (host tested):
// three layers — lower case, upper case, symbols (every printable ASCII
// character that is no letter or digit: passwords and URLs) — and the
// shift key: one tap for the next letter, a second tap locks it (caps),
// a third releases it. Digits sit on the top row of every layer.
//
// TextEntry is the overlay on LVGL's top layer: a title, the text field
// (one line; secrets hidden behind dots with a show / hide button), an
// error line and the keyboard below — the field never hides behind the
// keyboard. Text is UTF-8; the length limit counts bytes, as the
// configuration fields do (an umlaut takes two).

#include <lvgl.h>
#include <stddef.h>
#include <stdint.h>

#include "ui/theme.h"

namespace pocket {
namespace ui {

enum class KeyLayer : uint8_t { Lower = 0, Upper, Symbols };

/// What a key does.
enum class KeyKind : uint8_t {
  None = 0,
  Text,       ///< inserts KeyPress::text
  Shift,
  Symbols,    ///< to the symbols layer
  Letters,    ///< back to the letters
  Backspace,
  Ok,
};

struct KeyPress {
  KeyKind kind = KeyKind::None;
  const char* text = nullptr;  ///< Text: the UTF-8 characters to insert
};

class KeyboardModel {
 public:
  KeyLayer layer() const { return layer_; }
  /// Shift held for one letter (layer Upper) or locked (caps).
  bool shiftOnce() const { return layer_ == KeyLayer::Upper && !caps_; }
  bool capsLock() const { return caps_; }

  /// lv_buttonmatrix map of the current layer ("\n" between rows, ""
  /// at the end; static strings).
  const char* const* map() const;
  /// Number of buttons of the current layer (the map without "\n").
  uint16_t buttonCount() const;
  /// Relative width of button `id` (1..15, lv_buttonmatrix_set_button_width()).
  uint8_t width(uint16_t id) const;
  /// Label of button `id`, or null past the end.
  const char* label(uint16_t id) const;
  /// Button `id` of the current layer was pressed. Switches the layer
  /// itself (shift, symbols, a letter after a single shift) and returns
  /// what the text field should do.
  KeyPress press(uint16_t id);
  /// Back to lower case (a new entry).
  void reset();

 private:
  KeyLayer layer_ = KeyLayer::Lower;
  bool caps_ = false;
};

/// True if appending `add` to a text of `len` bytes stays within
/// `maxBytes`.
bool fitsBytes(size_t len, const char* add, size_t maxBytes);

// --- The overlay --------------------------------------------------------------

struct EntryOptions {
  const char* title = "";
  const char* hint = nullptr;    ///< small text under the field (or null; static)
  const char* initial = "";
  size_t maxBytes = 0;
  bool secret = false;           ///< hidden by default, with show / hide
};

class TextEntry {
 public:
  /// Called with ok = true and the text on "OK", ok = false on
  /// "Abbrechen". The handler may close() the entry (it is called last).
  using DoneFn = void (*)(void* ctx, bool ok, const char* text);

  TextEntry() = default;
  ~TextEntry();
  TextEntry(const TextEntry&) = delete;
  TextEntry& operator=(const TextEntry&) = delete;

  void open(const Metrics& m, const EntryOptions& o, DoneFn done, void* ctx);
  /// Hides the overlay and deletes it after the current event (safe
  /// inside its own events).
  void close();
  /// Deletes the overlay now, a closed one too (before the owner cleans
  /// LVGL's top layer; never inside the overlay's events).
  void discard();
  bool isOpen() const { return root_ != nullptr; }

  /// Shown in red under the field until the next key.
  void showError(const char* text);
  const char* text() const;
  /// A secret is shown in clear text (the eye button).
  bool revealed() const { return revealed_; }
  void setRevealed(bool on);
  const KeyboardModel& model() const { return model_; }
  lv_obj_t* keyboard() const { return keys_; }
  lv_obj_t* field() const { return field_; }

  // Event handlers (public for the LVGL callbacks).
  void onKey(uint16_t id);
  void finish(bool ok);
  void reap();

 private:
  void applyLayer();

  KeyboardModel model_;
  lv_obj_t* root_ = nullptr;
  lv_obj_t* dying_ = nullptr;  ///< closed, deleted by the next timer pass
  lv_obj_t* field_ = nullptr;
  lv_obj_t* error_ = nullptr;
  lv_obj_t* keys_ = nullptr;
  lv_obj_t* eye_ = nullptr;
  size_t maxBytes_ = 0;
  bool secret_ = false;
  bool revealed_ = false;
  const char* hint_ = nullptr;
  bool errorShown_ = false;
  DoneFn done_ = nullptr;
  void* ctx_ = nullptr;
};

}  // namespace ui
}  // namespace pocket
