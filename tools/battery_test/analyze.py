"""Estimate battery life from a battery_test.py CSV.

usage: analyze.py [CSV]   (default: the newest v3_*.csv next to this script)
Uses the firmware's LiPo voltage curve (protocol_parse.h) to turn the
smoothed battery millivolts into charge %, skips the first hour after USB
was unplugged (the voltage settles down from the charging level, which
looks like fast drain), and fits a straight line through the rest.
"""
import csv
import glob
import os
import sys
import re
from pathlib import Path
from functools import lru_cache

HEADER = Path(__file__).resolve().parents[2] / "firmware" / "smartwatch" / "protocol_parse.h"


@lru_cache(maxsize=1)
def load_curve():
    """Read the firmware's actual table instead of maintaining a divergent copy."""
    source = HEADER.read_text(encoding="utf-8")
    function = source.split("inline int lipoPercentFromMv", 1)[1]
    values = {}
    for name in ("MV", "PCT"):
        match = re.search(r"\b" + name + r"\[\]\s*=\s*\{([^}]+)\}", function)
        if not match:
            raise ValueError(f"Firmware battery table {name} not found in {HEADER}")
        values[name] = [int(v) for v in re.findall(r"-?\d+", match.group(1))]
    mv, pct = values["MV"], values["PCT"]
    if len(mv) != len(pct) or len(mv) < 2 or any(a >= b for a, b in zip(mv, mv[1:])):
        raise ValueError("Invalid firmware battery calibration table")
    return mv, pct


SETTLE_H = 1.0


def soc(mv):
    MV, PCT = load_curve()
    if mv <= MV[0]:
        return 0.0
    if mv >= MV[-1]:
        return 100.0
    for i in range(1, len(MV)):
        if mv <= MV[i]:
            return PCT[i - 1] + (mv - MV[i - 1]) * (PCT[i] - PCT[i - 1]) / (MV[i] - MV[i - 1])
    return 100.0


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    if len(sys.argv) > 1 and sys.argv[1] in ("-h", "--help"):
        print(__doc__)
        return
    candidates = glob.glob(os.path.join(here, "*.csv"))
    if len(sys.argv) <= 1 and not candidates:
        raise SystemExit("No battery CSV found; pass a battery_test.py output file")
    path = sys.argv[1] if len(sys.argv) > 1 else max(candidates, key=os.path.getmtime)
    rows = [r for r in csv.DictReader(open(path)) if r["battery_mv"] not in ("", "0")]
    if len(rows) < 2:
        sys.exit("not enough data yet")
    t = [float(r["elapsed_h"]) for r in rows]
    mv = [int(r["battery_mv"]) for r in rows]
    s = [soc(v) for v in mv]
    print(f"{os.path.basename(path)}: {len(rows)} samples over {t[-1] - t[0]:.2f} h")
    print(f"  start {mv[0]} mV ({s[0]:.0f}%)   now {mv[-1]} mV ({s[-1]:.0f}%)")

    use = [(ti, si) for ti, si in zip(t, s) if ti - t[0] >= SETTLE_H]
    if len(use) < 10:
        print(f"  need more than {SETTLE_H:.0f} h of data after the voltage settles for an estimate")
        return
    n = len(use)
    mt = sum(x for x, _ in use) / n
    ms = sum(y for _, y in use) / n
    sxx = sum((x - mt) ** 2 for x, _ in use)
    if not sxx:
        raise SystemExit("Samples need distinct elapsed times for a drain estimate")
    slope = sum((x - mt) * (y - ms) for x, y in use) / sxx  # % per hour (negative)
    last = rows[-1]
    print(f"  drain {-slope:.2f} %/h over the last {use[-1][0] - use[0][0]:.1f} h")
    if slope < 0:
        full = 100 / -slope
        left = s[-1] / -slope
        print(f"  => a full charge lasts ~{full:.0f} h ({full / 24:.1f} days); ~{left:.0f} h left now")
        print(f"     (about {450 * -slope / 100:.1f} mA average from the 450 mAh cell)")
    up_h = max(int(last["uptime_s"]) / 3600, 1e-9)
    print(f"  screen on {int(last['screen_on_s']) / 60:.0f} min, AOD {int(last['aod_min'])} min,"
          f" off {int(last['off_min'])} min in {up_h:.1f} h of uptime")
    print(f"  glances {last['glances']}, notifications {last['notifications']},"
          f" loop wakes {int(last['loop_wakes']) / up_h / 3600:.1f}/s, link {last['conn_interval_ms']} ms")
    print("  Note: the voltage-to-% curve is approximate, so treat this as an estimate; the")
    print("  real answer is running until the watch dies.")


if __name__ == "__main__":
    main()
