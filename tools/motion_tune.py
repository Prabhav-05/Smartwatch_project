"""Tune the watch's step counter and raise to wake on recorded sessions.

usage: motion_tune.py REPLAY_EXE SESSION [SESSION ...]
  REPLAY_EXE  firmware/test/motion_replay built for this computer
  SESSION     recording.csv:what=count[,what=count]   (what: steps, raises, flicks)

  e.g. motion_tune.py ./motion_replay walk.csv:steps=100,raises=0 \\
           raise.csv:raises=15 desk.csv:steps=0,raises=0

Recordings come from the watch's recorder (serial r / x / y, docs/POWER.md).
Prints how the current settings do, the best step and raise settings found,
and the config.h lines to use them.
"""
import itertools
import os
import re
import subprocess
import sys

CONFIG_H = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "firmware", "smartwatch", "config.h")

STEP_GRID = {
    "stepMinMg": [100, 130, 160, 180, 220, 260, 320],
    "stepPeakFracPct": [30, 40, 50, 60],
    "stepConfirm": [4, 6, 8],
    "stepRhythmPct": [25, 35, 45],
}
FLICK_GRID = {
    "flickAwayCosPct": [30, 40, 50, 60],
    "flickMaxMs": [300, 350, 450, 550, 700],
}
RAISE_GRID = {
    "raiseViewCosPct": [80, 84, 87, 90],
    "raiseAwayCosPct": [55, 64, 72],
    "raiseSettleMs": [120, 200, 240, 320],
    "raiseWindowMs": [1000, 1500, 2000],
}
CONFIG_NAMES = {
    "stepMinMg": "STEP_MIN_MG", "stepPeakFracPct": "STEP_PEAK_FRAC_PCT",
    "stepConfirm": "STEP_CONFIRM", "stepRhythmPct": "STEP_RHYTHM_PCT",
    "raiseViewCosPct": "RAISE_VIEW_COS_PCT", "raiseAwayCosPct": "RAISE_AWAY_COS_PCT",
    "raiseSettleMs": "RAISE_SETTLE_MS", "raiseWindowMs": "RAISE_WINDOW_MS",
    "flickAwayCosPct": "FLICK_AWAY_COS_PCT", "flickMaxMs": "FLICK_MAX_MS",
}
LINE = re.compile(r"^(.*): samples=\d+ seconds=[\d.]+ steps=(\d+) raises=(\d+) wristdowns=(\d+) flicks=(\d+)$")


def parse_sessions(args):
    sessions = []
    for a in args:
        path, _, truth = a.rpartition(":")
        if not path or "=" not in truth:
            sys.exit(f"bad session {a!r}: want file.csv:steps=100,raises=0")
        want = {}
        for kv in truth.split(","):
            k, v = kv.split("=")
            if k not in ("steps", "raises", "flicks"):
                sys.exit(f"unknown count {k!r} in {a!r}")
            want[k] = int(v)
        sessions.append((path, want))
    return sessions


def replay(exe, sessions, params):
    cmd = [exe] + [f"--{k}={v}" for k, v in params.items()] + [p for p, _ in sessions]
    out = subprocess.run(cmd, capture_output=True, text=True, check=True).stdout
    got = {}
    for line in out.splitlines():
        m = LINE.match(line.strip())
        if m:
            got[m.group(1)] = {"steps": int(m.group(2)), "raises": int(m.group(3)),
                               "wristdowns": int(m.group(4)), "flicks": int(m.group(5))}
    return got


def score(sessions, got, what):
    """Lower is better: relative error on step counts, missed/extra raises."""
    total = 0.0
    for path, want in sessions:
        if what not in want:
            continue
        g, w = got[path][what], want[what]
        if what == "steps":
            total += abs(g - w) / max(w, 20)
        else:
            total += abs(g - w) * (2.0 if w == 0 else 1.0)  # a false wake costs battery and annoys
    return total


def report(sessions, got):
    for path, want in sessions:
        g = got[path]
        wants = ", ".join(f"{k} {g[k]}/{v}" for k, v in want.items())
        print(f"  {path}: {wants}  (wrist-down sleeps {g['wristdowns']})")


def current_settings():
    """The values in config.h now, to break ties towards them."""
    text = open(CONFIG_H, encoding="utf-8").read()
    out = {}
    for key, define in CONFIG_NAMES.items():
        m = re.search(rf"^#define\s+{define}\s+(\d+)", text, re.M)
        if m:
            out[key] = int(m.group(1))
    return out


def sweep(exe, sessions, grid, what, current):
    keys = list(grid)
    results = []
    for combo in itertools.product(*(grid[k] for k in keys)):
        params = dict(zip(keys, combo))
        # Equal scores: prefer the smallest change from today's settings.
        change = sum(abs(v - current[k]) / max(current[k], 1) for k, v in params.items() if k in current)
        results.append((score(sessions, replay(exe, sessions, params), what), change, params))
    results.sort(key=lambda r: (r[0], r[1]))
    return [(s, p) for s, _, p in results]


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    exe, sessions = sys.argv[1], parse_sessions(sys.argv[2:])
    print("Current settings:")
    report(sessions, replay(exe, sessions, {}))

    best = {}
    current = current_settings()
    for what, grid in (("steps", STEP_GRID), ("raises", RAISE_GRID), ("flicks", FLICK_GRID)):
        if not any(what in w for _, w in sessions):
            continue
        results = sweep(exe, sessions, grid, what, current)
        print(f"\nBest {what} settings (score: lower is better):")
        for s, params in results[:5]:
            print(f"  {s:6.3f}  " + " ".join(f"{k}={v}" for k, v in params.items()))
        best.update(results[0][1])

    print("\nWith the best of both:")
    report(sessions, replay(exe, sessions, best))
    print("\nconfig.h:")
    for k, v in best.items():
        print(f"  #define {CONFIG_NAMES[k]} {v}")


if __name__ == "__main__":
    main()
