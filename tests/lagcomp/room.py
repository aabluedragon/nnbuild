#!/usr/bin/env python3
"""Writes a Duke Nukem 3D map (Build map version 7) for tests/lagcomp/run.sh:
one large square room with nothing in it to hide behind, four places to
start with a chaingun and ammunition at each, and pistol ammunition all over
the middle of the room.

Usage: room.py <file.map> [--wall|--card|--rr|--launch|--pickup|--rr-pickup|--subway|--rr-subway|--lift|--rr-lift|--fury-lift|--exhumed-lift|--sw-lift|--swing|--rr-swing|--fury-pit|--fury-shots|--fury-glass]
       room.py <file.map> [--contact|--rr-contact|--sw-contact|--exhumed-contact|--exhumed-fire|--exhumed-berries|--exhumed-stairs|--exhumed-cobra|--exhumed-wheel]
The wall variant faces every player at a short, unobstructed section of
wall and leaves the starting pistol equipped for the impact replay check.
The card variant puts a blue access switch in front of each start.
The Redneck variant provides flat ground with no pickups for movement tests.
The launch variant gives each player rockets and a clear flight to the east.
The lift variants start in a two-stop elevator which can be used in both directions.
The pickup variants put a shotgun on each player’s path, 6000 units ahead.
The subway variants start the players on a car making four right turns.
The swing variants start a player in the sweep of a hinged sector door.
The contact variants face two players toward one another in an empty room.
Append --circle to a contact variant for space to run a full circle.
"""
import struct, sys

HALF = 32000            # the room reaches this far from its middle each way
STARTS = [(-6000, -6000), (6000, -6000), (6000, 6000), (-6000, 6000)]
circle = sys.argv[-1] == "--circle"
if circle:
    sys.argv.pop()
card_test = sys.argv[2:] == ["--card"]
fury_shots = sys.argv[2:] == ["--fury-shots"]
exhumed_fire = sys.argv[2:] == ["--exhumed-fire"]
exhumed_cobra = sys.argv[2:] == ["--exhumed-cobra"]
exhumed_wheel = sys.argv[2:] == ["--exhumed-wheel"]
exhumed_berries = sys.argv[2:] == ["--exhumed-berries"]
contact = fury_shots or exhumed_fire or exhumed_cobra or exhumed_wheel or exhumed_berries or sys.argv[2:] in (["--contact"], ["--rr-contact"], ["--sw-contact"], ["--exhumed-contact"])
pit = sys.argv[2:] == ["--fury-pit"]
wall_test = card_test or contact or pit or sys.argv[2:] == ["--wall"]
pickup = sys.argv[2:] in (["--pickup"], ["--rr-pickup"])
rr_test = sys.argv[2:] in (["--rr"], ["--rr-pickup"], ["--rr-subway"], ["--rr-swing"], ["--rr-lift"], ["--rr-contact"])
subway = sys.argv[2:] in (["--subway"], ["--rr-subway"])
swing = sys.argv[2:] in (["--swing"], ["--rr-swing"])
launch = sys.argv[2:] == ["--launch"]
if pickup or launch:
    HALF = 13000
    STARTS = [(0, y) for y in (-6900, -2300, 2300, 6900)]
elif wall_test:
    HALF = 10000
    STARTS = [(-7000, 0), (7000, 0)] if contact else [(6200, y) for y in (-6900, -2300, 2300, 6900)]
    if fury_shots:
        # The opening weapon can miss above the target at this distance,
        # even when the client's speculative ray passes through a player.
        STARTS = [(-4500, 0), (4500, 0)]
    if exhumed_fire:
        # Inside flamethrower range and beyond reach of the starting sword.
        STARTS = [(-700, 0), (700, 0)]
    if exhumed_cobra:
        # A wall 7,600 units away, in earshot even after three recoils.
        STARTS = [(2400, -768), (2400, 768)]
    if circle:
        HALF = 48000
        STARTS = [(-2000, 0), (2000, 0)]
APLAYER, CHAINGUNSPRITE, AMMO, BATTERYAMMO = 1405, 22, 40, 41
FLOOR, CEILING, WALL = 0, -(160 << 8), 0
if rr_test:
    APLAYER, WALL = 3845, 1851

