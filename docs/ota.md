# Firmware update over Wi-Fi (OTA)

> **Status:** firmware update is **not available in the Zephyr firmware
> yet**; an MCUboot-based update is planned. This page is the design record
> of the shared update logic that is kept and host-tested
> (`src/net/ota_manifest.*`, `src/net/ota_updater.*`, `src/core/sha256.*`:
> manifest, version check, streamed download with SHA-256 and optional
> ECDSA signature). It was written for the former Wio Terminal / ESP32
> Arduino builds; their apply paths and `tools/make_ota.py` no longer exist.

This page describes the Wio Terminal. On the former ESP32 Arduino builds the
flow was the same up to the download; the image was staged in the inactive
app slot and activated by switching slots instead of copying.

The Wio Terminal can fetch a new firmware over Wi-Fi from a plain HTTP server
on the LAN, stage it in the QSPI flash, verify it and copy it into the
internal flash. The UF2 bootloader (first 16 KB of the internal flash) is
never touched, so USB flashing always stays the recovery
path.

## Overview

```
Settings → "Firmware-Update"  (PRESS)
  1. GET manifest.json        (POCKET_OTA_URL, plain HTTP, ≤ 1 KB)
  2. version newer?           no  → "Firmware ist aktuell"
                              yes → "Version x.y.z verfügbar – Drücken: installieren"
  3. PRESS: battery ≥ 30 % (with a Battery Chassis no cable counts, see below), else refused
  4. GET firmware.bin  → QSPI staging region (streamed, SHA-256 on the fly,
                         byte cap, deadline, watchdog fed)
  5. verify: size, SHA-256 of the received bytes, SHA-256 re-read from QSPI,
             optional ECDSA signature, vector table plausible
  6. "Update wird installiert – nicht ausschalten"
  7. RAM routine, interrupts off: QSPI (memory mapped) → internal flash
     0x4000…, verify every block, retry, then reset into the new firmware
```

On external power (mains mode) the device additionally checks the manifest
once a day; a newer version is only *announced* (settings entry
"Firmware-Update" shows "neu: x.y.z"), it is never installed without a key
press.

## Where updates come from

GitHub release assets of the (private) repository are not reachable without
a token, and HTTPS on the RTL8720 is slow and memory hungry. The firmware therefore fetches updates from a **plain
HTTP URL on the LAN**, e.g. a static directory served next to Bambuddy:

```
http://192.168.1.10:8080/pocket/manifest.json
http://192.168.1.10:8080/pocket/firmware-0.2.0.bin
```

The manifest URL is configured in `include/secrets.h`:

```c
#define POCKET_OTA_URL "http://192.168.1.10:8080/pocket/manifest.json"
```

plus **one** of

```c
#define POCKET_OTA_PUBKEY "-----BEGIN PUBLIC KEY-----\n…\n-----END PUBLIC KEY-----\n"  // signed (recommended)
#define POCKET_OTA_ALLOW_UNSIGNED                                                     // SHA-256 only
```

Without the URL, or with neither a key nor the explicit opt-in, the menu
page shows "nicht eingerichtet" (an unsigned update must be a conscious
choice, see Security). The Bambuddy API key is **never** sent to the update
server (the requests carry no `X-API-Key` header).

### Manifest

```json
{
  "version": "0.2.0",
  "size": 265432,
  "sha256": "9f86d081884c7d659a2feaa0c55ad015a3bf4f1b2b0b822cd15d6c15b0f00a08",
  "url": "firmware-0.2.0.bin",
  "sig": "3045022100…"
}
```

| Field | Rules |
|---|---|
| `version` | `MAJOR.MINOR.PATCH`, numbers 0…65535, at most 15 characters. Installed only if strictly newer than the running `kFirmwareVersion` (no downgrades). |
| `size` | bytes of the `.bin`, 8 … 507904 (the app region, see flash map) |
| `sha256` | 64 hex digits of the `.bin` |
| `url` | `http://…` absolute, or relative to the manifest's directory (`firmware.bin`, `sub/fw.bin`); no `..`, no query |
| `sig` | optional; hex DER ECDSA P-256 signature, see Security |

`tools/make_ota.py` writes it (see Publishing).

## Flash map

