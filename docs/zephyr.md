# Zephyr firmware

Zephyr is the product: the firmware runs on the CrowPanel Advance 7"
(HW V1.5); the 5" builds in CI. It started as an evaluation spike in
December 2026, whose feasibility report is kept at the end as a record.

This document covers four things:

- how to build the Zephyr port;
- how it is laid out (an upstream-ready out-of-tree module plus an
  application layer);
- what works today;
- the feasibility report of the evaluation ([Feasibility](#feasibility)).

Targets: Elecrow **CrowPanel Advance 7"** (DIS02170A, HW V1.5) and
**5"** (DIS02050A, HW V1.3), both ESP32-S3-WROOM-1-N16R8 (16 MB flash,
8 MB octal PSRAM, 800x480 RGB565 IPS panel, GT911 touch).

## Layout

```
zephyr/                        out-of-tree Zephyr module (Apache-2.0),
  module.yml                   laid out like the zephyr tree: upstreaming
  west.yml                     = moving directories
  boards/elecrow/...           CrowPanel Advance board(s)
  drivers/display/             ESP32-S3 LCD_CAM RGB driver (backport, see below)
  drivers/mfd|led|gpio/        STC8 helper MCU (backlight, buzzer, touch reset)
  drivers/buzzer/              speaker on an I2S amplifier (buzzer API)
  drivers/fuel_gauge/          MAX17043/MAX17044 fuel gauge (+ emulator)
  dts/bindings/...             bindings + vendor prefix "elecrow"
  samples/, tests/drivers/...
  app/                         the application (AGPL-3.0), NOT part of the module
    boards/pocket/             battery variants of the boards (MAX17048), not for upstream
    src/main.cpp               Zephyr entry point
    src/zephyr_*.cpp           platform layer on standard Zephyr APIs
    tests/platform/            ztest suites (native_sim)
```

The application builds the shared code of the repository **in place**, with
no copies. Its `CMakeLists.txt` globs these directories:

- `src/core`, `src/net`, `src/app` and `src/ui`;
- `src/platform` (portable helpers and interfaces);
- `src/third_party/tjpgd`.

It also uses ArduinoJson, which is header-only and runs without Arduino.

**No shared file had to change**: the Zephyr track needed no seam in
`src/`. The interfaces in `src/platform/platform.h`, `src/platform/touch.h`,
`src/ui/panel.h` and `src/net/bambuddy_http_client.h` were already clean.

### Platform layer → Zephyr APIs

The app has no pin or register code. Each device is found through a
devicetree chosen node or alias. If the node is missing, the feature is
switched off.

| Interface (shared code) | Zephyr implementation | Devicetree |
|---|---|---|
| `ui::Panel` | display API (`display_write`, blanking) | chosen `zephyr,display` |
| backlight | LED API (`led_set_brightness_dt`) | alias `backlight` |
| `ITouch` | input subsystem (`INPUT_CALLBACK_DEFINE`) | any pointer device (GT911) |
| `IBuzzer` | buzzer API + shared `ToneSequencer` | alias `buzzer0` (buzzer), `speaker0` (speaker) |
| `IBattery` | fuel_gauge API | alias `fuel-gauge0` |
| `IClock` | uptime + RTC API | alias `rtc` |
| `IPower` | hwinfo reset cause, watchdog API | alias `watchdog0` |
| `IStateStore` | retained_mem API (RAM fallback) | chosen `zephyr,state-store` |
| `INorFlash` (settings, power log) | flash_map API | partitions `settings_partition`, `power_log_partition` |
| `IWifi` | net_mgmt Wi-Fi API, DHCPv4 | Wi-Fi station interface |
| `ITimeSync` | SNTP client (`sntp_simple`) | — |
| `ITcpConnection` | BSD sockets (`zsock_*`), one deadline per exchange | — |

LVGL comes from Zephyr's module. It is configured through Kconfig in
`zephyr/app/prj.conf`, which mirrors `include/lv_conf.h`.
`CONFIG_LV_Z_AUTO_INIT` is off: `LvglView` creates the display and the
pointer device itself and flushes to `ui::Panel`.

## Setup

These are the commands used for this evaluation on Debian 13 (x86-64).
Disk use:

- the workspace is about 2.2 GB, plus a 0.9 GB Python virtual environment;
- the Xtensa ESP32-S3 and ESP32 toolchains are about 390 MB on top of the
  SDK host tools.

```sh
# Zephyr SDK 1.0.1 (minimal) with only the Xtensa ESP32-S3 toolchain
cd ~
wget https://github.com/zephyrproject-rtos/sdk-ng/releases/download/v1.0.1/zephyr-sdk-1.0.1_linux-x86_64_minimal.tar.xz
tar xf zephyr-sdk-1.0.1_linux-x86_64_minimal.tar.xz
zephyr-sdk-1.0.1/setup.sh -t xtensa-espressif_esp32s3_zephyr-elf -h -c

# West workspace from this repository's manifest ("T2": the repository is
# the manifest repository; zephyr/west.yml pins Zephyr v4.5.1 and only the
# modules the build needs, plus ArduinoJson 7.4.3)
mkdir ~/zephyrproject && cd ~/zephyrproject
python3 -m venv .venv && . .venv/bin/activate && pip install west
git clone https://github.com/peterus/bambuddy-display
west init -l bambuddy-display --mf zephyr/west.yml
west update
west packages pip --install
west blobs fetch hal_espressif        # Wi-Fi / PHY binary blobs
```

The evaluation workspace on the development machine was set up
differently:

- `west init -m https://github.com/zephyrproject-rtos/zephyr --mr v4.5.1`
  with `manifest.project-filter` set to the same modules, plus ArduinoJson
  cloned to `modules/lib/ArduinoJson`;
- the build was pointed at a different checkout of this repository. The
  app finds the module through `ZEPHYR_EXTRA_MODULES`, which it adds
  itself; modules are de-duplicated by name.

## Build and run

```sh
cd ~/zephyrproject && . .venv/bin/activate
APP=bambuddy-display/zephyr/app

# Device (configured on the device: "Device configuration" below)
west build -p -b crowpanel_advance_7/esp32s3/procpu $APP -d build-7
west build -p -b crowpanel_advance_5/esp32s3/procpu $APP -d build-5
west build -p -b crowpanel_advance_5/esp32s3/procpu/battery $APP -d build-5b   # + MAX17048
#   with a MAX17043 module instead: append -- -DEXTRA_DTC_OVERLAY_FILE=max17043.overlay
west flash -d build-7          # board on USB (UART0 via the CH340K)

# native_sim: demo story in an 800x480 SDL window
west build -p -b native_sim/native/64 $APP -d build-sim && build-sim/zephyr/zephyr.exe

# native_sim without a window (what CI runs)
west build -p -b native_sim/native/64 $APP -d build-sim -- \
  -DEXTRA_CONF_FILE=headless.conf -DEXTRA_DTC_OVERLAY_FILE=headless.overlay

# Tests: platform layer + shell (ztest), demo and config runs (console harness)
west twister -T $APP -p native_sim/native/64
# Driver build_all tests and board samples (build only)
west twister --build-only -T bambuddy-display/zephyr/tests -T bambuddy-display/zephyr/samples
```

CI (`.github/workflows/zephyr.yml`) runs exactly these steps. It uses
`zephyrproject-rtos/action-zephyr-setup`, which caches the SDK and ccache.

### The full app on the CrowPanel Advance 7"

The firmware needs no secrets at build time: Wi-Fi, server and API key are
set on the device (see "Device configuration" below). Until they are, the
device boots into the setup wizard and nothing is joined. Only DHCP is
supported (no static IP).

```sh
west build -p -b crowpanel_advance_7/esp32s3/procpu bambuddy-display/zephyr/app -d build-7
west flash -d build-7
```

The serial console (UART0, 115200 Bd) logs:

- the boot line: `Bambuddy Pocket <version> (Zephyr) wake=PowerOn`, then the
  config: `config: stored ssid=<ssid> url=<url> key=bb_...1234 ntp=… tz=…`
  (`defaults (not configured: …)` / `seeded` instead of `stored`; the key
  masked, the password never shown);
- `LVGL renders into the display's frame buffers`;
- the Wi-Fi join: `Wi-Fi connect result 0 …`, `Wi-Fi up, IPv4 a.b.c.d after N ms`
  and `Wi-Fi AP xx:xx:xx:dd:ee:ff channel C rssi R dBm` (only the end of
  the BSSID, not enough to look the AP up in a location database). The driver scans all
  channels and joins the strongest access point of the network
  (`CONFIG_ESP32_WIFI_STA_SCAN_ALL`). With
  the default fast scan, it took the first AP of a mesh at -84 dBm;
- SNTP: an unanswered request is retried once after 0.3 s, then
  `CONFIG_POCKET_NTP_FALLBACK_SERVER` is asked (time.cloudflare.com by
  default; set it to "" to ask only `time.ntp_server`). The queries stay
  within `config::kNtpTimeoutMs`, at most a third of it per try (rounded
  down to the end of a query of Zephyr's SNTP backoff: 3 s gives 0.7 s per
  try); DNS lookups come on top. Right after the DHCP lease, the first request
  timed out on the CrowPanel (`SNTP pool.ntp.org failed (-116)`);
- one line per screen update (`src/app/log_view.cpp`):
  - `[conn] wifi=…(<SSID> …) server=… key=… data=…`, with the SSID masked
    (first character only); `NOT CONFIGURED` inside the brackets while the
    device config is incomplete;
  - `[data] updated hh:mm … printers=N queue=N`, plus a line per printer
    with its progress (`RUNNING 35% eta …`; the log view formats it with
    `%f`, so the app enables picolibc's float printf. `src/main.cpp`
    refuses to build without it, because native_sim's host libc would not
    show the bug);
  - `[dev] pwr=mains bat=none/0% …` on a board without a fuel gauge (the
    first reading of a cold boot without a gauge decides mains at once). The `battery`
    variant shows `pwr=batt` with the gauge's values;
- `deep sleep <s>s, wake on timer or touch` right before a deep sleep, and
  `wake=timer` / `wake=button` in the boot line after it (battery variant).

The log buffer is 4 KB (`CONFIG_LOG_BUFFER_SIZE`). With the 1 KB default,
the boot burst dropped messages (`--- N messages dropped ---`).

Neither the API key nor the Wi-Fi password is ever logged.

## Device configuration

Everything that ties the device to a network and a server is a runtime
**device config** (`src/core/device_config.h`), stored in flash and set on
the device. The user-facing settings (intervals, alerts, display; the
"Einstellungen" pages) stay separate (`src/core/settings.h`).

| Key | Value | Default |
|---|---|---|
| `wifi.ssid` | network name, up to 32 bytes (2.4 GHz) | — |
| `wifi.password` | 8..63 characters or 64 hex digits; empty = open network (**secret**) | — |
| `bambuddy.url` | `http://host[:port][/prefix]`, plain HTTP, up to 127 characters | — |
| `bambuddy.api_key` | Bambuddy API key, up to 128 printable characters (**secret**) | — |
| `time.ntp_server` | host name or IPv4; empty = only `CONFIG_POCKET_NTP_FALLBACK_SERVER` | `pool.ntp.org` |
| `time.zone` | IANA name, sent to Bambuddy ("Heute" page) | `Europe/Vienna` |
| `time.utc_offset` | standard-time offset in minutes, -720..840, steps of 15 | `60` |
| `time.eu_dst` | EU daylight saving rules `on`/`off` | `on` |

Setting `time.zone` to a built-in European zone (or `UTC`) also sets
`time.utc_offset` and `time.eu_dst`; for other zones set those two as well
(only the EU DST rule is implemented). The time zone is part of the device
config, not of the settings: it is a string plus a rule, set once per
installation like the network, while settings are small values from option
lists.

### On the device: setup wizard and settings pages

A device whose config is incomplete (no SSID, server URL or API key)
boots into the **setup wizard** (`src/ui/gui_setup.cpp`) instead of the
main screen; a complete config skips it. Four steps, with "Zurück" /
"Weiter" ("Weiter" waits for the step's value):

1. **WLAN** — the networks in range (the scan runs on the app thread, as
   `pocket wifi scan`), strongest first, with signal strength and a lock
   for secured ones; "Anderes Netzwerk …" takes a name by hand (hidden
   networks). Picking a secured network asks for its password; network
   and password are stored together (all or nothing). WPA-Enterprise
   networks are listed but cannot be picked.
2. **Bambuddy-Server** — the URL (`http://` prefilled).
3. **API-Schlüssel** — shown masked (`bb_...1234`) once set.
4. **Verbindung testen** — starts by itself: ✔ / ✖ for "WLAN verbunden",
   "Server erreichbar" and "API-Schlüssel akzeptiert", with the reason of a
   failure. "Fertig" opens the app; after a failure "Ändern" goes back to
   the failing step, "Erneut testen" repeats, "Später" opens the app anyway
   (the server may just be down).

The same values can be changed later under **Einstellungen**:

- **Netzwerk**: WLAN ("WLAN wählen": the scan list), Passwort, Verbindung
  testen; ZEIT: Zeitzone (the built-in zones, or "Andere …": any IANA name
  with its standard-time offset in 15-minute steps and the EU DST switch),
  Zeitserver (NTP).
- **Bambuddy**: Server-Adresse, API-Schlüssel, Verbindung testen, and the
  poll interval ("Abfrage", also under Aktualisierung).

Every value is edited with the on-screen keyboard (`src/ui/keyboard.h`):
a German QWERTZ layout with ä ö ü ß (and capitals), digits on top, a
symbols layer with every printable ASCII character that is no letter or
digit (`` ! " # $ % & ' ( ) * + , - . / : ; < = > ? @ [ \ ] ^ _ ` { | } ~ ``),
shift for one letter or locked (the key shows a lock), backspace, OK and
Abbrechen. The text field stays above the keyboard. Lengths are counted in
UTF-8 bytes like the config fields (an umlaut takes two). The value is
validated by the `ConfigService` on OK; a rejected one keeps the keyboard
open with the German reason ("Mindestens 8 Zeichen", "Keine gültige
Adresse – …"). Password and API key are hidden while typed (the eye shows
them); their entries always start empty — a stored secret is never shown
on the screen again (Abbrechen keeps it).

A stored change is applied by the app without a reboot, as from the shell
(below); "Verbindung testen" asks the app for a refresh that first applies
a change made in the same loop pass (`App::handleAction()`), so it always
tests the new values. While the wizard or one of these pages is up, the
connection steps are shown on its test card instead of the connection
screen. The GUI reaches the config only through `ui::ConfigPort`
(`src/ui/config_port.h`, implemented by `ServiceConfigPort` over the
`ConfigService`), on the app thread.

### Setup via phone ("Am Handy eingeben")

Typing a long `bb_…` API key on the touch keyboard is tedious, so the
wizard's steps **Bambuddy-Server** and **API-Schlüssel** and the pages
**Bambuddy** and **Netzwerk** have a button **Am Handy eingeben**. It opens
a dialog and asks the app (`ViewAction::PhoneSetup`) to join the configured
Wi-Fi if needed — during the wizard the config is still incomplete, so no
poll cycle has joined it yet — and to start a tiny HTTP server
(`src/app/phone_setup.h`). The dialog then shows `http://<device-ip>/` as
text and as a QR code (LVGL's `lv_qrcode`), a random six-digit PIN and the
time left. On the phone (same Wi-Fi) the page asks for the PIN, the
Bambuddy URL, the API key and, folded away, a new Wi-Fi network; empty
fields stay unchanged. The values are validated and stored through the
`ConfigService` (all or nothing, like the shell); the dialog closes and the
screen's connection test runs. Its outcome is shown on the display and
returned to the phone (in the wizard, if a value is still missing, the
wizard goes on to that step instead). A new Wi-Fi network is checked and
answered first and stored 1.5 s later (once stored, the device leaves the
network the phone is on); the display shows the test.
Without Wi-Fi (no network set, or the join failed) the dialog explains
that the WLAN step comes first; there is no access-point mode.

**Why a minimal socket server, not `CONFIG_HTTP_SERVER`:** Zephyr's HTTP
server runs its own thread (a stack in the scarce internal RAM, ~95 % used
on the 7"), needs iterable resource sections, HTTP/2 framing code and more
socket descriptors, and is meant to run all the time. The feature needs one
page and one POST for a few minutes. The server here is polled from the
app's loop (no thread, no stack), keeps one connection at a time, and its
3.5 KB request buffer and the server object live in PSRAM; while the
connection test runs, only the held answer's socket stays open
(`CONFIG_NET_MAX_CONN=6` leaves room next to DHCP, DNS, SNTP and the
Bambuddy client); the request parser and form decoder
(`src/net/http_server.h`) are plain functions on buffers, unit tested on
the host (`test/test_phone_setup`). Cost on the 7" (Zephyr v4.5.1): internal
RAM +112 B, PSRAM +4 KB, image +7.3 KB (QR code generator included).

Security — the server is reachable from the whole LAN while it runs, so:

- it runs only while the dialog is up: closing it, leaving the page,
  sleep, 5 minutes, or the answer to a stored submission stop it;
- the PIN comes from the hardware RNG (`sys_csrand_get()`, uniform over
  000000–999999), is compared in constant time and is single-use (a stored
  submission consumes it). 5 wrong PINs: a new PIN on the display and no
  attempt for 30 s; after 3 such lockouts the server stops — at most 15
  guesses of 10^6 per session. The limit is global, not per client: anyone
  on the LAN can end a session with 15 bad requests (a nuisance only; the
  user restarts it, and such a host could disturb the Wi-Fi anyway). A
  correct PIN with invalid values keeps the PIN (the reason goes back to
  the phone);
- changes only by POST, with `Content-Type:
  application/x-www-form-urlencoded` and the header `X-Pocket-Setup: 1`:
  a page of another origin cannot send that header without a CORS
  preflight, and the server never sends CORS headers;
- the `Host` header must be the device's IP (`:80` allowed): a
  DNS-rebinding page under another name gets 421;
- nothing stored is ever sent: the page is static, no field is prefilled,
  no request returns a value; responses carry `Cache-Control: no-store`, a
  Content-Security-Policy that allows only the page's own script (by its
  SHA-256, checked by a host test) and requests to the device,
  `X-Frame-Options: DENY`;
- head ≤ 2 KB, 40 header lines, body ≤ 1 KB, one connection at a time
  (backlog 2), 5 s to send a request, 1.5 s for a connection that sends
  nothing (a browser's pre-connect must not block the real request); the buffer is wiped after each request, and the log
  names keys, never values or the PIN.

**Trade-off: plain HTTP.** The key and the Wi-Fi password cross the LAN
unencrypted between phone and device (TLS would need a certificate the
phone cannot verify for a bare IP, and a lot of RAM). Anyone who can sniff
the home Wi-Fi at that moment can read them — the same exposure as the
device's own HTTP polls, which send the API key to Bambuddy in every
request. Use it on a network you trust, with a read-only key (see "Threat
model").

### Serial shell (`CONFIG_POCKET_SHELL`)

The USB serial console (UART0, 115200 Bd) has a shell (prompt `pocket> `):

```text
pocket config list                  all keys, secrets masked, and the status
pocket config get <key>             one value (secrets masked)
pocket config set <key> <value>     set a value (quotes for spaces: "My Wifi")
pocket config set <key>             hidden entry: type the value, Enter (Ctrl-C cancels)
pocket config reset                 clear Wi-Fi, server and key; NTP and zone to defaults
pocket wifi scan                    networks in range: RSSI, channel, security, SSID
```

`set` validates the value (errors are explained with the key's help),
never echoes a secret back and reports when the app has saved and applied
it (`saved and applied`). Use the hidden entry for the password and the
API key: a value typed on the command line stays visible in the
terminal's scrollback. The keys complete with Tab.

The shell coexists with the logs: `printk()` (the serial log view) and the
log subsystem keep writing straight to the UART, so a log line may appear
in the middle of a command being typed; the command is not affected. The
shell is lean: `CONFIG_SHELL_MINIMAL`, no history, no other subsystems'
commands, a 256-byte command buffer (an inline 128-character API key
fits), the interrupt-driven UART with a 256-byte receive ring and a 2 KB
thread stack (the config edits keep their 500-byte candidate in the
`ConfigService`, not on that stack). An empty hidden entry (just Enter)
changes nothing; to clear a value, `set <key> ""`. It is on by
default for every device build (`depends on !POCKET_DEMO`).

Internal RAM (`dram0_0_seg`, 399108 B) cost, measured against main
(aa54275):

| Build | Before | After | Change |
|---|---|---|---|
| `crowpanel_advance_7/esp32s3/procpu` | 374488 B (93.83 %) | 379192 B (95.01 %) | +4704 B |
| `crowpanel_advance_5/esp32s3/procpu/battery` | 379248 B (95.02 %) | 383984 B (96.21 %) | +4736 B |

Of that, the shell thread stack is 2048 B, its context ~900 B and the UART
RX ring 256 B (the shell thread has the lowest priority: pasted input must
wait there while the app is busy); the
`ConfigService` (~1.6 KB) lives in PSRAM (`.ext_ram.bss`), and the shell's
own log backend is off (saves ~600 B).

### Applying a change

The shell runs on its own thread and only touches the `ConfigService`
(`src/app/config_service.h`) under a mutex. The app thread picks a change
up in `App::loop()`, saves it to flash and applies it without a reboot:

- new Wi-Fi credentials: the link is dropped and the new network joined
  (the cached channel is forgotten);
- new server URL: the old server's data, alerts and history are dropped
  (the data source id is the CRC of the URL, as across reboots); a new API
  key alone keeps them;
- new NTP server or time zone: synced / "Heute" refetched;
- then one refresh at once, showing the connection steps if the display is
  on.

While the app is busy (a Wi-Fi join, an HTTP request) or the device sleeps,
`set` answers `accepted` and the change applies on the next loop pass. In
deep sleep (battery variant) the console is off; wake the device first.
Nothing outside the app thread ever touches the Wi-Fi driver, the HTTP
client or LVGL. `pocket wifi scan` works the same way: the scan runs on
the app thread (`IWifi::scan()`, up to `config::kWifiScanTimeoutMs`), the
result is deduplicated per SSID (strongest access point), sorted by RSSI and
SSIDs are printed with control characters replaced.

An empty or incomplete config (no SSID, URL or key) is not an error: no
join is attempted (`WifiResult::NotConfigured`), no server alert is raised
and the device sleeps its normal interval on battery, so it neither crashes
nor burns the battery retrying. The connection screen shows "Nicht
eingerichtet (WLAN, Server, API-Schlüssel)" when the wizard is left with
"Später" and the config is still incomplete.

### Storage, versions, seeding

The config is one record of the power-loss-safe `FlashLog`
(`src/platform/flash_log.h`) in the settings partition, sectors 4 and 5
(the settings use sectors 0-1, the learned values 2-3; the device partition
has 16 sectors of 4 KB, native_sim's 8), in 1 KB slots: a save never
touches the slot of the current record, so a power loss during a save
leaves the old config. On load every field is validated again
(`sanitizeConfig()`); a field that fails falls back to its default.

The record has a version (`kDeviceConfigVersion`, now 1). A layout change
bumps it and adds a migration in `ConfigService::begin()`: load the old
record with its own version and size and copy its fields over the new
defaults, as `App::begin()` does for the settings. The 1 KB slot leaves
room for new fields (the slot size itself must not change, or old records
become unreadable). A record of a newer firmware (after a downgrade) is
left alone and the device starts unconfigured.

`include/secrets.h` is optional. If it exists at build time, its values
(`POCKET_WIFI_SSID`, `POCKET_WIFI_PASSWORD`, `POCKET_BAMBUDDY_URL`,
`POCKET_BAMBUDDY_API_KEY`, optional `POCKET_NTP_SERVER`,
`POCKET_TIME_ZONE`) seed the store on the first boot when it holds no
readable record and the seed is complete. A stored config is never
overwritten; `pocket config reset` stores an empty config (so a developer
build does not bring the old values back on the next boot).

### Threat model

The config, the Wi-Fi password and the API key included, is stored **in
plain text** in the ESP32-S3's external SPI flash. Anyone with physical
access can read it: over the USB serial port (esptool `read_flash` needs
no authentication on this board, there is no secure boot or flash
encryption), or by desoldering the flash chip. Masking in the shell and the
log only protects against shoulder surfing, screenshots and pasted logs;
anyone at the USB port can also simply run `pocket config set` or reflash.
No obfuscation is added: with the firmware public, it would protect
nothing. What it means in practice:

- use a Bambuddy API key with **read-only** permissions (the firmware only
  reads), so a leaked key cannot control printers;
- treat the device like any other device that knows the Wi-Fi password
  (a guest or IoT network is a good idea);
- before giving the device away, run `pocket config reset` — the old
  records stay in flash until their sectors are reused, so for a clean
  wipe erase the settings partition (`west flash --erase` or esptool
  `erase_region`).

ESP32-S3 flash encryption and secure boot would close the readout path; they
are not enabled (they make development and recovery much harder).

### Frame timing log (`CONFIG_POCKET_PERF_LOG`)

For tuning the display path. LVGL's own performance monitor printed nothing
on Zephyr, so the app has its own log (`zephyr/app/src/perf.h`):

```sh
west build -p -b crowpanel_advance_7/esp32s3/procpu $APP -d build-7 \
  -- -DCONFIG_POCKET_PERF_LOG=y
```

Once per second:

```
[perf] fps=F refr=avg/max sync=avg copy=avg render=avg flush=avg vsync=avg ms px=max% cpx=max% loop=max ms idle=I% heap=free/largest
```

- `fps`: frames LVGL drew.
- `refr`: the whole refresh, average and maximum.
- `sync`: layout, plus the copy of the last frame's dirty areas into the
  other buffer in direct mode.
- `copy`: that copy alone (by DMA or CPU, see "Frame buffer sync" below).
- `render`: drawing.
- `flush`: the band write or the present.
- `vsync`: waiting until the next buffer is off screen.
- `px`: the largest frame in % of the screen.
- `cpx`: the largest copy of a frame in % of the screen.
- `loop`: the longest main-loop pass.
- `idle`: CPU idle.

In a second with touch input, a second line on the touch latency:

```
[touch] n=N in>app=avg/max app>frame=avg/max in>frame=avg/max ms
```

- `n`: touch reports that changed the pointer (press, move, release) and
  were drawn (several taken in one loop pass count once, from the oldest;
  one that changed nothing on screen is not counted).
- `in>app`: from the driver's report (input thread) until the main loop
  takes it.
- `app>frame`: from there until the end of the first frame drawn after it
  (the frame presented).
- `in>frame`: the sum.

Not in the figures: the GT911's own scan and the poll period before the
driver reports (up to 5 ms, `CONFIG_INPUT_GT911_PERIOD_MS`), and the panel
picking up the presented frame at its next vsync (up to one panel frame,
~23 ms on the 7").

### Touch latency

The path of a touch, and what keeps it short:

- The GT911 is polled every 5 ms (the app's default for
  `CONFIG_INPUT_GT911_PERIOD_MS`; Zephyr's is 10).
- The input thread (priority -2) stores the report and, if it changed the
  pointer, wakes the main loop: the loop waits for a report or 10 ms
  (`ZephyrTouch::waitEvent()`), not a fixed 10 ms. It sleeps at least 2 ms
  between passes, so lower-priority threads (network, logging) still run
  during a drag.
- `LvglView` hands a changed sample to LVGL in the same pass
  (`lv_indev_read()`) and draws the frame right away; a move at most every
  13 ms, as LVGL's scroll throw sums the last 8 moves over 99 ms. LVGL's own read and
  refresh timers (`LV_DEF_REFR_PERIOD`, 30 ms each) would add up to two
  periods; they still run for long press, scroll throw and animations.
- The frame is shown at the panel's next vsync (direct mode, double
  buffered).

### Scrolling

A scroll step moves every widget of the scrolled container, so LVGL redraws
the container's whole visible area each frame; the time per frame follows
that area and what is drawn in it. Hence:

- **Only the body of a page scrolls.** A head above it stays put: the
  alert banner (Übersicht), the printer chips (Drucker; while they fit one
  row, else they scroll along), the counts (Warteschlange, Heute). Rail and status bar never scroll. Sub pages scroll
  their centred column only, not the empty margins beside it (a drag there
  does not scroll).
- **Bars, not rings, on the overview cards.** An anti-aliased arc costs a
  multiple of a bar per pixel. The printer page keeps its one ring: the
  page's focus, at its top, so it is on screen for the first part of a
  scroll only. While it is, it costs 11 % (Kompakt), 20 % (Normal) and
  36 % (Groß) of a frame (host probe, full redraw of the page).
- A step invalidates the scroll container and nothing beyond it (the probe
  below draws exactly the container's area per step): the scrollbar shows
  only while scrolling (`LV_SCROLLBAR_MODE_ACTIVE`) and no scrolled widget
  has a shadow that reaches outside.

The host probe measures this without hardware: it drags a finger up each
scrolling page in every GUI size and prints the share of the screen drawn
per step, the host time per step and what the page's labels, arcs and bars
cost of it:

```sh
cmake -S test -B build/test && cmake --build build/test -j --target test_gui
POCKET_PROBE=scroll build/test/test_gui | grep SCROLL
```

Screen drawn per scroll step, before → after the changes above:

| Page | Normal | Kompakt (7") | Groß |
|---|---|---|---|
| Übersicht, 4 printers + banner | 75 % → 64 % | fits, no scroll | 70 % → 57 % |
| Drucker, 2 printers | 75 % → 61 % | 80 % → 69 % | 70 % → 54 % |
| Warteschlange | 75 % → 68 % | 80 % → 74 % | 70 % → 61 % |
| Heute | 75 % → 66 % | 80 % → 73 % | 70 % → 60 % |
| Sub page (Anzeige) | 84 % → 71 % | fits, no scroll | 81 % (full width) |

Host time per step (Debug + ASan, relative only): Übersicht −34 % (Normal)
and −37 % (Groß), Drucker −21 % (Normal) and −22 % (Kompakt), Warteschlange
and Heute −5 % to −15 %. Labels are 30–55 % of what remains; their fonts
are already uncompressed 4 bpp bitmaps.

On the device, `[perf]` shows the effect (`CONFIG_POCKET_PERF_LOG`): while a
finger drags a page, `px` is the share of the screen per frame and
`render` the drawing time per frame.

### Main thread stack

The app, the poll, the JSON parser and LVGL's drawing all run on the main
thread (`CONFIG_MAIN_STACK_SIZE=16384`, `zephyr/app/prj.conf`; 8 KB more
would cost 2 % of the internal RAM).

**Large values are never built on the stack.** `x = PollSnapshot{}` first
builds the temporary in the function's frame and then copies it: 3 KB
(`PollSnapshot`), 4 KB (`AlertEventList`), 2.7 KB (`AlertLog`). With them,
`wake()`, `runCycle()`, `pollAll()` and `evaluateAlerts()` each had a 3-4 KB
frame, nested in one poll. From the device config store on (its config
copies added ~1 KB in `main()` and `begin()`, under the poll) that was more
than the 16 KB: the 7" overflowed ~1 s into the first poll, seen as a
"LoadProhibited" in another thread. The rules since:

- reset with `resetValue(x)` (`src/core/model.h`, placement new, no
  temporary), not `x = T{}`;
- a snapshot fetched into a local (to keep the old one on failure) is
  fetched in its own `noinline` function (`App::fetchQueue()`,
  `App::fetchHistory()`), not in a frame that is live under the poll;
- a `DeviceConfig` copy (472 B) likewise (`App::applyStoredConfig()`,
  `logConfig()` in `main.cpp`): `main()`'s and `begin()`'s frames stay
  under everything.

**Worst case from the call graph.** The firmware build with
`-DEXTRA_CFLAGS=-fcallgraph-info=su -DEXTRA_CXXFLAGS=-fcallgraph-info=su`
writes GCC's call graph with every function's frame (`.ci` files);
`tools/check_main_stack.sh <build dir>` (`tools/stack_report.py`) adds the
virtual calls of the app (by method name) and LVGL's and the sockets'
function pointers, and prints the deepest chain from `main()`. CI runs it
on all four CrowPanel builds: at most 8 KB (half the stack: recursion in
the JSON parser is counted once, interrupt frames not at all), no app
function over a 2 KB frame, no unbounded (alloca / VLA) frame on the
paths, and no new unresolved function pointer on them (resolve it with
`--link` in the script). The build must come from the same checkout
as the script (the `.ci` files name the sources by absolute path).

| build | worst case from `main()` |
|---|---|
| 7", before the config store (aa54275) | ~15.9 KB |
| 7", with it (24dffbd): overflow | 16,800 B (`wake()` → `runCycle()` → `pollAll()` → status → JSON parser) |
| now, 7" and 5" battery | 6,016 B (`fetchQueue()` → HTTP → JSON parser → socket send) |

`test/test_stack` runs a whole power-on wake (real HTTP client over the
Bambuddy fixtures, alert engine) on a painted host stack: 10.8 KB on the
host (x86-64, -O0, sanitizers), 48 KB with the temporaries; budget 12 KB
(one 3 KB temporary back fails it).

**On the device** (`zephyr/app/debug-stack.conf`):

```sh
west build -p -b crowpanel_advance_7/esp32s3/procpu $APP -d build-7 \
  -- -DEXTRA_CONF_FILE=debug-stack.conf
```

- `CONFIG_STACK_SENTINEL`: an overflow ends in "ZEPHYR FATAL ERROR 2:
  Stack overflow ... Current thread: main" instead of corrupting the
  memory below the stack (the ESP32-S3 has no MPU for
  `CONFIG_HW_STACK_PROTECTION`);
- `CONFIG_POCKET_STACK_LOG`: `[stack] main used=N of 16384 B` after the
  first wake and then once a minute (the high-water mark of the painted
  stack).

### Tests: host tests and twister

21 Unity suites (one per `test/test_*/`) test the shared code on the host: parsers, the app
state machine, device config, scheduler, alerts, HTTP, OTA logic, the main stack of a wake
and GUI screenshot tests.
They are portable C++, touch no Zephyr API, and build with plain CMake
(`test/CMakeLists.txt`, ASan + UBSan); porting them to ztest would only
add a west workspace to every test run:

```sh
cmake -S test -B build/test && cmake --build build/test -j
ctest --test-dir build/test --output-on-failure
```

The host tests use LVGL 9.2.2 (`include/lv_conf.h`), the firmware Zephyr's
LVGL module (9.6, configured in `zephyr/app/prj.conf`); the shared GUI
compiles on both. Aligning them on one version is open.

Twister covers only what is new on the Zephyr track, in
`zephyr/app/tests/platform`:

- the flash_map NOR flash together with the shared `FlashLog`;
- the state store bounds and record round trip;
- the wall clock;
- the touch latch fed through the input subsystem;
- the TCP connect / read / deadline / refused cases against a loopback
  server (native_sim offloaded sockets).

`zephyr/app/tests/shell` runs the `pocket` shell commands through the
shell's dummy backend (masking, no echo, the hidden entry, validation
errors, a busy app, the scan listing with a crafted SSID).

There are also console-harness runs of the whole app with the dummy
display: the demo, and the real firmware path (`pocket.app.config`,
`CONFIG_POCKET_DEMO=n`) booting with an empty config into the
not-configured state.

## What works (compile- and sim-tested)

| | native_sim | CrowPanel 7"/5" (build) |
|---|---|---|
| Shared app, GUI, demo story | runs (SDL or dummy display) | builds |
| Platform ztests (10 cases) | pass | — |
| RGB panel driver | — | builds (backport) |
| GT911, PCF8563 (BM8563) | — | upstream drivers in board DT |
| MAX17048 fuel gauge (`maxim,max17048`) | — | upstream driver, project board extension (battery variant) |
| MAX17043/MAX17044 (`max17043.overlay`) | ztests against an I2C emulator | new driver, builds |
| STC8 helper (backlight LED, buzzer, touch reset) | — | new drivers, build |
| Speaker (`i2s-buzzer` on I2S0) | ztests against a fake I2S controller | new driver, build |
| Wi-Fi, DHCP, DNS, SNTP, HTTP GET with X-API-Key | sockets tested on loopback | builds |

### Sizes (Zephyr v4.5.1, SDK 1.0.1, GCC 14.3)

| Build | Flash (image) | IRAM | internal DRAM | PSRAM |
|---|---|---|---|---|
| app, `crowpanel_advance_7` / `_5` | 1,611,364 B | 80,800 B (19 %) | 363,400 of 399,108 B (**91.1 %**) | 4 MiB heap (framebuffers, Wi-Fi/net buffers) |
| `samples/subsys/display/lvgl`, 7" | 596,244 B | 59,192 B | 211,256 B | 4.5 MiB |
| `samples/drivers/display`, 7" | 204,724 B | 55,636 B | 170,176 B | 4 MiB |
| board sample `board_controller` | 204,948 B | 57,076 B | 76,696 B | — |
| `hello_world`, 7" | 136,084 B | 47,504 B | 60,744 B | — |

The image includes the three 800x480 font sets (Kompakt / Normal / Groß,
611 KB together, all `const` in flash: 126 / 203 / 281 KB).

**Internal RAM is the tight resource.** The app's DRAM includes:

- a 110 KB libc heap (LVGL objects, the JSON parser budget, the JPEG
  decoder pool);
- 55 KB Wi-Fi heap;
- 32 KB RGB bounce buffers;
- the 16 KB main stack.

It only fits with `CONFIG_ESP32_WIFI_NET_ALLOC_SPIRAM`; the first attempt
overflowed by 64 KB.

**LVGL direct mode** (`CONFIG_POCKET_PANEL_DIRECT`, default on the CrowPanel
boards) removes the band buffer from the heap and the tearing:

- `ui::Panel::frameBuffers()` / `present()` hand the RGB driver's two PSRAM
  framebuffers (the driver's default of two) to LVGL; the panel probes the
  driver once at start. This is the
  interface drafted in PR #20.
- LVGL renders into the hidden buffer and syncs the areas the last frame
  changed.
- `present()` shows the finished frame with a no-copy `display_write()`.
  It retries a write the driver refused (flip timeout) and puts the
  buffer alternation back in step after a copying write.
- `prepareFrame()` runs on LVGL's `LV_EVENT_REFR_START`. It waits until
  the panel has left the buffer the next frame goes into, and only after a
  present, so idle refreshes cost nothing.
- Images drawn outside LVGL (the camera snapshot, `push()`) go into both
  buffers.
- Only `display_get_framebuffer()` and `display_write()` are used.
- Limitation: the backported RGB driver cannot rotate, so the 180-degree flip
  setting needs `CONFIG_POCKET_PANEL_DIRECT=n` (band path; the app's Kconfig
  then drops the driver to one frame buffer). In direct mode the settings row is
  hidden (`GuiCaps::flip`), and a stored flip is ignored by both the
  picture and the touch, so they stay consistent. Rotation in the driver (`display_set_orientation()`, as in the
  ESP-IDF bring-up's bounce-buffer refill) would lift this.

### Boards and drivers (module, Apache-2.0, upstream layout)

- **`boards/elecrow/crowpanel_advance/`**: one `board.yml` with two
  boards, `crowpanel_advance_5` and `crowpanel_advance_7`. The targets are
  `…/esp32s3/procpu` and `…/esp32s3/appcpu`.
  - This follows the upstream pattern for sibling products (`pjrc/teensy4`).
    They are separate SKUs with different panels, so they are not
    variants; HW revisions remain available as a later axis.
  - Shared dtsi; the pixel clock is 18 MHz on both (21 MHz flickered on the 5" V1.3).
  - 16 MB flash with the upstream AMP partition table (MCUboot slots) and
    8 MB octal PSRAM.
  - Wi-Fi/BT, UART0 console (CH340K), watchdog, TRNG, the BOOT button, and
    I2S0 to the NS4168 amplifier (DOUT 4, BCLK 5, LRCLK 6).
  - Vendor prefix `elecrow` in `dts/bindings/vendor-prefixes.txt`.
- **Display**: `espressif,esp32-lcd-cam-rgb` is a backport of the open
  upstream PR
  [#121066](https://github.com/zephyrproject-rtos/zephyr/pull/121066), by
  kartben; Espressif maintainer approval; tested by a user on a Waveshare
  7" 800x480 panel. It is the same compatible and binding as the PR, so
  the copy is deleted once the PR merges; the CMake file then warns.
  Differences from the PR:
  - v4.5.1's GDMA driver has no cyclic transfers (open PR #121094). The
    backport therefore starts its own descriptor ring with the GDMA LL
    calls.
  - It resets LCD_CAM at init, which fixes the half-line shift after a
    software reboot reported in the PR review.
  - The board uses the optional `refill` DMA channel (GDMA pair 0). Its
    descriptors used to sit on the stack of the panel interrupt and overflowed
    it (an open review item upstream); they are in the driver data now. The
    DMA bypasses the data cache, so the driver writes back each presented
    frame (and the rows written with one frame buffer), and flushes and
    invalidates the destination of a `write` DMA copy. `write` stays off.
  - The pixel clock idle level is fixed low.
- **Touch**: upstream `goodix,gt911` driver, polled. Its reset is a line
  of the STC8 GPIO controller (`reset-gpios`).
- **RTC**: upstream `nxp,pcf8563` driver for the register-compatible
  BM8563 (same precedent as the M5Stack boards).
- **Fuel gauge**: not part of the board. The MAX17043 is not on Elecrow's
  hardware; the project adds it in its own board variant (see below).
  Zephyr has no MAX17043 driver (its `maxim,max17048` driver refuses the
  older chip: VERSION must be 0x001x), so the module has a new one,
  `maxim,max17043` (also `maxim,max17044`, the 2-cell part), in
  `zephyr/drivers/fuel_gauge/max17043/`. The chips have only VCELL (12 bit,
  1.25 mV per step; 2.5 mV on the MAX17044), SOC (1/256 %), MODE, VERSION,
  CONFIG and COMMAND: no CRATE, HIBRT, VALRT, VRESET/ID or STATUS. The
  driver reports `FUEL_GAUGE_VOLTAGE_UV`,
  `FUEL_GAUGE_RELATIVE_STATE_OF_CHARGE_PCT`, the alert threshold
  `FUEL_GAUGE_STATE_OF_CHARGE_ALARM_PCT` (read and write, 1–32 %) and one
  custom property, `FUEL_GAUGE_MAX17043_SOC_FINE` (the raw SOC register,
  `<zephyr/drivers/fuel_gauge/max17043.h>`); everything else is `-ENOTSUP`
  without a bus access. It refuses a MAX17048/9 (VERSION 0x001x) with a
  hint to use `maxim,max17048`. Each property is one register read. Tests:
  `zephyr/tests/drivers/fuel_gauge/max17043` on native_sim against the
  driver's I2C emulator (`CONFIG_EMUL_MAX17043`), as upstream tests the
  MAX17048.
- **STC8 helper MCU** (I2C 0x30, write-only single-byte commands). There
  are three new drivers in the upstream MFD parent/child pattern (as with
  axp192 or m5pm1):
  - `elecrow,crowpanel-advance-stc8` (MFD): probes the MCU and runs the
    vendor recovery at init (command 250, then GT911 INT low for 120 ms).
  - `elecrow,crowpanel-advance-stc8-led` (LED API): backlight 0..100 %
    mapped onto the inverted 0..244 scale; 0 = off (command 245).
  - `elecrow,crowpanel-advance-stc8-gpio` (GPIO controller): three output
    lines (`buzzer`, `speaker-enable`, `touch-reset`). Standard consumers
    work unchanged:
    - the upstream `gpio-buzzer` (buzzer API, alias `buzzer0`);
    - the amplifier enable of the speaker (`i2s-buzzer`, below);
    - the GT911 `reset-gpios`, where a rising edge sends the reset pulse
      command.
- **Speaker** (NS4168 on I2S0): a new driver `i2s-buzzer`
  (`drivers/buzzer/buzzer_i2s.c`, alias `speaker0`) puts the buzzer API on
  a speaker behind any I2S amplifier, see "Speaker" below.
- Tests and samples: build_all tests for each new driver, a board sample
  (`samples/boards/elecrow/crowpanel_advance/board_controller`), and board
  docs (`doc/index.rst`).
- Style checks: clang-format with Zephyr's `.clang-format` is clean, and so
  is checkpatch on the new code. The verbatim backport keeps upstream's
  style.

Hardware facts with their Elecrow sources (pin map, RGB timing, STC8
commands and quirks, GT911 recovery, DIP switch) are collected in
[crowpanel.md](crowpanel.md). The devicetree here matches it.

**First hardware data (7" V1.5, Arduino/ESP-IDF 5.5 bring-up, not this
Zephyr build).** It confirms the parts of the board description that this
build relies on:

- I2C answers at 0x30 (STC8), 0x51 (BM8563 RTC, so the address is
  confirmed) and 0x5D (GT911, id "911", 800x480);
- the STC8 recovery, buzzer and backlight commands ran without I2C errors;
- 8 MB PSRAM;
- scan-out at 43.9 fps with 18 MHz PCLK, the 4/8/8 porches and the falling
  PCLK edge.

It also shows the main risk of an RGB panel on the ESP32-S3: refilling a
20-line bounce buffer from PSRAM took **914–1474 µs against a budget of
911 µs** (20 lines × 820 PCLK at 18 MHz). That is ESP-IDF with octal PSRAM
at 80 MHz.

This Zephyr build makes two choices because of it:

- **PSRAM at 80 MHz.** The board selects `CONFIG_SPIRAM_SPEED_80M`;
  Zephyr's SoC default is 40 MHz, which would halve the refill bandwidth.
- **10-line bounce buffers.** The driver uses them (455 µs per refill
  budget, at the same cost per line).

Bounce size does not change the bandwidth ratio, so the remaining levers,
to be measured on hardware, are:

- a lower PCLK: 16 MHz still gives 39 fps, 14 MHz 34 fps;
- the GDMA refill channel of the driver, now on (see above). By CPU, the
  refill used up almost all of the CPU: the first `[perf]` numbers on the 7"
  were about 750 ms for a full frame. 330 ms of that was LVGL's 768 KB buffer
  sync, which is 2.3 MB/s. The `idle` figure hid this, because interrupt time
  counts towards the thread it interrupts;
- keeping CPU-heavy PSRAM traffic (JPEG decode, LVGL rendering in PSRAM)
  away from the panel's critical window.

The VSYNC resync of the driver repairs a frame that fell behind.

#### Frame buffer sync

In direct mode LVGL draws each frame into the hidden one of the two frame
buffers, which still holds the frame before last. Before drawing, the areas
the last frame changed (and this one does not redraw) are copied over from
the buffer on screen. LVGL does that with the CPU, a PSRAM-to-PSRAM
`memcpy()` through the data cache; after a full-screen change that is the
whole 768 KB.

The app hooks that copy (LVGL 9.6 `lv_display_set_sync_cb()`, no LVGL
change) and hands it to `ZephyrPanel::syncArea()` (`zephyr/app/src/frame_sync.h`):
with `CONFIG_POCKET_PANEL_SYNC_DMA` (default) a GDMA pair of its own
(pair 2; `zephyr,user` `frame-sync-dma` / `frame-sync-channel` in
`zephyr/app/boards/crowpanel_advance.dtsi`) copies the 64-byte-aligned
middle of each row, whole rows merged into 4032-byte blocks, at the lowest
DMA priority (the panel's refills come first). The CPU copies the unaligned
head and tail of each row meanwhile; they lie in other cache lines than the
middle. Cache rules: the GDMA driver writes each source block back and
writes back and drops each destination block before the DMA starts, and
drops the destination blocks again at the end; the thread waits for the end
of the copy before LVGL draws, so nothing reads or writes the copied lines
while the DMA runs. A run has at most 8 blocks: the driver drops the cache
over all blocks of a run at the end of each one.

At start a test copy of a rectangle with unaligned edges in PSRAM must give
the same bytes as the CPU; if it does not, or a copy fails or times out
(100 ms), the CPU copies from then on (logged). `copy` and `cpx` in the
frame timing log show what it costs. The platform tests run the same code
on native_sim with the DMA emulator (`pocket.platform.syncdma`).

Still open (board docs): the STC8 timing and the "send 0 before dimming
from off" quirk (exercised by the former Arduino bring-up, but without a
visual check yet).

### Speaker (alarm sound)

The alarms can sound on the speaker connector instead of the buzzer
(Einstellungen → Alarme → Ton: Summer / Lautsprecher, with Lautstärke and
Testton; the rows only appear on boards with the alias `speaker0`). Quiet
hours and "Töne" off mute both outputs; Testton plays the "done" pattern
once on the chosen output, also in quiet hours.

- **Hardware:** NS4168 class-D amplifier on I2S0 (SDIN 4, BCLK 5, LRCLK 6),
  enabled / muted by the STC8 (commands 248 / 249, line 1 `speaker-enable`
  of its GPIO controller). The DIP switch S1/S0 must be at 00, the factory
  default (docs/crowpanel.md). The output is bridge-tied: never connect a
  speaker terminal to GND.
- **Driver** (`drivers/buzzer/buzzer_i2s.c`, compatible `i2s-buzzer`, any
  I2S amplifier): the buzzer API, so the app drives it like the buzzer
  with the shared `ToneSequencer` patterns. A feeder thread per instance
  synthesizes a sine (phase accumulator, quarter-wave table in flash) at
  16 kHz into a slab of 4 blocks of 128 stereo frames (2 KB internal RAM,
  8 ms each) and `i2s_write()`s them; tones start at phase 0 and fade in
  and out over 8 ms (raised cosine), so they do not click. The volume is a
  dB scale: 100 % is `max-amplitude` (8192 = -12 dBFS on the CrowPanel:
  the NS4168 drives the small speaker bridged from 5 V, near full scale it
  distorts and crackles), every percent below takes `volume-range-db`/100
  dB off (30 dB on the CrowPanel). The default volume is 40 %.
- **No pop at the start:** a stream starts on silence with the amplifier
  still disabled; after `CONFIG_BUZZER_I2S_LEAD_MS` (20 ms) of running
  clocks and zero data (rounded up to whole 8 ms blocks: 24 ms) the
  amplifier is enabled, and the tone follows at least `enable-delay-ms`
  (10 ms on the CrowPanel) later; the silence already queued counts, so in
  practice it is the queue, 32 ms. The first tone of a stream therefore
  plays about 56 ms after the request, a later one about 32 ms after it
  (the queue). The app times the notes, so the first note of a pattern is
  about 24 ms shorter.
- **No pops between beeps:** after a tone the stream keeps playing silence
  for `CONFIG_BUZZER_I2S_HOLD_MS` (300 ms), so the gaps of a pattern
  neither restart the I2S nor send an I2C command. Then the driver mutes
  the amplifier first and drops the stream after it. The amplifier is only
  enabled while the stream runs.
- **Timing:** the feeder thread runs at a cooperative priority
  (`CONFIG_BUZZER_I2S_THREAD_PRIORITY=-1` in `socs/esp32s3_procpu.conf`),
  above the main loop, whose LVGL frames take up to ~100 ms; the queue
  covers 32 ms. After an underrun the driver restarts the stream once
  and logs `Stream underrun, restarting`.
- **Limits:** one tone at a time, as with any buzzer (no mixing, no
  sample playback). Tones above 40 % of the sample rate (6.4 kHz) are
  clamped. The pattern steps are still timed by the main loop, like the
  buzzer's, so a long frame can stretch a step. The first tone after a
  pause starts a few milliseconds late (amplifier enable over I2C).

### Battery variant (project-specific, not for upstream)

The fuel gauge, an Adafruit MAX17048 breakout (#5580, I2C 0x36), is
an add-on between the cell and the board, read over the I2C-OUT connector
of our units. It is not Elecrow hardware, so the upstream-bound board in
`zephyr/boards/elecrow/` does not mention it at all. The project adds it as
a **board extension** (HWMv2 `extend:`, supported since Zephyr 3.7) in
`zephyr/app/boards/pocket/`, outside the module:

```yaml
board:
  extend: crowpanel_advance_5          # same for crowpanel_advance_7
  variants:
    - name: battery
      qualifier: esp32s3/procpu
```

- Targets: `crowpanel_advance_{5,7}/esp32s3/procpu/battery`. The plain
  `crowpanel_advance_{5,7}/esp32s3/procpu` builds have no fuel gauge, and
  the app treats them as mains powered.
- The variant's devicetree includes the base board's `_procpu.dts` and adds
  `fuel_gauge: fuel-gauge@36` (`maxim,max17048`, the upstream driver) on
  `&i2c0` plus the alias `fuel-gauge0` that the app uses. The defconfig
  adds `CONFIG_FUEL_GAUGE`.
- **A MAX17043 module instead** (SparkFun LiPo Fuel Gauge V1.1; same
  address, other registers): build the same target with
  `-DEXTRA_DTC_OVERLAY_FILE=max17043.overlay` (`zephyr/app/max17043.overlay`
  switches the node to our `maxim,max17043` driver; CI builds it for the
  5"). Each driver refuses the other chip at init, so a wrong build shows
  no battery and logs why (`Found a MAX17048/9 …` or the MAX17048 driver's
  version error). We kept one target with an overlay rather than a second
  variant: a variant per gauge would double the battery targets in CI and
  in every build command for the less used part.
- The app's `CMakeLists.txt` appends `zephyr/app` to `BOARD_ROOT`.
- Two wrinkles of extensions in v4.5.1:
  - the base board directory is not on the devicetree include path of an
    extension, so the base dts is included by its relative path in the
    repository;
  - application files are looked up by the exact variant name with no
    fallback. The variant's `socs/` and `boards/` files are therefore
    symlinks to the `esp32s3_procpu` ones.
  - the variant gets its own board Kconfig symbol
    (`BOARD_CROWPANEL_ADVANCE_5_ESP32S3_PROCPU_BATTERY`). Anything in the
    base board keyed on `BOARD_…_ESP32S3_PROCPU` silently skips the variant.
    The base board therefore keys its defaults (octal PSRAM at 80 MHz, PSRAM
    heap, LED) on `SOC_ESP32S3_PROCPU`, and the extension's
    `Kconfig.crowpanel_advance_<n>` selects `SOC_ESP32S3_PROCPU` for the
    variant. CI compares the SoC/PSRAM/display settings of the plain and
    battery builds.

**Why a board variant and not a shield.** A shield is Zephyr's usual model
for add-on hardware on a standard connector, and it would also work
(`--shield max17043_i2c_out` with one overlay). We chose a variant for
three reasons:

- I2C-OUT is not a shield connector with a nexus node, so a shield could
  not be portable anyway: it would hard-code `&i2c0` of this one board.
- The battery units are a different product configuration: the fuel gauge
  decides whether the app runs on mains or battery. A distinct board target
  keeps that out of every build command and CI line, so nobody can forget
  the `--shield` flag.
- An extension lives entirely in the project and never touches the
  upstream board.

If the gauge ever became a sold module, a shield definition would be the
right shape for it.

**Wiring** (Adafruit MAX17048 breakout #5580):

| Adafruit board | Goes to |
|---|---|
| one JST-PH | the LiPo cell |
| the other JST-PH (battery out, in parallel) | the CrowPanel's battery connector (`BAT`), polarity as marked |
| `VIN` | I2C-OUT 3.3 V (see below) |
| `GND` | I2C-OUT GND |
| `SDA` / `SCL` | I2C-OUT SDA / SCL (I2C0) |
| `ALRT` (alert, open drain) | not connected; the app polls |

`VIN`/`GND`/`SCL`/`SDA` come from the HY2.0-4P I2C-OUT cable, soldered to
the breakout's through-holes. Check that the `VDD` jumper on the back is on
`Vin` (the logic/pull-up supply then is the 3.3 V of I2C-OUT, which the
ESP32-S3's non-5 V-tolerant I2C lines need). Cut the LED jumper on the back
to save 1–2 mA, which matters in deep sleep.

*MAX17043 instead* (`max17043.overlay`, SparkFun LiPo Fuel Gauge V1.1): its
JST goes to the LiPo, `+` / `−` (battery out) to the CrowPanel's battery
connector, `VCC` to I2C-OUT 3.3 V (only the I2C pull-ups; the chip runs
from the cell), `GND`, `SDA` / `SCL` as above, `ALT` open.

The cell feeds the CrowPanel through the board, and the CrowPanel's TP4059
charges it the same way, so the gauge sees both directions. The I2C supply must be
3.3 V: the I2C lines of the ESP32-S3 are not 5 V tolerant.

**SparkFun board revision (MAX17043 overlay).** Check it with a meter before you
connect anything. On the **V1.1**: `VCC` is tied to the battery input `+`, and the two
4.7 kΩ (`472`) pull-ups on SDA and SCL go to `VCC`, i.e. to the cell (up
to 4.2 V).

- V1.1 needs a small modification first:
  1. Remove or snip off the two 4.7 kΩ resistors on SDA and SCL. Find them
     by continuity to the SDA and SCL holes; the other two `472`s stay.
  2. Leave `VCC` unconnected. The MAX17043 runs from the cell.
  3. Connect only SDA, SCL and GND to I2C-OUT. The CrowPanel's own 4.7 kΩ
     pull-ups to 3.3 V on that bus serve the gauge too.
- **Never connect an unmodified V1.1**: it would put the cell voltage on the
  3.3 V rail and on SDA/SCL.
- V1.2 and newer separate `VCC` from the battery. Wire them as in the SparkFun note above.
- The default MAX17048 breakout (Adafruit #5580, 3.3 V pull-ups) avoids all of this.

**Charge level and charging.** `ZephyrBattery` reads the state of charge
and the cell voltage through the fuel_gauge API. Neither MAX1704x has
current sense, and neither driver reports a current, so:

- **Charging, MAX17043** (`max17043.overlay`): the chip has no charge rate, so the
  app measures one from the fine state of charge (`FUEL_GAUGE_MAX17043_SOC_FINE`,
  1/256 %; `BatteryInfo::socQ8`). `App::readBattery()` feeds it to a
  `SocTrend` (`core/charge_rate.h`, host-tested) in the persistent state
  with the wall-clock time, so a window may span deep sleeps (the state
  sits in the retained RAM). A window counts once it is at least 2 min
  long, at most 12 h (longer: device off or stale state, restart without a
  rate). Charging starts at +5.0 %/h and ends below +1.0 %/h: higher than
  with CRATE, because the model's charge dips and recovers with the load
  (Wi-Fi). A charging LiPo gains roughly charge current / capacity, about
  10–100 %/h (the TP4059 allows up to 600 mA). Until the first window
  (and without a clock: before the first RTC read or SNTP sync) there is no
  rate, `rateKnown` stays false, and the device counts as on battery. The
  plug-in shows up after one window: within 2 min while awake, otherwise
  at the next wake (the window then spans the sleep); the unplug within
  two windows. The voltage alone would react faster but jumps with every
  load change; the gauge's model already filters it.
- **Charging, MAX17048**: from the gauge's charge rate CRATE (register 0x16,
  0.208 %/h per LSB, positive while charging). The driver uses CRATE only
  internally (for its run-time estimates), so `ZephyrBattery` reads the
  register itself over I2C, only when the `fuel-gauge0` node is a
  `maxim,max17048`. Charging starts at +2.0 %/h and ends below +0.5 %/h
  (`core/charge_rate.h`, host-tested). We chose the gauge's own rate over a
  voltage trend of our own: the gauge already filters the voltage with its
  cell model, and a trend would need samples across sleeps. The TP4059
  charger's CHRG/DONE lines go only to the STC8, so there is no direct
  signal. CRATE lags by minutes after plugging in or out.
- **Mains detection** (`core/power_source.h`) uses only "charging" with
  these gauges (`BatteryInfo::currentKnown` is false). Without that flag, the
  missing current (0 mA) would read as "full battery resting on the
  cable", and the device would never sleep. Known limit: a full cell on
  the charger shows a rate of about 0, so it counts as battery, and the
  device sleeps as on battery.
- **Countdown**: the learner (`core/battery_estimate.h`) normally works on
  the remaining mAh. The MAX1704x report none, so it works on the charge
  in 0.01 % steps instead (`chargeUnits()`). The countdown is a ratio, so
  the unit does not matter. The gauge reports whole percent, so a window
  needs a drop of at least 2 %, or 48 h before a single step counts
  (`estimateConfigFor()`).
- **GUI**: the status bar shows the level icon and the percentage, with a
  bolt while charging and a plug on external power. The colour is amber
  at 20 % and below, red at 10 % and below. Einstellungen → Info has an
  "Akku" card with the charge, voltage, state, charge rate and countdown.
  The `[dev]` log line shows `chg` while charging and the rate as
  `cur=-3.1%/h` instead of a current (`cur=-` while the MAX17043's first
  window is still open). The Info card shows "Laderate" only once a rate
  is known.

### Deep sleep (battery variant)

On battery the app sleeps between polls (`App::goToSleep()`: settings and
state saved, display and backlight off, Wi-Fi disconnected, then
`IPower::sleep()`). `CONFIG_POCKET_DEEP_SLEEP` decides what that sleep
is. It is on by default on boards with the `fuel-gauge0` alias, i.e. the
battery variants. The choice comes from the devicetree, not from the board
name. It selects `CONFIG_POWEROFF`.

- **Deep sleep** (`zephyr/app/src/zephyr_sleep.cpp`):
  `esp_sleep_enable_timer_wakeup()` from the HAL (Zephyr has no portable
  timer wake; this is how Zephyr's `samples/boards/espressif/deep_sleep`
  does it), then `sys_poweroff()`. The chip restarts on wake, and the app
  starts over in `App::begin()`. The state survives in the retained RAM
  (RTC slow memory). The ESP32-S3 has no power-down switch for that memory
  (no `SOC_PM_SUPPORT_RTC_SLOW_MEM_PD`), so it stays powered in deep sleep.
  The wall clock survives in the BM8563 RTC.
- **Touch wake**: the GT911's INT line (GPIO1, an RTC GPIO, pulled down on
  the board) is armed through the GPIO API with `GPIO_INT_WAKEUP`. The
  ESP32 GPIO driver turns that into an ext1 wake on a high level. The
  GT911 signals touches on INT as set in its Module_Switch1 register
  (0x804D, bits 1:0). In the edge modes it only sends short pulses, which
  a level wake may miss. Before the first sleep the app therefore sets the
  controller to **high level** (3): INT stays high while a finger is on the
  panel. It rewrites the configuration block (0x8047, checksum,
  Config_Fresh) only if the mode differs (`src/platform/gt911_config.h`,
  host-tested). Zephyr's GT911 driver rewrites the same block on every boot
  (touch count) and keeps the mode. The driver holds INT low through the
  controller reset, so after a wake the GT911 again comes up at 0x5D.
- **A finger still on the panel** (INT high) would wake the chip at once.
  The sleep therefore waits up to 2 s for the release and otherwise
  sleeps with the timer wake only. So does a controller that does not
  answer. The line `deep sleep <s>s, wake on timer or touch` (or
  `on timer`) is the last output before sleeping.
- **Wake cause**: hwinfo reports `RESET_LOW_POWER_WAKE`, and
  `esp_sleep_get_wakeup_causes()` tells ext1 (touch → `WakeCause::Button`,
  an interactive wake with the display on) from the timer
  (`WakeCause::Timer`, a background poll with the display dark). Any other
  or unknown cause counts as a timer wake. It is printed in the boot line
  (`wake=timer` / `wake=button`).
- **Backlight dark at boot**: every timer wake is a boot, and most never
  light the display. So the battery variant sets the STC8 backlight's
  `default-brightness` to 0. The app switches it on with the first frame.
- **Watchdog**: the TIMG watchdog powers down with the digital domain, and
  the next boot starts it again. The wait for a finger release feeds it.
- **Internal RAM**: `CONFIG_POWEROFF` links the HAL's sleep code, which
  must run from IRAM (about 4.3 KB) plus about 0.4 KB of data. That adds
  about 4.7 KB of internal RAM on the battery builds (DRAM 95.0 %). The
  plain builds do not change.
- **Limits**: the RGB panel's supply cannot be switched (only the backlight
  through the STC8), and its controller-less interface just stops in deep
  sleep. The GT911 keeps scanning (it must, to see the wake touch). Its
  own sleep mode can only be left through INT driven by the host, so it is
  not used. Nothing of this has been measured yet.
- **To check on the device** (5" battery variant with the gauge):
  - after the idle timeout on battery, the line `deep sleep <s>s, wake on
    timer or touch`, then silence;
  - after the poll interval a boot with `wake=timer`, display and
    backlight staying dark, `[dev] pwr=batt`, then the next `deep sleep`;
  - a touch during the sleep: a boot with `wake=button`, the display on,
    and touch working (the GT911 found at 0x5D);
  - `touch INT set to high level` only once (the first sleep after
    flashing a fresh GT911 configuration);
  - a finger held on the panel while the device falls asleep: `deep sleep
    … wake on timer` without "or touch", after about 2 s;
  - the sleep current at the battery. Expect the panel and the GT911,
    which stay powered, to dominate it, not the ESP32-S3.

On mains boards (no gauge) `sleep()` keeps waiting awake with the display
off. The app only calls it there when mains mode is switched off.

**GUI size** (`CONFIG_POCKET_UI_DENSITY_COMPACT` / `_NORMAL` / `_LARGE`):
the default "Anzeigegröße" of the board (src/ui/theme.h), passed to the
code as `POCKET_UI_DENSITY=Compact|Normal|Large`. 800x480 is 133 dpi on the
7" and 187 dpi on the 5", so `zephyr/app/boards/crowpanel_advance_7_*.conf`
selects Kompakt and the 5" Normal (the Kconfig default, also for
native_sim). The user can change it in Einstellungen → Anzeige; the setting
is stored with the others and the GUI is rebuilt at once. Every build
links all three font sets.

### Application features

| Feature | Zephyr app |
|---|---|
| All screens, pages, alerts, settings, demo | same code |
| Polling Bambuddy (GET + `X-API-Key`, read-only) | same `BambuddyHttpClient` on BSD sockets |
| Camera snapshot (JPEG) | same tjpgd decoder (`src/third_party`); nothing missing |
| Settings / learned values in flash | same `FlashLog` on a flash_map partition |
| State across resets | retained RAM in RTC slow memory |
| Wi-Fi fast reconnect | channel hint passed to the connect request |
| Device config (Wi-Fi, server, key, NTP, zone) | `FlashLog` record + serial shell `pocket config`; DHCP only |
| Power log CSV dump (`powerlog`) | **not wired yet** (would become a shell command) |
| Firmware update | **not wired yet** (MCUboot, see below) |
| Deep sleep / touch wake | battery variant: ESP32-S3 deep sleep, timer + GT911 INT (ext1) wake; plain boards wait awake |
| Battery | fuel_gauge API; charging from the gauge's CRATE (MAX17043: charge trend); status bar and Info page; battery variant only (plain boards = mains) |
| Alarm sound on the speaker | buzzer API on the `i2s-buzzer` (alias `speaker0`) |

## Feasibility

> **Record of the December 2026 evaluation.** The decision has been made:
> Zephyr is the product, and the Arduino/PlatformIO build was removed.
> "PlatformIO" below means that former build.

### Effort to parity (estimates, one developer, plus hardware validation)

| Item | Upstream state | Work | Estimate |
|---|---|---|---|
| Display on hardware | driver in an open PR (backported) | validate stability under Wi-Fi + PSRAM load (ESP-IDF already overruns the refill budget at 18 MHz, see above); tune PCLK / GDMA refill; check the pixel-clock polarity on both panels | 2–4 days |
| Touch / STC8 / RTC on hardware | upstream GT911/PCF8563; new STC8 drivers | validate the recovery and reset timing and the backlight scale | 1–2 days |
| OTA | MCUboot is the board's sysbuild default; `flash_img` + `boot_request_upgrade()` + `boot_write_img_confirmed()` exist | `IOtaInstaller` streams into `slot1_partition`; the existing manifest/ECDSA check stays or moves to MCUboot's imgtool signature (P-256 is supported); `--sysbuild` build in CI | 3–5 days |
| Deep sleep + touch wake (battery 5") | `sys_poweroff()` = ESP32 deep sleep; timer wake via the HAL | done: see "Deep sleep (battery variant)" above; hardware validation pending | — |
| Fuel gauge MAX17048 (MAX17043 by overlay) | MAX17048 upstream; new module driver for the MAX17043 | done: charging from CRATE (charge trend on the MAX17043), see "Battery variant" above; hardware validation pending | — |
| Camera JPEG | tjpgd (shared) | none | 0 |
| Power-log shell command | APIs exist | small | 1 day |
| Internal-RAM headroom | — | done: LVGL direct mode on the PSRAM framebuffers | — |
| LVGL version skew | Zephyr ships LVGL 9.6, PlatformIO 9.2.2 | the shared GUI compiles on 9.6 (only `lv_obj_add/remove_flag` deprecation warnings); align both tracks on one version | 0.5–1 day |

**Total: roughly 3–4 weeks to parity**, most of it hardware
validation, OTA and deep sleep.

### What an upstream PR would contain

1. **`drivers: display: esp32 lcd-cam rgb`.** This is not our PR: we
   depend on #121066 (and #121094 for cyclic GDMA). Our contribution would
   be review feedback from real hardware: the reboot reset and the
   descriptor-ring fallback.
2. **`dts: bindings: vendor-prefixes: add elecrow`**, plus
   **`boards: elecrow: add CrowPanel Advance 5"/7"`**. Move
   `zephyr/boards/elecrow/` and the vendor prefix line into the tree, and
   reference `&lcd_cam_rgb` from the SoC dtsi instead of defining the node.
   - Still missing for acceptance:
     - board photos (Elecrow permission);
     - a docs build check and the dts-linter;
     - real-hardware runs of the display, LVGL, touch and RTC samples.
   - Blocked by #121066.
3. **`drivers: mfd/led/gpio: elecrow crowpanel advance stc8`**. Move the
   three drivers, bindings and header; turn the out-of-tree `Kconfig` /
   `CMakeLists.txt` stand-ins into lines in upstream
   `drivers/{mfd,led,gpio}`; merge the build_all nodes into upstream's
   `tests/drivers/build_all/{mfd,led,gpio}`.
   - Still missing for acceptance:
     - hardware validation of the recovery sequence and the backlight
       scale;
     - reviewers will question the GT911 reset as a "rising edge sends a
       pulse" GPIO line (the alternative, a reset controller, is not
       consumed by `goodix,gt911`);
     - possibly a MAINTAINERS entry.
4. The **application** (`zephyr/app`) stays in this repository under
   AGPL-3.0.

### Recommendation: **hybrid now, switch the CrowPanel after a hardware gate**

Arguments for Zephyr:

- **The port was cheap.** The shared code (app state machine, GUI, client,
  OTA logic) builds unchanged; no file in `src/` had to change.
- **The platform layer is small**: about 1,250 lines on standard APIs,
  including `main.cpp`.
- **The hardware description is upstream material**: devicetree and
  drivers instead of `#define`s in `platformio.ini`.
- **Most drivers already exist upstream**: GT911, PCF8563, MAX17048,
  Wi-Fi, LVGL and MCUboot. Only the STC8 helper is new.
- **MCUboot gives a better-trodden OTA path** than the custom one: A/B
  slots, test-and-confirm, image signatures.
- **twister and native_sim give a real-OS test target in CI**: sockets,
  flash, input.

Arguments against switching today:

- **The RGB display driver is not upstream yet**, and our backport works
  around a second missing upstream piece (cyclic GDMA). Until #121066 and
  #121094 merge, we carry about 800 lines of someone else's driver.
- **Nothing has run on hardware.** The display under Wi-Fi + PSRAM load is
  the classic ESP32-S3 RGB failure mode.
- **Deep sleep with a timer wake needs an Espressif HAL call**, so it is
  not portable Zephyr API. It is small, but the battery 5" depends on it.
- **Internal RAM is at 90 %** statically; direct mode keeps the LVGL band
  out of the heap.

Proposed path:

1. Keep PlatformIO as the product for now. Keep the Zephyr app building in
   CI: it costs nothing, since it shares all code.
2. **Hardware gate** on the 7" (mains):
   - the Zephyr build shows the GUI without tearing or drift for 24 h
     with Wi-Fi polling;
   - touch, backlight, buzzer and RTC work;
   - an MCUboot OTA round trip works.
3. If the gate passes, **make Zephyr the CrowPanel product** and drop the
   Arduino CrowPanel env. Then:
   - upstream the board and STC8 drivers once #121066 is merged;
   - implement deep sleep for the 5" on the Zephyr side only.
4. If the display is unstable, stay on Arduino (ESP-IDF's mature
   `esp_lcd` RGB driver with bounce buffers) and revisit after the
   upstream driver has matured.
