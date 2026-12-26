"""Seppuku Station regression fixtures for prediction.sh. Needs a local SW.GRP."""
import math
from pathlib import Path
import re
import struct
import sys


def fixture(script, source, dest):
    # Shareware always loads the built-in map. Use an isolated copy and
    # move starts (and the existing Uzis) without changing the level geometry.
    data = bytearray(Path(source).read_bytes())
    assert data[:12] == b"KenSilverman"
    count, = struct.unpack_from("<I", data, 12)
    start = 16 + 16 * count
    for i in range(count):
        name, size = struct.unpack_from("<12sI", data, 16 + 16 * i)
        if name.rstrip(b"\0").upper() == b"$BULLET.MAP":
            break
        start += size
    else:
        raise SystemExit("SW.GRP does not contain Seppuku Station")
    board = memoryview(data)[start:start + size]
    assert struct.unpack_from("<i", board)[0] == 7
    walls = 22 + 40 * struct.unpack_from("<H", board, 20)[0]
    sprites = walls + 2 + 32 * struct.unpack_from("<H", board, walls)[0]
    if script == "toycar":
        x, y, sector, angle = -64256, 43008, 35, 0
    else:
        x, y, sector, angle = -65000, 49024, 477, 1024
    floor, = struct.unpack_from("<i", board, 22 + 40 * sector + 8)
    struct.pack_into("<iiihh", board, 4, x, y, floor - (58 << 8), angle, sector)
    for i in range(struct.unpack_from("<H", board, sprites)[0]):
        pos = sprites + 2 + 44 * i
        tile, = struct.unpack_from("<h", board, pos + 14)
        tag, = struct.unpack_from("<h", board, pos + 40)
        if tile == 2307 and tag in (42, 48):
            struct.pack_into("<h", board, pos + 28, angle)
        elif tile != 1797 or script != "lamps":
            continue
        struct.pack_into("<iii", board, pos, x, y, floor)
        struct.pack_into("<h", board, pos + 24, sector)
    with Path(dest).open("xb") as out:
        out.write(data)


def check(script, path):
    lines = Path(path).read_text(errors="replace").splitlines()
    reports = [int(x) for line in lines for x in re.findall(r"; (\d+) ticks differed", line)]
    assert reports and not any(reports), "missing or divergent match states"
    if script == "lamps":
        # Both the fixture and its shadow must disappear in one transition.
        frames, lit = [], []
        for line in lines:
            if line.startswith("viewlog: at ") and " view z " in line:
                frames.append(float(line.split()[2]))
                lit.append(False)
            elif frames and " sprite 184 " in line and " tile 4816 " in line:
                lit[-1] = True
        assert sum(lit) > 20 and frames[-1] - frames[len(lit) - 1 - lit[::-1].index(True)] > 1000, "lamp did not break"
        transitions = sum(a != b for a, b in zip(lit, lit[1:]))
        assert transitions == 1, f"lamp visibility changed {transitions} times"
        print(f"Lamp vanished once and stayed gone through {len(frames)} frames")
        return

    # A flag mounted on the toy car sits about 321 units from the pivot.
    # Measure distance from the *rendered* line of sight to that attachment.
    driving = False
    bearings, offsets = [], []
    until = None
    for line in lines:
        if line.startswith("viewlog: at ") and " on object " in line:
            now = float(line.split()[2])
            # Stop before the second Use, when the camera is released
            # before the host's delayed player leaves the controls.
            if until is None and " run (tick " in line:
                until = now + 5400
            driving = " run (tick " in line and " on object 1," in line and now < until
            if driving:
                bearings.append(float(line.split()[9]))
        elif driving and line.startswith("viewlog: at ") and " view z " in line:
            angle = float(line.split()[11]) * math.pi / 1024
        elif driving and line.startswith("tswatch: ") and " sprite 152 at " in line:
            x, y = map(int, line.split()[7:9])
            offsets.append(abs((x + 64256) * math.sin(angle) - (y - 43008) * math.cos(angle)))
    assert len(offsets) >= 50, "remote control not exercised"
    assert max(offsets) < 355, f"car separated from tracking camera by {max(offsets):.1f}"
    turn = max((x - 1536 + 1024) % 2048 - 1024 for x in bearings)
    assert 540 < turn < 1000, f"unexpected steering angle {turn}"
    print(f"Car tracked for {len(offsets)} frames, maximum flag offset {max(offsets):.1f}, turn {turn:.0f}/2048")


if __name__ == "__main__":
    if sys.argv[1] == "fixture":
        fixture(*sys.argv[2:])
    else:
        check(*sys.argv[2:])
