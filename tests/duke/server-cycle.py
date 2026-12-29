#!/usr/bin/env python3
"""Dedicated console, maplist, companions and exit-button regressions on loopback."""
import argparse
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tests/bots"))
sys.path.insert(0, str(ROOT / "tests/rounds"))
import run as match
from loading import check_loading


def room(path, flag):
    subprocess.run([sys.executable, ROOT / "tests/lagcomp/room.py", path, flag], check=True)


def log(directory):
    return (directory / "out.txt").read_text(errors="replace")


def wait(directory, processes, pattern, after=0, timeout=30):
    deadline = time.monotonic() + timeout
    while True:
        text = log(directory)[after:]
        if re.search(pattern, text, re.I):
            return text
        if any(p.poll() is not None for p in processes) or time.monotonic() > deadline:
            raise RuntimeError(f"{directory.name} did not reach {pattern!r}\n{text[-1100:]}")
        time.sleep(.02)


def send(server, command):
    server.stdin.write((command + "\r\n").encode())
    server.stdin.flush()


def check(game, folder, port, mode):
    host, guest = folder / "host", folder / "guest"
    server, client = match.prepare(game, host), match.prepare(game, guest)
    server += ["--dedicated", "--name", "Arena", "--monsters", "0"]
    if mode in ("exit", "changelevel"):
        # A local E1L1 override uses the real end-of-level path and level
        # names. A changelevel command would update the menu state too early.
        # Shareware always reads its built-in levels from the base archive.
        if mode == "exit":
            for directory in (host, guest):
                room(directory / "E1L1.MAP", "--exit")
        server += ["--volume", "1", "--level", "1"]
    else:
        maps = host / "maps"
        maps.mkdir()
        (host / "maplist.txt").write_text(
            '\ufeff# cycle\r\n\r\n"maps/First Room.MAP" # 1\r\nmaps/bravo.map\r\nE1L1\r\n', encoding="utf-8")
        room(maps / "First Room.MAP", "--wall")
        room(maps / "bravo.map", "--pickup")
        # A silent MIDI with an end-of-track event, plus a two-by-two tile.
        music = bytes.fromhex("4d546864 00000006 0000 0001 0060 4d54726b 0000000b 00ff510307a120 60ff2f00")
        art = struct.pack("<4i2hi4B", 1, 1, 6066, 6066, 2, 2, 0, 1, 9, 21, 27)
        for stem, suffix in (("first room", "_00.ART"), ("bravo", ".art")):
            (maps / (stem + ".MID")).write_bytes(music)
            (maps / (stem + suffix)).write_bytes(art)
        (guest / "bravo.map").write_bytes(b"personal copy")
        if mode == "direct":
            server += ["-map", "maps/First Room.MAP", "--cmd", "sv_maprotation 1"]
        else:
            server += ["--mapcycle-start", "1"]
    match.connect("duke", server, client, 1, port)
    processes = []
    try:
        match.launch(host, server, processes)
        wait(host, processes, "Server console ready")
        admin = processes[0]
        send(admin, "listplayers")
        wait(host, processes, "Players:")
        if mode in ("cycle", "direct"):
            send(admin, "mapcycle list")
            wait(host, processes, r"1\. current \| maps/First Room\.MAP \(current\)")
        previous = os.environ.pop("NNB_TESTUSE", None)
        try:
            if mode == "exit":
                os.environ["NNB_TESTUSE"] = "36"
            match.launch(guest, client, processes)
        finally:
            if previous is None:
                os.environ.pop("NNB_TESTUSE", None)
            else:
                os.environ["NNB_TESTUSE"] = previous
        joined = wait(guest, processes, "Late join: in the match")
        if mode in ("exit", "changelevel"):
            if mode == "changelevel":
                send(admin, "changelevel 1 2" if game == "atomic" else "changelevel 2")
            text = wait(guest, processes, "E1L2: RED LIGHT DISTRICT", len(joined), 45)
            check_loading(text, "RED LIGHT DISTRICT")
            if mode == "changelevel":
                history = log(host)
                assert history.index("joined the game in progress") < history.index("Changing server level to E1L2")
        else:
            # Request rotation as soon as the client has a snapshot, even
            # if its first live input hasn't reached the host yet.
            send(admin, "nextmap")
            text = wait(guest, processes, r"User map: .*/bravo\.map", len(joined))
            check_loading(text, "bravo")
            for title in ("First Room", "bravo"):
                cached = list((guest / "netcache").glob("*/" + title + "_00.art"))
                assert len(cached) == 1 and cached[0].read_bytes() == art
                assert (cached[0].parent / (title + ".mid")).read_bytes() == music
                assert re.search(r"Per-map \.art file .*/" + title + r"_00\.art loaded", joined + text)
                assert re.search(r"Map companion music: .*/" + title + r"\.mid", joined + text)
            assert (guest / "bravo.map").read_bytes() == b"personal copy"
            mark = len(log(guest))
            send(admin, "sv_maprotation 0")
            send(admin, "mapcycle start 3")
            text = wait(guest, processes, "E1L1: HOLLYWOOD HOLOCAUST", mark)
            check_loading(text, "HOLLYWOOD HOLOCAUST")
            send(admin, "mapcycle list")
            wait(host, processes, r"3\. current \| E1L1 \(current\)")
        send(admin, "quit")
        assert admin.wait(timeout=12) == 0
        print(f"PASS {game} {mode}", flush=True)
    finally:
        match.stop(processes)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--atomic", action="store_true", help="use NNB_DUKE_FULL instead of NNB_DUKE")
    parser.add_argument("--port", type=int, default=39082)
    args = parser.parse_args()
    os.environ["NNB_LOADLOG"] = "1"
    for case in ["cycle", "direct", "changelevel"] + (["exit"] if args.atomic else []):
        with tempfile.TemporaryDirectory(prefix="nnb-cycle-") as work:
            check("atomic" if args.atomic else "duke", Path(work), args.port, case)
