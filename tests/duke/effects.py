#!/usr/bin/env python3
"""Check that network prediction presents Duke's shots, flashes and pump sounds once.

Run with NNB_GRP=/path/to/atomic/DUKE3D.GRP and the built NNBuild.
NNB_BIN can point to another build with eduke32.dat next to it.
"""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import os
import random
import re
import subprocess
import sys
import tempfile
import time


ROOT = Path(__file__).resolve().parents[2]
ROOM = ROOT / "tests/lagcomp/room.py"
SHOTS = 8
EFFECT = re.compile(r"Presentation effect (\d+): tick (\d+), sprite (-?\d+), value (\d+)")


def run_case(root, keyboard, binary, group, port, name, key, weapon, pickup, ammo, sounds):
    case = root / name
    case.mkdir()
    room = case / "effects.map"
    room_script = case / "room.py"
    room_script.write_text(ROOM.read_text().replace(
        "APLAYER, CHAINGUNSPRITE, AMMO, BATTERYAMMO = 1405, 22, 40, 41",
        f"APLAYER, CHAINGUNSPRITE, AMMO, BATTERYAMMO = 1405, {pickup}, 40, {ammo}",
    ))
    subprocess.run([sys.executable, str(room_script), str(room)], check=True)
    for role in ("host", "client"):
        folder = case / role
        folder.mkdir()
        (folder / "home").mkdir()
        (folder / "DUKE3D.GRP").symlink_to(group)
        (folder / "eduke32.dat").symlink_to(binary.with_name("eduke32.dat"))
        (folder / "autoexec.cfg").write_text("r_maxfps 80\ncl_autoaim 0\n")

    common = ["--game", "duke", "--skip-menu", "--skip-cinema", "-usecwd", "-nomusic",
              "-gamegrp", "DUKE3D.GRP", "--monsters", "0", "-masteraddr", "127.0.0.1:9"]
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", SDL_VIDEODRIVER="dummy")
    children = []

    def launch(role, args, **extra):
        folder = case / role
        with (folder / "log").open("w") as log:
            process = subprocess.Popen([str(binary), *common, *args], cwd=folder,
                                       env=dict(env, HOME=str(folder / "home"), **extra),
                                       stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT)
        children.append(process)
        return process

    try:
        children.append(subprocess.Popen(
            [sys.executable, str(ROOT / "tests/sw/udp_delay.py"), str(port + 1), str(port),
             "45", "32", "2", "15"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL))
        launch("host", ["--dedicated", "--startnow", "-map", str(room), "-net", f"/p{port}", "/n0:2"])
        time.sleep(3)
        keys = f"s7 key:{key} s0.5 key:{key} s1.1 " + " ".join(["key:Mouse1 s1.12"] * SHOTS)
        client = launch("client", ["-net", f"/p{port + 2}", "/n0", f"127.0.0.1:{port + 1}"],
                        NNB_KEYS=keys, LD_PRELOAD=str(keyboard), NNB_EFFECTLOG="1", NNB_STREAMLOG="1")
        try:
            client.wait(timeout=22)
        except subprocess.TimeoutExpired:
            pass
    finally:
        for process in reversed(children):
            if process.poll() is None:
                process.terminate()
        for process in children:
            try:
                process.wait(timeout=4)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()

    log = (case / "client/log").read_text(errors="replace")
    assert re.search(r"\b[1-9]\d* were taken\b", log), (name, "no host snapshots applied")
    effects = [tuple(map(int, row)) for row in EFFECT.findall(log)]
    flashes = [(tick, actor) for effect, tick, actor, value in effects if effect == 1 and value == weapon]
    assert len(flashes) == SHOTS and len(set(flashes)) == SHOTS, (name, "flashes", flashes)
    player = flashes[0][1]
    firstShot = min(tick for tick, _ in flashes)
    for sound in sounds:
        starts = [tick for effect, tick, actor, value in effects
                  if effect == 0 and actor == player and value == sound and tick >= firstShot - 4]
        assert len(starts) == SHOTS and len(set(starts)) == SHOTS, (name, "sound", sound, starts)
    assert not re.search(r"out of sync|state differs|segmentation fault|sigsegv", log, re.I), case
    print(f"{name} passed with {SHOTS} flashes and {SHOTS} presentations of each sound", flush=True)


def main():
    group = Path(os.environ["NNB_GRP"]).resolve(strict=True)
    binary = Path(os.environ.get("NNB_BIN", ROOT / "nnbuild")).resolve(strict=True)
    root = Path(tempfile.mkdtemp(prefix="nnb-duke-effects-"))
    print(root, flush=True)
    keyboard = root / "keys.so"
    flags = subprocess.check_output(["sdl2-config", "--cflags"], text=True).split()
    subprocess.run([os.environ.get("CC", "cc"), "-shared", "-fPIC", "-O2", "-o", str(keyboard),
                    str(ROOT / "tests/menus/sdlkeys.c"), *flags, "-lSDL2", "-lpthread"], check=True)
    port = random.randrange(29600, 32800)
    cases = [
        ("pistol", "2", 1, 21, 40, (3,)),
        ("shotgun", "3", 2, 28, 49, (109, 169)),
        ("rocket launcher", "5", 4, 23, 44, (7,)),
    ]
    with ThreadPoolExecutor(max_workers=2) as pool:
        jobs = [pool.submit(run_case, root, keyboard, binary, group, port + 6 * index, *case)
                for index, case in enumerate(cases)]
        for job in jobs:
            job.result()


if __name__ == "__main__":
    main()
