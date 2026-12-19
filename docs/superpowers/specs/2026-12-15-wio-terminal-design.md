# Bambuddy Pocket on the Wio Terminal — design

Status: approved by the user (overnight autonomous build, 2026-12-15:
"du hast freie hand"). Supersedes the LilyPi draft
(`2026-12-15-lilypi-design-superseded.md`) for the hardware choice; intent,
goals and alert rules carry over.

## Intent

A battery-powered handheld that shows Bambuddy printer and queue status and
wakes the user when a print is about to finish or something goes wrong. The
user carries it around the house/workshop. Most of the time it sleeps with
the display off. Independent of Kitwright (own repo, `peterus/bambuddy-pocket`).

The hardware may change later (ePaper device under consideration). Therefore
everything except the board layer must be hardware-independent and testable
on the PC.

## Hardware: Seeed Wio Terminal D51R + Wio Terminal Battery Chassis

- ATSAMD51P19 (Cortex-M4F, 120/200 MHz, 192 KB RAM, 512 KB flash) + 4 MB
  external QSPI flash.
- Wi-Fi/BLE: Realtek RTL8720DN co-processor over SPI/eRPC
  (Seeed "rpc" libraries: `Seeed_Arduino_rpcWiFi`, `Seeed_Arduino_rpcUnified`,
  `Seeed_Arduino_mbedtls`, `Seeed_Arduino_FS`, `Seeed_Arduino_SFUD`).
  2.4 + 5 GHz.
- 2.4" 320×240 LCD (ILI9341, Seeed TFT_eSPI fork `Seeed_Arduino_LCD`),
  backlight `LCD_BACKLIGHT`. No touch.
- Inputs: 3 top buttons `WIO_KEY_A/B/C`, 5-way switch
  `WIO_5S_UP/DOWN/LEFT/RIGHT/PRESS`, power/reset slide switch.
- Buzzer `WIO_BUZZER`, light sensor, LIS3DHTR accelerometer, microphone.
- Battery Chassis (650 mAh): fuel gauge BQ27441 on I2C (`Wire1`), Seeed lib
  exists. Must also work without the chassis (USB only) → "no battery" icon.
- No hardware on this machine: the device is **not connected** during the
  overnight build. Everything that can be verified must be verified by
  `pio run -e wio` (build) and `pio test -e native` (host tests).

### Power strategy (the hard part)

The RTL8720 is the big consumer and does not have a usable low-power mode
from the SAMD51 side. Strategy (to be validated by research in the platform
PR, documented with sources):

- Between polls: LCD backlight off, LCD sleep command, RTL8720 held in reset
  / power-down (`RTL8720D_CHIP_PU` low), SAMD51 in STANDBY (or BACKUP) sleep
  with RTC alarm + button EIC wake.
- After wake the RTL8720 needs a full re-init. If re-initialising rpcWiFi
  after standby is unreliable, use a clean MCU reset after wake and keep the
  persistent state (previous printer states, alert keys, next alarm) in
  SAMD51 backup RAM or in a small flash record — pick what works, document why.
- Fast reconnect: cache BSSID/channel if the library allows it, static IP
  optional (config).
- Interactive mode is "awake": backlight on, Wi-Fi up, refresh every 30 s
  while the user looks; back to sleep after the idle timeout.

## Goals (v1)

1. **Background polling** while switched on: wake every 15 min (config),
   poll Bambuddy with the display off, evaluate alert rules, sleep again.
2. **Wake on button** (any of A/B/C or 5-way press): connection screen, then
   the last-viewed page. Display off after 30 s idle (config).
3. **Pre-finish alert**: when a print's remaining time is known, schedule a
   wake at ETA − 5 min; re-poll on that wake; if still printing and near the
   end → display on + short beep.
4. **Problem alerts**: display on + beep pattern on:
   - print state → `FAILED`
   - print state → `PAUSE` (any pause; show `stg_cur_name` as reason)
   - new HMS error (`hms_errors`, keyed by code)
   - printer `connected` true → false (offline in Bambuddy)
   - print finished (`RUNNING` → `FINISH`) — "done" alert, friendlier tone
   - Bambuddy unreachable / key rejected for 3 polls in a row
   Each distinct event alerts **once** (key = printer + event (+ HMS code));
   it re-arms only after it cleared. Beep for at most 2 min (e.g. 3 short
   beeps every 10 s), display on during that time, then sleep; unacknowledged
   alerts are shown first on the next wake. Any button acknowledges.
5. **Quiet hours** (default 22:00–07:00, config): alerts switch the display
   on but do not beep. Needs wall-clock time → SNTP on each poll, RTC keeps it.
   On external power ("mains mode", added 2026-12-16, see docs/power.md) the
   device never sleeps, refreshes every 30 s and keeps the display on except
   in quiet hours.
6. **Read-only**, but actions-ready: the API client is a command interface;
   write commands (pause/resume/stop, start queue item) can be added later
   behind a confirm dialog. v1 registers none.
7. **Never show stale data as current**: after wake the connection screen
   shows each step (Wi-Fi → server → API key → data) with ✔/…/✖ + reason.
   Data pages show "updated hh:mm" and switch to a clear "stale" marker if the
   last successful poll is older than 2 poll intervals.

## Screens (320×240, landscape)

Navigation: 5-way LEFT/RIGHT = previous/next page, UP/DOWN = scroll within a
page, PRESS = refresh now, A/B/C = shortcuts (A = overview, B = queue,
C = status/settings). Exact mapping is the UI child's call; keep it
consistent and show a hint line. (Implemented: see README "Buttons"; on a
printer page PRESS opens the camera snapshot instead of refreshing.)

1. **Connection** (on wake): Wi-Fi SSID + RSSI, server, API key, data —
   with state icons; battery %.
