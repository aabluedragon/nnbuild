#!/usr/bin/env python3
"""Check wall smoke and moving keycard use in Duke's two-player fixtures."""
import re
import sys
from pathlib import Path


def verify_switch(directory, log, trace):
    keys = [line.split() for line in (directory / "keys.txt").read_text().splitlines()]
    def pressed(scan):
        hits = [float(p[1]) for p in keys if p[:1] == ["K"] and p[2:] == ["down", scan]]
        if len(hits) != 1:
            sys.exit(f"FAIL expected one keydown for {scan} in {directory}")
        return hits[0]

    start, use = pressed("26"), pressed("8")  # W, E
    frames, hand = [], []
    for line in trace:
        p = line.split()
        if p[:1] == ["F"]:
            frames.append((float(p[1]), int(p[3])))
        elif p[:1] == ["A"]:
            hand.append((float(p[1]), int(p[2]), int(p[3])))
    if not hand or not 0 <= hand[0][0] - use <= 250:
        sys.exit(f"FAIL keycard animation missing or late in {directory}")
    if hand[0][1] > 4 or hand[-1][1] < 12 or any(b[1] < a[1] for a, b in zip(hand, hand[1:])):
        sys.exit(f"FAIL keycard animation restarted or incomplete in {directory}")

    # Both times here come from timerGetTicks(), including its 32-bit wrap.
    # Only the confirmed commands can change the switch at animation step 12.
    switches = [tuple(map(int, row)) for row in re.findall(
        r"match turns switch (\d+) \(sprite\) at tick (\d+), (\d+) ms", log)]
    if not switches or not any(s == switches[0][0] and t == switches[0][1] + 11
                               for s, t, _ in switches):
        sys.exit(f"FAIL no confirmed card use and activation in {directory}")
    lead = (switches[0][2] - hand[0][2]) & 0xffffffff
    if lead >= 0x80000000:
        sys.exit(f"FAIL keycard was only shown after confirmation in {directory}")

    # All starts face east. Forward inertia may subside but the predicted
    # stop must not push the camera back to an old position.
    before = [x for t, x in frames if t <= start]
    walk = [x for t, x in frames if start < t <= hand[0][0] + 40]
    path = [x for t, x in frames if use - 150 <= t <= hand[0][0] + 500]
    if not before or not walk or max(walk) - before[-1] < 32 or len(path) < 4:
        sys.exit(f"FAIL client did not approach the slot in {directory}")
    peak = path[0]
    back = 0
    for x in path:
        peak = max(peak, x)
        back = max(back, peak - x)
    if back > 24:
        sys.exit(f"FAIL keycard use pulled the camera back {back} units in {directory}")
    print(f"PASS keycard shown {hand[0][0] - use:.1f} ms after Use, {lead} ms before confirmation, "
          f"activated 11 ticks later, largest pullback {back} units")


