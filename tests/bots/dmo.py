#!/usr/bin/env python3
"""Measure input timing in local proDuke and Shadow Warrior multiplayer demos, without names or chat."""
import argparse
from collections import Counter, defaultdict
from itertools import groupby
import math
from pathlib import Path
import re
import struct
import sys

HZ = 30
SW_HZ = 40
INPUT = struct.Struct("<bbhhI")  # turn, look, world X and Y, buttons
SW_INPUT = struct.Struct("<hhbbI")  # classic X, Y, turn, aim, buttons
KURO = struct.Struct("<hhiiiiI")  # X, Y, turn, aim, angle, horizon, buttons
MODES = ("dm", "coop", "tdm")


def check(ok):
    if not ok:
        raise ValueError("invalid or unsupported input block")


def unpack(chunk):
    """Build KLZW (source/build/src/klzw.cpp), including the shorter code words."""
    size, end = struct.unpack_from("<HH", chunk)
    check(size <= 16384)
    if not end:
        check(len(chunk) == size + 4)
        return chunk[4:]
    check(256 < end <= 256 + size)
    table = [bytes([v]) for v in range(256)]
    result = bytearray()
    bit, width = 32, 8
    for i in range(256, end):
        pos = bit >> 3
        v = (int.from_bytes(chunk[pos:pos+3], "little") >> (bit & 7)) & ((1 << width) - 1)
        bit += width
        mask = (1 << (width - 1)) - 1
        if (v & mask) > ((i - 1) & mask):
            bit -= 1
            v &= mask
        check(v < i and bit <= len(chunk) * 8)
        text = table[v]
        if i > 256:
            table[-1] = table[-1][:-1] + text[:1]
        table.append(text + text[:1])
        result.extend(text)
        check(len(result) <= size)
        if i + 1 > 1 << width:
            width += 1
    check(len(result) == size)
    return bytes(result)


def blocks(data, records, end, players):
    pos = 96 + players * 40
    if data[28] == 1 and data[pos:pos+2] == b"\0\0":
        pos += 202  # equipment carried over from a previous co-op map
    check(pos < end <= len(data))
    while pos < end:
        count, n = struct.unpack_from("<HB", data, pos)
        pos += 3
        check(0 < count <= min(records, 5000) and 1 <= n <= 8 and count % n == 0)
        raw = bytearray()
        while len(raw) < count * INPUT.size:
            length, = struct.unpack_from("<H", data, pos)
            pos += 2
            check(4 <= length <= 16388 and pos + length <= end)
            part = unpack(data[pos:pos+length])
            check(len(part))
            raw.extend(part)
            pos += length
        check(len(raw) == count * INPUT.size)
        # One absolute input per player followed by bytewise deltas.
        stride = n * INPUT.size
        for i in range(stride, len(raw)):
            raw[i] = (raw[i] + raw[i-stride]) & 255
        records -= count
        yield n, raw
    check(records == 0 and pos == end)


