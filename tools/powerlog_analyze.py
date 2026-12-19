#!/usr/bin/env python3
"""Summarises a serial capture of the firmware's `powerlog` command.

    python3 tools/powerlog_analyze.py capture.txt
    python3 tools/powerlog_analyze.py < capture.txt       # or "-" for stdin

The capture may contain any other log lines. Only the CSV rows after the last
powerlog header are used (one capture can hold several dumps). The report
covers the time span, wakes per cause and hour, awake time, battery drain
while asleep (mAh per sleep hour) and while awake (mAh per awake minute), and
wakes that were not preceded by a sleep record (resets, watchdog, power loss).
"""

import argparse
import datetime
import sys

HEADER = ("seq,type,epoch,cause,battery,bat_pct,bat_mv,bat_mah,avg_ma,stby_ma,"
          "charging,mains,interactive,motion_armed,motion_streak,awake_ms,"
          "wifi_ms,wifi_path,wifi_tries,wifi_result,outcome,sleep_s,wakes,"
          "motion_wakes,watchdog,log_err")
COLUMNS = HEADER.split(",")
TEXT_COLUMNS = {"type", "cause", "wifi_path", "wifi_result", "outcome"}
MAX_GAPS_LISTED = 10


def parse_int(text):
    text = text.strip()
    return int(text) if text else 0


def parse(lines):
    """Returns the rows after the last header, sorted by seq, or None if no header."""
    rows = None
    for line in lines:
        line = line.strip()
        if line == HEADER:
            rows = {}  # a new dump starts: forget everything before it
            continue
        if rows is None:
            continue
        fields = line.split(",")
        if len(fields) != len(COLUMNS):
            continue
        try:
            seq = int(fields[0])
            row = {c: (f.strip() if c in TEXT_COLUMNS else parse_int(f))
                   for c, f in zip(COLUMNS, fields)}
        except ValueError:
            continue
        rows.setdefault(seq, row)  # drop duplicate seqs, keep the first
    if rows is None:
        return None
    return [rows[s] for s in sorted(rows)]


def usable_pair(a, b):
    """Both rows have a clock, a gauge reading, no external power, and time moved on."""
    for r in (a, b):
        if r["epoch"] <= 0 or r["battery"] != 1 or r["bat_mah"] <= 0:
            return False
    return b["epoch"] > a["epoch"]


def powered(a, b):
    return any(r["charging"] or r["mains"] for r in (a, b))


def mean(values):
    return sum(values) / len(values) if values else None


def analyze(rows):
    wakes = [r for r in rows if r["type"] == "wake"]
    sleeps = [r for r in rows if r["type"] == "sleep"]
    epochs = [r["epoch"] for r in rows if r["epoch"] > 0]
    st = {
        "records": len(rows), "wakes": len(wakes), "sleeps": len(sleeps),
        "first_epoch": min(epochs) if epochs else 0,
        "last_epoch": max(epochs) if epochs else 0,
        "causes": {},
        "sleep_mah": 0, "sleep_hours": 0.0, "sleep_pairs": 0, "sleep_skipped": 0,
        "awake_mah": 0, "awake_minutes": 0.0, "awake_pairs": 0, "awake_skipped": 0,
        "gaps": [],
    }
    st["span_hours"] = (st["last_epoch"] - st["first_epoch"]) / 3600
    for r in wakes:
        st["causes"][r["cause"]] = st["causes"].get(r["cause"], 0) + 1
    awake = [r["awake_ms"] for r in sleeps]
    st["awake_mean_s"] = mean(awake) / 1000 if awake else None
    st["awake_max_s"] = max(awake) / 1000 if awake else None
    st["sleep_avg_ma"] = mean([r["avg_ma"] for r in sleeps if r["battery"] == 1])
    st["wake_avg_ma"] = mean([r["avg_ma"] for r in wakes if r["battery"] == 1])

    for i, r in enumerate(rows):
        prev = rows[i - 1] if i > 0 else None
        adjacent = prev is not None and prev["seq"] == r["seq"] - 1
        if r["type"] == "wake" and i > 0 and not (adjacent and prev["type"] == "sleep"):
            st["gaps"].append(r)  # the first record has no known history
        if not adjacent or not usable_pair(prev, r):
            continue
        if prev["type"] == "sleep" and r["type"] == "wake":
            if powered(prev, r) or r["bat_mah"] > prev["bat_mah"]:
                st["sleep_skipped"] += 1
                continue
            st["sleep_mah"] += prev["bat_mah"] - r["bat_mah"]
            st["sleep_hours"] += (r["epoch"] - prev["epoch"]) / 3600
            st["sleep_pairs"] += 1
        elif prev["type"] == "wake" and r["type"] == "sleep":
            if powered(prev, r) or r["bat_mah"] > prev["bat_mah"]:
                st["awake_skipped"] += 1
                continue
            minutes = (r["awake_ms"] / 60000 if r["awake_ms"] > 0
                       else (r["epoch"] - prev["epoch"]) / 60)
            st["awake_mah"] += prev["bat_mah"] - r["bat_mah"]
            st["awake_minutes"] += minutes
            st["awake_pairs"] += 1
    st["mah_per_sleep_hour"] = (st["sleep_mah"] / st["sleep_hours"]
                                if st["sleep_hours"] > 0 else None)
    st["mah_per_awake_minute"] = (st["awake_mah"] / st["awake_minutes"]
                                  if st["awake_minutes"] > 0 else None)
    return st


