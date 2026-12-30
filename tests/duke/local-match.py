#!/usr/bin/env python3
"""Duke local match lag meter and legacy MIDI marker regressions."""
import argparse
import os
from pathlib import Path
import signal
import struct
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tests/bots"))
import run as match


def wait(folder, processes, message):
    deadline = time.monotonic() + 25
    while True:
        log = (folder / "out.txt").read_text(errors="replace")
        if message in log:
            return log
        if any(p.poll() is not None for p in processes) or time.monotonic() > deadline:
            raise RuntimeError(f"Waiting for {message!r}\n{log[-900:]}")
        time.sleep(.04)


def room(game, folder):
    cmd = match.prepare(game, folder)
    subprocess.run([sys.executable, ROOT / "tests/lagcomp/room.py", folder / "room.map", "--wall"], check=True)
    return cmd + ["--monsters", "0", "--map", "room.map"]


def music(game, folder, events, playable):
    cmd = room(game, folder) + ["--bots", "1"]
    # Silent track. Test both explicit and running status, plus malformed
    # events next to the three controller/value pairs used by Cosmic Duel.
    track = bytes.fromhex(events)
    header = struct.pack(">4sIHHH4sI", b"MThd", 6, 0, 1, 96, b"MTrk", len(track))
    (folder / "room.mid").write_bytes(header + track)
    processes = []
    try:
        match.launch(folder, cmd, processes)
        log = wait(folder, processes, "User map:")
        assert "Map companion music:" in log and "/room.mid" in log
        playing = any("Music: playing " in line and "/room.mid" in line for line in log.splitlines())
        assert playing == playable, f"{events}: expected playable={playable}\n{log[-800:]}"
    finally:
        match.stop(processes)


def meter(game, folder, port=None):
    from Xlib import X, display

    processes = []
    try:
        if port is None:
            cmd = room(game, folder) + ["--bots", "1"]
        else:
            host = room(game, folder) + ["--dedicated"]
            folder = folder / "guest"
            cmd = match.prepare(game, folder)
            match.connect("duke", host, cmd, 1, port)
            match.launch(folder.parent, host, processes)
            wait(folder.parent, processes, "Server console ready")
        (folder / "autoexec.cfg").write_text("r_maxfps 60\nr_showfps 1\ncl_showcoords 0\n")
        env = dict(os.environ, HOME=str(folder / "home"), SDL_VIDEODRIVER="x11",
                   SDL_AUDIODRIVER="dummy", NNB_STREAMLOG="1", NNB_BOTSEED="0")
        with (folder / "out.txt").open("wb") as stream:
            player = subprocess.Popen(cmd + ["-windowed"], cwd=folder, env=env, stdin=subprocess.PIPE,
                                      stdout=stream, stderr=subprocess.STDOUT)
            processes.append(player)
        log = wait(folder, processes, "User map:" if port is None else "states came")
        if port is None:
            assert "Local match with 1 bot" in log
        wid = subprocess.check_output(["xdotool", "search", "--onlyvisible", "--pid", str(player.pid)])
        screen = display.Display()
        win = screen.create_resource_object("window", int(wid.splitlines()[-1]))
        width = win.get_geometry().width

        def dots():
            # The normal 8x8 period glyph lights pixels 2 and 3 of row 5.
            # The counter on the right starts red and turns white. Check
            # the red channel in Xvfb's BGRX pixels for both.
            raw = win.get_image(0, 0, width, 10, X.ZPixmap, 0xffffffff).data
            row = raw[5*width*4:6*width*4]
            assert max(row[-160*4+2::4]) > 175, "missing FPS counter"
            return sum(min(row[x:x+3] + row[x+4:x+7]) > 215 for x in range(6*4, width*2, 16))

        if port is None:
            time.sleep(.6)
            count = dots()
            assert count == 0, f"offline bots triggered {count} lag dots"
        else:
            time.sleep(3)  # let the join announcement clear the same row
            processes[0].send_signal(signal.SIGSTOP)
            try:
                time.sleep(1)
                count = dots()
                assert 20 <= count <= width//16, f"{count} lag dots while stalled at width {width}"
            finally:
                processes[0].send_signal(signal.SIGCONT)
            time.sleep(.6)
            count = dots()
            assert count < 20, f"{count} lag dots after recovery"
        screen.close()
    finally:
        match.stop(processes)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--atomic", action="store_true")
    parser.add_argument("--port", type=int, default=39438)
    parser.add_argument("--meter", action="store_true", help="also check the rendered HUD on a private X display")
    args = parser.parse_args()
    if args.meter and not os.environ.get("NNB_METER_XVFB"):
        env = dict(os.environ, NNB_METER_XVFB="1")
        env.pop("WAYLAND_DISPLAY", None)
        return subprocess.call(["xvfb-run", "-a", sys.executable, *sys.argv], env=env)
    game = "atomic" if args.atomic else "duke"
    with tempfile.TemporaryDirectory(prefix="nnb-local-") as work:
        root = Path(work)
        if args.meter:
            meter(game, root / "bots")
            meter(game, root / "host", args.port)
            print(f"PASS {game} local match, stalled server and recovery")
        music(game, root / "ordinary", "00b00142 60ff2f00", True)
        music(game, root / "markers", "00b06d80 00b06eff 00b06f80 60ff2f00", True)
        music(game, root / "running", "00b06d80 006eff 006f80 60ff2f00", True)
        music(game, root / "wrong-value", "00b06dff 60ff2f00", False)
        music(game, root / "other-control", "00b00780 60ff2f00", False)
        music(game, root / "truncated", "00b06e", False)
        music(game, root / "no-end", "00b06eff", False)
        print(f"PASS {game} map music and invalid MIDI rejection")


if __name__ == "__main__":
    sys.exit(main())
