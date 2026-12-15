#!/usr/bin/env python3
"""Check shareware map ambience against a headless server streaming snapshots."""

from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import random
import re
import subprocess
import sys
import tempfile
import time


ROOT = Path(__file__).resolve().parents[2]
AMBIENCE = re.compile(r"Random ambience: (\d+) ms, sprite (\d+), sound (\d+), cooldown (\d+) ticks")
LOOP = re.compile(r"Ambient loop (started|stopped): sprite (\d+), sound (\d+)")


def run_level(work, level, emitter, group, host_binary, binary, port):
    binaries = {"host": host_binary, "player": binary}
    for role, exe in binaries.items():
        folder = work / role
        (folder / "home").mkdir(parents=True)
        (folder / "DUKE3D.GRP").symlink_to(group)
        (folder / "eduke32.dat").symlink_to(exe.with_name("eduke32.dat"))
    (work / "player/autoexec.cfg").write_text("r_maxfps 80\n")

    common = ["--game", "duke", "--skip-menu", "--skip-cinema", "-usecwd", "-nomusic",
              "-gamegrp", "DUKE3D.GRP", "-masteraddr", "127.0.0.1:9"]
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", SDL_VIDEODRIVER="dummy",
               NNB_EFFECTLOG="1", NNB_STREAMLOG="1")
    children = []

    def launch(role, args):
        folder = work / role
        with (folder / "out").open("w") as log:
            process = subprocess.Popen([str(binaries[role]), *common, *args], cwd=folder,
                                       env=dict(env, HOME=str(folder / "home")),
                                       stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT)
        children.append(process)
        return process

    try:
        children.append(subprocess.Popen(
            [sys.executable, str(ROOT / "tests/sw/udp_delay.py"), str(port + 1), str(port),
             "45", "115", "2", "25"], stdout=subprocess.DEVNULL))
        # Co-op gives the late joiner a fixed starting sector with a random ambience emitter.
        launch("host", ["--headless", "--startnow", "-v1", f"-l{level}", "--monsters", "0", "--coop", "2",
                        "-net", f"/p{port}", "/n0:8"])
        time.sleep(3)
        client = launch("player", ["-net", f"/p{port + 2}", "/n0", f"127.0.0.1:{port + 1}"])
        try:
            client.wait(timeout=85)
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

    host = (work / "host/out").read_text(errors="replace")
    log = (work / "player/out").read_text(errors="replace")
    assert f"Joined E1L{level}:" in log, f"player never joined E1L{level}"
    taken = [int(count) for count in re.findall(r"in all (\d+) taken", log)]
    assert taken and max(taken) >= 20, "too few snapshots applied during the test"
    assert not re.search(r"out of sync|state differs|segmentation fault|sigsegv", log + host, re.I)

    starts = [(int(ms), int(delay)) for ms, source, _, delay in AMBIENCE.findall(log) if int(source) == emitter]
    assert len(starts) >= 2, f"E1L{level} ambience did not play again after its cooldown"
    for (first, delay), (second, _) in zip(starts, starts[1:]):
        assert (second - first) % (1 << 32) >= (delay + 1) * 1000 // 30, (first, second, delay)
    loops = LOOP.findall(log)
    if level == 1:
        assert ("started", "35", "91") in loops, "the rooftop wind never started"
        assert sum(source == "35" for _, source, _ in loops) == 1, "the rooftop wind restarted or stopped while in range"
    print(f"E1L{level} ambience respected its cooldown across {max(taken)} snapshots", flush=True)


def main():
    group = Path(os.environ["NNB_GRP"]).resolve(strict=True)
    binary = Path(os.environ.get("NNB_BIN", ROOT / "nnbuild")).resolve(strict=True)
    host = Path(os.environ.get("NNB_HOST", binary)).resolve(strict=True)
    work = Path(tempfile.mkdtemp(prefix="nnb-duke-ambience-"))
    print(work, flush=True)
    port = random.randrange(33000, 38000)
    with ThreadPoolExecutor(max_workers=2) as pool:
        checks = [pool.submit(run_level, work / f"e1l{level}", level, emitter, group, host, binary, port + 5 * level)
                  for level, emitter in ((1, 36), (2, 826))]
        for check in checks:
            check.result()


if __name__ == "__main__":
    main()
