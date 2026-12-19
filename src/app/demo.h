#pragma once
// Demo mode (build flag POCKET_DEMO, Kconfig CONFIG_POCKET_DEMO): no Wi-Fi, no server.
// The app runs unchanged against these stand-ins, so screens, buttons,
// alerts, beeps and sleep/wake can be checked on the device right away.
//
// DemoClient plays a scripted story of kDemoSteps polls that loops forever;
// every poll (a PRESS, a background wake, the 30 s refresh while an alert is
// shown) advances one step. Every sleep resets the MCU, so the step is taken
// from the app's persisted poll counter (setPollCounter()) and the story
// continues across sleeps:
//
//   step  "Demo P1S"                     "Demo A1"
//   0     RUNNING 35 %, 52 min           RUNNING 70 %, 60 min
//   1     RUNNING 70 %, 20 min           PAUSE (filament runout)   -> alert
//   2     RUNNING 94 %, 4 min  -> alert  PAUSE + HMS error         -> alert
//   3     FINISH               -> alert  RUNNING 72 %, 58 min
//   4     IDLE                           RUNNING 80 %, 45 min
//   5     PREPARE (next job)             FAILED                    -> alert
//
// A third printer, "Demo X1C", is not connected to Bambuddy. The pending
// queue holds three jobs. "Demo P1S" has one AMS, "Demo A1" an AMS lite with
// an empty slot, "Demo X1C" only the external spool. "Heute" lists three
// prints that ended in the hours before the poll. There is no camera: the
// snapshot fails like a printer without one (HTTP 404).

#include <stdint.h>

#include "net/bambuddy_client.h"
#include "platform/platform.h"

namespace pocket {

constexpr uint8_t kDemoSteps = 6;
/// Clock used when the RTC is not set yet: 2026-12-16 10:00 UTC.
constexpr int64_t kDemoEpoch = 1797415200;

class DemoClient : public IBambuddyClient {
 public:
  /// Takes the story step from `*polls` (polls completed so far, kept in
  /// backup RAM by the app) instead of the internal counter, which restarts
  /// at 0 on every MCU reset.
  void setPollCounter(const uint32_t* polls) { polls_ = polls; }
  /// Step (0 .. kDemoSteps-1) the next poll will show.
  uint8_t step() const {
    return polls_ != nullptr ? static_cast<uint8_t>(*polls_ % kDemoSteps) : step_;
  }

  /// Advances the story by one step.
  FetchResult fetchPrinters(PrinterList& out) override;
  FetchResult fetchStatus(int32_t printerId, PrinterStatus& out, AmsInfo* ams = nullptr) override;
  FetchResult fetchPendingQueue(int32_t printerId, QueueSnapshot& out) override;
  FetchResult fetchHistory(const char* day, int64_t dayStartEpoch, int64_t dayEndEpoch,
                           HistorySnapshot& out) override;
  FetchResult fetchCameraToken(char* token, size_t size) override;
  FetchResult fetchCameraSnapshot(int32_t printerId, const char* token,
                                  ISnapshotSink& sink) override;

 private:
  const uint32_t* polls_ = nullptr;
  uint8_t step_ = 0;   ///< used without a poll counter
  uint8_t shown_ = 0;  ///< step whose status fetchStatus() returns
};

class DemoWifi : public IWifi {
 public:
  WifiResult join(const WifiAp* /*hint*/, uint32_t /*timeoutMs*/) override {
    connected_ = true;
    return WifiResult::Connected;
  }
  void disconnect() override { connected_ = false; }
  bool currentAp(WifiAp& /*out*/) override { return false; }
  bool isConnected() override { return connected_; }
  int16_t rssi() override { return connected_ ? -52 : 0; }
  const char* ssid() override { return "Demo"; }
  void powerOff() override { connected_ = false; }

 private:
  bool connected_ = false;
};

/// "SNTP" that keeps the RTC as it is, or starts it at kDemoEpoch.
class DemoTimeSync : public ITimeSync {
 public:
  explicit DemoTimeSync(IClock& clock) : clock_(clock) {}
  bool sync(uint32_t /*timeoutMs*/, int64_t& epochOut) override {
    const int64_t now = clock_.nowEpoch();
    epochOut = now > 0 ? now : kDemoEpoch;
    return true;
  }

 private:
  IClock& clock_;
};

}  // namespace pocket
