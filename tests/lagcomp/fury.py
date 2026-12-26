#!/usr/bin/env python3
"""Check both Fury editions on the two-sector range from room.py."""
import re
import sys
from pathlib import Path

root = Path(sys.argv[1])
host, player = ((root / role / "out.txt").read_text(errors="replace") for role in ("host", "player"))
assert "invalid sprite" not in host + player, "particle script used the empty server slot"
hits = list(map(int, re.findall(r"^wall impact: side (\d+) ", host, re.M)))
assert hits[:1] == [1] and hits.count(1) == 1 and 5 in hits, f"window did not break: {hits[:16]}"
for log in (host, player):
    assert re.search(r"^wall impact: side 1 mask 6357 .* size 128x128$", log, re.M), "missing intact window artwork"
press = None
latencies = {}
shown = matched = 0
for line in player.splitlines():
    m = re.match(r"Local trigger: input \d+ weapon (\d+) at (\d+) ms", line)
    if m:
        press = tuple(map(int, m.groups()))
    m = re.match(r"zeroping (?:particle )?trail: shown,? (\d+) pieces,? at (\d+) ms", line)
    if m and int(m[1]):
        shown += 1
        if press:
            weapon, start = press
            latencies.setdefault(weapon, []).append(int(m[2]) - start)
            press = None
    if line.startswith(("zeroping particle trail: matched", "zeroping trail: the match's left out")):
        matched += 1

assert shown and matched, f"trails shown {shown}, matched {matched}"
assert 1 in latencies and 2 in latencies, f"no pistol or shotgun trails: {latencies}"
if "zeroping particle trail:" in player:
    assert re.search(r"^tswatch: .* preview \d+ maker -1$", player, re.M), "no rendered prediction"
    # Generic effects such as sparks can use this tile too. Only the
    # directly player-owned particles are the corresponding bullet trail.
    shooter = re.search(r"^zeroping particle trail: shown .* owner (\d+)$", player, re.M)[1]
    assert not re.search(rf"^tswatch: .* preview -1 maker {shooter}$", player, re.M), "duplicate particle trail"
print(f"PASS glass broke on first shot, {shown} trails shown, {matched} matched, input-to-trail ms {latencies}")
