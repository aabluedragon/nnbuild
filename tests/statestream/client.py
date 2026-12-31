#!/usr/bin/env python3
"""Exercise a stalled client, real chat packets and the console on a private X display."""
import argparse
import os
from pathlib import Path
import signal
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "bots"))
import run as match


def x(*args):
    return subprocess.check_output(["xdotool", *map(str, args)], text=True, timeout=5).strip()


def keys(*names):
    x("key", "--delay", 48, *names)
    time.sleep(.1)


def type_text(text):
    x("type", "--delay", 32, text)
    time.sleep(.1)


def play(game, root, port, clipboard):
    runtime = match.GAMES[game][0]
    host = match.prepare(game, root) + ["--dedicated"]
    peer = root / "peer"
    guest = match.prepare(game, peer)
    if runtime in ("duke", "rr", "ionfury"):
        host.append("-m")
    if runtime in ("duke", "rr", "ionfury", "nam", "ww2gi"):
        guest.append("-windowed")
    bots = int(runtime == "exhumed")
    if bots:
        host += ["--bots", "1"]
    match.connect(runtime, host, guest, bots, port)
    processes = []

    def log(folder):
        return (folder / "out.txt").read_text(errors="replace")

    def wait_for(test, what, timeout=4):
        limit = time.monotonic() + timeout
        while all(p.poll() is None for p in processes) and time.monotonic() < limit:
            if test():
                return
            time.sleep(.05)
        raise RuntimeError(f"{game}: failed waiting for {what}\n{log(peer)[-600:]}")

    def check_selection(expected):
        time.sleep(.15)
        actual = clipboard.clipboard_get()
        if actual != expected:
            raise RuntimeError(f"{game}: expected {expected!r}, clipboard has {actual!r}")

    try:
        match.launch(root, host, processes)
        time.sleep(2)
        env = dict(os.environ, HOME=str(peer / "home"), SDL_VIDEODRIVER="x11",
                   SDL_AUDIODRIVER="dummy", NNB_STREAMLOG="1", NNB_ASYNCLOG="1")
        with (peer / "out.txt").open("wb") as stream:
            player = subprocess.Popen(guest, stdin=subprocess.PIPE, stdout=stream, stderr=subprocess.STDOUT,
                                      cwd=peer, env=env)
            processes.append(player)
        wait_for(lambda: "states came" in log(peer), "the match", 24)
        window = x("search", "--onlyvisible", "--pid", player.pid).splitlines()[-1]
        x("windowactivate", "--sync", window)
        # A minimized window should continue servicing the connection
        # beyond the normal five- or six-second silence timeout.
        x("windowminimize", "--sync", window)
        state = subprocess.check_output(["xprop", "-id", window, "WM_STATE"], text=True, timeout=5)
        if "Iconic" not in state:
            raise RuntimeError(f"{game}: the window did not minimize")
        time.sleep(7)
        restored = len(log(peer))
        x("windowmap", "--sync", window)
        x("windowactivate", "--sync", window)
        wait_for(lambda: "states came" in log(peer)[restored:], "the restored window to receive states", 3)
        # A suspended native process can still have a live transport for
        # a few seconds. Keep the pause below the server's idle timeout.
        start = len(log(peer))
        player.send_signal(signal.SIGSTOP)
        try:
            time.sleep(3)
        finally:
            player.send_signal(signal.SIGCONT)
        wait_for(lambda: "Async input:" in log(peer)[start:], "input recovery", 2)
        time.sleep(.6)
        x("keydown", "t")
        time.sleep(.18)
        x("keyup", "t")
        time.sleep(.35)
        type_text("alpha bravo")
        keys("ctrl+Left", "shift+Right", "shift+Right", "shift+Right", "ctrl+c")
        check_selection("bra")
        keys("ctrl+x")
        check_selection("bra")
        keys("Home", "ctrl+v", "End", "shift+ctrl+Left", "Delete")
        type_text("beta")
        keys("ctrl+a", "ctrl+c")
        check_selection("braalpha beta")
        keys("End", "shift+Return")
        type_text("charliedelta")
        keys("ctrl+a", "ctrl+x")
        check_selection("braalpha beta\ncharliedelta")
        keys("ctrl+v", "ctrl+a", "ctrl+c")
        check_selection("braalpha beta\ncharliedelta")
        keys("Return")
        wait_for(lambda: "braalpha beta" in log(root) and "charliedelta" in log(root),
                 "both lines of the edited message on the host")
        time.sleep(.4)
        keys("grave")
        time.sleep(.65)
        # The console must take only the first line of the same clipboard.
        type_text("echo ")
        keys("ctrl+v", "ctrl+Left", "ctrl+shift+Right", "ctrl+x")
        check_selection("beta")
        type_text("test")
        keys("ctrl+a", "ctrl+c")
        check_selection("echo braalpha test")
        keys("Return")
        wait_for(lambda: "echo braalpha test" in log(peer), "the edited console command")
        keys("Up", "ctrl+a", "ctrl+c")
        check_selection("echo braalpha test")
        # A completion in the middle must preserve the arguments, even
        # after replacing the selection made when checking the history.
        keys("Home", "Right", "Right", "Right", "Delete", "Tab", "ctrl+a", "ctrl+c")
        check_selection("echo braalpha test")
        if ("braalpha test" in log(root) or log(root).count("braalpha beta") != 1
                or log(root).count("charliedelta") != 1):
            raise RuntimeError(f"{game}: unexpected chat delivery")
        print(f"{game}: restored, resumed, sent a two-line message, executed and recalled the command", flush=True)
    finally:
        match.stop(processes)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("games", choices=match.GAMES, nargs="+")
    parser.add_argument("--port", type=int, default=36640)
    args = parser.parse_args()
    # Never send keystrokes or access the clipboard on the caller's display.
    if not os.environ.get("NNB_CLIENT_XVFB"):
        env = dict(os.environ, NNB_CLIENT_XVFB="1")
        env.pop("WAYLAND_DISPLAY", None)
        return subprocess.call(["xvfb-run", "-a", sys.executable, *sys.argv], env=env)

    import tkinter
    with tempfile.TemporaryDirectory() as work:
        wm = subprocess.Popen(["openbox"], env=dict(os.environ, HOME=work),
                              stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            clipboard = tkinter.Tk()
            clipboard.withdraw()
            for i, game in enumerate(args.games):
                play(game, Path(work) / f"{i}-{game}", args.port + i*2, clipboard)
        finally:
            wm.terminate()
            wm.wait(timeout=5)


if __name__ == "__main__":
    sys.exit(main())
