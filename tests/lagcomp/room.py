#!/usr/bin/env python3
"""Writes a Duke Nukem 3D map (Build map version 7) for tests/lagcomp/run.sh:
one large square room with nothing in it to hide behind, four places to
start with a chaingun and ammunition at each, and pistol ammunition all over
the middle of the room.

Usage: room.py <file.map> [--wall|--card|--exit|--rr|--launch|--duke64-launch|--duke64-seek|--duke64-ally|--pickup|--rr-pickup|--subway|--marker|--rr-subway|--lift|--rr-lift|--fury-lift|--exhumed-lift|--sw-lift|--swing|--rr-swing|--fury-pit|--fury-shots|--fury-glass]
       room.py <file.map> [--contact|--rr-contact|--sw-contact|--exhumed-contact|--exhumed-fire|--exhumed-berries|--exhumed-stairs|--exhumed-cobra|--exhumed-wheel]
       room.py <file.map> [--bot-close|--bot-far|--bot-supply|--bot-ally|--bot-airstrike|--bot-garand|--bot-colts|--bot-eye|--bot-boost|--rr-bot-boost|--bot-holo]
       room.py <file.map> [--bot-escort|--rr-bot-escort|--exhumed-bot-escort|--blood-bot-escort] [--obstacles|--lift|--locked]
The wall variant faces every player at a short, unobstructed section of
wall and leaves the starting pistol equipped for the impact replay check.
The card variant puts a blue access switch in front of each start.
The exit variant puts an end-of-level button in front of each start.
The Redneck variant provides flat ground with no pickups for movement tests.
The launch variants give each player rockets and a clear flight to the east.
--duke64-launch uses the mod's launcher in weapon slot 8.
--duke64-seek supplies its heat-seeking ammo at two off-axis starts.
--duke64-ally uses the same layout with cooperative spawn points.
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
exit_test = sys.argv[2:] == ["--exit"]
fury_shots = sys.argv[2:] == ["--fury-shots"]
exhumed_fire = sys.argv[2:] == ["--exhumed-fire"]
exhumed_cobra = sys.argv[2:] == ["--exhumed-cobra"]
exhumed_wheel = sys.argv[2:] == ["--exhumed-wheel"]
exhumed_berries = sys.argv[2:] == ["--exhumed-berries"]
obstacles = sys.argv[3:] == ["--obstacles"] and sys.argv[2].endswith("bot-escort")
lift = sys.argv[3:] == ["--lift"] and sys.argv[2].endswith("bot-escort")
locked = sys.argv[3:] == ["--locked"] and sys.argv[2] in ("--exhumed-bot-escort", "--blood-bot-escort")
if obstacles or lift or locked:
    sys.argv.pop()
bot_close = sys.argv[2:] == ["--bot-close"]
bot_far = sys.argv[2:] == ["--bot-far"]
bot_eye = sys.argv[2:] == ["--bot-eye"]
bot_boost = sys.argv[2:] in (["--bot-boost"], ["--rr-bot-boost"], ["--bot-holo"])
contact = bot_boost or bot_eye or bot_close or bot_far or fury_shots or exhumed_fire or exhumed_cobra or exhumed_wheel or exhumed_berries or sys.argv[2:] in (["--contact"], ["--rr-contact"], ["--sw-contact"], ["--exhumed-contact"])
pit = sys.argv[2:] == ["--fury-pit"]
wall_test = card_test or exit_test or contact or pit or sys.argv[2:] == ["--wall"]
pickup = sys.argv[2:] in (["--pickup"], ["--rr-pickup"])
rr_test = sys.argv[2:] in (["--rr"], ["--rr-pickup"], ["--rr-subway"], ["--rr-swing"], ["--rr-lift"], ["--rr-contact"], ["--rr-bot-boost"], ["--rr-bot-escort"])
marker = sys.argv[2:] == ["--marker"]
subway = marker or sys.argv[2:] in (["--subway"], ["--rr-subway"])
swing = sys.argv[2:] in (["--swing"], ["--rr-swing"])
ally = sys.argv[2:] == ["--duke64-ally"]
seek = ally or sys.argv[2:] == ["--duke64-seek"]
duke64 = seek or sys.argv[2:] == ["--duke64-launch"]
launch = duke64 or sys.argv[2:] == ["--launch"]
if seek:
    # Face each other off-axis. The target strafes across the edge of
    # the launcher's cone while the fire input travels to the host.
    HALF = 23000
    STARTS = [(-7000, -4800), (7000, 4800)]
elif pickup or launch:
    HALF = 13000
    STARTS = [(0, y) for y in (-6900, -2300, 2300, 6900)]
elif wall_test:
    HALF = 10000
    STARTS = [(-7000, 0), (7000, 0)] if contact else [(6200, y) for y in (-6900, -2300, 2300, 6900)]
    if bot_close:
        STARTS = [(-420, 0), (420, 0)]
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

def sector(start=0, count=4, extra=-1, floor=FLOOR, lotag=0, ceiling=None, hitag=0):
    # wallptr, wallnum, ceilingz, floorz, ceilingstat, floorstat,
    # ceilingpicnum, ceilingheinum, ceilingshade, ceilingpal, ceilingxpan, ceilingypan,
    # floorpicnum, floorheinum, floorshade, floorpal, floorxpan, floorypan,
    # visibility, filler, lotag, hitag, extra
    return struct.pack("<hhiihhhhbBBBhhbBBBBBhhh", start, count, CEILING if ceiling is None else ceiling, floor, 0, 0, WALL, 0, 0, 0, 0, 0, WALL, 0, 0, 0, 0, 0, 0, 0, lotag, hitag, extra)

def wall(x, y, point2, other=-1, sect=-1):
    # x, y, point2, nextwall, nextsector, cstat, picnum, overpicnum, shade, pal,
    # xrepeat, yrepeat, xpanning, ypanning, lotag, hitag, extra
    return struct.pack("<iihhhhhhbBBBBBhhh", x, y, point2, other, sect, 0, WALL, 0, 0, 0, 8, 8, 0, 0, 0, 0, -1)

def sprite(x, y, picnum, ang=0, sect=0, lotag=0, z=FLOOR, hitag=0):
    # x, y, z, cstat, picnum, shade, pal, clipdist, filler, xrepeat, yrepeat,
    # xoffset, yoffset, sectnum, statnum, ang, owner, xvel, yvel, zvel, lotag, hitag, extra
    return struct.pack("<iiihhbBBBBBbbhhhhhhhhhh", x, y, z, 0, picnum, 0, 0, 32, 0, 32, 32, 0, 0, sect, 0, ang, -1, 0, 0, 0, lotag, hitag, -1)

if sys.argv[2:] in (["--bot-escort"], ["--rr-bot-escort"], ["--exhumed-bot-escort"], ["--blood-bot-escort"]):
    # The host stands beyond a blind corner. The bot must turn the
    # corner, find the host and stop without crowding them.
    passage = [(1500, -1500), (14000, -1500), (14000, 1500), (1500, 1500)]
    if obstacles:
        # Keep both barriers inside one sector. Merely aiming for
        # the next sector or the leader cannot get through this room.
        passage = [(1500, -1500), (1500, -4200), (4300, -4200), (4300, 3240), (5400, 3240),
                   (5400, -4200), (14000, -4200), (14000, 4200), (8900, 4200), (8900, -3240),
                   (7800, -3240), (7800, 4200), (1500, 4200), (1500, 1500)]
    rooms = [passage, [(-1500, -1500), (1500, -1500), (1500, 1500), (-1500, 1500)],
             [(-1500, 1500), (1500, 1500), (1500, 13000), (-1500, 13000)]]
    if locked:
        # Put the key well to the side of the direct route to the door.
        rooms[2][-1:] = [(-7000, 13000), (-7000, 1500)]
    n = len(passage)
    pairs = {n-1: (n+1, 1), n+1: (n-1, 0), n+2: (n+4, 2), n+4: (n+2, 1)}
    sectors, walls = [], []
    for corners in rooms:
        start = len(walls)
        # Start downstairs with the elevator parked upstairs. Call it,
        # ride up and turn right to disembark in the host's passage.
        if locked and len(sectors) == 1:
            if sys.argv[2] == "--blood-bot-escort":
                # Z-Motion ceiling door with skull key and Wallpush.
                bits = (10 << 84) | (1 << 183) | (1 << 191)
                stops = struct.pack("<iiii", 0, CEILING, 0, 0)
                sectors.append(sector(start, len(corners), extra=1, ceiling=0, lotag=600) +
                               bits.to_bytes(28, "little") + stops + bytes(16))
            else:
                # Power key, press to raise the ceiling.
                sectors.append(sector(start, len(corners), ceiling=0, lotag=4001, hitag=1001))
        elif lift and len(sectors) == 1:
            if sys.argv[2] == "--blood-bot-escort":
                # Z-Motion. Both stops are usable with Push (inside)
                # and Wallpush (outside). Each trip takes 2 seconds.
                bits = (20 << 84) | (1 << 186) | (1 << 191) | (20 << 194)
                stops = struct.pack("<iiii", CEILING, CEILING+(96 << 8), 0, 96 << 8)
                sectors.append(sector(start, len(corners), extra=1, lotag=600) +
                               bits.to_bytes(28, "little") + stops + bytes(16))
            elif sys.argv[2] == "--exhumed-bot-escort":
                sectors.append(sector(start, len(corners), lotag=1013))  # automatic
            else:
                sectors.append(sector(start, len(corners), extra=384, lotag=18))
        elif lift and len(sectors) == 2:
            sectors.append(sector(start, len(corners), floor=96 << 8))
        else:
            sectors.append(sector(start, len(corners)))
        for k, (x, y) in enumerate(corners):
            link, other = pairs.get(start+k, (-1, -1))
            walls.append(wall(x, y, start + (k+1)%len(corners), link, other))
    if sys.argv[2] == "--blood-bot-escort":
        import zlib
        # Blood 6.3, the same fields as blood_room.py. Type 1 is the
        # co-op start. The extended sprite names the player in data1.
        starts = []
        for n in range(8):
            start = (sprite(0, 11000, 0, ang=1536, sect=2, lotag=1, z=96 << 8 if lift else FLOOR)
                     if n == 1 else sprite(12500, 0, 0, lotag=1))
            starts.append(start[:-2] + struct.pack("<h16xh38x", 1, n))
        if locked:
            key = bytearray(sprite(-5600, 9000, 0, sect=2, lotag=100))
            struct.pack_into("<h", key, 26, 3)  # kStatItem
            starts.append(key[:-2] + struct.pack("<h", 1) + bytes(56))
        out = b"BLM\x1a" + struct.pack("<hiiihhhiibihhhh", 0x0603, 12500, 0, FLOOR, 0, 0, 0, 0, 0, 0, 1,
                                       len(sectors), len(walls), len(starts), 0)
        out += b"".join(sectors + walls + starts)
        out += struct.pack("<I", zlib.crc32(out))
    else:
        if sys.argv[2] == "--exhumed-bot-escort":
            starts = [sprite(12500, 0, 0, lotag=62),
                      sprite(0, 11000, 0, ang=1536, sect=2, lotag=62, z=96 << 8 if lift else FLOOR)]
            if locked:
                starts.append(sprite(-5600, 9000, 0, sect=2, lotag=45))
        else:
            starts = [sprite(0, 11000, APLAYER, ang=1536, sect=2, lotag=1, z=96 << 8 if lift else FLOOR)]
        out = struct.pack("<iiiihh", 7, 12500, 0, FLOOR - (40 << 8), 0, 0)
        for group in (sectors, walls, starts):
            out += struct.pack("<H", len(group)) + b"".join(group)
    open(sys.argv[1], "wb").write(out)
    sys.exit(0)

if sys.argv[2:] in (["--bot-ally"], ["--bot-airstrike"], ["--bot-garand"], ["--bot-colts"]):
    spawn = -620 if sys.argv[2] in ("--bot-garand", "--bot-colts") else 0
    out = struct.pack("<iiiihhH", 7, spawn, 0, FLOOR - ((40 if sys.argv[2] == "--bot-ally" else 38) << 8), 0, 0, 1) + sector()
    if sys.argv[2] == "--bot-ally":
        # TDM. Stand beside the enemy in a narrow hall, with our teammate
        # looking down the hall at both of us. Give the teammate an RPG.
        corners = [(-9700, -920), (1450, -920), (1450, 920), (-9700, 920)]
        starts = [sprite(-6400, 0, APLAYER), sprite(1200, 0, APLAYER, ang=1024),
                  sprite(-6400, 0, 23), sprite(-6400, 0, 44)]
    else:
        corners = [(-10000, -10000), (10000, -10000), (10000, 10000), (-10000, 10000)]
        if sys.argv[2] == "--bot-airstrike":
            # In NAM and WWII GI, tile 51 drops vertically and explodes.
            starts = [sprite(0, 0, APLAYER), sprite(0, 0, APLAYER), sprite(2000, 0, 51, z=-39000)]
        else:
            # WWII GI. At this range the Colts are safe, the Garand is not.
            pickup = 25 if sys.argv[2] == "--bot-garand" else 36
            starts = []
            for i, x in enumerate((-620, 620)):
                starts.extend([sprite(x, 0, APLAYER, ang=i*1024), sprite(x, 0, pickup)])
    walls = [wall(x, y, (i+1)%4) for i, (x, y) in enumerate(corners)]
    for group in (walls, starts):
        out += struct.pack("<H", len(group)) + b"".join(group)
    open(sys.argv[1], "wb").write(out)
    sys.exit(0)

if sys.argv[2:] == ["--bot-supply"]:
    # A row of floor seams separates each player from a shotgun.
    # Both starts have line of sight to the opponent and their weapon.
    ys = [-5600, 1700, 1880, 2060, 2240, 5600]
    rooms = len(ys) - 1
    out = struct.pack("<iiiihhH", 7, -3800, 0, FLOOR - (40 << 8), 0, 0, rooms)
    walls = []
    for i, (top, bottom) in enumerate(zip(ys, ys[1:])):
        out += sector(i * 4)
        corners = [(-7000, top), (7000, top), (7000, bottom), (-7000, bottom)]
        links = {}
        if i > 0:
            links[0] = (i*4 - 2, i - 1)
        if i + 1 < rooms:
            links[2] = (i*4 + 4, i + 1)
        for k, (x, y) in enumerate(corners):
            walls.append(wall(x, y, i*4 + (k+1)%4, *links.get(k, ())))
    sprites = [sprite(-3800, 0, APLAYER), sprite(3800, 0, APLAYER, ang=1024),
               sprite(-3800, 4000, 28, sect=rooms-1), sprite(3800, 4000, 28, sect=rooms-1)]
    out += struct.pack("<H", len(walls)) + b"".join(walls)
    out += struct.pack("<H", len(sprites)) + b"".join(sprites)
    open(sys.argv[1], "wb").write(out)
    sys.exit(0)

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
    if marker:  # Walk a few steps to collect the item, then watch it respawn.
        sprites += [sprite(x + 1070, y, 23) for x, y in starts]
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
        elif bot_eye:
            sprites.append(sprite(x, y, 0, ang=n * 1024, lotag=62))
            if n == 1:
                # The Unseen Eye needs 400 magic. Each Essence adds 100.
                sprites.append(sprite(x, y, 0, lotag=21))
                # One of the four lies off the direct route to the enemy.
                sprites.extend(sprite(x, y, 3502, lotag=49) for _ in range(3))
                sprites.append(sprite(x - 900, y - 1940, 3502, lotag=49))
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
            # The last pickup initially equips the wrong gun for
            # this distance. Let the bot decide to switch for itself.
            if bot_boost:
                sprites.append(sprite(x, y, 1348 if sys.argv[2] == "--bot-holo" else 55))
            if bot_close:
                sprites.extend(sprite(x, y, tile) for tile in (22, 28, 23, 44, 49))
            if bot_far:
                sprites.extend(sprite(x, y, tile) for tile in (23, 28, 44, 49))
        continue
    angle = 0 if wall_test or launch or pickup else (n * 512 + 256) & 2047
    sprites.append(sprite(x, y, APLAYER, ang=n * 1024 if seek else angle, lotag=int(ally)))
    if pickup:
        sprites.append(sprite(x + 6000, y, 28))  # Shotgun
        continue
    if launch:
        sprites.append(sprite(x, y, 29 if duke64 else 23))   # RPG
        sprites.append(sprite(x, y, 43 if seek else 42 if duke64 else 44))   # heat seekers or regular rockets
        continue
    if exit_test:
        # A usable end button in front of every multiplayer spawn.
        button = bytearray(sprite(x + 484, y, 142, ang=1024, lotag=-1, z=-(24 << 8)))
        struct.pack_into("<h", button, 12, 80)
        struct.pack_into("<BB", button, 20, 16, 16)
        sprites.append(button)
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
