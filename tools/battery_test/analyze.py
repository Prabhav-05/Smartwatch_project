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

MV = [3270, 3610, 3690, 3710, 3730, 3750, 3770, 3790, 3800, 3820, 3840,
      3850, 3870, 3910, 3950, 3980, 4020, 4080, 4110, 4150, 4200]
PCT = list(range(0, 101, 5))
SETTLE_H = 1.0


def soc(mv):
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
    path = sys.argv[1] if len(sys.argv) > 1 else max(glob.glob(os.path.join(here, "v3_*.csv")), key=os.path.getmtime)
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
