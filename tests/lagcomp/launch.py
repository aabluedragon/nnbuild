#!/usr/bin/env python3
"""Check actual rendered poses, including the first server-confirmed pictures."""
import math
import os
import re
import sys

game, path, *mode = sys.argv[1:]
throw = mode == ["throw"]
stars = game == "sw"
tile = 26 if throw else (2102 if stars else 2605)
launches = []
confirmed = []
late = set()
smoke = {}
missiles = {}
camera = None
picture_ms = None
voices = 0

def fail(message):
    sys.exit(f"FAIL {game} {message} in {path}")

with open(path, errors="replace") as log:
    for line in log:
        if line.startswith("ahead: picture at "):
            picture_ms = float(line.split()[3])
        elif line.startswith("viewlog:") and " xy " in line:
            camera = tuple(map(int, line.split(" xy ")[1].split()[:2]))
            # The predictor chooses the pose before drawing the room. Older
            # logs only have the camera sample, also before the room draw.
            camera_ms = picture_ms if picture_ms is not None else float(line.split()[2])
            picture_ms = None
        elif line.startswith("Local voice started: sound 7 "):
            voices += 1
        elif line.startswith("zeroping shown:"):
            shot = re.search(r"tick (\d+) key 8:(\d+) ", line)
            if shot and int(shot[2]) == tile:
                if not launches or launches[-1][0] != shot[1]:
                    launches.append((shot[1], {}))
        elif line.startswith("ahead: late launch "):
            shot = re.search(r"at tick (\d+) tile (\d+) ", line)
            if shot and int(shot[2]) == tile:
                late.add(shot[1])
                if not launches or launches[-1][0] != shot[1]:
                    launches.append((shot[1], {}))
        elif throw and line.startswith(("ahead: sprite ", "ahead: restored sprite ")):
            handoff = re.search(r"continues flight of \d+ tile 26 at tick (\d+) \(\+0\)", line)
            if handoff:
                confirmed.append(handoff[1])
        elif line.startswith("tswatch:") and launches and camera:
            s = line.split()
            ms = float(s[2])
            if not throw and not stars and 2329 <= int(s[11]) <= 2335:
                # The previous rocket's last puff can outlive the next
                # muzzle flash. Only compare each puff with its own parent.
                if s[19:20] != ["maker"]:
                    fail("missing smoke parent in sprite trace")
                smoke.setdefault((ms, s[20]), []).append(int(s[7]) - camera[0])
                continue
            # Thrown explosives are actors. Ignore the stationary pickups.
            if s[14] != ("1" if throw else "4"):
                continue
            # The stationary shooter looks along the test lane. A raw
            # unanimated rocket uses 2605 and faces the wrong way.
            if not throw and not stars and int(s[11]) != 2611:
                fail(f"incorrect rocket view tile {s[11]} at {s[2]} ms")
            missiles[ms] = s[5], camera_ms
            distance = math.hypot(int(s[7]) - camera[0], int(s[8]) - camera[1])
            launches[-1][1].setdefault(ms, []).append(distance)

if len(launches) != (3 if throw else (4 if stars else 5)):
    fail(f"unexpected number of volleys ({len(launches)})")
if throw and confirmed != [tick for tick, _ in launches]:
    fail(f"incorrect explosive handoffs at ticks {confirmed}")
if not throw and not stars and os.getenv("PR_VOICES") == "1" and voices != len(launches):
    fail(f"heard {voices} RPG sounds for {len(launches)} launches")
samples = 0
for tick, frames in launches:
    if not frames:
        fail(f"no visible flight from tick {tick}")
    first = next(iter(frames.values()))
    if throw:
        # Both games release at 256 units, even on a fully charged throw.
        if len(first) != 1 or abs(first[0] - 256) > 3:
            fail(f"incorrect initial throw at tick {tick}: {first}")
    elif stars:
        # SW actually spawns a spread of three, 750 units ahead of the eye.
        if len(first) != 3 or any(abs(d - 750) > 4 for d in first):
            fail(f"incorrect initial star spread at tick {tick}: {first}")
        if any(len(d) > 3 for d in frames.values()):
            fail(f"duplicate stars at tick {tick}")
        # All three travel through open space here. Stop checking forward
        # movement before the first wall, where they can ricochet.
        nearest = min(first)
        for ms, distance in frames.items():
            if min(distance) < nearest - 32:
                fail(f"star returned toward the hand at {ms} ms")
            nearest = min(distance)
            if max(distance) >= 2500:
                break
    else:
        if not (first[0] < 128 and max(d[0] for d in frames.values()) > 9000):
            fail(f"incomplete flight at tick {tick}")
        previous = None
        trail = 0
        for ms, distance in frames.items():
            if len(distance) != 1:
                fail(f"duplicate rocket at {ms} ms")
            missile, pose_ms = missiles[ms]
            puffs = smoke.get((ms, missile))
            if puffs:
                trail += 1
                if len(set(puffs)) != len(puffs):
                    fail(f"duplicate puff in the straight rocket trail at {ms} ms")
                ahead = max(puffs) - distance[0]
                if ahead > 32:
                    fail(f"smoke leads the rocket by {ahead:.0f} units at {ms} ms")
            if previous:
                # Keep the sprite pass as the smoke/rocket pairing key, but
                # don't charge one frame's room draw time to the next step.
                dt, dx = pose_ms - previous[0], distance[0] - previous[1]
                # A rocket travels 320 units/tick. Allow a full tick of
                # phase noise plus render scheduling, never a lag-sized jump.
                if dx < -128 or dx > 9.6 * dt + 480:
                    fail(f"rocket moved {dx:.0f} units in {dt:.1f} ms at {ms} ms")
            previous = pose_ms, distance[0]
        if not trail:
            fail(f"missing smoke trail for rocket at tick {tick}")
    samples += len(frames)
if late and os.getenv("PR_CHECK_LATE") != "1":
    fail(f"{len(late)} launches needed the confirmed muzzle pose at ticks {sorted(late)}")
print(f"PASS {game} {len(launches)} launches and {samples} rendered frames ({len(late)} first drawn on confirmation)")
