#!/usr/bin/env python3
"""Verify that the target and host resolve the same shots after state jumps."""
import re
import sys
from pathlib import Path


SHOT = re.compile(r"Lag compensation: tick (\d+) player (\d+) shot tile (\d+), "
                  r"view (\d+) ticks old, (\d+) players put back,.*?tried: (hit|miss)")
JUMPS = re.compile(r"\b(\d+) jumps,")


def read_log(directory):
    shots = {}
    jumps = 0
    for line in (directory / "out.txt").read_text(errors="replace").splitlines():
        match = JUMPS.search(line)
        if match:
            jumps = max(jumps, int(match[1]))
        match = SHOT.search(line)
        if match:
            tick, player, tile, age, count, result = match.groups()
            shots.setdefault((int(tick), player, tile), []).append((age, count, result))
    return shots, jumps


def verify(directory):
    host, _ = read_log(directory / "host")
    target, jumps = read_log(directory / "target")
    # There is no shot on the client for a tick it skipped altogether.
    # Check every shot it did resolve, including the first after a stall.
    shared = host.keys() & target.keys()
    if not jumps or len(shared) < 10:
        sys.exit(f"FAIL insufficient coverage in {directory}, {len(shared)} shots and {jumps} jumps")
    # Dual Uzis can fire twice on one tick. A rollback can also replay
    # all of a tick's shots. Check each group, including those replays.
    mismatches = [k for k in sorted(shared) if host[k] * (len(target[k]) // len(host[k])) != target[k]]
    if mismatches:
        k = mismatches[0]
        sys.exit(f"FAIL {len(mismatches)} shots disagreed in {directory}, first at tick {k[0]}, "
                 f"host {host[k]} target {target[k]}")
    total = sum(len(host[k]) for k in shared)
    if not any(int(count) > 0 for k in shared for _, count, _ in host[k]):
        sys.exit(f"FAIL no lag compensated shots in {directory}")
    print(f"PASS {total} shared shots matched through {jumps} state jumps")


if __name__ == "__main__":
    verify(Path(sys.argv[1]))
