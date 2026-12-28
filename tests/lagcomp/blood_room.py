#!/usr/bin/env python3
"""Writes a Blood map for tests/lagcomp/blood.sh: one large square room with
nothing in it to hide behind, and eight places to start, in a ring.

The map is of the old kind (version 6.3), which the game still reads and
which is written as it is: the newer kind scrambles its parts. Nothing lies
about in the room: the match is started with all weapons in hand
(-mp_spawnweap 13).

Usage: blood_room.py <file.map> [--contact] [--akimbo] [--lift] [--bot-clear|--bot-barrels|--bot-cloak]
The bot rooms face two players down the same lane. The barrels put TNT
within blast range of each start. The cloak test hides the two players.
With --contact the two players start opposite each other on a short
diagonal. Blood needs all eight numbered starts even in a two-player test.
With --akimbo every starting point gets a Guns Akimbo pickup.
"""
import math, struct, sys, zlib

HALF = 24000            # the room reaches this far from its middle each way
CONTACT = "--contact" in sys.argv[2:]
BOT_TEST = any(opt in sys.argv for opt in ("--bot-clear", "--bot-barrels", "--bot-cloak"))
RING = 5500 if BOT_TEST else 1340 if CONTACT else 3500
FLOOR, CEILING, TILE = 0, -(256 << 8), 0
MPSTART = 2             # kMarkerMPStart

def sector():
    # wallptr, wallnum, ceilingz, floorz, ceilingstat, floorstat,
    # ceilingpicnum, ceilingheinum, ceilingshade, ceilingpal, ceilingxpan, ceilingypan,
    # floorpicnum, floorheinum, floorshade, floorpal, floorxpan, floorypan,
    # visibility, filler, type, hitag, extra
    return struct.pack("<hhiihhhhbBBBhhbBBBBBhhh", 0, 4, CEILING, FLOOR, 0, 0, TILE, 0, 0, 0, 0, 0, TILE, 0, 0, 0, 0, 0, 0, 0, 0, 0, -1)

def wall(x, y, point2):
    # x, y, point2, nextwall, nextsector, cstat, picnum, overpicnum, shade, pal,
    # xrepeat, yrepeat, xpanning, ypanning, type, hitag, extra
    return struct.pack("<iihhhhhhbBBBBBhhh", x, y, point2, -1, -1, 0, TILE, 0, 0, 0, 8, 8, 0, 0, 0, 0, -1)

def start(n, x, y, ang):
    # x, y, z, cstat, picnum, shade, pal, clipdist, filler, xrepeat, yrepeat,
    # xoffset, yoffset, sectnum, statnum, ang, owner, index, yvel, inittype, type, flags, extra
    spr = struct.pack("<iiihhbBBBBBbbhhhhhhhhhh", x, y, FLOOR, 0, TILE, 0, 0, 32, 0, 32, 32, 0, 0, 0, 0, ang, -1, 0, 0, 0, MPSTART, 0, 1)
    # Its other record (56 bytes in this kind of map): all nothing but
    # "data1", the number of the place, which is 16 bits from bit 128 on.
    more = bytearray(56)
    struct.pack_into("<h", more, 16, n)
    return spr + bytes(more)

corners = [(-HALF, -HALF), (HALF, -HALF), (HALF, HALF), (-HALF, HALF)]   # clockwise with y down: the room is on the right
starts = []
for n in range(8):
    a = (n % 2) * 1024 + 128 if CONTACT else n * 256  # of 2048 a turn
    if BOT_TEST:
        a = (n % 2) * 1024
    x = int(RING * math.cos(a * math.pi / 1024)); y = int(RING * math.sin(a * math.pi / 1024))
    starts.append(start(n, x, y, (a + 1024) & 2047))    # facing the middle
    if "--akimbo" in sys.argv[2:] or "--bot-cloak" in sys.argv:
        item = 113 if "--bot-cloak" in sys.argv else 117
        starts.append(struct.pack("<iiihhbBBBBBbbhhhhhhhhhh", x, y, FLOOR, 0, 0, 0, 0, 32, 0,
                                  32, 32, 0, 0, 0, 3, 0, -1, 0, 0, 0, item, 0, -1))

if "--bot-barrels" in sys.argv:
    # Each row is 2320 units in front of one spawn. The upper half of a
    # barrel can catch a passing rocket even if the ray to a player misses.
    for side in (-1, 1):
        for y in range(-1200, 1201, 400):
            starts.append(struct.pack("<iiihhbBBBBBbbhhhhhhhhhh", side * 3180, y, -6400, 385, 907, 0, 0, 15, 0,
                                      64, 64, 0, 0, 0, 4, 0, -1, 0, 0, 0, 400, 0, 1) + bytes(56))

out = b"BLM\x1a" + struct.pack("<h", 0x0603)
# x, y, z, angle, sector of the single-player start; bits of the sky; visibility;
# song (0: not scrambled); parallax type; revision; sectors, walls, sprites
out += struct.pack("<iiihhhiibihhh", RING, 0, FLOOR, 1024, 0, 0, 0, 0, 0, 1, 1, 4, len(starts))
out += struct.pack("<h", 0)                         # the sky's one offset
if "--lift" in sys.argv:
    # Z-Motion sector. Trigger at level start (channel 7), repeat both ways.
    out += sector()[:-6] + struct.pack("<hhh", 600, 0, 1)
    bits = 7 << 64 | 12 << 84 | 6 << 96 | 3 << 126 | 12 << 194 | 6 << 206
    out += bits.to_bytes(28, "little")
    out += struct.pack("<iiii", CEILING, CEILING - (96 << 8), 0, -(96 << 8)) + bytes(16)
else:
    out += sector()
out += b"".join(wall(x, y, (i + 1) % 4) for i, (x, y) in enumerate(corners))
out += b"".join(starts)
out += struct.pack("<I", zlib.crc32(out) & 0xffffffff)
open(sys.argv[1], "wb").write(out)
