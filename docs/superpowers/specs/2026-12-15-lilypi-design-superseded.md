# Bambuddy Pocket — design

Status: draft for approval · 2026-12-15

A battery-powered handheld that shows Bambuddy printer status and wakes the
user when a print is about to finish or something goes wrong. Independent of
Kitwright (separate repo). Working name "bambuddy-pocket" is a placeholder.

## Intent

The user wants to carry a small device around the house/workshop and glance at
their Bambu printers via Bambuddy without opening a PC or phone. Most of the
time it sleeps with the display off. It must run for a long time on battery.

Success: pick it up, tap it, and within a few seconds see a verified-fresh
printer status; get beeped at ~5 min before a print finishes and whenever a
print fails or needs attention — without having touched the device.

## Goals

1. **Main switch on → background polling.** While switched on, the device wakes
   every 15 min (configurable), polls Bambuddy with the display off, and goes
   back to deep sleep.
2. **Wake on touch.** A tap wakes the device: connection screen first, then
   printer status. Display turns off again after ~30 s idle (configurable).
3. **Pre-finish alert.** When a print's ETA is known, set an RTC alarm for
   ETA − 5 min; on that wake, re-poll (ETA drifts), and if still printing near
   the end: display on + short beep.
4. **Problem alert.** On any poll, if something is wrong: display on + beep
   until the user taps. "Wrong" = printer HMS errors, print state FAILED,
   print paused, printer went offline in Bambuddy (was online at the last poll).
5. **Read-only in v1, actions later.** The architecture must allow actions
   (pause/resume/stop, start queue item, …) to be added without restructuring.

## Non-goals (v1)

- Any action that changes printer/Bambuddy state.
- Camera snapshot (planned later; LilyPi has 8 MB PSRAM, colour LCD).
- Access from outside the home network (no VPN on the ESP32).
- MQTT / live streaming (needs a permanent connection → kills the battery).
- Kitwright integration.

## Anti-goals

- **Never show stale data as if current.** After wake the user sees the
  connection screen until fresh data is loaded; a failed step stays visible in
  red with its reason (no Wi-Fi / server unreachable / API key rejected /
  printer offline). No "last known" status screen.
- No silent failures: if background polling cannot reach Bambuddy for several
  consecutive wakes, that is itself an alert (proposal: 3 in a row).
- Must not drain the battery in the pocket: accidental touches only wake the
  display, never trigger anything.

## Constraints

### Hardware (decided): LilyGo LilyPi (T51 V1.3 main board + T52 V1.4 display)

- ESP32-WROVER-E N16R8 (16 MB flash, 8 MB PSRAM), 2.4 GHz Wi-Fi only.
- 3.5" 480×320 IPS, ILI9481 (SPI: MISO 23, MOSI 19, SCLK 18, CS 5, DC 27,
  RST –, backlight 12), GT911 capacitive touch (I2C SDA 21, SCL 22, INT 34).
- PCF8563 RTC on the same I2C bus, INT on IO36 → wake source for timed wakes.
- Battery: PH2.0 2-pin connector (+ top / − bottom per silkscreen),
  TP4054 charger (charges from USB-C or DC jack), battery voltage on IO35.
- Relay (IO32), USB-A-shaped I/O sockets, terminal block: unused.
- Buzzer: **none on the board** (schematic checked) — see Open points.
- BOOT button = IO0, an RTC-capable pin → usable as a physical wake button
  (ext0) in addition to / as fallback for touch wake.
- Sleep current of the board is unknown (SY8089 buck, 5 V boost, CP2104 on
  board). Must be measured early; it decides the real battery life.
- Source: github.com/Xinyuan-LilyGO/LilyPi (schematic LilyPi_V1.2.pdf), box
  label pin map.

Wake sources in deep sleep: ext1 on IO34 (touch INT) and IO36 (RTC INT) —
both RTC-capable input-only pins. Verify GT911 INT behaviour in sleep (it may
need the controller kept powered / in a gesture-wake mode).

### Battery (user's choice pending)

Free space between main board and display board, 9 mm clear height:
27×55 mm or 45×45 mm. Candidate pouch cells: 802550 (~1000 mAh) or 804040
(~1500 mAh), with PH2.0 plug; verify polarity before plugging in. Keep the cell
away from the ESP32 module's antenna end.

### Bambuddy

- REST API with `X-API-Key` header; key with read-only permissions in v1.
- Endpoints known from prior art: `GET /api/v1/printers`,
  `GET /api/v1/printers/{id}/status` (incl. `hms_errors`, state, progress,
  remaining time, layers, temperatures). Full API reference:
  `bambuddy-docs/api/api-docs.json` in the prior-art repo.
- Local network only, plain HTTP is acceptable on LAN; HTTPS optional.

### Prior art

