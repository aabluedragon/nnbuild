#!/usr/bin/env python3
"""Compare the missiles actually created by all three Blood peers."""
import os
import re
import sys
from collections import Counter
from pathlib import Path


MISSILE = re.compile(r"projectile made: tick (\d+) tile (\d+) stat [45] type (\d+) velocity (-?\d+ -?\d+ -?\d+),")
PREDICTION = re.compile(r"zeroping (shown|matched): tick (\d+) key 8:(\d+) shown for (\d+)")


def check(directory, missile):
    def fail(reason):
        sys.exit(f"FAIL Blood projectile {missile} in {directory}: {reason}")

    def read(role):
        text = (directory / role / "out.txt").read_text(errors="replace")
        if "State stream:" not in text or re.search(r"[1-9]\d* ticks (?:of players )?differed|Missing sequence|Could not load QAV", text):
            fail(f"{role} did not stay in sync")
        launches = {}
        for tick, tile, kind, velocity in MISSILE.findall(text):
            if int(kind) != missile:
                continue
            # Two guns can fire on the same tick, and a correction may
            # replay that tick. Compare all distinct launches on it.
            launches.setdefault(int(tick), set()).add((tile, velocity))
        return text, launches

    _, host = read("host")
    target_log, target = read("target")
    log, shooter = read("shooter")
    shared = host.keys() & target.keys() & shooter.keys()
    if len(shared) < 3:
        fail(f"only {len(shared)} shared launch ticks")
    # A peer can leave before the next burst, or take an authoritative
    # state past a missile it never had to simulate.
    first, last = min(shared), max(shared)
    for role, text, launches in (("target", target_log, target), ("shooter", log, shooter)):
        if not re.search(r"\b[1-9]\d* jumps\b", text):
            missing = [t for t in host.keys() ^ launches.keys() if first <= t <= last]
            if missing:
                fail(f"{role} and host disagree about launch tick {min(missing)}")
    for tick in sorted(shared):
        if host[tick] != shooter[tick] or host[tick] != target[tick]:
            fail(f"tile or velocity differed on tick {tick}")
    if os.getenv("AKIMBO") == "1" and missile in (302, 306):
        if not any(t+1 in shared for t in shared):
            fail("never fired the second Tesla Cannon")
    tiles = {tile for t in shared for tile, _ in host[t]}
    if missile == 428:
        # A split creates new actors of the same type, owned by the
        # shooter. Only the weapon itself can take over a predicted shot.
        transfers = re.findall(r"ahead: sprite \d+ continues flight of \d+ tile (\d+) at tick (\d+)", log)
        transferred = {int(t) for tile, t in transfers if tile in tiles}
        if transferred - shooter.keys():
            fail(f"a fragment took over a launch at tick {min(transferred - shooter.keys())}")
        if len(shared & transferred) < 2 or not re.search(r"zeroping shown: tick \d+ key 11:3281\b", log):
            fail("did not exercise napalm splitting during predicted launches")
        if re.search(r"projectile caught up: tick \d+ player \d+ tile 3281 by [1-9]", log):
            fail("napalm motion advanced past the fire callbacks")
    counts = Counter((str(t), tile) for t in shared for tile, _ in host[t])
    shown, used = Counter(), set()
    for action, tick, tile, predicted in PREDICTION.findall(log):
        if tile not in tiles:
            continue
        if action == "shown":
            shown[(predicted, tile)] += 1
        else:
            tick = int(tick)
            if tick not in shooter:
                fail(f"handed off a predicted missile on tick {tick} without a launch")
            if tick in shared:
                used.add((predicted, tile))
    if len(used) < 2:
        fail(f"only {len(used)} launches matched a prediction")
    if any(n > counts[key] for key, n in shown.items() if key in counts) or not used.issubset(shown):
        fail("duplicate or unrecorded predicted launch")
    delay = os.getenv("SHOT_FRAME_MS", "0")
    if delay != "0" and f"SDL test frame delay {delay} ms" not in log:
        fail("display delay was not exercised")
    print(f"PASS Blood projectile {missile}, {sum(counts.values())} matching launches, {len(used)} predicted ticks handed off")


if __name__ == "__main__":
    check(Path(sys.argv[1]), int(sys.argv[2]))
