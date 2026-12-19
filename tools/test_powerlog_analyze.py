"""Tests for powerlog_analyze.py: python3 -m unittest discover -s tools -p 'test_*.py'"""

import contextlib
import io
import os
import shutil
import tempfile
import unittest

import powerlog_analyze as pa


def row(seq, typ, epoch, cause, mah, awake_ms=0, avg_ma=-50, charging=0, mains=0, battery=1):
    """One CSV record in the firmware's column order."""
    sleep = typ == "sleep"
    values = {
        "seq": seq, "type": typ, "epoch": epoch, "cause": cause, "battery": battery,
        "bat_pct": 80, "bat_mv": 3900, "bat_mah": mah, "avg_ma": avg_ma, "stby_ma": -1,
        "charging": charging, "mains": mains, "interactive": 0, "motion_armed": 1,
        "motion_streak": 0, "awake_ms": awake_ms if sleep else 0,
        "wifi_ms": 1200 if sleep else "", "wifi_path": "fast" if sleep else "",
        "wifi_tries": 1 if sleep else "", "wifi_result": "ok" if sleep else "",
        "outcome": "printing" if sleep else "", "sleep_s": 3600 if sleep else 0,
        "wakes": seq, "motion_wakes": 0, "watchdog": 0, "log_err": 0,
    }
    return ",".join(str(values[c]) for c in pa.COLUMNS)


# seq 1..8: two clean sleep/awake cycles, then a charging stretch, then a reset.
ROWS = [
    row(1, "wake", 1000, "PowerOn", 500, avg_ma=-60),
    row(2, "sleep", 1060, "poll", 499, awake_ms=30000, avg_ma=-40),
    row(3, "wake", 4660, "Timer", 497, avg_ma=-60),
    row(4, "sleep", 4700, "poll", 496, awake_ms=0, avg_ma=-40),  # awake via epoch fallback
    row(5, "wake", 8300, "Timer", 500, charging=1),
    row(6, "sleep", 8330, "finish", 501, awake_ms=30000, charging=1),
    row(7, "wake", 9000, "Watchdog", 495),
    row(8, "wake", 9100, "Button", 495),  # no sleep record before it
]


def capture(rows, newline="\n"):
    lines = ["[dev] booting", "# powerlog 8 records", pa.HEADER, "[view] redraw"]
    lines[3:3] = rows[:3]
    lines += ["[dev] wifi up, not a,csv row"] + rows[3:] + ["# powerlog end"]
    return newline.join(lines) + newline


class ParseTest(unittest.TestCase):
    def test_junk_and_crlf(self):
        rows = pa.parse(io.StringIO(capture(ROWS, "\r\n"), newline=""))
        self.assertEqual([r["seq"] for r in rows], list(range(1, 9)))
        self.assertEqual(rows[1]["type"], "sleep")
        self.assertEqual(rows[1]["bat_mah"], 499)
        self.assertEqual(rows[0]["wifi_ms"], 0)  # empty on wake rows
        self.assertEqual(rows[1]["wifi_path"], "fast")

    def test_rows_before_header_ignored(self):
        text = ROWS[0] + "\n" + pa.HEADER + "\n" + ROWS[1] + "\n"
        self.assertEqual([r["seq"] for r in pa.parse(text.splitlines())], [2])

    def test_last_header_wins_sorted_dedup(self):
        text = "\n".join([pa.HEADER, ROWS[0], ROWS[1],
                          pa.HEADER, ROWS[3], ROWS[2], ROWS[3], "x,y"])
        rows = pa.parse(text.splitlines())
        self.assertEqual([r["seq"] for r in rows], [3, 4])

    def test_non_integer_seq_ignored(self):
        bad = "abc" + ROWS[0][1:]
        self.assertEqual(pa.parse([pa.HEADER, bad, ROWS[1]])[0]["seq"], 2)

    def test_no_header(self):
        self.assertIsNone(pa.parse(ROWS))