`rico001/bambuddy-screen-4848S040CI-esp32` (AGPL-3.0, ESP32-S3, LVGL 9,
PlatformIO, Arduino). Reusable: connection-state model
(Wi-Fi → server → auth → printer), status parsing, HMS/FAILED/FINISH event
detection, API client. Code may be copied; this project is therefore
**AGPL-3.0**, with attribution.

## Approaches considered

| Approach | Trade-off | Decision |
|---|---|---|
| Wio Terminal (existing) | Small 2.4" LCD, power-hungry RTL8720 Wi-Fi, different MCU → little reuse | rejected |
| ESP32-2432S028 "CYD" (existing) | 2.8", no LiPo charger, high sleep current | rejected |
| ePaper device (M5Stack PaperS3 / LilyGo T5 S3 / reTerminal E1001) | Best battery life (weeks), but not deliverable before mid-January; no colour camera | later option |
| **LilyGo LilyPi (existing)** + flat LiPo + printed case | Available now, 3.5" colour touch, RTC wake, charger on board; LCD → days not weeks; needs own case | **chosen** |

Because an ePaper switch is possible later, the firmware keeps everything
except the display/touch driver hardware-independent.

## Design

### Architecture

```
core/        Bambuddy client, status model, alert rules, scheduler   (no Arduino deps where practical)
platform/    board support: power, sleep/wake, RTC, battery, buzzer
ui/          screens (connection, printer pages, alert), LVGL
app/         main state machine
```

- **Core is testable on the PC** (PlatformIO `native` env): JSON parsing,
  alert rules, wake scheduling — tested against recorded Bambuddy responses
  from the user's server.
- **Actions-ready:** the client is built as a command interface
  (`get_status`, later `pause`, `stop`, …), and the UI has a slot for an
  action bar with confirm dialog. v1 registers no write commands.

### Wake/sleep cycle

```
deep sleep ──(RTC timer: poll interval or ETA−5min)──► background poll ──► alert? ─yes─► display on + beep
     ▲                                                      │ no                         │
     └──────────────────────────────────────────────────────┘                            ▼
     ▲                                                                       interactive mode
     └──(idle 30 s)── interactive mode ◄──(touch)── deep sleep
```

On each wake: Wi-Fi connect → poll all printers → evaluate rules against the
state kept in RTC memory (previous state per printer, to detect transitions
like "went offline" or "→ FAILED") → schedule next RTC alarm = min(poll
interval, nearest ETA−5min) → sleep.

### Screens (480×320)

1. **Connection screen** — Wi-Fi (SSID, RSSI), server, API key, status fetch;
   each with ✔ / … / ✖ + reason. Battery %.
2. **Printer page** — one printer per page, swipe left/right. Name, state,
   file, progress bar, remaining time + clock ETA, layer, nozzle/bed temp,
   HMS errors if any.
3. **Alert screen** — what happened, which printer, when; tap to acknowledge.

### Configuration

v1: Wi-Fi credentials, Bambuddy URL and API key compiled in via
`secrets.h` (gitignored), like the prior art. Poll interval, idle timeout and
pre-finish lead time as constants.

### Calls made during the builder check (author's calls, user may override)

- **Re-alerting:** each distinct problem alerts once — keyed by printer +
  HMS code, or printer + state transition (→ FAILED, → PAUSED, → offline).
  It alerts again only after it cleared and came back. Pre-finish alerts
  once per print.
- **Alert duration:** beep pattern for at most 2 min (e.g. 3 short beeps
  every 10 s), display on for those 2 min, then back to sleep; the
  unacknowledged alert is shown first on the next wake. Never beep until the
  battery is flat.
- **Wake fallback:** if GT911 touch wake costs too much sleep current or is
  unreliable, the BOOT button (IO0) is the wake button; it is reachable at
  the case edge.
- **Case:** separate later step, not part of the firmware plan. Firmware
  must not depend on case decisions.
- **Bambuddy version:** the user's server runs Bambuddy 1.4.0 (verified
  2026-12-14 in the Kitwright project). Recorded responses for the native
  tests are captured from that server with a read-only key during the first
  task.
- **Power-measurement first:** the very first hardware task measures deep
  sleep current of the unmodified board (battery line, display off, Wi-Fi
  off). The poll interval is a constant and can be raised if needed.

## Open points (user)

- Buzzer hardware and pin (board has none).
- Main switch hardware (board has no power switch in the battery line).
- Quiet hours at night.
- Battery-life target and whether board modifications are allowed.

## Left to the builder

- LVGL vs. plain TFT_eSPI drawing (LVGL suggested — prior art uses it).
- Exact rule for "paused" (user-paused vs. error-paused).
- How to keep Wi-Fi reconnect fast (static IP, BSSID/channel cached in RTC RAM).
- Font choice and German/English strings (UI language German, code English).