2. **Overview**: one line per printer: name, state badge, progress %, ETA
   clock time. Alert count.
3. **Printer detail** (one per printer): name, state, file/subtask name,
   big progress bar + %, remaining time + ETA clock, layer x/y, nozzle/bed
   (chamber if present) temperatures, current stage name, HMS errors list,
   door open, AMS active tray if cheap.
4. **Queue**: pending items (position, name, target printer, estimated print
   time, waiting reason / manual start); "next up" highlighted; count of
   items printing.
5. **Alerts**: list of recent events (time, printer, text), newest first;
   acknowledge.
6. **Device/status**: battery %, voltage, charging, Wi-Fi RSSI, last poll,
   next scheduled wake + reason, firmware version, uptime counters (wakes,
   polls, failures). Helpful for tuning battery life.
7. **Filament** (added 2026-12-16; one per printer, after its printer page):
   AMS units and external spools from the status response (`ams`,
   `vt_tray`, `tray_now`; no extra request, not persisted across sleep).
8. **Heute** (added 2026-12-16): prints that ended today (local day) from
   `GET /api/v1/archives/prints?date_from=…&date_to=…&tz=Europe/Vienna` —
   covers prints started outside the queue too, filtered by the server.
   Fetched only while the display is on (at most every 5 min, on PRESS and
   after midnight), streamed item by item.
9. **Camera** (added 2026-12-16; PRESS on a printer page): `POST
   /api/v1/printers/camera/stream-token` (60 min token; the camera routes do
   not take the API key when auth is on), then `GET
   /api/v1/printers/{id}/camera/snapshot?token=…`; the JPEG is decoded by
   TJpgDec while it streams in, straight onto the panel (no JPEG or frame
   buffer), scaled 1/1..1/8 and centre-cropped / letterboxed to 320x240.

Header bar on every page: page title, clock, Wi-Fi bars, battery icon.
UI language: German strings (user is Austrian); code/comments English.

## Bambuddy API (verified against the user's server, Bambuddy 1.4.0)

- Auth header `X-API-Key: <key>`; wrong key → HTTP 401.
- `GET /api/v1/printers/` → list (id, name, model, …).
- `GET /api/v1/printers/{id}/status` → `connected`, `state`
  (`RUNNING`, `PAUSE`, `FAILED`, `FINISH`, `IDLE`, …), `progress` (float %),
  `remaining_time` (**minutes**), `layer_num`, `total_layers`,
  `subtask_name`, `current_print`, `stg_cur_name`, `hms_errors` (list),
  `temperatures` (object), `door_open`, `wifi_signal`, …
- `GET /api/v1/queue/?printer_id={id}&status=pending` and `GET /api/v1/queue/`
  → items with `status` (`pending`, `printing`, `completed`, `cancelled`),
  `position`, `archive_name`/`library_file_name`, `printer_name`,
  `print_time_seconds`, `waiting_reason`, `manual_start`, `scheduled_time`.
- Sanitized real responses: `test/fixtures/bambuddy-1.4.0/`. Further state
  variants (FAILED, PAUSE, FINISH, offline, HMS) are derived from the running
  fixture by editing fields; keep them clearly named.
- The full status JSON is ~4–5 KB, the full queue list ~50 KB: **parse with
  ArduinoJson filters** and prefer the filtered `status=pending` queue query;
  never hold the full queue document in RAM.
- Plain HTTP on the LAN is the default (`http://<host>:8000`); HTTPS optional
  (rpcWiFi has TLS, but it is slow and memory-hungry — not needed in v1).
- Reference: OpenAPI in prior art
  `rico001/bambuddy-screen-4848S040CI-esp32/bambuddy-docs/api/api-docs.json`.

## Architecture

```
src/core/      model, JSON parsing, alert rules, wake scheduler, clock helpers   (no Arduino deps)
src/net/       Bambuddy client (interface + Arduino HTTP impl)
src/platform/  Wio board: power/sleep/wake, buttons, buzzer, battery, backlight, persistent state
src/ui/        screens + navigation (TFT_eSPI via Seeed_Arduino_LCD), sprite double-buffer where RAM allows
src/app/       main state machine (boot → connect → poll → evaluate → interactive/alert → sleep)
include/config.h        tunables (intervals, quiet hours, timeouts)
include/secrets.h       Wi-Fi + Bambuddy URL + key (gitignored; secrets.example.h committed)
test/                   PlatformIO Unity tests, env `native`
```

- `core/` is pure C++17 + ArduinoJson and is fully tested on the host.
- The UI renders through a small drawing interface so it can also be
  rendered on the host to PNG for screenshots/review (nice to have; do it if
  cheap — e.g. a framebuffer implementation of the same interface used by a
  native test that writes `docs/screens/*.png`).
- PlatformIO envs: `wio` (platform `atmelsam`, board `seeed_wio_terminal`,
  framework arduino) and `native` (unit tests).
- CI: GitHub Actions — `pio test -e native` and `pio run -e wio` on every PR.

## Prior art

`rico001/bambuddy-screen-4848S040CI-esp32` (AGPL-3.0): connection-state model,
HMS/FAILED/FINISH event detection, API usage. Code may be adapted with
attribution; this project is AGPL-3.0.

## Non-goals (v1)

Any write action; camera; MQTT/live streaming; access outside the LAN;
on-device settings UI beyond what is listed (config is compile-time;
superseded 2026-12-16 by the settings menu, see README and docs/power.md);
OTA updates; Kitwright integration.

## Risks

- rpcWiFi re-init after deep sleep (see power strategy).
- RAM: 192 KB; a full-screen 16-bit sprite is 150 KB → use partial sprites
  or direct drawing.
- Unknown real battery life: the device/status page exists to measure it.
