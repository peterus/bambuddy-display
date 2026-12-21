#pragma once
// State of the phone setup server ("Am Handy eingeben", app/phone_setup.h)
// as its screen shows it (ui/config_port.h).

#include <stdint.h>

namespace pocket {

enum class PhoneSetupState : uint8_t {
  Off = 0,
  NoWifi,   ///< start() failed: the device has no address on the LAN
  Failed,   ///< start() failed: no socket or no random source
  Waiting,  ///< listening for the phone; url and pin are valid
  Testing,  ///< values stored; the phone waits for the connection test
  Done,     ///< values stored and answered; the server is off
  Expired,  ///< the time ran out (or too many wrong PINs); the server is off
};

/// "http://" + dotted IPv4 + "/".
constexpr uint8_t kPhoneSetupUrlMax = 24;
constexpr uint8_t kPhoneSetupPinDigits = 6;

struct PhoneSetupStatus {
  PhoneSetupState state = PhoneSetupState::Off;
  char url[kPhoneSetupUrlMax] = {};
  char pin[kPhoneSetupPinDigits + 1] = {};
  uint32_t remainingSec = 0;  ///< until the server stops (Waiting)
  uint32_t lockedSec = 0;     ///< > 0: too many wrong PINs, no attempt accepted
  bool wifiChanged = false;   ///< the stored values include a new Wi-Fi network
  bool serverChanged = false; ///< ... a new server URL or API key
  /// Bumped on every change the screen shows (state, PIN, lockout).
  uint32_t seq = 0;
};

}  // namespace pocket
