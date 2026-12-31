#!/usr/bin/env python3
"""Duke64 heat-seeking rocket in the generated two-player room."""
import math
import os
import re
import sys


def require(ok, message):
    if not ok:
        raise SystemExit(f"FAIL Duke64 guidance: {message}")


ally = os.getenv("PR_SEEK_ALLY") == "1"
missiles = {}
lights = {}
smoke = set()
smoke_frames = set()
targets = []
picture = confirmation = None
states = 0
with open(sys.argv[1], errors="replace") as log:
    for line in log:
        if line.startswith("ahead: picture at "):
            picture = float(line.split()[3])
        elif "continues flight of" in line and "tile 2605 " in line:
            confirmation = picture
        elif "State stream:" in line and "ticks differed" in line:
            require(not re.search(r"; [1-9]\d* ticks differed", line), line.strip())
            states += 1
        elif line.startswith("tswatch:"):
            fields = line.split()
            stamp = float(fields[2])
            tile, status = int(fields[11]), int(fields[14])
            xyz = tuple(map(int, fields[7:10]))
            if status == 10:
                targets.append(xyz)
            elif status == 4:
                require(stamp not in missiles, "duplicate missile")
                missiles[stamp] = (picture, xyz)
            elif tile == 3845:
                require(stamp not in lights, "duplicate light")
                lights[stamp] = xyz
            elif 3659 <= tile <= 3667:
                # Each puff stays at a different point on the spiral.
                puff = (stamp, xyz[:2])
                require(puff not in smoke, f"duplicate smoke at {puff}")
                smoke.add(puff)
                smoke_frames.add(tile)

require(states and len(missiles) > 25, "missing state stream or missile frames")
require(targets, "missing second player")
if not ally:
    require(abs(targets[-1][1] - targets[0][1]) > 4500, "target failed to strafe")
first, origin = next(iter(missiles.values()))
require(confirmation is not None and first < confirmation, "no local flight before confirmation")
require(abs(origin[0]) > 6800, f"missed the muzzle at {origin}")
require(lights.keys() <= missiles.keys(), "orphan missile light")
previous = None
turns = direction = 0
for stamp, (now, pos) in missiles.items():
    if ally:
        # With no enemy the spiral stays near its original axis, even
        # during the first local prediction before the host replies.
        require(abs(pos[1] - origin[1]) < 400, f"steered toward a teammate at {pos}")
    if now - first > 34:
        # The mod biases its light one unit away from the viewer.
        require(stamp in lights and all(abs(a-b) <= 1 for a, b in zip(lights[stamp], pos)),
                f"detached light at {stamp}")
    if previous:
        then, old = previous
        dx, dy, dz = (a - b for a, b in zip(pos, old))
        # 322 units per 30 Hz tick, with z in sixteenths. A correction
        # used to move the rocket sideways by 700 units in a single draw.
        distance = math.sqrt(dx*dx + dy*dy + (dz/16)**2)
        require(abs(distance - 9.66 * (now - then)) < 100, f"jump of {distance:.0f} in {now-then:.1f} ms")
        if abs(dz) > 20:
            turns += int(direction * dz < 0)
            direction = dz
    previous = now, pos

require(turns >= 5, "lost the scripted spiral")
if ally:
    require(abs(pos[0]) > 22000, f"did not reach the opposite wall at {pos}")
else:
    require(math.hypot(pos[0] - targets[-1][0], pos[1] - targets[-1][1]) < 1600,
            f"did not follow the moving target to {targets[-1]}, ended at {pos}")
require(len(smoke_frames) == 9, f"incomplete smoke animation {sorted(smoke_frames)}")
mode = "ignored ally" if ally else "tracked opponent"
print(f"PASS Duke64 {mode}, {len(missiles)} frames, {turns} vertical turns, light attached, smoke animated")
