#pragma once
// LogView — IView that writes one-line summaries to a text sink (the serial
// port), next to the GUI through TeeView (config::kSerialLogView). Handy for
// debugging over USB; it has no input.

#include <stdint.h>

#include "app/view.h"
#include "core/time_util.h"

namespace pocket {

/// Room for maskSsid()'s output; an SSID is at most 32 bytes.
constexpr size_t kMaskedSsidLen = 40;

/// The SSID as it may appear in a log: its first character (a whole UTF-8
/// sequence, else '*'), then one '*' per further character (logs leave the
/// device; the length still helps to tell networks apart).
void maskSsid(const char* ssid, char* out, size_t size);

class LogView : public IView {
 public:
  using Sink = void (*)(const char* line);
  using DisplayPower = void (*)(bool on);

  /// `display` (optional) switches the backlight; LogView never draws.
  /// `tz` formats the times while the ViewModel carries none (ViewModel::tz).
  explicit LogView(Sink sink, DisplayPower display = nullptr, const TimeZone& tz = TimeZone{})
      : sink_(sink), display_(display), tz_(tz) {}

  void setDisplayOn(bool on) override;
  void showConnection(const ViewModel& m) override;
  void showData(const ViewModel& m) override;
  void showAlerts(const ViewModel& m) override;
  void showCamera(const FetchResult& result, const ViewModel& m) override;
  void showOta(const ViewModel& m) override;
  uint8_t page() const override { return page_; }
  void restorePage(uint8_t page) override { page_ = page; }

 private:
  void emit(const char* line);
  const TimeZone& zoneOf(const ViewModel& m) const;

  Sink sink_;
  DisplayPower display_;
  TimeZone tz_;
  uint8_t page_ = 0;
};

}  // namespace pocket