class Sample:
    def __init__(self, hz=HZ):
        self.hz = hz
        self.counts = Counter()
        self.runs = defaultdict(Counter)

    def player(self, data, n, slot):
        # A signed byte in proDuke turns by two Build angle units.
        self.track((turn*2, x, y, buttons & 4, buttons & 1, (buttons >> 8) & 15, buttons)
                   for turn, _, x, y, buttons in interleaved(data, INPUT, n, slot))

    def track(self, inputs):
        counts, runs = Counter(), defaultdict(Counter)
        prev = None
        change = start = held_jump = 0
        pressed = False
        selection = last_buttons = 0
        for tick, (turn, x, y, shoot, up, key, buttons) in enumerate(inputs):
            speed = math.hypot(x, y)
            check(speed < 6000)
            move, fire, jump = speed > 150, bool(shoot), bool(up)
            angle = math.atan2(y, x) * 1024 / math.pi
            counts["inputs"] += 1
            counts["move"] += move
            counts["fast"] += speed > 2980
            counts["fire"] += fire
            counts["moving_fire"] += move and fire
            # A key press is a request. Availability, ammo and the current
            # weapon animation determine whether the switch succeeds.
            if key and key != selection:
                counts["select"] += 1
                runs["key"][key] += 1
            selection = key
            # SW stores one inventory shortcut in bits 4..6. Duke
            # has independent action bits. Count presses, not held ticks.
            if self.hz == SW_HZ:
                if (buttons >> 4) & 7 == 3 and (last_buttons >> 4) & 7 != 3:
                    counts["smoke_bomb"] += 1
            else:
                pressed_now = buttons & ~last_buttons
                if pressed_now & (1 << 12):
                    counts["steroids"] += 1
                if pressed_now & (1 << 24):
                    counts["holoduke"] += 1
            last_buttons = buttons
            if jump:
                counts["jump"] += held_jump == 0
                held_jump += 1
            elif held_jump:
                runs["jump_hold"][held_jump] += 1
                held_jump = 0
            if turn:
                counts["turn"] += 1
                runs["turn"][abs(turn)] += 1
            if prev:
                delta = (angle - prev[3] + 1024) % 2048 - 1024
                if move != prev[0] or (move and abs(delta) > 158):
                    if change:
                        runs["direction"][tick - change] += 1
                    change = tick
            prev = move, fire, jump, angle
            if tick == 0 or fire != pressed:
                if tick:
                    runs["burst" if pressed else "gap"][tick - start] += 1
                start = tick
                pressed = fire
        runs["burst" if pressed else "gap"][counts["inputs"] - start] += 1
        if held_jump:
            runs["jump_hold"][held_jump] += 1
        if counts["move"] < 50:
            return  # inactive or disconnected player
        self.counts.update(counts)
        for key, values in runs.items():
            self.runs[key].update(values)

    def add(self, sample):
        check(self.hz == sample.hz)
        self.counts.update(sample.counts)
        for key, values in sample.runs.items():
            self.runs[key].update(values)

    def report(self, mode):
        counts = self.counts
        total = counts["inputs"]
        if not total:
            return
        games = counts["games"]
        print(f"{mode}  {games} match{'es' if games != 1 else ''}, {total} active inputs at {self.hz} Hz")
        print("  " + ", ".join(f"{key} {100 * counts[key] / total:.2f}%" for key in ("move", "fast", "fire", "turn"))
              + f", jump starts/min {60 * self.hz * counts['jump'] / total:.2f}")
        if counts["fire"]:
            print(f"  moving while firing {100 * counts['moving_fire'] / counts['fire']:.2f}%")
        keys = ", ".join(f"{key}={count}" for key, count in sorted(self.runs["key"].items()))
        print(f"  weapon requests/min {60 * self.hz * counts['select'] / total:.2f}  {keys}")
        actions = ("smoke_bomb",) if self.hz == SW_HZ else ("steroids", "holoduke")
        print("  inventory hotkey presses  " + ", ".join(f"{key}={counts[key]}" for key in actions))
        for key in ("burst", "gap", "direction", "turn", "jump_hold"):
            hist = self.runs[key]
            if not hist:
                continue
            percentiles = []
            for p in (25, 50, 75, 90):
                left = p * sum(hist.values())
                for length in sorted(hist):
                    left -= 100 * hist[length]
                    if left <= 0:
                        percentiles.append(str(length))
                        break
            print(f"  {key} p25/50/75/90  {' / '.join(percentiles)}")


def interleaved(data, packet, n, slot):
    for pos in range(slot * packet.size, len(data), n * packet.size):
        yield packet.unpack_from(data, pos)


def sw_demo(data):
    """Kuro v2 adds a prefix and fixed-point fields to the classic format."""
    if data.startswith(b"KURODMO\x1a"):
        version, header = struct.unpack_from("<HH", data, 8)
        check(version == 2 and header >= 315)
        n, packet, unit = data[32], KURO, 65536
    else:
        header, n, packet, unit = 35, data[16], SW_INPUT, 1
    check(2 <= n <= 8)
    settings = header + 18*n + 2  # x, y, z, flags, angle per player and a short skill
    game, team = struct.unpack_from("<hB", data, settings+12)
    check(game in (1, 3) and team <= 1)
    mode = "coop" if game == 3 else "tdm" if team else "dm"
    start = settings + 20
    # Stop at the terminator, before any trailer or chat records.
    marker = b"\xff" * packet.size
    end = next((pos for pos in range(start, len(data), packet.size)
                if data.startswith(marker, pos)), -1)
    check(end >= start and (end-start) % (n * packet.size) == 0)
    sample = Sample(SW_HZ)
    if end-start >= n * packet.size * SW_HZ * 60:
        rows = memoryview(data)[start:end]
        for slot in range(n):
            # SW uses 2240 for a full-speed axis vs 2560 in proDuke. Convert
            # the turn with the three-tic DoPlayerTurn scale.
            sample.track((round(turn * 180 / (128 * unit)), x*8/7, y*8/7, bits & (1<<17), bits & (1<<19), bits & 15, bits)
                         for x, y, turn, *_, bits in interleaved(rows, packet, n, slot))
        sample.counts["games"] = 1
    return "sw " + mode, sample


