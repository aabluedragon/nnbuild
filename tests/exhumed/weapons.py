#!/usr/bin/env python3
"""Read the player's log from the PowerSlave weapon scenarios in tests/sw/prediction.sh."""
import re
import sys
from pathlib import Path


def check_stairs(log):
    # With acceleration over and the trigger released, the player should
    # walk straight through all 26 steps in both directions. Check both the
    # phase and the radius of the actual sway used by DrawWeapons.
    x = sector = previous = None
    crossings = {1: set(), -1: set()}
    frames = 0
    worst = 0
    for line in log.splitlines():
        if line.startswith("viewlog:"):
            fields = line.split()
            x, sector = int(fields[8]), int(fields[11])
        elif line.startswith("boblog:") and x is not None:
            fields = line.split()
            angle, speed = int(fields[5]), int(fields[7])
            if previous and 1 <= sector <= 25:
                px, old_angle, old_speed = previous
                delta = ((angle - old_angle + 1024) & 2047) - 1024
                if delta < -2:
                    sys.exit(f"FAIL weapon reversed direction in sector {sector} ({delta})")
                worst = max(worst, abs(speed - old_speed))
                if x != px:
                    crossings[1 if x > px else -1].add(sector)
                frames += 1
            previous = x, angle, speed
    counts = [len(sectors) for sectors in crossings.values()]
    if min(counts) < 22 or worst > 12:
        sys.exit(f"FAIL stair traversal {counts}, maximum change in sway speed {worst}")
    print(f"PASS stairs, {frames} frames, {counts} sectors each way, maximum change in sway speed {worst}")


def check_cobra(log):
    playing = {}
    durations = []
    for at, event, owner in re.findall(r"([\d.]+)s INFO\| Cobra sound: (start|stop) (\d+)", log):
        if event == "start" and owner not in playing:
            playing[owner] = float(at)
        elif event == "stop" and owner in playing:
            durations.append(round(1000 * (float(at) - playing.pop(owner))))
        else:
            sys.exit(f"FAIL unexpected cobra {event} for {owner}")
    # Recoil adds a little distance to each successive shot. All three
    # impacts are within earshot, well before the next trigger.
    if playing or len(durations) != 3 or not all(275 <= d <= 850 for d in durations):
        sys.exit(f"FAIL cobra durations {durations} ms, still playing {list(playing)}")
    # No movement input. Three kicks of 1,037 units, no forward lurch
    # when the match catches up or the 256-tick history wraps.
    xs = [int(line.split()[8]) for line in log.splitlines() if line.startswith("viewlog:")]
    if not xs or abs(xs[0] - xs[-1] - 3111) > 8:
        sys.exit("FAIL expected three staff kicks")
    drift = sum(max(0, b - a) for a, b in zip(xs, xs[1:]))
    if drift > 32:
        sys.exit(f"FAIL recoil moved the camera forward {drift} units")
    print(f"PASS cobra, three shots, loop durations {durations} ms, forward drift {drift}")


def check_wheel(log):
    path = []
    for weapon in re.findall(r"^weapon drawn: (\d+)", log, re.M):
        if not path or path[-1] != weapon:
            path.append(weapon)
    # Start on sword, step forward twice, back twice, then wrap both ways.
    if "".join(path[-7:]) != "0121020":
        sys.exit(f"FAIL wheel selected {path}")
    print("PASS wheel, both directions and wraparound", path)


if __name__ == "__main__":
    text = Path(sys.argv[2]).read_text(errors="replace")
    if "states came and" not in text or re.search(r"[1-9]\d* ticks differed", text):
        sys.exit("FAIL expected a synchronized multiplayer session")
    {"stairs": check_stairs, "cobra": check_cobra, "wheel": check_wheel}[sys.argv[1]](text)
