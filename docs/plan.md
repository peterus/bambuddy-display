# Bambuddy Pocket — build plan (overnight, 2026-12-15/16)

> **Note (2026-12-17):** historical build plan. The Wio Terminal was
> dropped on 2026-12-17 (envs `wio*`, `src/platform/wio/` removed); the key
> driven UI was replaced by the LVGL touch GUI
> (`docs/superpowers/specs/2026-12-17-touch-gui-design.md`). Current state:
> [README](../README.md).

Design: `docs/superpowers/specs/2026-12-15-wio-terminal-design.md`.
Each step is one PR by one child session (TDD, CI green, review-loop to 0).

## PR 1 — Foundation + core (child A)

- PlatformIO project: envs `wio` and `native`; pinned platform/library
  versions; `include/config.h`, `include/secrets.example.h`.
- GitHub Actions CI: `pio test -e native`, `pio run -e wio` (cache
  `~/.platformio`).
- `src/core/`: data model (Printer, PrinterStatus, QueueItem, HmsError),
  JSON parsers with ArduinoJson filters for the 1.4.0 fixtures, alert rules
  engine (events + once-per-event keys + re-arm), wake scheduler
  (min(poll interval, ETA−5 min), quiet hours), time helpers.
- Derived fixtures: FAILED, PAUSE, FINISH, offline, HMS error.
- `src/net/bambuddy_client.h` interface (+ fake for tests); Arduino impl may
  be a stub that compiles.
- `src/main.cpp` minimal so `pio run -e wio` builds.
- README (what it is, build, flash, configure), LICENSE AGPL-3.0, NOTICE for
  prior-art attribution if code is adapted.

## PR 2 — Platform + network + app state machine (child B, after PR 1)

- Wio Wi-Fi (rpcWiFi) connect with timeout + status reporting; HTTP client
  impl of the Bambuddy interface (X-API-Key, timeouts, 401 handling,
  streaming parse with filters).
- Power: backlight/LCD sleep, RTL8720 power-down, SAMD51 sleep with RTC alarm
  and button wake; persistent state across sleep/reset; document the chosen
  mechanism and its sources in `docs/power.md`.
- Buttons (debounced, wake-capable), buzzer patterns, battery (BQ27441, with
  "no chassis" fallback), SNTP clock.
- `src/app/`: state machine wiring core + net + platform, with a UI interface
  (`IView`) that PR 3 implements; app logic unit-tested on host with fakes.

## PR 3 — UI screens (child C, after PR 1, parallel to PR 2)

- Owns `src/ui/` only (+ its tests). Implements the screens from the design
  against the core model and a drawing interface; host renderer that writes
  PNG screenshots to `docs/screens/` from the fixtures.
- German strings, consistent navigation, header bar, stale marker.

## PR 4 — Integration + polish (child D, after PR 2 and PR 3)

- Wire UI into the app (`IView` impl), final navigation, alert screen +
  acknowledge, device/status page counters.
- `docs/flashing.md` (secrets, build, flash via UF2/bootloader double-tap),
  `docs/testing-on-device.md` checklist for the user's first hardware test
  (battery measurement procedure included).
