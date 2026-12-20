# Power strategy (Wio Terminal)

> **Design record.** This page was written for the former Wio Terminal
> build. The battery logic it describes stays in the shared core
> (`src/core/`, `src/app/app.cpp`) and is host-tested; it is meant for the
> battery-powered CrowPanel Advance 5" (MAX17048 fuel gauge, deep sleep
> with touch and timer wake: see "Deep sleep (battery variant)" in
> [zephyr.md](zephyr.md); after a wake the chip restarts, as described
> below for the Wio). The Wio drivers, envs, keys and menus it
> names no longer exist, nor do the SNTP and LIS3DH helpers
> (`src/platform/sntp.*`, `lis3dh.*`) and their host tests.
>
> The CrowPanel's MAX17048 differs from the BQ27441 described below. It has
> no current sense and reports no mAh. Charging comes from its charge rate,
> mains is detected only while it charges, and the countdown learns in
> percent: see "Battery variant" in [zephyr.md](zephyr.md).

Status: **implemented but not yet verified on hardware.** The firmware was
built in CI (`pio run -e wio`) and its logic is host-tested
(`pio test -e native`), but nobody has run it on a device. The section
[What to verify on the device](#what-to-verify-on-the-device) lists what must
be checked and measured on the first hardware test. The text marks what was
confirmed in a source **[V]** and what is our inference **[I]**.

## Summary of the chosen approach

| Concern | Choice | Code |
|---|---|---|
| Sleep mode | SAMD51 **STANDBY**: RTC alarm + button EIC wake (+ optional accelerometer, [below](#wake-by-motion)) | `src/platform/wio/wio_power.cpp` `WioPower::sleep` |
| Wi-Fi radio while asleep | RTL8720DN **held in reset** (`RTL8720D_CHIP_PU` low) | `WioWifi::powerOff`, `WioPower::sleep` |
| After wake | **MCU reset** (`NVIC_SystemReset`); wake cause handed over in backup RAM | `WioPower::sleep` / `WioPower::begin` |
| Persistent state | SAMD51 **backup RAM** (8 KB): integrity-checked record | `WioBackupStore`, `src/platform/persist.h`, `PersistentState` in `src/app/app.h` |
| Settings, learned values | **QSPI flash** (last 64 KB of the W25Q32): log-structured, CRC-checked records | `WioNorFlash`, `src/platform/flash_log.*` ([below](#settings-and-learned-values-in-flash)) |
| Backlight | PWM through TC1 → CCL → EVSYS → PORT event (PC05 has no timer output) | `src/platform/wio/wio_backlight.cpp` ([below](#backlight-brightness)) |
| Wall clock | RTC MODE0 32-bit counter at 1 Hz from the always-on **ULP 1 kHz** oscillator; SNTP on every wake | `WioClock`, `WioTimeSync` |
| Hang protection | WDT, 16 s, fed from every blocking loop; a run of watchdog resets skips the network on background wakes | `wio::feedWatchdog`, `App` (`kMaxWatchdogStreak`) |
| Display | Backlight off and, in the real UI, ILI9341 SLPIN (0x10) via `IView::setDisplayOn(false)` | `src/app/view.h` contract |
| External power | **Mains mode**: never sleep, refresh every 30 s, display off only in quiet hours | `src/core/power_source.*`, `App` ([below](#mains-mode-external-power)) |

## Why

### Why not keep running after wake (no reset)

- rpcUnified wraps `main()`. Before `setup()` runs, it starts `Serial`, pulses
  `RTL8720D_CHIP_PU` low/high, brings up the eRPC UART transport and starts
  the FreeRTOS scheduler. The sketch then runs as a task
  ([erpc_Unified_init.cpp](https://github.com/Seeed-Studio/Seeed_Arduino_rpcUnified/blob/master/src/erpc_Unified_init.cpp)) **[V]**.
- rpcWiFi cannot be shut down and started again in the same session:
  - Its de-init is a no-op ("deinit not working yet!") and
    `tcpip_adapter_init()` runs only once
    ([WiFiGeneric.cpp](https://github.com/Seeed-Studio/Seeed_Arduino_rpcWiFi/blob/master/src/WiFiGeneric.cpp)) **[V]**.
  - Forum reports of re-initialising after a `CHIP_PU` toggle are mixed
    ([forum](https://forum.seeedstudio.com/t/rpcwifi-static-ip-dont-working/256688)) **[V]**.
- An eRPC call can block forever when the co-processor stops answering. The
  known working fix is a supervisor that resets the device
  ([forum](https://forum.seeedstudio.com/t/rpcwifi-problem-when-wifi-is-lost/262273)) **[V]**.

Every wake in this design needs Wi-Fi: a timer wake polls, and a button wake
shows the connection screen and polls. So the robust path is to reset the MCU
on every wake. The boot code then powers the radio up cleanly, and the app
starts from a known state. The cost is the UF2 bootloader's 500 ms
double-tap window on each non-power-on reset
([uf2-samdx1](https://github.com/adafruit/uf2-samdx1/blob/master/src/main.c)) **[V]**,
plus about 200 ms of eRPC start-up. That is roughly 0.7 s per wake **[I]**,
small next to the Wi-Fi join.

### Why STANDBY and not BACKUP/OFF

- BACKUP mode can only be woken by backup-domain sources (RTC, tamper/wake
  pins). The EIC cannot wake it
  ([SAMD5x PM](https://onlinedocs.microchip.com/oxy/GUID-51DDFE08-15B0-47B7-B507-52F360800F5A-en-US-3/GUID-3BE2C599-DBF4-4A0A-ADB1-2B6CF0E9710E.html)) **[V]**.
- The Wio keys are on PC26/27/28 (A/B/C) and PD08–PD20 (5-way)
  ([variant.cpp](https://github.com/Seeed-Studio/ArduinoCore-samd/blob/master/variants/wio_terminal/variant.cpp)) **[V]**.
  None of them is a tamper pin **[I, from the datasheet pin table]**.
- Button wake is a design goal, so STANDBY is the deepest usable mode.
  STANDBY keeps all RAM, and the reset afterwards gives a clean restart anyway.

### Wake sources

- RTC compare 0 in MODE0. The counter runs in STANDBY because its clock
  (OSCULP32K → 1 kHz) is always on.
- EIC lines of **KEY_A, KEY_B, KEY_C and 5-way PRESS** only, set to
  asynchronous LOW-level sensing on the ULP32K clock so they work in
  STANDBY. The other 5-way directions are left out on purpose:
  - 5S_UP shares EXTINT10 with KEY_A.
  - 5S_RIGHT shares EXTINT4 with the RTL8720's SPI IRQ line
    ([variant.cpp](https://github.com/Seeed-Studio/ArduinoCore-samd/blob/master/variants/wio_terminal/variant.cpp)) **[V]**.
- Before WFI:
  - All NVIC lines except RTC and the armed EIC lines are disabled.
  - PRIMASK is set, so no handler runs (FreeRTOS, USB, eRPC). A pending
    enabled IRQ still ends WFI.
  - SysTick and USB are switched off.
- Optionally the accelerometer's INT1 ([Wake by motion](#wake-by-motion)),
  which takes over EXTINT5 from the 5-way PRESS.
- A key still held at sleep time is not armed, so it cannot wake the device
  at once. The code first waits up to 2 s for release.
- A spurious wake (neither RTC nor key flag set) goes back to sleep.

### Why backup RAM for state

- WDT reset, system reset request and NVM reset do **not** clear the RTC or
  backup RAM
  ([SAMD5x RSTC](https://onlinedocs.microchip.com/oxy/GUID-F5813793-E016-46F5-A9E2-718D8BCED496-en-US-15/GUID-0AA633A1-17A8-45FE-8CB2-F8BCB27E4CED.html)) **[V]**.
- Main SRAM is a poor choice:
  - The Wio linker script has no `.noinit` section.
  - The UF2 bootloader runs on every reset and uses main SRAM.
- Flash would survive power loss, but it wears with writes every 15 minutes
  and adds code. Losing the state on a real power-off is fine: alerts re-arm
  and the clock re-syncs.

Layout of the 8 KB at `0x47000000`:

| Offset | Content |
|---|---|
| 0–63 | `WakeMarker`: magic, pending wake cause, RTC-to-epoch offset, clock-valid flag, CRC-32 |
| 64– | `IStateStore` holding one `PersistentState` record: `RecordHeader` (magic, version, size, CRC-32) followed by the payload |

`PersistentState` holds the alert engine state, the alert log, the last good
poll, counters and the last viewed page. A host test checks that it fits.

Every record is validated on load (magic, version, size, CRC), as
`core/alerts.h` requires. On a mismatch the app starts from a default state.
A save writes a blank header first, then the payload, then the real header,
so a reset in the middle of a save is detected.

Reset-cause mapping at boot (`WioPower::begin`):

| `RSTC->RCAUSE` | Wake cause | Notes |
|---|---|---|
| POR / BOD | `PowerOn` | Clock marked invalid |
| WDT | `Watchdog` | |
| SYST with a pending marker | Cause stored by `sleep()` | |
| Anything else (reset button, flashing) | `PowerOn` | |

### Why the ULP oscillator for the RTC

- Seeed's core `startup.c` rewrites `OSC32KCTRL->XOSC32K` on every reset
  without the 1 kHz output enabled
  ([startup.c](https://github.com/Seeed-Studio/ArduinoCore-samd/blob/master/cores/arduino/startup.c)) **[V]**.
- An RTC clocked from the crystal would therefore pause on every
  wake-reset **[I]**.
- The ULP oscillator is never touched by startup code, so the counter keeps
  running across resets.
- The ULP oscillator is less accurate than the crystal. This does not matter
  much:
  - The app runs SNTP on every wake (UDP to `config::kNtpServer`).
  - Sleep lengths are relative.
  - The pre-finish alert has a 2-minute tolerance.
- The difference between RTC and SNTP at each sync is shown as
  `clockCorrectionSec` on the device page, so drift can be measured
  (see below).
- rpcWiFi has no `configTime` / SNTP of its own (rpcUnified's
  `ntp_conf_time` is a stub) **[V]**. Hence the small client in
  `src/platform/sntp.*`.

## Wi-Fi join (fast reconnect)

The first device test showed that the join dominates a wake: wake → data on
screen took ~7.3 s, and `WiFi.begin()` blocked for ~6.2 s of it on every
wake. A full join scans every 2.4/5 GHz channel before it associates. Seeed's
rpcWiFi 1.1.0 runs both the scan and the association inside
`WiFi.begin()` (`wifi_connect()` on the RTL8720); only DHCP runs after it
returns **[V, WiFiSTA.cpp]**.

Strategy (`src/platform/wifi_join.*`, host-tested in `test/test_wifi_join`):

1. **Fast attempt** with the channel of the last successful join, cached in
   `PersistentState::wifi` (backup RAM) together with a hash of the SSID.
   `WiFi.begin(ssid, pass, channel)` makes rpcWiFi restrict the next scan to
   that one channel (`wifi_set_pscan_chan`, `PSCAN_FAST_SURVEY`) **[V]**.
   No BSSID is passed: with a BSSID rpcWiFi takes the
   `wifi_connect_bssid()` branch and drops the channel restriction **[V]**.
   Budget `config::kWifiFastJoinTimeoutMs`.
2. **Full attempt** (all channels) if there is no cache, or the fast attempt
   failed. The cache is then dropped and refreshed after a successful join.
   Budget `config::kWifiJoinTimeoutMs`.
3. **One retry** of the full attempt after `Timeout` or `NoSsid`
   (`config::kWifiJoinAttempts`). A first join after a restart once timed
   out on the device while a second attempt worked. A wrong password
   (`AuthFailed`) or a dead co-processor (`NoModule`) is not retried.

A failed fast attempt counts as the first attempt: after it only one full
join runs. Worst-case Wi-Fi time per wake is therefore fast + one full
budget (10 + 12 s), or two full budgets without a cache (2 × 12 s), plus
the time `begin()` blocks per attempt. Every blocking driver call stays
below the 16 s watchdog, and the watchdog is fed between attempts. A `Watchdog` wake drops the cache, in case the hang
was the fast attempt itself.

Why a join failed comes from the reason of rpcWiFi's `STA_DISCONNECTED`
event (no AP found → `NoSsid`, auth/assoc failure → `AuthFailed`).
`WiFi.status()` cannot tell: it reports `WL_DISCONNECTED` whenever the
station is not associated **[V, WiFiSTA.cpp]**. Whether the RTL8720 firmware
delivers that event with a reason is unverified **[I]**. Without it every
failure is a `Timeout`, so a wrong password costs one extra full join.

Optional: a static IPv4 address in `include/secrets.h`
(`POCKET_WIFI_STATIC_IP` etc., see `secrets.example.h`) skips DHCP. The boot
line shows `ip=static`, `ip=dhcp` or `ip=INVALID` (unparsable: DHCP is used).
rpcWiFi only reports `WL_CONNECTED` after a `STA_GOT_IP` event. Whether the
RTL8720 sends it for a static address is unverified **[I]**: check on the
device that a static-IP join ends in `wifi=ok`, not a timeout.

The `[conn]` log line shows the path, the attempts and the join time, e.g.
`wifi=ok(net -55dBm fast/1/850ms)`.

### Timings (measured 2026-12-16, Wio D51R, RTL8720 eRPC fw 2.1.3)

`wio_debug` build, `[dbg]` lines, AP on channel 5, RSSI −45…−56 dBm:

| Phase | Measured |
|---|---|
| Display on after a key wake | 0.2 s |
| Full join, `WiFi.begin()` until `WL_CONNECTED` (scan + association + DHCP) | 4.8–5.8 s |
| Wake → data on screen (full join) | ~7.3 s |
| Fast join, `WiFi.begin(ssid, pass, channel)` | **rejected after ~190 ms, every time** (`WL_CONNECT_FAILED`, reason 0) |

Findings:

- `WiFi.channel()` returns garbage with this firmware (e.g. 234920709 for
  channel 5). `wifi_get_setting("wlan0", …)` reports the right channel;
  `WioWifi::currentAp()` uses that.
- The channel-restricted join never succeeds, so the fast path is **off**
  (`config::kWifiFastJoin = false`): otherwise the failed fast attempt uses
  up the retry and a wake whose first full join fails would fail as a whole.
  The channel is still learned, in case a firmware update fixes the join.
- The first full join after a power-on regularly fails after ~4.8 s
  (`WL_CONNECT_FAILED`, reason 0) and the retry succeeds: the retry is what
  makes wakes reliable (`join=retry/2/~10 s` in the `[dev]` line).
- Not yet measured: how much of the ~5.5 s is DHCP. A static IP
  (`POCKET_WIFI_STATIC_*` in `secrets.h`) is the next lever to try.

The `[dev]` log line (repeated on every refresh and before sleep) carries
`join=<path>/<attempts>/<ms>`, so join stats can be read without catching
the start of a wake.

## Mains mode (external power)

On a cable the battery budget does not matter, so the device behaves like a
desk display instead (user request 2026-12-16). Code:
`src/core/power_source.*` (detection, host-tested in
`test/test_power_source`), `App` in `src/app/app.*` (behaviour,
`test/test_app` `test_mains_*`).

### Detection

The Wio has no VBUS sense line that the firmware could read **[I]**, so
three indirect signals are combined; any of them means mains:

| Signal | Source | Why |
|---|---|---|
| No fuel gauge answers | `WioBattery::read()` (`present == false`) | Without the Battery Chassis (or with its switch off) the device can only be running from USB. |
| Charging, or average battery current ≥ −5 mA | BQ27441 `AverageCurrent` (`config::kMainsEnterCurrentMa`) | A full battery on the cable rests at ~0 mA; the awake device on battery draws 70+ mA. Once on mains the current must drop below −20 mA (`kMainsExitCurrentMa`) to count as battery again, so a charger that lets the cell supply a few mA does not flap. |
| ~~USB host sends start-of-frame packets~~ **no longer a mains signal** (2026-12-17, measured: with the Battery Chassis attached, the Wio's own USB-C port neither powers the device nor charges the battery — it kept discharging at ~-100 mA while "mains" kept the display on; only the chassis port charges). Still read for the log. | `WioPower::usbHostActive()`: `USBDevice.configured()` and `USB->DEVICE.FNUM` advancing within 1.5 ms | Covers a PC port. `configured()` alone stays set after unplugging; SOFs stop at once. A charger without data lines never enumerates. |

The decision is debounced (`config::kPowerDebounceMs`, 5 s): a change
needs the raw rule to agree for that long, one contrary sample cancels
it, and a gap between two samples longer than the debounce (a slow poll)
restarts it. A false "mains" on battery would keep the device awake until
the battery is empty, so every wake starts on battery and has to confirm
mains. Samples are taken every `kPowerSampleMs` (1 s) while awake and
before and after the wake's poll. The fuel gauge is re-probed at most
every 5 s while it does not answer.

**Weak evidence.** A resting battery current alone (no chassis missing, no
USB host, not charging) is treated as weak: it needs
`kPowerWeakDebounceMs` (25 s), and it never keeps a *background* (timer)
wake awake. Reason: the average current lags behind load changes, and in
its own SLEEP mode the BQ27441 samples only every ~20 s **[I, TI
bq27441-G1 TRM: SLEEP mode]**, so right after a timer wake it may still
report the small sleep draw (≥ −5 mA) for longer than the 5 s debounce.
Consequence: a full battery on a **wall charger** (no USB data) is
recognised as mains only while the device is in use (25 s after a key
wake) or while it charges; a PC port or a missing chassis is recognised on
any wake.

The BQ27441's FC (full charge) flag is not used: it stays set after
unplugging until the state of charge has dropped, so it cannot tell cable
from battery.

### Behaviour on mains

- **Never sleeps.** The idle timeout and the end of an alert do not send
  the device to sleep. An alert beeps under the usual rules (quiet hours =
  no sound) for at most `kAlertBeepMaxSec`, then stops and stays
  unacknowledged.
- **Wi-Fi stays connected.** A dropped link is rejoined by the next
  refresh with the normal join policy (fast/full/retry). After a failed
  join or an unreachable server the next try waits `kMainsWifiRetrySec`
  (2 min) instead of 30 s, so a long outage does not block the keys in a
  join or HTTP timeout most of the time.
- **Refresh every `config::kMainsRefreshSec` (30 s)**, with the same alert
  engine as on battery. The first refresh of each poll interval counts as
  the scheduled poll, so "server unreachable / key rejected" still alerts
  after 3 failed polls (45 min), as on battery. SNTP repeats every `kMainsNtpResyncSec` (1 h): on
  battery each wake syncs, but on mains the RTC (ULP oscillator) would
  otherwise drift unchecked.
- **Display on**, except in **quiet hours** (22:00–07:00): there it is off
  (backlight off + panel SLPIN), polling continues. Any key switches it on
  for `kIdleTimeoutSec` (the press does nothing else); an alert switches it
  on silently until the alert ends. Unknown clock = not quiet = display on.
- **Plug in while awake:** mains mode after the debounce (25 s for a full
  battery on a wall charger), no reboot.
  **Timer wake on the cable:** with a strong signal (USB host, no chassis,
  charging) the wake stays awake (display off) until the debounce decides;
  on mains the display comes on (outside quiet hours). A resting current
  alone lets the background wake sleep as usual (see weak evidence).
- **Unplug:** after the debounce the battery rules apply again, starting
  with a full idle period on a lit display, then sleep.
- **Watchdog:** fed on every loop pass; every blocking step (Wi-Fi join,
  HTTP, SNTP) is bounded as on battery. A completed poll cycle clears the
  watchdog streak, so two hangs days apart do not count as "in a row". The
  one exception to "never sleeps": a background wake after
  `kMaxWatchdogStreak` watchdog resets in a row still sleeps one poll
  interval without the radio (the reset-loop back-off), also on mains.
- **UI:** the header shows the battery with a charge bolt (or the plug
  without a battery); the device page shows `Strom: Netzbetrieb · 100 %`
  vs. `Akku · 76 % · 3,91 V`, and `Nächstes Wecken: – (kein Schlaf)`. The
  `[dev]` log line starts with `pwr=mains` / `pwr=batt`.

## Settings and learned values in flash

The settings menu (`core/settings.h`, opened with C on the device page) and
two learned values must survive a power loss (empty battery, chassis
switched off), which backup RAM does not. They live in flash:

| Option | Verdict |
|---|---|
| SAMD51 internal flash (last blocks of the 512 KB) | **No.** `pio run -t upload` runs bossac with `--erase`, which wipes the whole application area: every firmware update would reset the settings. It would also need a reserved region the linker must never grow into. |
| SAMD51 SmartEEPROM | No: needs NVM user-row fuses changed, risky and invisible to UF2 users. |
| **4 MB QSPI flash (W25Q32) via SFUD** | **Chosen.** Never touched by flashing, 4 KB sectors, 100 k erase cycles; Seeed SFUD is already a dependency (rpcWiFi). |
| Backup RAM | Lost on power loss (that is the point). |

Layout (`WioNorFlash`: the last 64 KB of the chip, of which 16 KB are
used): two record stores (`platform/flash_log.h`) of two 4 KB sectors
each, settings first, then the learned values. Each save appends a 64-byte
slot `[magic, version, size, sequence, CRC-32][payload]`; the slot with the
highest sequence and a valid CRC wins. When a sector is full the *other*
sector is erased and continued, so the newest record is never erased before
a newer one exists: a reset or power loss at any moment leaves the old or
the new record. 64 saves per erase spread the wear. A wrong version or size
counts as absent; `sanitize()` resets any field outside its option list, so
a foreign record can never configure absurd values. Host tests:
`test/test_settings` (power loss at every program step, corruption,
version bump, garbage).

Reads and writes are rare:

- Settings are cached in `PersistentState` (backup RAM). A normal wake
  does not read the settings store; it is read only when backup RAM was lost
  (power-on). (The [power log](#power-log) does touch the QSPI flash on
  every wake.) Edits are written 3 s after the last change
  (`kSettingsSaveDelayMs`) or before sleep; a factory reset at once.
- The learned values (battery consumption, RTC rate) are copied at most
  every 12 h (`kLearnedCheckpointSec`).

SFUD port quirks handled in `wio_flash.cpp` (Seeed Arduino SFUD 2.0.2): the
default read command has no path in the port, so fast (quad) read is
enabled as Seeed's own filesystem does; the busy-wait budget is raised from
~0.1 s to > 1 s because a sector erase can take 400 ms. **Unverified on the
device**: whether SFUD initialises the chip and quad mode works; the info
page (settings → Info) shows `Speicher: Flash OK` / `nicht verfügbar`.
Without flash everything works with the defaults (or the backup-RAM copy).

Not done: putting the QSPI chip into deep power-down before sleep (a few
µA at best; it would need a release-from-power-down before every SFUD
init).

## Backlight brightness

`LCD_BACKLIGHT` is PC05, which has no TC/TCC output (Seeed `variant.cpp`:
`NOT_ON_PWM`, `NOT_ON_TIMER`), so `analogWrite()` cannot dim it. The known
Wio technique (ciniml's `lcd_backlight`) routes a timer through the
configurable custom logic to a port event:

TC1 (8-bit NPWM, GCLK0 120 MHz / 16, PER 99 → 75 kHz, CC0 = percent) →
CCL LUT1 (input 0 = TC, truth 0xAA = pass-through, event output) → EVSYS
channel 11 (asynchronous, generator `CCL_LUTOUT_1`) → PORT event 0
(`EVACT = OUT` on PC05).

- TC0 belongs to `tone()` (buzzer), hence TC1/LUT1; both share GCLK
  channel 9, which is left at GCLK0 exactly as `Tone.cpp` sets it.
- At 100 % or when off the routing is torn down and PC05 is a plain GPIO,
  so the default (100 %, auto off) behaves exactly as before, and sleep
  always leaves a static LOW pin with no timer running.
- **Unverified**: that LUT1's TC input is TC1 (documented for SAM L21 and
  PIC32CX SG41, a SAME5x derivative; ciniml uses LUT0/TC0) and the NPWM
  polarity. If dimming does not work on the device, set brightness 100 % /
  auto off (the defaults) and report it.

Auto brightness (`core/brightness.h`): the light sensor (`WIO_LIGHT`, ADC
0..1023) is read once a second while the display is on, smoothed (time
constant 3 s), mapped through a perceptual table to 10–100 % and only
applied when it moved by ≥ 8 points (or hit the ends).

## Battery countdown

`core/battery_estimate.h`. The BQ27441 has no TimeToEmpty command (that is
the bq27z/bq274xx-with-impedance-track family), and its AverageCurrent
while awake (~100 mA) says nothing about a mostly-sleeping device. Instead:

- Every fuel gauge sample feeds `RemainingCapacity` (mAh) with the time.
  A window starts at an anchor; it is learned once it is ≥ 3 h long and
  dropped ≥ 5 mAh (after 12 h any drop counts). Rate = drop / hours,
  averaged (EWMA, weight 0.3). Charging, mains, a capacity increase or a
  gap of more than 7 days restart the window without learning.
- Countdown = remaining mAh / learned rate. "–" until the first window is
  learned; "– (lädt)" / "– (Netz)" on the cable.
- Shown on the device page (`Restlaufzeit: ca. 2 T 5 h`), optionally
  instead of the percentage in the header (setting "Kopfzeile Akku"), and
  as `left=` in the `[dev]` log line. The average current is on the info
  page.

## Timer wake (review 2026-12-16)

Report: no background timer wake was observed for ~19 min with a 15-minute
poll interval. Findings:

1. **Not a timer bug if the device was on USB**: since mains mode
   (PR #8) the device never sleeps on a PC port, and a background wake
   keeps the display dark anyway. Check `pwr=` in the `[dev]` line.
2. **ULP oscillator tolerance.** The SAMD5x datasheet ("Internal Ultra Low
   Power 32 kHz RC Oscillator Characteristics") gives 27.12–37.68 kHz over
   temperature (simulated, not production tested): −17 %/+15 %. A 900-tick
   sleep can last 13–18 min. **Fix:** the RTC rate is now learned at each
   SNTP sync (`core/rtc_rate.h`: RTC ticks vs. real seconds since the
   previous sync, summed over consecutive syncs until the window is ≥ 10 min — a 5-min poll needs two wakes —, outliers outside 0.5–2× ignored, EWMA)
   and every sleep is converted into ticks (`App::goToSleep`). The info
   page shows the deviation (`Uhr-Abweichung`), the `[dev]` line `corr=`
   and `rtc=…ppm`.
3. **ULP 1 kHz output enable.** The SAMD51 CMSIS header documents
   `OSCULP32K.EN1K` with reset value 0, related datasheets with 1. With it
   clear the RTC would never count and no timer wake could happen.
   `rtcBegin()` now sets `EN1K | EN32K` explicitly (no-op if already set).
4. Checked and fine: COMP0 written with SYNCBUSY waited, INTFLAG cleared
   before INTENSET; target ≥ 2 ticks ahead; 32-bit wrap; `RTC_IRQn`
   enabled in the NVIC with PRIMASK set (a pending enabled IRQ ends WFI);
   RCAUSE mapping (SYST + marker → handed-over cause). SLEEPDEEP is not
   needed on SAMD51.
5. Scheduling side (host tests in `test/test_app`, `test_timer_wake_*`,
   `test_sleep_*`, `test_slow_rtc_is_learned_and_compensated`): a chain of
   timer wakes reschedules every time with the poll interval, the planned
   wake equals the time the fake RTC wakes, no clock → poll interval,
   bounds min sleep / interval hold, a changed poll interval applies to the
   next sleep.

**Device check:** with the device on battery (not USB), note the time of
sleep and of the next timer wake (USB re-enumerates, `wake=Timer` in the
boot line, `timerWakes` / `Aufgewacht` count up). Report `corr=` of a few
wakes: after the first two syncs the learned rate should make the wakes
punctual.

## Wake by motion

Setting **Bewegung → Aufwecken durch Bewegung** (default **off**) wakes the
device when it is picked up, like a key wake: display on, refresh.
Sensitivity: **Empfindlichkeit** niedrig / mittel / hoch.

### Is the interrupt wired?

Yes. The LIS3DHTR's INT1 goes to **PC21**, Arduino pin 79
(`WIO_LIS3DH_INT` / `GYROSCOPE_INT1` in
[variant.h](https://github.com/Seeed-Studio/ArduinoCore-samd/blob/master/variants/wio_terminal/variant.h)),
and the pin table maps it to **EXTINT5**
([variant.cpp](https://github.com/Seeed-Studio/ArduinoCore-samd/blob/master/variants/wio_terminal/variant.cpp),
entry "79 GYROSCOPE_INT1") **[V]**. The sensor is on `Wire1` (SERCOM4,
PA12/PA13) **[V]**. The variant defines no pin for INT2 **[V]**.

- **STANDBY:** EXTINT5 is an EIC line. It is armed the same way as the
  keys: asynchronous level sensing on the ULP32K clock, so it works in
  STANDBY.
- **Conflict:** the 5-way **PRESS** (PD10) is also on EXTINT5 **[V]**.
  - The SAMD51 has one input per EXTINT line. The datasheet does not say
    what happens when two pins are muxed to the same line; we found no
    source either way.
  - So the code never muxes both. With motion wake armed, PC21 gets EXTINT5
    and PRESS is not a wake source. KEY_A/B/C still wake.
  - With motion wake off, nothing changes.
- **Interrupt line:** INT1 is push-pull and active high (CTRL_REG6 = 0), so
  PC21 is a plain input without pull and EXTINT5 senses HIGH.

### Detector

Register values: `src/platform/lis3dh.h` (host-tested). The driver is
`prepareAccel()` in `wio_power.cpp`. The approach is the "wake-up"
interrupt of ST's
[AN3308](https://www.st.com/resource/en/application_note/an3308-lis3dh-mems-digital-output-motion-sensor-ultralowpower-highperformance-3axis-nano-accelerometer-stmicroelectronics.pdf) **[V]**:

- **Mode:** low-power, 25 Hz, ±2 g, X/Y/Z enabled (CTRL_REG1 0x3F).
- **Filter:** high-pass on interrupt generator 1 (CTRL_REG2 0x01, normal
  mode, lowest cut-off), so gravity and slow drift do not count.
  - Turning the device still passes the filter for a moment; lying still
    in any orientation does not.
  - Reading REFERENCE resets the filter. It is read after the first
    samples (a 120 ms pause).
- **Interrupt:** OR of X/Y/Z high events (INT1_CFG 0x2A), routed to INT1
  (CTRL_REG3 0x40).
  - It is latched (CTRL_REG5 LIR_INT1). INT1_SRC is read at every sleep
    to clear it, and the EIC is armed afterwards.
  - Motion between the clear and WFI wakes at once. That is correct.
- **Threshold and duration** (LSB 16 mg, 1/ODR = 40 ms) **[I]**, tuned on
  paper only:

  | Empfindlichkeit | INT1_THS | Duration |
  |---|---|---|
  | niedrig | 256 mg | 120 ms |
  | mittel (default) | 128 mg | 80 ms |
  | hoch | 64 mg | 40 ms |

  A lift is a few hundred mg for a few hundred ms. Desk vibrations from a
  printer and hand tremor are shorter or smaller.
  - The datasheet compares the filtered value with the threshold. Whether
    it uses the absolute value per axis (whether a downward push counts) is
    our reading of AN3308 **[I]**.
  - At 25 Hz without anti-aliasing, a vibrating desk may alias into
    the band **[I]**. Check on the device.
- **Address:** the I2C address is 0x18 in Seeed's examples, but sources
  disagree **[I]**. The driver probes 0x18 and 0x19 (WHO_AM_I 0x33) and
  silently keeps keys + timer if neither answers.
- **I2C timing:** all I2C happens before the watchdog is stopped. A stuck
  bus ends in a watchdog reset, not a hang in sleep.
  - A flag in the wake marker is set during the I2C sequence. A watchdog
    reset with that flag set disables all further accelerometer I2C until
    the next power-on, so a broken sensor or bus cannot keep the device
    from sleeping. It costs one watchdog reset. Motion wake then silently
    stays off, and keys + timer still wake.
- **Power-down:** a flag in the wake marker remembers that the sensor may
  be running. It is set before the first configuring write.
  - When motion wake is switched off, the next sleep powers the sensor
    down (INT1_CFG 0, CTRL_REG3 0, ODR 0, latch read).
  - A device that never used the feature does no I2C at all.
  - The flag logic is host-tested: `lis3dh::stateAfterReset` and
    `actionFor`.
- **Quiet hours:** the detector is not armed during quiet hours (Ruhezeit).
  A sleep armed in the evening can still end in a motion wake after quiet
  start. That wake is handled as a background wake: poll, display stays
  dark, no streak count, and the next sleep is not armed. So a vibrating
  desk cannot light the display at night.

### Cost

- **LIS3DH:** about 4 µA at 25 Hz in low-power mode (datasheet: 2 µA at
  1 Hz, 6 µA at 50 Hz; 0.5 µA power-down,
  [LIS3DH datasheet](https://www.st.com/resource/en/datasheet/lis3dh.pdf))
  **[V]**. That is noise next to the mA-range STANDBY estimate below.
- **Unwanted wakes** are the real cost. Each one is a full interactive
  wake (Wi-Fi, ~100 mA for the idle timeout, ~1 mAh).
  - A device carried in a bag would wake on every step. So each motion
    wake without a key press counts.
  - After `config::kMotionWakeMaxStreak` (4) in a row the detector stays
    off. Keys and timer still wake.
  - A key press (or key wake) re-arms it. Timer wakes do not, so a bag
    costs at most 4 wakes.
  - Side effect: glancing at the device 4 times without pressing a key
    also disarms it until the next key press.

### Why no polling alternative

The interrupt exists, so periodic RTC wakes to poll the sensor (MCU and
I2C every few seconds, mA for ms each time) are not needed.

## Power log

Battery drain in the field is hard to see with a cable attached (the cable
changes what is measured). The firmware therefore logs every wake to the
QSPI flash (`flash_map::kPowerLog`, 0x380000–0x3EFFFF, 448 KB between the
OTA staging region and the settings store; src/platform/power_log.h):

- **wake** record right after the first fuel-gauge sample of a wake: wake
  cause, epoch, battery %, mV, RemainingCapacity (mAh), AverageCurrent and
  StandbyCurrent (mA), motion streak, wake / motion / watchdog counters.
- **sleep** record right before `IPower::sleep()`: awake time, last Wi-Fi
  join (ms, path, attempts, result), poll outcome, a fresh fuel-gauge
  reading, planned sleep (s), reason of the planned wake, motion wake armed.

On mains the device does not sleep, so nothing is logged then.

Records are 64-byte slots with a sequence number and a CRC-32, written
with one page program; a 4 KB sector is erased right before its first slot
(once every 64 records, <= 400 ms). The ring holds 7168 records (about
12 days at a 5-minute poll interval); the oldest sector goes first. A torn
or corrupt record is skipped, a failed write never stops the wake (after 4
failures the log leaves the flash alone until the next boot; the Info page
shows "Fehler (n)"). Each wake reads ~176 slots (first slot of every sector
plus the newest sector) to find its place.

**Cost of the log itself** (estimate, not measured): SFUD init plus ~176
slot reads (11 KB of quad reads) and two 64-byte page programs per wake —
a few ms of extra awake time at ~20–30 mA, i.e. well below 0.01 mAh per
wake — plus one sector erase (typically 45 ms, at most 400 ms) every 32
wakes. Compare `awake_ms` of builds with and without the log if in doubt.

The Info page shows the record count, the time of the oldest record and
the drain of the last sleep (mAh/h from the sleep record to the following
wake record; the gauge counts whole mAh, so a single 5-minute sleep is
coarse — use the analyser for averages).

### Reading it out

1. Attach USB, open a terminal (DTR set), e.g.
   `pio device monitor -b 115200 | tee powerlog.txt`.
2. Wake the device with a key (the commands are read while it is awake).
3. Type `powerlog` + Enter. It prints `# powerlog: N records`, a CSV header
   (`seq,type,epoch,cause,...`), one row per record oldest first and
   `# powerlog end: N rows` (a few records per loop pass; ~7000 records take
   a few seconds, well inside the idle timeout).
4. `python3 tools/powerlog_analyze.py powerlog.txt` prints wakes per cause
   per hour, average awake time, mAh per sleep hour (sleep → next wake
   RemainingCapacity) and mAh per awake minute. Other log lines in the
   capture are ignored; with several dumps the last one counts.

`powerlog clear` erases the log (all 112 sectors, a few seconds).

## Expected currents (estimates — measure them!)

| State | Expected | Basis |
|---|---|---|
| Awake, display on, Wi-Fi connected | ~100–130 mA | factory firmware 120 mA, screen on 100 mA ([forum](https://forum.seeedstudio.com/t/power-consumption-low-power/251932)) **[V]** |
| Wi-Fi TX bursts | up to ~280 mA | Seeed staff, same thread **[V]** |
| Background poll (display off, Wi-Fi up) | ~70–80 mA for ~5–10 s | RTL8720 idle ~70 mA **[V]**; duration **[I]** |
| STANDBY, radio in reset, backlight off, panel asleep | **unknown**: a few mA hoped, tens of mA possible | only published figure is 37 mA at USB, from a sketch that did not reset the radio or disable USB **[V]**; nobody has published a sub-mA Wio figure **[V]** |
| Battery Chassis own standby | <200 µA (650 mAh chassis) | [Core Electronics](https://core-electronics.com.au/wio-terminal-chassis-battery-650mah.html) **[V]** |
| ILI9341 after SLPIN | ~0.1 mA (vs ~6 mA awake) | [done.land](https://done.land/components/humaninterface/display/tft/ili9341/) **[V]** |

Rough battery budget for 650 mAh, polling every 15 min, ~10 s awake per poll
at 80 mA (≈ 0.9 mAh/h) **[I]**:

| Sleep current | Battery life |
|---|---|
| 5 mA | ~4.5 days |
| 1 mA | ~2.5 weeks |
| 30 mA | < 1 day — then a longer poll interval is the only lever |

## What to verify on the device

Do these in order on the first hardware test (the former Wio checklist
`testing-on-device.md` was removed).

1. **Boot and logs**
   - Flash, open the serial monitor (115200).
   - Expect a `Bambuddy Pocket … wake=PowerOn` line (printed once the
     terminal has reconnected after the reset) and `[data]` lines; the
     first `[conn]` steps may be lost while the port reopens.
   - Without `include/secrets.h` the Wi-Fi step fails by design.
2. **Sleep entry** (on battery: with USB plugged in the device is in mains
   mode and never sleeps)
   - After 30 s idle the log shows `[view] display off`, then USB
     disconnects. That is expected: USB is switched off in sleep.
3. **Timer wake**
   - The device should reset and poll after the scheduled time (default
     15 min).
   - Then check the counters on the device page or in the `[dev]` log line
     after the next button wake: `wake=Timer`, `polls` and `timerWakes`
     should go up.
4. **Button wake**
   - KEY_A, KEY_B, KEY_C and the 5-way PRESS must wake the device.
   - The 5-way directions are not wake sources.
   - Check that a held key does not cause a wake loop.
5. **Sleep current** (the key number)
   - Measure in series with the battery, or at USB with a USB meter (USB
     includes the chassis/regulator losses), with the radio in reset and
     USB off.
   - If it is tens of mA, check in this order:
     - the backlight pin (`LCD_BACKLIGHT` low);
     - the panel SLPIN from the real UI, and its SCK/MOSI lines parked low;
     - `RTL8720D_CHIP_PU` really low (the line has no external pull);
     - LIS3DH and external QSPI flash in power-down (not handled yet);
     - leakage through pull-ups on held keys.
     - whether the core really reaches STANDBY. The code selects it via
       `PM->SLEEPCFG` only, like Adafruit SleepyDog's SAMD51 branch (it sets
       `SCB->SCR.SLEEPDEEP` only on other SAMD parts). If the current looks
       like IDLE (CPU clock gated only), try setting SLEEPDEEP as well.
6. **Clock drift**
   - Compare `clockCorrectionSec` on the device page across several wakes
     to measure the ULP oscillator's drift over a 15-minute sleep.
   - If it is large (> 1 min per 15 min), switch the RTC to XOSC1K and
     re-enable `EN1K` in `WioPower::begin` (see the startup.c note above).
7. **Watchdog**
   - Pull the Wi-Fi AP's power during a poll.
   - Expect at most one 16 s hang, then a `Watchdog` wake and recovery.
   - After two watchdog resets in a row, a background wake sleeps one poll
     interval without touching the radio.
8. **Bootloader**
   - Confirm a sleep → wake → reset never lands in the UF2 bootloader.
   - A double reset within 500 ms does that. The design never resets twice
     that fast, but a watchdog firing right after boot could.
9. **Wake by motion** (switch it on in the menu: Bewegung)
   - Set the device down, wait for sleep, then pick it up: it must wake
     (log `wake=Motion`).
   - With it on, the 5-way PRESS does not wake; A/B/C do.
   - Lying on the desk next to a running printer: no wakes for an hour at
     "mittel". If there are, try "niedrig" and report.
   - Carry it around for a few minutes: at most 4 motion wakes, then
     only keys/timer until a key is pressed.
   - Compare the sleep current with the feature on and off (expect no
     visible difference).
   - Switch it off again: the next sleep must power the sensor down.
10. **Mains mode**: as in the former Wio checklist (removed).
11. **Battery chassis**
   - With the chassis switched off or removed, the device page shows
     `Strom: Netzbetrieb · kein Akku` (USB only means mains mode).
   - With it on and no cable, it shows `Akku · %` and V.
   - The fuel gauge is on `Wire` (SERCOM3), not on `Wire1` as the design
     draft assumed: the SparkFun library hard-codes `Wire`, and Seeed's
     example uses it unchanged **[V]**.

## Known gaps

- The external QSPI flash is not explicitly put into power-down (it holds
  the settings and the power log, which is written on every wake, see
  above). It powers up in a low-power state after reset
  **[I]**. Verify with the current measurement.
- The LIS3DH powers up in power-down **[V]** and is only started by wake by
  motion. It is powered down again at the first sleep after the setting is
  switched off.
- Wake by motion is not verified on the device. Unknowns: the I2C address,
  the thresholds and the desk-vibration behaviour, see the checklist.
- The panel SLPIN is sent by `UiView::setDisplayOn(false)` through
  `TftDisplay::sleep()`. The panel is only initialised when the display is
  switched on, so a background wake does not touch it (it is still asleep
  from the previous sleep; an MCU reset does not reset the panel). After a
  watchdog reset the panel may have been left awake: `setup()` then pulses
  its hardware reset (`TftDisplay::forcePanelSleep()`), which leaves the
  ILI9341 in Sleep In. Before every sleep the panel's SCK/MOSI lines are
  driven low so they do not float through STANDBY.
- The fast reconnect is not yet measured on the device, and the
  behaviour of the RTL8720's partial-scan setting after a failed fast join
  is unverified (see the fallback check under
  [Wi-Fi join](#wi-fi-join-fast-reconnect)).
