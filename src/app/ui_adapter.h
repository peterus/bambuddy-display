#pragma once
// Glue between the app's ViewModel (src/app/view.h) and the GUI's input
// (src/ui/ui_state.h). Pure functions, host tested.

#include <stddef.h>
#include <stdint.h>

#include "app/view.h"
#include "config.h"
#include "core/time_util.h"
#include "net/bambuddy_client.h"
#include "ui/config_port.h"
#include "ui/ui_state.h"

namespace pocket {

/// Fixed inputs of the UI that the ViewModel does not carry.
struct UiContext {
  /// Used while the ViewModel carries none (ViewModel::tz).
  TimeZone tz;
  /// Server label for the connection screen, e.g. "192.168.1.10:8000"
  /// (see formatServerLabel()), while the ViewModel carries none
  /// (ViewModel::server). Must outlive the view.
  const char* server = "";
  /// Used while the ViewModel carries no settings (else their interval).
  uint32_t pollIntervalSec = config::kPollIntervalSec;
  /// A camera result (image or error) stays up this long without a touch,
  /// then the printer page returns (on mains the device never sleeps, and
  /// the snapshot is not refreshed).
  uint32_t cameraHoldSec = config::kIdleTimeoutSec;
  /// Heap figures for the info page (null = unknown): free bytes, the
  /// largest free block (what the next big allocation can get) and the
  /// lowest free heap since boot. Not read by toUiData(): the largest-block
  /// query walks the heap, so the view samples it only with new data.
  void (*heap)(uint32_t& freeBytes, uint32_t& largestBlock, uint32_t& minFree) = nullptr;
  /// The device config for the setup wizard and the Netzwerk / Bambuddy
  /// pages (app/config_port.h); null: none (demo). Must outlive the view.
  ui::ConfigPort* config = nullptr;
};

/// Fills `out` (reset first) from the app state. Pointers in `out` point
/// into `m`'s snapshots. Data is only handed over when it may be shown:
///   - `poll` only with a successful poll (hasData); the UI marks it stale
///     by age (lastSuccessEpoch) and clock validity — never as current;
///   - `queue` only when it was fetched during this wake (queueValid);
///   - `ams` only with the poll it came with (amsValid);
///   - `history` only when fetched this wake and still for today;
///   - the next wake only when it lies in the future.
void toUiData(const ViewModel& m, const UiContext& ctx, ui::UiData& out);

/// Camera page state for the outcome of a snapshot request.
ui::CameraInfo toCameraInfo(const FetchResult& r);

/// Writes "host:port" (":80" omitted) of an http base URL, or "" if the URL
/// does not parse. Never includes user info, paths or the API key.
void formatServerLabel(const char* baseUrl, char* buf, size_t size);

/// Page persisted across sleep (IView::page()): the tab and the printer
/// shown on the Drucker tab. Invalid values decode to the overview.
uint8_t encodePage(const ui::NavState& nav);
ui::NavState decodePage(uint8_t page);

/// True if a step of the connection screen failed (the screen should stay
/// up until the user leaves it or a retry succeeds).
bool connectionFailed(const ConnectionView& c);

}  // namespace pocket
