#!/usr/bin/env python3
"""Check rendered SW pickup text, tint and both halves of weapon changes."""
from pathlib import Path
import sys

root = Path(sys.argv[1])
clock = next(line.split() for line in (root / "trace.txt").open() if line.startswith("T "))
offset = float(clock[1]) - float(clock[2])
presses = [(float(t) - offset, int(key)) for _, t, direction, key in
           map(str.split, (root / "keys.txt").read_text().splitlines()) if direction == "down"]
panels, ages, strengths = [], [], []
for line in (root / "player/out.txt").open(errors="replace"):
    fields = line.split()
    if line.startswith("panel:"):
        panels.append((float(fields[2]), fields[5], int(fields[7]), int(fields[10])))
    if line.startswith("info:") and "UZI" in line.upper():
        ages.append(int(fields[6]))
        if int(fields[8]) == 144:
            strengths.append(int(fields[10]))

assert ages and ages[0] < 200 and 2800 < ages[-1] < 3000, "missing or short pickup notice"
assert all(0 <= b-a < 200 for a, b in zip(ages, ages[1:])), "pickup vanished or restarted"
assert strengths and max(strengths) == 2, "wrong or missing pickup flash"
assert len(presses) == 5, "incomplete weapon input"
old = 2004  # spawned with Uzis
latencies = []
for pressed, key in presses:
    new = {30: 2080, 31: 2130, 33: 2004}[key]  # sword, stars, Uzis
    frames = [(t-pressed, mode, tile, y) for t, mode, tile, y in panels if 0 <= t-pressed < 1100]
    lowered = [dt for dt, mode, tile, y in frames if mode == "switch" and tile == old and y > 208]
    assert lowered and lowered[0] < 110, (old, new, "late retraction", lowered[:1])
    raised = [dt for dt, mode, tile, y in frames if tile == new and y <= 208]
    assert raised and not any(tile == old and dt > raised[0] for dt, _, tile, _ in frames), "weapon played twice"
    latencies.append(round(lowered[0]))
    old = new
print("PASS SW pickup through %d ms, tint %d, switch response (ms) %s" % (ages[-1], max(strengths), latencies))