Internal flash (ATSAMD51P19, 512 KB, NVM block = 8 KB, page = 512 B):

| Range | Size | Use |
|---|---|---|
| `0x00000–0x03FFF` | 16 KB | UF2 bootloader — **never written** (apply refuses addresses below `0x4000`) |
| `0x04000–0x7FFFF` | 496 KB | application (`firmware.bin`); max image 507904 bytes |

QSPI flash (W25Q32, 4 MB, sector = 4 KB):

| Range | Size | Use |
|---|---|---|
| `0x000000–0x2FFFFF` | 3 MB | unused |
| `0x300000–0x37FFFF` | 512 KB | **OTA staging**: image at offset 0 |
| `0x380000–0x3EFFFF` | 448 KB | power log (platform/power_log.h, docs/power.md "Power log") |
| `0x3F0000–0x3FFFFF` | 64 KB | settings + learned values (platform/flash_log.h) |

The map is `src/platform/flash_map.h`; `static_assert`s and host tests
(test_ota, test_power_log) check that the regions do not overlap, are sector/block aligned,
stay inside the chips and that the staging region holds the largest app.

## Download (src/net/ota_updater.cpp)

- Manifest: one GET, body cap 1 KB, `kHttpTimeoutMs`.
- Image: one GET, `Content-Length` is required and must equal the
  manifest's `size` (no chunked encoding: HTTP/1.0); TCP connect is bounded
  by `kHttpTimeoutMs` (the driver call does not feed the watchdog), the
  whole transfer by the deadline `config::kOtaDownloadTimeoutMs`
  (WioTcpConnection feeds the watchdog while waiting inside the deadline).
- Streaming in 4 KB sectors: erase sector, program, hash; never more than
  `size` bytes are accepted.
- After the transfer: the received SHA-256 must match the manifest, then the
  staged image is **read back from QSPI and hashed again** (catches flash
  write errors), then the signature (if configured) is checked.

## Apply (src/core/ota_apply.h, src/platform/wio/wio_ota.cpp)

The copy must not execute from the internal flash it overwrites, and the
QSPI driver (SFUD, in flash) cannot be called either. So:

1. Still running from flash: switch the QSPI peripheral to **memory-mapped
   read** (quad output read `0x6B`, the same mode Seeed's/Adafruit's QSPI
   transport uses for `readMemory`) and hash the staged image **through that
   path** with SHA-256; it must equal the manifest. This proves that the
   read path the RAM routine uses delivers the right bytes before anything
   is erased. The first two words of the image (initial stack pointer,
   reset vector) must point into RAM / the app region.
2. Interrupts off, cache controller (CMCC) and the NVM line caches off.
3. The RAM routine (`.data.ota_ramfunc`, copied to RAM by the startup code;
   every helper is `always_inline`, no library calls) runs the algorithm
   of `ota_apply.h`:
   - **erase the first block (vector table) first**: from now on a reset
     leaves the UF2 bootloader in charge (it only starts an app whose reset
     vector points into the flash; erased = `0xFFFFFFFF`), instead of
     jumping into a half-written image;
   - blocks 1…n: erase, write quad words (`WQW`), compare with the source;
     on a mismatch erase and rewrite (3 attempts per block);
   - block 0 last, its first quad word (stack pointer + reset vector) last
     of all;
   - feed the watchdog per block.

   (The Wio-only check of this routine, `tools/check_ramfunc.py`, was
   removed with the Wio Terminal.)
4. Success: reset (`NVIC_SystemReset`) into the new firmware. A block that
   fails three times leaves block 0 erased and resets: the device then
   stays in the UF2 bootloader (blue LED pulsing), recover by USB.

SAMD51 references: NVMCTRL chapter of the SAM D5x/E5x datasheet (DS60001507:
block erase `EB`, page buffer clear `PBC`, write quad word `WQW`, manual
write mode), the UF2 bootloader's `flash_samd51.c` and
`check_start_application()` (github.com/adafruit/uf2-samdx1), the QSPI
memory-mapped read in Adafruit_SPIFlash `Adafruit_FlashTransport_QSPI_SAMD`
(vendored by Seeed Arduino SFUD as `Arduino_QSPI_Hal.cpp`).

