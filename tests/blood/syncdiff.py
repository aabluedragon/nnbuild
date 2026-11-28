#!/usr/bin/env python3
"""Compares the state checksums two machines of one Blood match wrote.

Usage: syncdiff.py <syncdump.txt of one machine> <syncdump.txt of another>

The game writes syncdump.txt when it runs with BLOOD_SYNCDUMP=1: one line per
tick of the simulation, with the level time, the level (and how many levels
were started before it, so that a level played twice counts as two) and
checksums of the whole state (random numbers, players, sprites, sectors,
walls). Lines with equal level and level time must be equal on every machine
of a match. A machine that joined late
or left early has fewer lines; only the level times both have are compared.

Prints one line. Exit status: 0 the same, 1 different, 2 nothing in common.

       syncdiff.py --moved <syncdump.txt> <player number>

Prints how many different places that player was seen in and how many ticks
the file covers: a player that walks has many.
"""
import sys


def load(path):
    ticks = {}
    with open(path, errors="replace") as lines:
        for line in lines:
            if line.startswith("L="):
                fields = line.split()
                ticks[(fields[1], int(fields[0][2:]))] = fields     # (level, level time)
    return ticks


if sys.argv[1] == "--moved":
    ticks, name = load(sys.argv[2]), "p" + sys.argv[3] + "="
    places = set()
    for fields in ticks.values():
        for field in fields:
            if field.startswith(name):
                places.add(tuple(field[len(name):].split(",")[:2]))
    print("%d places in %d ticks" % (len(places), len(ticks)))
    sys.exit(0 if len(places) > 1 else 1)

one, other = load(sys.argv[1]), load(sys.argv[2])
common = sorted(set(one) & set(other))
if not common:
    print("no level time in common")
    sys.exit(2)
different = [tick for tick in common if one[tick] != other[tick]]
levels = sorted(set(key[0] for key in common))
text = "%d ticks in common (%s), %d different" % (len(common), ", ".join(
    "%s time %d to %d" % (level.replace("=", " ").split("#")[0], min(k[1] for k in common if k[0] == level), max(k[1] for k in common if k[0] == level))
    for level in levels), len(different))
if different:
    first = different[0]
    parts = [a + " | " + b for a, b in zip(one[first], other[first]) if a != b]
    text += "; first at %s time %d: %s" % (first[0].replace("=", " ").split("#")[0], first[1], ", ".join(parts))
print(text)
sys.exit(1 if different else 0)
