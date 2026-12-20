"""Tests for audio_dump.py: python3 -m unittest discover -s tools -p 'test_*.py'"""

import array
import base64
import os
import tempfile
import unittest
import wave

import audio_dump as ad


def dump_lines(samples, hz=1800):
    data = array.array("f", samples).tobytes()
    text = base64.b64encode(data).decode()
    lines = [f"dump-begin hz={hz} level=-120 pcm-rate=32000 samples={len(samples)} format=f32le"]
    lines += [text[i:i + 76] for i in range(0, len(text), 76)]
    lines.append("dump-end")
    return lines


class ParseTest(unittest.TestCase):
    def test_round_trip_with_noise_lines(self):
        samples = [0.0, 0.5, -0.25, 0.125] * 50
        lines = ["uart:~$ pocket audio dump 1800 -12", "dump: rx 10 blocks"] + dump_lines(samples)
        lines.insert(5, "[00:00:01.000,000] <inf> app: something")
        dumps = list(ad.parse(lines))
        self.assertEqual(len(dumps), 1)
        fields, got = dumps[0]
        self.assertEqual(fields["hz"], "1800")
        self.assertEqual(list(got), samples)

    def test_incomplete_dump_is_ignored(self):
        lines = dump_lines([0.1] * 30)[:-1]
        self.assertEqual(list(ad.parse(lines)), [])

    def test_main_writes_wav(self):
        with tempfile.TemporaryDirectory() as tmp:
            cap = os.path.join(tmp, "cap.txt")
            with open(cap, "w") as f:
                f.write("\n".join(dump_lines([0.01, -0.02] * 100, hz=3000) + dump_lines([0.0] * 10, hz=0)))
            self.assertEqual(ad.main([cap, tmp]), 0)
            with wave.open(os.path.join(tmp, "dump1_3000Hz.wav")) as w:
                self.assertEqual(w.getframerate(), 32000)
                self.assertEqual(w.getnframes(), 200)
            self.assertTrue(os.path.exists(os.path.join(tmp, "dump2_0Hz.f32")))


if __name__ == "__main__":
    unittest.main()