### Power loss

| When | Result |
|---|---|
| during download / verify | nothing happened; the old firmware runs, the staging area is simply overwritten next time |
| during apply (a few seconds) | block 0 is erased → UF2 bootloader stays active → flash again over USB |

This is why the update is refused on battery below
`config::kOtaMinBatteryPercent` (30 %), checked when PRESS starts it and
again right before the copy (after the download). Below the limit only a
USB host attached *right now* counted as external power (removed 2026-12-17: with a Battery Chassis the Wio's own USB-C port does not power the device, it keeps running from the battery — measured; now only the battery level counts) (start-of-frame
packets, no averaging): the fuel gauge's charging flag and the mains
decision rest on an averaged current that still looks like "charging" for
seconds after unplugging. On a plain charger, charge to 30 % first. A
device that never saw its fuel gauge in this boot is USB powered and may
update; a gauge that answered before but not now counts as empty.

## Security

Threat model: the update server and the network are on the user's LAN,
plain HTTP. Anyone who can answer the manifest/image requests (a device on
the LAN doing ARP/DNS spoofing, a compromised server) could otherwise
install arbitrary firmware — which can read the Wi-Fi password and the
Bambuddy API key from the image.

- **SHA-256 from the manifest** (always): protects against corrupted
  transfers and flash errors, *not* against an attacker (who controls the
  manifest too). Accepted alone only with `POCKET_OTA_ALLOW_UNSIGNED`.
- **ECDSA P-256 signature** (optional, recommended): define
  `POCKET_OTA_PUBKEY` (PEM public key) in `secrets.h`. The device then
  requires `sig` and verifies it with mbedtls (2.16, part of the build) over
  the message

  ```
  bambuddy-pocket-ota\n<version>\n<size>\n<sha256 hex>\n
  ```

  binding version, size and hash (no replay of an old signed image under a
  newer version number). Generate a key once and keep the private key off
  the server:

  ```sh
  openssl ecparam -name prime256v1 -genkey -noout -out ota_key.pem
  python3 tools/make_ota.py --print-pubkey ota_key.pem   # → line for secrets.h
  ```

  Ed25519 is not available in mbedtls 2.16, hence ECDSA.
- Downgrades are refused (version must be strictly newer). Not covered:
  an attacker on the LAN can replay an *older* signed release that is still
  newer than the running firmware (there is no freshness binding); keep the
  published directory to the latest release.
- The bootloader is never written; USB recovery always works.

Not covered: confidentiality (the image is plain on the LAN and contains
`secrets.h`) — serve it only on a trusted network, without directory
listing, ideally restricted to the device's address (`make_ota.py` prints
this warning).

## Publishing

> Historical: `tools/make_ota.py` and the `pio` builds were removed with the
> Arduino builds; the MCUboot update will bring its own tooling.

```sh
pio run -e cyd
python3 tools/make_ota.py --board cyd --out /srv/pocket-cyd                    # unsigned
python3 tools/make_ota.py --board cyd --out /srv/pocket-cyd --key ota_key.pem  # signed
```

`make_ota.py` refuses images the device would refuse (size, image header)
and images that do not contain the version string (a stale build),
signs with the `openssl` command line tool (verifying the signature right
away) and reads the version from `src/core/version.h` (bump
`kFirmwareVersion` for every release), copies `.pio/build/<board>/firmware.bin`
to `<out>/firmware-<version>.bin` and writes `<out>/manifest.json`. Serve the
directory with any static web server, e.g. next to Bambuddy:

```sh
cd /srv && python3 -m http.server 8080      # quick test only: lists the directory
```

or an nginx/Caddy `file_server` location.

## Must be verified on the device

Host tests cover manifest parsing, version compare, flash map, the download
state machine (fake HTTP, simulated QSPI) and the apply algorithm
(simulated NOR flash with fault injection). Not host-testable:

- the memory-mapped QSPI read and the NVMCTRL sequence in the RAM routine;
- that the Wio's UF2 bootloader stays active with an erased block 0
  (pull power during "Update wird installiert" once on purpose);
- download throughput / deadline over rpcWiFi with a ~270 KB image;
- an ECDSA verification with mbedtls on the device (signed manifest).
