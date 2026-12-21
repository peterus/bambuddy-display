#pragma once
// The device configuration (core/device_config.h) as the GUI sees it: the
// setup wizard and the Netzwerk / Bambuddy pages read, validate and store
// values and start Wi-Fi scans through this port. The app implements it
// over its ConfigService (app/config_port.h); every call happens on the
// app thread, inside the Gui's event handlers. Validation stays behind
// the port (setConfigValue()): the GUI only maps the error to German
// (configErrorGerman(), ui/format.h).

#include <stddef.h>
#include <stdint.h>

#include "core/device_config.h"
#include "core/phone_setup_state.h"
#include "platform/platform.h"

namespace pocket {
namespace ui {

class ConfigPort {
 public:
  virtual ~ConfigPort() = default;

  /// Wi-Fi, server URL and API key are set (else the setup wizard opens).
  virtual bool complete() const = 0;
  /// Value of `k`; secrets masked unless `masked` is false.
  virtual void value(ConfigKey k, bool masked, char* buf, size_t size) const = 0;
  /// Validates and stores; the app applies it on its next loop pass.
  virtual ConfigError set(ConfigKey k, const char* value) = 0;
  /// A network and its password, all or nothing; `failed` names the
  /// rejected value.
  virtual ConfigError setWifi(const char* ssid, const char* password, ConfigKey& failed) = 0;
  /// Counts changes (any source: the GUI, the serial shell).
  virtual uint32_t changeSeq() const = 0;
  /// The app saved the latest change, and the flash write failed.
  virtual bool saveFailed() const = 0;

  /// Wi-Fi scan on the app thread; scanSeq() counts finished scans.
  virtual void requestScan() = 0;
  virtual uint32_t scanSeq() const = 0;
  /// The radio could scan (the last scan's result).
  virtual bool scanOk() const = 0;
  /// Entry `i` of the last scan (strongest first); false past the end.
  virtual bool scanEntry(uint8_t i, WifiScanEntry& out) const = 0;

  // "Am Handy eingeben" (app/phone_setup.h). The server is started by
  // Action::PhoneSetup (the app joins Wi-Fi first if needed).
  /// A phone setup server exists (else the GUI offers none).
  virtual bool phoneAvailable() const { return false; }
  virtual void phoneStatus(PhoneSetupStatus& out) const { out = PhoneSetupStatus{}; }
  /// Stops the server (its screen closed).
  virtual void phoneStop() {}
  /// Outcome of the connection test a phone submission asked for: sent
  /// to the phone.
  virtual void phoneFinish(bool /*ok*/, const char* /*message*/) {}
};

}  // namespace ui
}  // namespace pocket
