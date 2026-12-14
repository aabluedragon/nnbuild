#!/usr/bin/env python3
"""Writes a Shadow Warrior map (Build map version 7) for tests/lagcomp/sw.sh:
one large square room with nothing in it to hide behind, eight places to
start (for a deathmatch and for a co-operative game) with Uzis at each, and
clips all over the middle of the room.

A level of one's own needs the full game: the free episode loads only its own
four, and its licence allows no new levels for it.

Usage: swroom.py <file.map>
"""
import math, struct, sys

HALF = 32000            # the room reaches this far from its middle each way
RING = 7000             # the places to start are on a circle this far from the middle
ST1, ICON_UZI, ICON_LG_UZI_AMMO = 2307, 1797, 1799
MULTI_PLAYER_START, MULTI_COOPERATIVE_START = 42, 48
FLOOR, CEILING = 0, -(320 << 8)
WALLPIC, FLOORPIC, CEILINGPIC = 135, 140, 121

def sector():
    # wallptr, wallnum, ceilingz, floorz, ceilingstat, floorstat,
    # ceilingpicnum, ceilingheinum, ceilingshade, ceilingpal, ceilingxpan, ceilingypan,
    # floorpicnum, floorheinum, floorshade, floorpal, floorxpan, floorypan,
    # visibility, filler, lotag, hitag, extra
    return struct.pack("<hhiihhhhbBBBhhbBBBBBhhh", 0, 4, CEILING, FLOOR, 0, 0, CEILINGPIC, 0, 0, 0, 0, 0, FLOORPIC, 0, 0, 0, 0, 0, 0, 0, 0, 0, -1)

def wall(x, y, point2):
    # x, y, point2, nextwall, nextsector, cstat, picnum, overpicnum, shade, pal,
    # xrepeat, yrepeat, xpanning, ypanning, lotag, hitag, extra
    return struct.pack("<iihhhhhhbBBBBBhhh", x, y, point2, -1, -1, 0, WALLPIC, 0, 0, 0, 8, 8, 0, 0, 0, 0, -1)

def sprite(x, y, picnum, ang=0, lotag=0, hitag=0, owner=-1):
    # x, y, z, cstat, picnum, shade, pal, clipdist, filler, xrepeat, yrepeat,
    # xoffset, yoffset, sectnum, statnum, ang, owner, xvel, yvel, zvel, lotag, hitag, extra
    # (extra 2: there at every skill, as the game's own levels have it)
    return struct.pack("<iiihhbBBBBBbbhhhhhhhhhh", x, y, FLOOR, 0, picnum, 0, 0, 32, 0, 64, 64, 0, 0, 0, 0, ang, owner, 0, 0, 0, lotag, hitag, 2)

corners = [(-HALF, -HALF), (HALF, -HALF), (HALF, HALF), (-HALF, HALF)]   # clockwise with y down: the room is on the right
starts = [(int(RING * math.cos(n * math.pi / 4)), int(RING * math.sin(n * math.pi / 4))) for n in range(8)]
sprites = []
for n, (x, y) in enumerate(starts):
    ang = (n * 256 + 1024) & 2047      # looking at the middle
    sprites.append(sprite(x, y, ST1, ang, n, MULTI_PLAYER_START, 0))
    sprites.append(sprite(x, y, ST1, ang, n, MULTI_COOPERATIVE_START, 0))
    # (Six: a player takes up to four of them, each with a clip in it, and
    # whoever starts here next within half a minute must find one too.)
    sprites += [sprite(x, y, ICON_UZI) for k in range(6)]
# Clips all over the middle of the room, for whoever comes by.
for gx in range(-9000, 9001, 1500):
    for gy in range(-9000, 9001, 1500):
        sprites.append(sprite(gx, gy, ICON_LG_UZI_AMMO))

out = struct.pack("<iiiihh", 7, starts[0][0], starts[0][1], FLOOR - (58 << 8), 1024, 0)
out += struct.pack("<H", 1) + sector()
out += struct.pack("<H", 4) + b"".join(wall(x, y, (i + 1) % 4) for i, (x, y) in enumerate(corners))
out += struct.pack("<H", len(sprites)) + b"".join(sprites)
open(sys.argv[1], "wb").write(out)
