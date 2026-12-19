#include "platform/platform.h"

namespace pocket {

const char* wifiResultName(WifiResult r) {
  switch (r) {
    case WifiResult::Connected:
      return "Connected";
    case WifiResult::NoSsid:
      return "NoSsid";
    case WifiResult::AuthFailed:
      return "AuthFailed";
    case WifiResult::Timeout:
      return "Timeout";
    case WifiResult::NoModule:
      return "NoModule";
  }
  return "?";
}

const char* wakeCauseName(WakeCause c) {
  switch (c) {
    case WakeCause::PowerOn:
      return "PowerOn";
    case WakeCause::Timer:
      return "Timer";
    case WakeCause::Button:
      return "Button";
    case WakeCause::Watchdog:
      return "Watchdog";
    case WakeCause::Motion:
      return "Motion";
  }
  return "?";
}

}  // namespace pocket
