#!/usr/bin/env python3
"""Builds the OTA manifest for a firmware image (docs/ota.md, "Publishing").

    pio run -e wio
    python3 tools/make_ota.py --out /srv/pocket                    # unsigned
    python3 tools/make_ota.py --out /srv/pocket --key ota_key.pem  # signed
    python3 tools/make_ota.py --print-pubkey ota_key.pem           # for secrets.h

    pio run -e cyd                                                 # ESP32 CYD
    python3 tools/make_ota.py --board cyd --out /srv/pocket-cyd --key ota_key.pem

Copies .pio/build/<board>/firmware.bin to <out>/firmware-<version>.bin and
writes <out>/manifest.json. Each board needs its own <out> directory (and
POCKET_OTA_URL): the manifest does not name the board. The version comes
from src/core/version.h. The image is checked the way the device checks it
(size, and the Wio vector table / the ESP32 image header). Signing uses the
openssl command line tool (ECDSA P-256 over the message the firmware builds
in otaSignedMessage()); no Python packages needed.
"""

import argparse
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BOARDS = ("wio", "cyd")


def default_bin(board):
    return os.path.join(ROOT, ".pio", "build", board, "firmware.bin")


DEFAULT_BIN = default_bin("wio")
VERSION_H = os.path.join(ROOT, "src", "core", "version.h")

# src/platform/flash_map.h
APP_START = 0x4000
APP_END = 0x80000
MAX_IMAGE = APP_END - APP_START
MIN_IMAGE = 8
RAM_START = 0x20000000
RAM_END = 0x20030000

# ESP32 (src/platform/esp32/esp32_board.h kMaxImageSize = one app slot of
# partitions_esp32_4MB.csv) and the image header the IDF checks
# (esp_image_header_t: magic 0xE9, chip_id at offset 12, 0 = ESP32).
ESP32_MAX_IMAGE = 0x1C0000
ESP32_IMAGE_MAGIC = 0xE9
ESP32_CHIP_ID = 0x0000
ESP32_HEADER_SIZE = 24
ESP32_MAX_SEGMENTS = 16

VERSION_RE = re.compile(r"^(\d{1,5})\.(\d{1,5})\.(\d{1,5})$")


class OtaError(Exception):
    pass


def read_version(path=VERSION_H):
    with open(path, encoding="utf-8") as f:
        m = re.search(r'kFirmwareVersion\s*=\s*"([^"]+)"', f.read())
    if not m:
        raise OtaError(f"no kFirmwareVersion in {path}")
    return check_version(m.group(1))


# kOtaVersionLen (16) incl. the terminating NUL.
MAX_VERSION_LEN = 15


def check_version(version):
    m = VERSION_RE.match(version)
    if not m or any(int(p) > 65535 for p in m.groups()):
        raise OtaError(f"version {version!r} is not MAJOR.MINOR.PATCH (0..65535)")
    if len(version) > MAX_VERSION_LEN:
        raise OtaError(f"version {version!r} longer than {MAX_VERSION_LEN} characters")
    return version


def check_embedded_version(image, version):
    """The image must be the build of `version` (kFirmwareVersion is in it as
    a C string): a stale firmware.bin published under a new version number
    would be installed again on every check."""
    if version.encode("ascii") + b"\0" not in image:
        raise OtaError(f"version {version} not found in the image: stale build? (run pio run)")


def check_image(image, board="wio"):
    """Mirrors the device's checks: imageLooksBootable() and the size limits
    on the Wio, the header check of Esp32OtaInstaller on the ESP32 boards."""
    if board == "cyd":
        check_esp32_image(image)
        return
    if board != "wio":
        raise OtaError(f"unknown board {board!r}")
    if not MIN_IMAGE <= len(image) <= MAX_IMAGE:
        raise OtaError(f"image size {len(image)} outside {MIN_IMAGE}..{MAX_IMAGE}")
    sp, reset = struct.unpack_from("<II", image, 0)
    if sp % 4 != 0 or not RAM_START < sp <= RAM_END:
        raise OtaError(f"initial stack pointer 0x{sp:08x} not in RAM: not a Wio firmware?")
    if reset & 1 == 0 or not APP_START < reset < APP_END:
        raise OtaError(f"reset vector 0x{reset:08x} not in the app region (built without bootloader offset?)")


def check_esp32_image(image):
    """Walks the image like the IDF's esp_image_verify(): header, segments,
    checksum and the appended SHA-256 (a truncated or garbled build would
    otherwise only be refused after it has overwritten the device's
    inactive app slot)."""
    if not max(MIN_IMAGE, ESP32_HEADER_SIZE) <= len(image) <= ESP32_MAX_IMAGE:
        raise OtaError(f"image size {len(image)} outside {ESP32_HEADER_SIZE}..{ESP32_MAX_IMAGE}")
    if image[0] != ESP32_IMAGE_MAGIC:
        raise OtaError(f"image magic 0x{image[0]:02x} is not 0xe9: not an ESP32 firmware?")
    (chip_id,) = struct.unpack_from("<H", image, 12)
    if chip_id != ESP32_CHIP_ID:
        raise OtaError(f"image chip id {chip_id} is not the ESP32's (0): built for another chip?")
    segments = image[1]
    if not 1 <= segments <= ESP32_MAX_SEGMENTS:
        raise OtaError(f"implausible segment count {segments}")
    hash_appended = image[23] == 1
    pos = ESP32_HEADER_SIZE
    checksum = 0xEF
    for i in range(segments):
        if pos + 8 > len(image):
            raise OtaError(f"segment {i} header past the end of the image (truncated?)")
        _, length = struct.unpack_from("<II", image, pos)
        pos += 8
        if pos + length > len(image):
            raise OtaError(f"segment {i} ({length} bytes) past the end of the image (truncated?)")
        for b in image[pos:pos + length]:
            checksum ^= b
        pos += length
    pos += 15 - (pos % 16)  # pad so the checksum byte ends a 16-byte block
    if pos >= len(image):
        raise OtaError("checksum byte past the end of the image (truncated?)")
    if image[pos] != checksum:
        raise OtaError(f"image checksum 0x{image[pos]:02x} != 0x{checksum:02x}: corrupt image")
    end = pos + 1
    if hash_appended:
        if end + 32 > len(image):
            raise OtaError("appended SHA-256 missing (truncated?)")
        if hashlib.sha256(image[:end]).digest() != image[end:end + 32]:
            raise OtaError("appended SHA-256 does not match: corrupt image")
        end += 32
    if end != len(image):
        raise OtaError(f"{len(image) - end} unexpected bytes after the image")