def verify(directory, card=False, taps=False, voices=False):
    log = (directory / "player/out.txt").read_text(errors="replace")
    host = (directory / "host/out.txt").read_text(errors="replace")
    for peer, text, pattern in (("host", host, r"(\d+) ticks? of players differed"),
                                ("client", log, r"(\d+) ticks? differed from the host")):
        counts = re.findall(pattern, text)
        if not counts or any(map(int, counts)):
            sys.exit(f"FAIL {peer} state stream missing or inconsistent in {directory}")
    # timeout can stop the client halfway through writing the final line.
    # Check every complete record, including the first frame after a join.
    trace = (directory / "trace.txt").read_text().rpartition("\n")[0].splitlines()
    # The room has a flat floor at 0 and a ceiling at -160 units. Before
    # the first simulation tick both cached heights were 0, placing the
    # camera at -156 instead of the player start for one or more frames.
    frames = [line.split() for line in trace if line.startswith("F ")]
    if not frames or any(len(frame) < 6 or int(frame[5]) < -(64 << 8) for frame in frames):
        sys.exit(f"FAIL camera jumped above the spawn in {directory}")
    if card:
        return verify_switch(directory, log, trace)

    # One trigger, one pellet hitting a solid wall. In this room there
    # are no actors to bleed or break, and no other source of smoke.
    events = {"shown": {}, "matched": {}}
    puff = None
    drawn = set()
    seen = set()
    visible = 0
    for line in log.splitlines():
        event = re.match(r"zeroping (shown|matched|missed): tick (\d+) key (1:2595|3:0) shown for (-?\d+) ", line)
        if event:
            action, tick, key, preview = event.groups()
            if action == "missed" or (tick, key) in events[action]:
                sys.exit(f"FAIL missed or repeated impact in {directory}: {line}")
            events[action][tick, key] = preview
            if action == "shown" and key == "3:0":
                puff = preview
        if line.startswith("tswatch:"):
            fields = line.split()
            # ZpDraw uses a free slot for the projected impact. The last
            # slot is always free on this map. A real SMALLSMOKE actor
            # means a projected impact was missed or duplicated.
            if puff is None or int(fields[5]) != 16383 or fields[14] != "0":
                sys.exit(f"FAIL unexpected smoke source in {directory}: {line}")
            # Two projected sprites can share the scratch slot. One shot
            # may still be visible as the next one hits. On older builds
            # without a per-sprite origin keep the single-puff check.
            origin = fields[18] if fields[17:18] == ["preview"] else puff
            if events["shown"].get((origin, "3:0")) != origin:
                sys.exit(f"FAIL smoke from an unknown shot in {directory}: {line}")
            if (fields[2], origin) in drawn:
                sys.exit(f"FAIL two smoke sprites for one shot in {directory}: {line}")
            drawn.add((fields[2], origin))
            visible += 1
            seen.add(origin)

    # A host may confirm a shot on a different tick. It still has to
    # match the same single preview for the shot and the impact together.
    for action, records in events.items():
        shots = {tick: preview for (tick, key), preview in records.items() if key == "1:2595"}
        puffs = {tick: preview for (tick, key), preview in records.items() if key == "3:0"}
        if shots != puffs or len(shots) != len(seen) or set(shots.values()) != seen:
            sys.exit(f"FAIL {action} shots, impacts and rendered previews differ in {directory}")
    if taps:
        clicks = sum(line.split()[2:] == ["down", "513"]
                     for line in (directory / "keys.txt").read_text().splitlines())
        if clicks != 12 or clicks != len(seen):
            sys.exit(f"FAIL {clicks} quick presses produced {len(seen)} confirmed shots in {directory}")
    if len(seen) < 6:
        sys.exit(f"FAIL too few confirmed and visible wall shots in {directory}")
    audio = ""
    if voices:
        # A shot can be confirmed directly by the weapon code or by the
        # world preview. Count the mixer's actual starts in both paths.
        started = re.findall(r"^Local voice started: sound 3 mode \d+ at (\d+) ms$", log, re.M)
        if len(started) != len(seen):
            sys.exit(f"FAIL {len(seen)} shots produced {len(started)} pistol sounds in {directory}")
        if taps:
            # Each physical click has its own sound. A double followed
            # by a silent shot would pass a total-count test.
            per_click = {}
            press = None
            for line in log.splitlines():
                trigger = re.match(r"Local trigger: input (\d+) weapon 1 ", line)
                if trigger:
                    press = trigger[1]
                    per_click[press] = 0
                if line.startswith("Local voice started: sound 3 "):
                    if press is None:
                        sys.exit(f"FAIL pistol sound before the first trigger in {directory}")
                    per_click[press] += 1
            if len(per_click) != len(seen) or any(count != 1 for count in per_click.values()):
                sys.exit(f"FAIL expected one sound per trigger in {directory}, got {per_click}")
        audio = f"{len(started)} sounds, "
    print(f"PASS {len(seen)} confirmed pistol shots, {len(seen)} visible smoke effects, "
          f"{audio}{visible} rendered samples, no repeated impact")


if __name__ == "__main__":
    verify(Path(sys.argv[1]), card="--card" in sys.argv[2:], taps="--taps" in sys.argv[2:],
           voices="--voices" in sys.argv[2:])
