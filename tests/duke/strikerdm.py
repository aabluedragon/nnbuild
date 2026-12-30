#!/usr/bin/env python3
"""Verify StrikerDM's rendered effect sizes on a client with a stalling connection."""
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

# Drive the mod's real shots and sample tsprites after its own scaling
# event. The server never renders, so its animation clock stays at zero.
PROBE = """
gamevar CHECK_TICK 0 GAMEVAR_PERPLAYER
gamevar CHECK_SLOT 0 GAMEVAR_PERPLAYER
gamevar CHECK_RAIL 0 GAMEVAR_NOMULTI
gamevar CHECK_PLASMA 0 GAMEVAR_NOMULTI
onevent EVENT_PROCESSINPUT
    getactor[THISACTOR].yvel CHECK_SLOT
    ifvare CHECK_SLOT 1
    {
        addvar CHECK_TICK 1
        ifvare CHECK_TICK 44 shoot RAILGUNSHOT
        ifvare CHECK_TICK 100 shoot PLASMABALL
        ifvarg CHECK_TICK 161 setvar CHECK_TICK 0
    }
endevent
appendevent EVENT_ANIMATESPRITES
    ifactor RAILGUNTRAIL
    {
        gettspr[THISACTOR].tsprxrepeat CHECK_RAIL
        addlogvar CHECK_RAIL
    }
    ifactor LDEXPLOSION
    {
        gettspr[THISACTOR].tsprxrepeat CHECK_PLASMA
        addlogvar CHECK_PLASMA
    }
endevent
"""


def check(root, mod, port):
    arena = root / "wall.map"
    subprocess.run([sys.executable, ROOT / "tests/lagcomp/room.py", arena, "--wall"], check=True)

    def prepare(folder):
        command = match.prepare("atomic", folder)
        (folder / "SDM.pk3").symlink_to(mod)
        (folder / arena.name).symlink_to(arena)
        (folder / "check.con").write_text(PROBE)
        return command + ["-m", "-gSDM.pk3", "-mx", "check.con", "--zeroping", "all"]

    host, guest = root / "host", root / "guest"
    server = prepare(host) + ["--dedicated", "-map", arena.name]
    client = prepare(guest)
    match.connect("duke", server, client, 0, port)
    client[client.index(f"127.0.0.1:{port}")] = f"127.0.0.1:{port+2}"
    processes = []
    try:
        processes.append(subprocess.Popen(
            [sys.executable, ROOT / "tests/sw/udp_delay.py", str(port+2), str(port), "64", "90", "0", "12"],
            env=dict(os.environ, UDP_RETURN_STALL="4900:2800"), stdin=subprocess.PIPE, stdout=subprocess.DEVNULL))
        match.launch(host, server, processes)
        time.sleep(2.5)
        match.launch(guest, client, processes)
        start = time.monotonic()
        joined = None
        while True:
            log = (guest / "out.txt").read_text(errors="replace")
            now = time.monotonic()
            if any(p.poll() is not None for p in processes) or now - start > 55:
                raise RuntimeError(f"Match failed\n{log[-1000:]}")
            if joined is None and "in the match as player" in log:
                joined = now
            if joined is not None and now - joined > 24:
                break
            time.sleep(.2)
    finally:
        match.stop(processes)

    for kind, floor, ceiling in (("RAIL", 6, 18), ("PLASMA", 24, 72)):
        values = [int(x) for x in re.findall(rf"CONLOGVAR: L=\d+ CHECK_{kind} .*? =(\d+)", log)]
        if len(values) < 10 or not floor < max(values) <= ceiling:
            raise RuntimeError(f"{kind}: {len(values)} samples, maximum {max(values, default=0)}")
        print(f"{kind}: {len(values)} samples, maximum {max(values)}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--mod", type=Path, default=os.environ.get("NNB_SDM"))
    parser.add_argument("--port", type=int, default=36910)
    args = parser.parse_args()
    if not args.mod or not args.mod.is_file():
        parser.error("set NNB_SDM or pass --mod with the path to StrikerDM-r245.pk3")
    with tempfile.TemporaryDirectory(prefix="duke-sdm-") as work:
        check(Path(work), args.mod.resolve(), args.port)