def signed_message(version, size, sha256_hex):
    """Must match otaSignedMessage() in src/net/ota_manifest.cpp."""
    return f"bambuddy-pocket-ota\n{version}\n{size}\n{sha256_hex}\n".encode("ascii")


def openssl(*args, data=None):
    try:
        res = subprocess.run(["openssl", *args], input=data, capture_output=True, check=False)
    except FileNotFoundError as e:
        raise OtaError("openssl not found (needed for signing)") from e
    if res.returncode != 0:
        raise OtaError(f"openssl {' '.join(args)} failed: {res.stderr.decode(errors='replace').strip()}")
    return res.stdout


def public_key_pem(key_path):
    return openssl("ec", "-in", key_path, "-pubout").decode("ascii")


def sign(message, key_path):
    """DER ECDSA signature over SHA-256(message); verified right away."""
    pem = public_key_pem(key_path)
    if "BEGIN PUBLIC KEY" not in pem:
        raise OtaError("could not derive a public key")
    sig = openssl("dgst", "-sha256", "-sign", key_path, data=message)
    with tempfile.TemporaryDirectory() as tmp:
        pub = os.path.join(tmp, "pub.pem")
        sig_path = os.path.join(tmp, "sig.der")
        with open(pub, "w", encoding="ascii") as f:
            f.write(pem)
        with open(sig_path, "wb") as f:
            f.write(sig)
        openssl("dgst", "-sha256", "-verify", pub, "-signature", sig_path, data=message)
    # The firmware only accepts P-256 keys.
    text = openssl("ec", "-in", key_path, "-noout", "-text").decode("ascii", errors="replace")
    if "prime256v1" not in text and "P-256" not in text:
        raise OtaError("key is not an ECDSA P-256 (prime256v1) key")
    return sig


def pubkey_define(key_path):
    pem = public_key_pem(key_path)
    body = "\\n".join(line for line in pem.strip().splitlines())
    return f'#define POCKET_OTA_PUBKEY "{body}\\n"'


def make(bin_path, out_dir, version=None, key_path=None, board="wio"):
    with open(bin_path, "rb") as f:
        image = f.read()
    version = check_version(version) if version else read_version()
    check_image(image, board)
    check_embedded_version(image, version)
    digest = hashlib.sha256(image).hexdigest()
    name = f"firmware-{version}.bin"
    manifest = {"version": version, "size": len(image), "sha256": digest, "url": name}
    if key_path:
        manifest["sig"] = sign(signed_message(version, len(image), digest), key_path).hex()
    if len(json.dumps(manifest)) > 1024:
        raise OtaError("manifest larger than the device's 1 KB cap")
    os.makedirs(out_dir, exist_ok=True)
    shutil.copyfile(bin_path, os.path.join(out_dir, name))
    # Written last and atomically: a device never sees a manifest whose
    # image is not there yet.
    tmp = os.path.join(out_dir, ".manifest.json.tmp")
    with open(tmp, "w", encoding="ascii") as f:
        json.dump(manifest, f, indent=2)
        f.write("\n")
    os.replace(tmp, os.path.join(out_dir, "manifest.json"))
    return manifest


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--board", choices=BOARDS, default="wio", help="target board (default: %(default)s)")
    ap.add_argument("--bin", help="firmware image (default: .pio/build/<board>/firmware.bin)")
    ap.add_argument("--out", help="directory to publish into")
    ap.add_argument("--version", help="override the version from src/core/version.h")
    ap.add_argument("--key", help="ECDSA P-256 private key (PEM) to sign the manifest")
    ap.add_argument("--print-pubkey", metavar="KEY", help="print the secrets.h line for this private key")
    args = ap.parse_args(argv)
    try:
        if args.print_pubkey:
            print(pubkey_define(args.print_pubkey))
            return 0
        if not args.out:
            ap.error("--out is required")
        m = make(args.bin or default_bin(args.board), args.out, args.version, args.key, args.board)
    except (OtaError, OSError) as e:
        print(f"make_ota: {e}", file=sys.stderr)
        return 1
    signed = "signed" if "sig" in m else "UNSIGNED"
    print(f"{args.out}/manifest.json: {m['version']}, {m['size']} bytes, {signed}")
    print("WARNING: the image contains secrets.h (Wi-Fi password, Bambuddy API key) in plain text.\n"
          "Serve it only on a trusted LAN, without directory listing, ideally restricted to the\n"
          "device's IP (see docs/ota.md, Security).", file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
