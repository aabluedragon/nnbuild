#!/usr/bin/env python3
"""Verify remote pain, death and jetpack sound lifetimes in Duke Atomic."""
import argparse
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tests/bots"))
import run as match

# Drive the playing host. Ask for the same sample while hurt and when
# killed, as GAME.CON can do. Turning the pack off directly models a
# correction that missed the normal toggle's call to S_StopEnvSound.
PROBE = """
gamevar CHECK_AGE 0 GAMEVAR_PERPLAYER
gamevar CHECK_PLAYER 0 GAMEVAR_PERPLAYER
onevent EVENT_PROCESSINPUT
    getactor[THISACTOR].yvel CHECK_PLAYER
    ifvare CHECK_PLAYER 0
    {
        addvar CHECK_AGE 1
        ifvare CHECK_AGE 180
        {
            strength 20
            sound DUKE_DEAD
        }
        ifvare CHECK_AGE 225
        {
            setplayer[THISACTOR].jetpack_amount 500
            setplayer[THISACTOR].jetpack_on 11
        }
        ifvare CHECK_AGE 253 setplayer[THISACTOR].jetpack_on 0
        ifvare CHECK_AGE 285
        {
            strength 0
            sound DUKE_DEAD
        }
    }
endevent
"""


def check(root, port):
    arena = root / "wall.map"
    subprocess.run([sys.executable, ROOT / "tests/lagcomp/room.py", arena, "--wall"], check=True)

    def prepare(folder):
        command = match.prepare("atomic", folder)
        (folder / arena.name).symlink_to(arena)
        (folder / "test.con").write_text(PROBE)
        return command + ["-m", "-mx", "test.con", "--zeroping", "all"]

    host, guest = root / "host", root / "guest"
    server, client = prepare(host) + ["-map", arena.name], prepare(guest)
    match.connect("duke", server, client, 0, port)
    processes = []
    try:
        match.launch(host, server, processes)
        time.sleep(2)
        match.launch(guest, client, processes)
        start = time.monotonic()
        log = ""
        while time.monotonic() - start < 13 and all(p.poll() is None for p in processes):
            time.sleep(.2)
            log = (guest / "out.txt").read_text(errors="replace")
            voices = re.findall(r"sound started: (\d+) \(asked 41\) sprite (\d+) by match tick (\d+)", log)
            if len(voices) < 2:
                continue
            (_, actor, _), (_, victim, _) = voices[:2]
            assert [v[0] for v in voices[:2]] == ["211", "41"] and actor == victim, voices
            assert f"sound started: 50 (asked 50) sprite {actor}" in log
            assert f"Jetpack voice stopped: sound 50 sprite {actor} " in log
            print("Remote wound, jetpack correction and death passed")
            return
        raise RuntimeError("Missing voice events\n" + log[-800:])
    finally:
        match.stop(processes)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", type=int, default=36920)
    os.environ["NNB_SOUNDLOG"] = "1"
    with tempfile.TemporaryDirectory(prefix="duke-voices-") as work:
        check(Path(work), parser.parse_args().port)