def bot_log(path):
    """Project local steering onto the same world axes as the reference demos."""
    sample = None
    lives = defaultdict(list)
    jumps = Counter()
    mode = None
    with path.open(errors="replace") as log:
        for line in log:
            if "Bot input " not in line and "Bot map " not in line:
                continue
            fields = {k: int(v) for k, v in re.findall(r"(\w+)=(-?\d+)", line)}
            if "Bot map " in line:
                hz = fields["hz"]
                check(hz in (HZ, SW_HZ))
                if sample is None:
                    sample = Sample(hz)
                label = ("dm", "tdm", "coop")[fields["mode"]]
                if hz == SW_HZ:
                    label = "sw " + label
                check(sample.hz == hz and (mode is None or mode == label))
                mode = label
                sample.counts["games"] += 1
                continue
            slot = fields["slot"]
            check(sample is not None)
            if fields["tick"] == 1 and lives[slot]:
                sample.track(lives[slot])
                lives[slot].clear()
                jumps[slot] = 0
            if len(lives[slot]) != fields["tick"]-1:
                raise ValueError("use NNB_BOTLOG=2 for every input")
            angle = fields["angle"] * math.pi / 1024
            f, r = fields["forward"], fields["right"]
            # Normalize both games to 2560 world units per full-speed axis.
            x = round((math.cos(angle)*f - math.sin(angle)*r)*2.5)
            y = round((math.sin(angle)*f + math.cos(angle)*r)*2.5)
            item = fields.get("item", -1)
            if sample.hz == SW_HZ:
                buttons = (item + 1) << 4
            else:
                buttons = 1 << item if item in (12, 24) else 0
            lives[slot].append((fields["turn"], x, y, fields["shoot"], fields["jump"] > jumps[slot],
                                fields.get("select", -1) + 1, buttons))
            jumps[slot] = fields["jump"]
    check(mode is not None)
    for data in lives.values():
        sample.track(data)
    return mode, sample


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bot-log", action="store_true", help="read Duke or SW host logs made with NNB_BOTLOG=2")
    parser.add_argument("files", nargs="+", type=Path)
    opt = parser.parse_args()
    modes = {}
    for path in opt.files:
        try:
            check(96 <= path.stat().st_size <= 64 * 1024 * 1024)
            if opt.bot_log:
                mode, sample = bot_log(path)
                modes.setdefault(mode, Sample(sample.hz)).add(sample)
                continue
            data = path.read_bytes()
            if data.startswith(b"KURODMO\x1a") or data[:16].split(b"\0")[0].lower().endswith(b".map"):
                mode, sample = sw_demo(data)
                modes.setdefault(mode, Sample(sample.hz)).add(sample)
                continue
            records, version = struct.unpack_from("<IB", data)
            end, = struct.unpack_from("<I", data, 21)
            players, mode = data[95], data[28]
            if version not in (151, 152) or mode >= len(MODES) or not 2 <= players <= 8 or records < players * HZ * 60:
                continue
            check(records <= 4_000_000)
            sample = Sample()
            for n, rows in groupby(blocks(data, records, end, players), key=lambda row: row[0]):
                track = b"".join(raw for _, raw in rows)
                for slot in range(n):
                    sample.player(track, n, slot)
            sample.counts["games"] = 1
            modes.setdefault(MODES[mode], Sample()).add(sample)
        except (OSError, ValueError, KeyError, IndexError, struct.error) as error:
            print(f"Skipping {path.name} ({error})", file=sys.stderr)
    for mode, sample in sorted(modes.items()):
        sample.report(mode)
    return int(not any(s.counts["inputs"] for s in modes.values()))


if __name__ == "__main__":
    sys.exit(main())