def sector(start=0, count=4, extra=-1, floor=FLOOR, lotag=0):
    # wallptr, wallnum, ceilingz, floorz, ceilingstat, floorstat,
    # ceilingpicnum, ceilingheinum, ceilingshade, ceilingpal, ceilingxpan, ceilingypan,
    # floorpicnum, floorheinum, floorshade, floorpal, floorxpan, floorypan,
    # visibility, filler, lotag, hitag, extra
    return struct.pack("<hhiihhhhbBBBhhbBBBBBhhh", start, count, CEILING, floor, 0, 0, WALL, 0, 0, 0, 0, 0, WALL, 0, 0, 0, 0, 0, 0, 0, lotag, 0, extra)

def wall(x, y, point2, other=-1, sect=-1):
    # x, y, point2, nextwall, nextsector, cstat, picnum, overpicnum, shade, pal,
    # xrepeat, yrepeat, xpanning, ypanning, lotag, hitag, extra
    return struct.pack("<iihhhhhhbBBBBBhhh", x, y, point2, other, sect, 0, WALL, 0, 0, 0, 8, 8, 0, 0, 0, 0, -1)

def sprite(x, y, picnum, ang=0, sect=0, lotag=0, z=FLOOR, hitag=0):
    # x, y, z, cstat, picnum, shade, pal, clipdist, filler, xrepeat, yrepeat,
    # xoffset, yoffset, sectnum, statnum, ang, owner, xvel, yvel, zvel, lotag, hitag, extra
    return struct.pack("<iiihhbBBBBBbbhhhhhhhhhh", x, y, z, 0, picnum, 0, 0, 32, 0, 32, 32, 0, 0, sect, 0, ang, -1, 0, 0, 0, lotag, hitag, -1)

if sys.argv[2:] == ["--exhumed-stairs"]:
    # A straight run up and back down. Cross it in both directions
    # without turning. Each step is shorter than three ticks at full speed.
    floors = [-(13 - abs(13 - i)) * 2048 for i in range(27)]
    xs = [-3500] + [2304 + i * 512 for i in range(26)] + [17800]
    CEILING = min(floors) - (192 << 8)
    out = struct.pack("<iiiihhH", 7, 0, -768, FLOOR - (40 << 8), 0, 0, len(floors))
    walls = []
    for i, floor in enumerate(floors):
        out += sector(i * 4, floor=floor)
        portals = {}
        if i > 0:
            portals[3] = (4*i - 3, i - 1)
        if i + 1 < len(floors):
            portals[1] = (4*i + 7, i + 1)
        corners = [(xs[i], -3072), (xs[i+1], -3072), (xs[i+1], 3072), (xs[i], 3072)]
        for j, (x, y) in enumerate(corners):
            walls.append(wall(x, y, i*4 + (j+1)%4, *portals.get(j, ())))
    sprites = [sprite(0, y, 0, lotag=tag) for y in (-768, 768) for tag in (62, 28)]
    out += struct.pack("<H", len(walls)) + b"".join(walls)
    out += struct.pack("<H", len(sprites)) + b"".join(sprites)
    with open(sys.argv[1], "wb") as file:
        file.write(out)
    sys.exit(0)

if sys.argv[2:] in (["--lift"], ["--rr-lift"], ["--fury-lift"], ["--sw-lift"], ["--exhumed-lift"]):
    # Stay in the middle and press Use twice. One stop is at the floor of
    # each side room. Both the ceiling and the floor travel with the rider.
    if sys.argv[2] == "--fury-lift":
        WALL = 8000
    walls = []
    portals = {1: (11, 2), 3: (5, 1), 5: (3, 0), 11: (1, 0)}
    for i, x in enumerate((-4096, -12288, 4096)):
        for j, (px, py) in enumerate(((x, -4096), (x+8192, -4096), (x+8192, 4096), (x, 4096))):
            walls.append(wall(px, py, i*4 + (j+1)%4, *portals.get(len(walls), ())))
    sprites = [sprite(0, y, APLAYER) for y in (-1024, 1024)]
    out = struct.pack("<iiiihhH", 7, 0, -1024, FLOOR - (40 << 8), 0, 0, 3)
    if sys.argv[2] == "--exhumed-lift":
        # Bobbing floor, a lower stop and two multiplayer starts.
        sprites = [sprite(0, y, 0, lotag=62) for y in (-1024, 1024)]
        out += sector(lotag=4013) + sector(4) + sector(8, floor=96 << 8)
    elif sys.argv[2] == "--sw-lift":
        CEILING = -(320 << 8)
        # Automatic floor vator (ST1 / tag 92, type 2).
        WALL = 135
        sprites = [sprite(0, y, 2307, lotag=i, hitag=hitag)
                   for i, y in enumerate((-1024, 1024)) for hitag in (42, 48)]
        vator = bytearray(sprite(1024, 0, 2307, ang=180, lotag=1, hitag=92, z=-(96 << 8)))
        vator[18] = 2
        struct.pack_into("<h", vator, 30, 2 << 8)
        sprites.append(vator)
        out += sector(extra=0) + sector(4, extra=0) + sector(8, extra=0, floor=-(96 << 8))
    else:
        out += sector(extra=128, lotag=18) + sector(4) + sector(8, floor=-(96 << 8))
    out += struct.pack("<H", len(walls)) + b"".join(walls)
    out += struct.pack("<H", len(sprites)) + b"".join(sprites)
    with open(sys.argv[1], "wb") as file:
        file.write(out)
    sys.exit(0)

