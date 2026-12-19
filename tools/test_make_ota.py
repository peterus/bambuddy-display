"""Tests for make_ota.py: python3 -m unittest discover -s tools -p 'test_*.py'"""

import hashlib
import json
import os
import shutil
import struct
import subprocess
import tempfile
import unittest

import make_ota


def image(size=1000, sp=0x20030000, reset=0x4101, version="1.2.3"):
    tag = version.encode() + b"\0"
    body = bytes(i % 251 for i in range(size - 8 - len(tag))) + tag
    return struct.pack("<II", sp, reset) + body


class MakeOtaTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp()
        self.bin = os.path.join(self.tmp, "firmware.bin")
        self.out = os.path.join(self.tmp, "out")

    def tearDown(self):
        shutil.rmtree(self.tmp)

    def write(self, data):
        with open(self.bin, "wb") as f:
            f.write(data)

    def test_manifest(self):
        data = image()
        self.write(data)
        m = make_ota.make(self.bin, self.out, "1.2.3")
        with open(os.path.join(self.out, "manifest.json"), encoding="ascii") as f:
            self.assertEqual(json.load(f), m)
        self.assertEqual(m["version"], "1.2.3")
        self.assertEqual(m["size"], len(data))
        self.assertEqual(m["sha256"], hashlib.sha256(data).hexdigest())
        self.assertEqual(m["url"], "firmware-1.2.3.bin")
        self.assertNotIn("sig", m)
        with open(os.path.join(self.out, m["url"]), "rb") as f:
            self.assertEqual(f.read(), data)

    def test_version_from_header(self):
        self.assertRegex(make_ota.read_version(), r"^\d+\.\d+\.\d+$")

    def test_stale_build_rejected(self):
        self.write(image(version="1.2.2"))
        with self.assertRaises(make_ota.OtaError):
            make_ota.make(self.bin, self.out, "1.2.3")
        self.assertFalse(os.path.exists(os.path.join(self.out, "manifest.json")))

    def test_rejects(self):
        self.assertEqual(make_ota.check_version("65535.65535.123"), "65535.65535.123")  # 15 chars
        for bad in ["1.2", "1.2.3-rc", "70000.0.0", "v1.0.0", "65535.65535.1234"]:
            with self.assertRaises(make_ota.OtaError):
                make_ota.check_version(bad)
        for data in [image(sp=0x4000), image(reset=0x2001), image(reset=0x4100), b"\0" * 4,
                     image(size=make_ota.MAX_IMAGE + 4)]:
            with self.assertRaises(make_ota.OtaError):
                make_ota.check_image(data)

    def test_esp32_image(self):
        def esp(size=4096, magic=0xE9, chip=0, version="1.2.3", hashed=True):
            """A well-formed ESP32 image of exactly `size` bytes (two segments)."""
            tag = version.encode() + b"\0"
            tail = 32 if hashed else 0
            header = bytes([magic, 2, 2, 0x20]) + struct.pack("<I", 0x40080000) + bytes([0xEE, 0, 0, 0])
            header += struct.pack("<H", chip) + bytes(9) + bytes([1 if hashed else 0])
            seg1 = bytes(i % 251 for i in range(100)) + tag
            # Segment 2 fills the rest: header, two segment headers, padding to
            # 16 with the checksum byte, hash.
            fixed = len(header) + 8 + len(seg1) + 8
            seg2_len = size - tail - fixed - 1
            seg2_len -= (fixed + seg2_len) % 4
            seg2 = bytes((i * 7) % 256 for i in range(seg2_len))
            body = header + struct.pack("<II", 0x3F400000, len(seg1)) + seg1
            body += struct.pack("<II", 0x400D0000, len(seg2)) + seg2
            checksum = 0xEF
            for b in seg1 + seg2:
                checksum ^= b
            body += bytes(15 - len(body) % 16) + bytes([checksum])
            if hashed:
                body += hashlib.sha256(body).digest()
            return body

        make_ota.check_image(esp(), "cyd")
        make_ota.check_image(esp(hashed=False), "cyd")
        make_ota.check_image(esp(size=make_ota.ESP32_MAX_IMAGE - 64), "cyd")
        good = esp()
        corrupt = bytearray(good)
        corrupt[200] ^= 0xFF
        bad_hash = bytearray(good)
        bad_hash[-1] ^= 0xFF
        for data in [esp(magic=0xE8), esp(chip=9), esp(size=make_ota.ESP32_MAX_IMAGE + 64), b"\xe9" * 8,
                     good[:-40], good[:300], bytes(corrupt), bytes(bad_hash), good + b"\0" * 16]:
            with self.assertRaises(make_ota.OtaError):
                make_ota.check_image(data, "cyd")
        # A Wio image is refused for the CYD and the other way round.
        with self.assertRaises(make_ota.OtaError):
            make_ota.check_image(image(), "cyd")
        with self.assertRaises(make_ota.OtaError):
            make_ota.check_image(esp(), "wio")
        with self.assertRaises(make_ota.OtaError):
            make_ota.check_image(esp(), "lilygo")
        self.write(esp())
        m = make_ota.make(self.bin, self.out, "1.2.3", board="cyd")
        self.assertEqual(m["size"], len(esp()))

    def test_esp32_limit_matches_firmware_and_partitions(self):
        root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
        with open(os.path.join(root, "src", "platform", "esp32", "esp32_board.h"), encoding="utf-8") as f:
            self.assertIn(f"kMaxImageSize = 0x{make_ota.ESP32_MAX_IMAGE:X};", f.read())
        slots = []
        with open(os.path.join(root, "partitions_esp32_4MB.csv"), encoding="ascii") as f:
            for line in f:
                cols = [c.strip() for c in line.split("#")[0].split(",")]
                if len(cols) >= 5 and cols[1] == "app":
                    slots.append(int(cols[4], 0))
        self.assertEqual(slots, [make_ota.ESP32_MAX_IMAGE, make_ota.ESP32_MAX_IMAGE])

    def test_signed_message_matches_firmware(self):
        # Same string as test_signed_message in test/test_ota.
        digest = bytes(range(32)).hex()
        self.assertEqual(make_ota.signed_message("0.2.0", 1234, digest),
                         b"bambuddy-pocket-ota\n0.2.0\n1234\n" + digest.encode() + b"\n")

    @unittest.skipIf(shutil.which("openssl") is None, "openssl missing")
    def test_signed(self):
        key = os.path.join(self.tmp, "key.pem")
        subprocess.run(["openssl", "ecparam", "-name", "prime256v1", "-genkey", "-noout", "-out", key],
                       check=True, capture_output=True)
        self.write(image(version="0.2.0"))
        m = make_ota.make(self.bin, self.out, "0.2.0", key)
        sig = bytes.fromhex(m["sig"])
        self.assertEqual(sig[0], 0x30)  # DER SEQUENCE
        self.assertLessEqual(len(sig), 72)
        define = make_ota.pubkey_define(key)
        self.assertTrue(define.startswith('#define POCKET_OTA_PUBKEY "-----BEGIN PUBLIC KEY-----\\n'))
        self.assertNotIn("\n", define)

    @unittest.skipIf(shutil.which("openssl") is None, "openssl missing")
    def test_rejects_other_curve(self):
        key = os.path.join(self.tmp, "key.pem")
        subprocess.run(["openssl", "ecparam", "-name", "secp384r1", "-genkey", "-noout", "-out", key],
                       check=True, capture_output=True)
        self.write(image(version="0.2.0"))
        with self.assertRaises(make_ota.OtaError):
            make_ota.make(self.bin, self.out, "0.2.0", key)


if __name__ == "__main__":
    unittest.main()