def iso(epoch):
    if epoch <= 0:
        return "unknown"
    return datetime.datetime.fromtimestamp(epoch, datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


def fmt(value, spec=".2f"):
    return "n/a" if value is None else format(value, spec)


def report(st):
    out = [
        f"Span:      {iso(st['first_epoch'])} .. {iso(st['last_epoch'])} ({st['span_hours']:.2f} h)",
        f"Records:   {st['records']} ({st['wakes']} wakes, {st['sleeps']} sleeps)",
        "",
        "Wakes per cause:",
    ]
    for cause, n in sorted(st["causes"].items(), key=lambda kv: (-kv[1], kv[0])):
        rate = f"  {n / st['span_hours']:.2f}/h" if st["span_hours"] > 0 else ""
        out.append(f"  {cause or '?':<10} {n:5d}{rate}")
    out += [
        "",
        f"Awake time: mean {fmt(st['awake_mean_s'], '.1f')} s, max {fmt(st['awake_max_s'], '.1f')} s",
        "",
        f"Sleep drain: {fmt(st['mah_per_sleep_hour'], '.3f')} mAh per sleep hour "
        f"({st['sleep_mah']} mAh over {st['sleep_hours']:.2f} h, {st['sleep_pairs']} pairs, "
        f"{st['sleep_skipped']} skipped: charging/mains/charge rose)",
        f"Awake drain: {fmt(st['mah_per_awake_minute'], '.3f')} mAh per awake minute "
        f"({st['awake_mah']} mAh over {st['awake_minutes']:.2f} min, {st['awake_pairs']} pairs, "
        f"{st['awake_skipped']} skipped: charging/mains/charge rose)",
        f"Mean avg_ma: {fmt(st['sleep_avg_ma'], '.1f')} mA at sleep entry, "
        f"{fmt(st['wake_avg_ma'], '.1f')} mA at wake",
        "",
        f"Wakes without a preceding sleep record: {len(st['gaps'])}",
    ]
    for r in st["gaps"][:MAX_GAPS_LISTED]:
        out.append(f"  seq {r['seq']:>6}  {iso(r['epoch'])}  {r['cause']}")
    if len(st["gaps"]) > MAX_GAPS_LISTED:
        out.append(f"  ... {len(st['gaps']) - MAX_GAPS_LISTED} more")
    return "\n".join(out) + "\n"


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("capture", nargs="?", default="-", help="serial capture file, '-' = stdin (default)")
    args = ap.parse_args(argv)
    if args.capture == "-":
        rows = parse(sys.stdin)
    else:
        with open(args.capture, encoding="utf-8", errors="replace") as f:
            rows = parse(f)
    if rows is None:
        print("error: no powerlog header found in the capture", file=sys.stderr)
        return 1
    if not rows:
        print("error: powerlog header found but no records after it", file=sys.stderr)
        return 1
    sys.stdout.write(report(analyze(rows)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