if sys.argv[2:] == ["--fury-glass"]:
    # Fire east. The first shot meets a pane on wall 1, the next should
    # cross the portal and hit wall 5, in both editions of Ion Fury.
    WALL = 8000
    walls = []
    for i, x in enumerate((-8192, 0)):
        corners = [(x, -8192), (x + 8192, -8192), (x + 8192, 8192), (x, 8192)]
        walls += [wall(*pt, 4*i + (j+1)%4) for j, pt in enumerate(corners)]
    for i, y in ((1, -8192), (7, 8192)):
        pane = bytearray(wall(0, y, i+1 if i == 1 else 4, 8-i, 1 if i == 1 else 0))
        struct.pack_into("<hhh", pane, 14, 1 | 16 | 64, WALL, 6357)
        walls[i] = pane
    sprites = [sprite(-2000, y, APLAYER) for y in (-1024, 1024)]
    out = struct.pack("<iiiihhH", 7, -2000, 0, FLOOR - (40 << 8), 0, 0, 2)
    out += sector() + sector(4) + struct.pack("<H", len(walls)) + b"".join(walls)
    out += struct.pack("<H", len(sprites)) + b"".join(sprites)
    with open(sys.argv[1], "wb") as file:
        file.write(out)
    sys.exit(0)

if swing:
    start = (-232, -196)
    corners = [(-4096, -4096), (4096, -4096), (4096, 4096), (-4096, 4096)]
    door = [(0, -370), (60, -370), (60, 250), (0, 250)]
    top = -(80 << 8)
    walls = [wall(x, y, (i+1)%4) for i, (x, y) in enumerate(corners)]
    walls += [wall(*door[-i], 4+(i+1)%4, 11-i, 1) for i in range(4)]
    walls += [wall(*door[i], 8+(i+1)%4, 7-i, 0) for i in range(4)]
    sprites = [sprite(*start, APLAYER), sprite(8, -360, 1, ang=512, sect=1, lotag=11, z=top)]
    out = struct.pack("<iiiihhH", 7, *start, FLOOR - (40 << 8), 0, 0, 2)
    out += sector(0, 8) + sector(8, 4, extra=64, floor=top, lotag=23)
    out += struct.pack("<H", len(walls)) + b"".join(walls)
    out += struct.pack("<H", len(sprites)) + b"".join(sprites)
    with open(sys.argv[1], "wb") as file:
        file.write(out)
    sys.exit(0)

if subway:
    def square(size, x=0, y=0):
        return [(x+dx*size, y+dy*size) for dx, dy in [(-1,-1), (1,-1), (1,1), (-1,1)]]

    center = (-10000, -10000)
    starts = square(850, *center)
    car = square(3000, *center)
    # First sector is the car. Its four portals meet the reversed inner
    # loop of the surrounding sector, which holds the four locators.
    walls = [wall(x, y, (i+1)%4, 11-i, 1) for i, (x, y) in enumerate(car)]
    walls += [wall(x, y, 4+(i+1)%4) for i, (x, y) in enumerate(square(30000))]
    walls += [wall(*car[-i], 8+(i+1)%4, 3-i, 0) for i in range(4)]
    sprites = [sprite(*xy, APLAYER) for xy in starts] + [sprite(*center, 1, lotag=6)]
    route = square(10000)
    sprites += [sprite(*xy, 6, sect=1, lotag=i) for i, xy in enumerate(route[1:] + route[:1])]
    out = struct.pack("<iiiihhH", 7, *starts[0], FLOOR - (40 << 8), 0, 0, 2) + sector(0, 4, 160) + sector(4, 8, 0)
    out += struct.pack("<H", len(walls)) + b"".join(walls)
    out += struct.pack("<H", len(sprites)) + b"".join(sprites)
    with open(sys.argv[1], "wb") as file:
        file.write(out)
    sys.exit(0)