class AnalyzeTest(unittest.TestCase):
    def setUp(self):
        self.st = pa.analyze(pa.parse(capture(ROWS).splitlines()))

    def test_span_and_causes(self):
        st = self.st
        self.assertEqual((st["records"], st["wakes"], st["sleeps"]), (8, 5, 3))
        self.assertEqual((st["first_epoch"], st["last_epoch"]), (1000, 9100))
        self.assertAlmostEqual(st["span_hours"], 8100 / 3600)
        self.assertEqual(st["causes"], {"PowerOn": 1, "Timer": 2, "Watchdog": 1, "Button": 1})

    def test_awake_time(self):
        self.assertAlmostEqual(self.st["awake_mean_s"], 20.0)
        self.assertAlmostEqual(self.st["awake_max_s"], 30.0)

    def test_sleep_drain(self):
        st = self.st
        # Only 2->3 counts: 499 - 497 = 2 mAh over 3600 s. 4->5 and 6->7 are charging.
        self.assertEqual((st["sleep_pairs"], st["sleep_skipped"]), (1, 2))
        self.assertEqual(st["sleep_mah"], 2)
        self.assertAlmostEqual(st["sleep_hours"], 1.0)
        self.assertAlmostEqual(st["mah_per_sleep_hour"], 2.0)

    def test_awake_drain(self):
        st = self.st
        # 1->2: 1 mAh in 0.5 min (awake_ms); 3->4: 1 mAh in 40 s (epoch fallback).
        self.assertEqual((st["awake_pairs"], st["awake_skipped"]), (2, 1))
        self.assertEqual(st["awake_mah"], 2)
        self.assertAlmostEqual(st["awake_minutes"], 0.5 + 40 / 60)
        self.assertAlmostEqual(st["mah_per_awake_minute"], 2 / (0.5 + 40 / 60))

    def test_mean_currents(self):
        self.assertAlmostEqual(self.st["sleep_avg_ma"], (-40 - 40 - 50) / 3)
        self.assertAlmostEqual(self.st["wake_avg_ma"], (-60 - 60 - 50 - 50 - 50) / 5)

    def test_gaps(self):
        self.assertEqual([r["seq"] for r in self.st["gaps"]], [8])

    def test_mains_pair_skipped_and_unknown_clock(self):
        rows = pa.parse([pa.HEADER,
                         row(1, "sleep", 1000, "poll", 500, awake_ms=1000),
                         row(2, "wake", 4600, "Timer", 499, mains=1),
                         row(3, "sleep", 0, "poll", 499, awake_ms=1000),
                         row(4, "wake", 0, "Timer", 498)])
        st = pa.analyze(rows)
        self.assertEqual((st["sleep_pairs"], st["sleep_skipped"]), (0, 1))
        self.assertIsNone(st["mah_per_sleep_hour"])
        self.assertIn("n/a mAh per sleep hour", pa.report(st))

    def test_charge_rose_pair_skipped(self):
        # As the firmware's sleep drain: a gauge re-estimate upwards or a
        # charge during the sleep is no consumption.
        rows = pa.parse([pa.HEADER,
                         row(1, "sleep", 1000, "poll", 500, awake_ms=1000),
                         row(2, "wake", 4600, "Timer", 490),
                         row(3, "sleep", 4610, "poll", 495, awake_ms=1000),
                         row(4, "wake", 8210, "Timer", 530)])
        st = pa.analyze(rows)
        self.assertEqual((st["sleep_pairs"], st["sleep_skipped"]), (1, 1))
        self.assertEqual((st["awake_pairs"], st["awake_skipped"]), (0, 1))
        self.assertAlmostEqual(st["mah_per_sleep_hour"], 10.0)


class MainTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp()

    def tearDown(self):
        shutil.rmtree(self.tmp)

    def run_main(self, text):
        path = os.path.join(self.tmp, "capture.txt")
        with open(path, "w", encoding="utf-8", newline="") as f:
            f.write(text)
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = pa.main([path])
        return code, out.getvalue(), err.getvalue()

    def test_report(self):
        code, out, _ = self.run_main(capture(ROWS, "\r\n"))
        self.assertEqual(code, 0)
        self.assertIn("1970-01-01T00:16:40Z", out)
        self.assertIn("2.000 mAh per sleep hour", out)
        self.assertIn("Timer", out)
        self.assertIn("seq      8", out)

    def test_no_header_exit_1(self):
        code, out, err = self.run_main("[dev] nothing here\n" + "\n".join(ROWS))
        self.assertEqual(code, 1)
        self.assertEqual(out, "")
        self.assertIn("no powerlog header", err)

    def test_empty_exit_1(self):
        self.assertEqual(self.run_main("")[0], 1)
        self.assertEqual(self.run_main(pa.HEADER + "\n")[0], 1)


if __name__ == "__main__":
    unittest.main()
