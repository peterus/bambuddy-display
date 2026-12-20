#pragma once
// ui::ConfigPort over the app's ConfigService (app/config_service.h): what
// the GUI's setup wizard and settings pages edit.

#include "app/config_service.h"
#include "ui/config_port.h"

namespace pocket {

class ServiceConfigPort : public ui::ConfigPort {
 public:
  explicit ServiceConfigPort(ConfigService& s) : s_(s) {}

  bool complete() const override { return s_.complete(); }
  void value(ConfigKey k, bool masked, char* buf, size_t size) const override {
    s_.get(configKeyName(k), masked, buf, size);
  }
  ConfigError set(ConfigKey k, const char* value) override {
    return s_.set(configKeyName(k), value);
  }
  ConfigError setWifi(const char* ssid, const char* password, ConfigKey& failed) override {
    const ConfigAssignment list[] = {{configKeyName(ConfigKey::WifiSsid), ssid},
                                     {configKeyName(ConfigKey::WifiPassword), password}};
    size_t i = 0;
    const ConfigError e = s_.set(list, 2, &i);
    failed = i == 0 ? ConfigKey::WifiSsid : ConfigKey::WifiPassword;
    return e;
  }
  uint32_t changeSeq() const override { return s_.changeSeq(); }
  bool saveFailed() const override {
    bool ok = true;
    const uint32_t seq = s_.changeSeq();
    return seq != 0 && s_.savedChange(seq, ok) && !ok;
  }
  void requestScan() override { s_.requestScan(); }
  uint32_t scanSeq() const override { return s_.scanSeq(); }
  bool scanOk() const override { return s_.scanOk(); }
  bool scanEntry(uint8_t i, WifiScanEntry& out) const override { return s_.scanEntry(i, out); }

 private:
  ConfigService& s_;
};

}  // namespace pocket