corners = [(-HALF, -HALF), (HALF, -HALF), (HALF, HALF), (-HALF, HALF)]   # clockwise with y down: the room is on the right
sprites = []
for n, (x, y) in enumerate(STARTS):
    if contact:
        if sys.argv[2] == "--sw-contact":
            sprites.append(sprite(x, y, 2307, ang=n * 1024, lotag=n, hitag=42))  # ST1, multiplayer start
        elif exhumed_wheel:
            # Add two guns to the starting sword so direction matters.
            sprites += [sprite(x, y, 0, lotag=tag) for tag in (62, 28, 29)]
        elif exhumed_cobra:
            sprites += [sprite(x, y, 0, lotag=tag) for tag in (62, 32)]
        elif exhumed_berries:
            # Two venom bowls first so even a player with double starting
            # health can collect a berry. Distances force a fixed order.
            sprites += [sprite(x, y, 0, lotag=62), sprite(x, y, 332, lotag=14),
                        sprite(x + 64, y, 332, lotag=14), sprite(x + 128, y, 718, lotag=12)]
        elif exhumed_fire or sys.argv[2] == "--exhumed-contact":
            sprites.append(sprite(x, y, 0, ang=n * 1024, lotag=62))
            if exhumed_fire:
                # Collect weapons, ammo, a heart, magic and a key before dying.
                # A dropped gun can be picked up again on the spawn tick.
                sprites += [sprite(x + 96, y, 3328, lotag=45, hitag=1000),
                            sprite(x, y, 488, lotag=28), sprite(x, y, 881, lotag=8, hitag=60),
                            sprite(x, y, 771, lotag=18), sprite(x, y, 3502, lotag=49)]
        else:
            sprites.append(sprite(x, y, APLAYER, ang=n * 1024))
        continue
    sprites.append(sprite(x, y, APLAYER, ang=0 if wall_test or launch or pickup else (n * 512 + 256) & 2047))
    if pickup:
        sprites.append(sprite(x + 6000, y, 28))  # Shotgun
        continue
    if launch:
        sprites.append(sprite(x, y, 23))   # RPG
        sprites.append(sprite(x, y, 44))   # rockets
        continue
    if card_test:
        switch = bytearray(sprite(x + 1240, y, 130, ang=1024))
        struct.pack_into("<ih", switch, 8, -(38 << 8), 16)  # z and wall alignment
        struct.pack_into("<h", switch, 38, 77 + n)         # independent lotags
        sprites.append(switch)
    if wall_test or rr_test:
        continue
    sprites.append(sprite(x, y, CHAINGUNSPRITE))
    sprites += [sprite(x, y, BATTERYAMMO) for k in range(3)]
    sprites += [sprite(x, y, AMMO) for k in range(8)]
if pit:
    # SE 102 clears loose debris below its height. With no damage flag,
    # every player standing below it must remain intact.
    sprites.append(sprite(0, 0, 1, lotag=102, z=-(96 << 8)))
# Pistol ammunition all over the middle of the room, for whoever comes by.
if not rr_test and not launch and not pickup and not pit and not contact:
    for gx in range(-9000, 9001, 1500):
        for gy in range(-9000, 9001, 1500):
            sprites.append(sprite(gx, gy, AMMO))

out = struct.pack("<iiiihh", 7, STARTS[0][0], STARTS[0][1], FLOOR - (40 << 8), 0 if wall_test or launch or pickup else 256, 0)
out += struct.pack("<H", 1) + sector()
out += struct.pack("<H", 4) + b"".join(wall(x, y, (i + 1) % 4) for i, (x, y) in enumerate(corners))
out += struct.pack("<H", len(sprites)) + b"".join(sprites)
open(sys.argv[1], "wb").write(out)
