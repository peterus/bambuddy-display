#!/usr/bin/env python3
"""Extracts the recordings of `pocket audio dump` from a serial capture.

    python3 tools/audio_dump.py capture.txt [outdir]

Each `dump-begin ... dump-end` block (32 kHz float32 PCM of the board's
microphone, base64) becomes `dump<N>_<hz>Hz.wav`: 16-bit mono, normalised
to -1 dBFS peak (the gain is printed, so levels stay comparable), plus the
raw samples as `dump<N>_<hz>Hz.f32`. Shell prompts or log lines between the
base64 lines are skipped. Only the Python standard library is needed.
"""

import argparse
import array
import base64
import binascii
import os
import re
import sys
import wave

BEGIN = re.compile(r"dump-begin\s+(.*)$")
B64 = re.compile(r"^[A-Za-z0-9+/]+={0,2}$")


def parse(lines):
    """Yields (fields, samples) for every complete dump in the lines."""
    fields = None
    chunks = []
    for raw in lines:
        line = raw.strip()
        m = BEGIN.search(line)
        if m:
            fields = dict(kv.split("=", 1) for kv in m.group(1).split() if "=" in kv)
            chunks = []
            continue
        if fields is None:
            continue
        if line.endswith("dump-end"):
            data = base64.b64decode("".join(chunks))
            samples = array.array("f")
            samples.frombytes(data[: len(data) // 4 * 4])
            if sys.byteorder != "little":
                samples.byteswap()
            yield fields, samples
            fields = None
        elif B64.match(line):
            chunks.append(line)


def write_wav(path, samples, rate):
    """16-bit WAV normalised to -1 dBFS; returns the gain applied."""
    peak = max((abs(x) for x in samples), default=0.0)
    gain = 0.89 / peak if peak > 0 else 1.0
    pcm = array.array("h", (max(-32768, min(32767, int(round(x * gain * 32767)))) for x in samples))
    if sys.byteorder != "little":
        pcm.byteswap()
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(pcm.tobytes())
    return gain


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("capture", help="serial capture with pocket audio dump output, - for stdin")
    ap.add_argument("outdir", nargs="?", default=".")
    args = ap.parse_args(argv)
    src = sys.stdin if args.capture == "-" else open(args.capture, encoding="utf-8", errors="replace")
    os.makedirs(args.outdir, exist_ok=True)
    n = 0
    try:
        for n, (fields, samples) in enumerate(parse(src), start=1):
            rate = int(fields.get("pcm-rate", "32000"))
            base = os.path.join(args.outdir, f"dump{n}_{fields.get('hz', '0')}Hz")
            with open(base + ".f32", "wb") as f:
                samples.tofile(f)
            gain = write_wav(base + ".wav", samples, rate)
            print(f"{base}.wav: {len(samples)} samples at {rate} Hz, {fields}, gain {gain:.1f}")
    except binascii.Error as e:
        print(f"broken base64 in dump {n + 1}: {e}", file=sys.stderr)
        return 1
    if n == 0:
        print("no complete dump-begin ... dump-end block found", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
