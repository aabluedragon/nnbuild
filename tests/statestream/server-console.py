#!/usr/bin/env python3
"""Exercise a dedicated server through stdin with stdout and stderr separated."""
import argparse
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "bots"))
import run as match


def wait(folder, processes, pattern):
    deadline = time.monotonic() + 25
    while True:
        log = (folder / "out.txt").read_text(errors="replace")
        if re.search(pattern, log, re.I | re.M):
            return log
        if any(p.poll() is not None for p in processes) or time.monotonic() > deadline:
            raise RuntimeError(f"Missing {pattern!r} in {folder.name} stdout\n{log[-1000:]}")
        time.sleep(.04)


def send(server, command):
    server.stdin.write((command + "\r\n").encode())
    server.stdin.flush()


def check(game, folder, port, startup):
    host, guest = folder / "host", folder / "guest"
    server = match.prepare(game, host) + ["--dedicated"]
    client = match.prepare(game, guest)
    runtime = match.GAMES[game][0]
    slot = 1
    if startup == "default":
        server.remove("--skip-menu")
        server.remove("--skip-cinema")
        server += ["--noweb"]
        match.connect(runtime, [], client, 0, 23513)
    elif startup == "wait":
        match.connect(runtime, server, client, 0, port, wait=True)
    else:
        # A bot holds slot 1, so a private packet sent to the wrong slot
        # or broadcast to every player on a lookup failure fails the test.
        server += ["--bots", "1"]
        match.connect(runtime, server, client, 2, port)
        slot = 2
    client[client.index("Guest")] = "Guest Two"
    env = dict(os.environ, HOME=str(host / "home"), SDL_VIDEODRIVER="dummy",
               SDL_AUDIODRIVER="dummy", NNB_STREAMLOG="1")
    procs = []
    try:
        with (host / "out.txt").open("wb") as out, (host / "err.txt").open("wb") as err:
            admin = subprocess.Popen(server, cwd=host, env=env, stdin=subprocess.PIPE, stdout=out, stderr=err)
        procs.append(admin)
        log = wait(host, procs, "Server console ready")
        if "Server console ready. Waiting" in log:
            send(admin, "listplayers")
            send(admin, "tell 1 before join")
            wait(host, procs, "tell is available when the match starts")
        send(admin, "echo console-online")
        wait(host, procs, r"\| console-online$")
        match.launch(guest, client, procs)
        wait(host, procs, r"Guest Two gets the state of the match")
        send(admin, "listplayers")
        wait(host, procs, rf"\b{slot}: Guest Two\b")
        send(admin, "say hello everyone")
        if slot == 2:
            send(admin, "tell 1 bot only")
        send(admin, f"tell {slot} matched by slot")
        send(admin, "tell 0 no host")
        send(admin, "tell 57 no slot")
        send(admin, "tell Guest no partial match")
        send(admin, 'sayto "gUeSt tWo" matched by name')
        wait(host, procs, f"Sent a private message to slot {slot}")
        for target in ("0", "57", "Guest"):
            wait(host, procs, f"Player '{target}' is not connected")
        log = wait(guest, procs, "Server: matched by name")
        for message in ("hello everyone", "matched by slot", "matched by name"):
            assert log.count("Server: " + message) == 1, (game, message)
        for message in ("before join", "bot only", "no host", "no slot", "no partial match"):
            assert message not in log, (game, message)
        diagnostics = (host / "err.txt").read_text(errors="replace")
        assert "console-online" not in diagnostics and "Server console ready" not in diagnostics
        send(admin, "quit")
        code = admin.wait(timeout=10)
        assert code == 0, (game, code)
        print(f"{game} ({startup}): console, roster, broadcast and private messages passed", flush=True)
    finally:
        match.stop(procs)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("games", nargs="+", choices=match.GAMES)
    parser.add_argument("--port", type=int, default=39480)
    parser.add_argument("--startup", choices=("late", "wait", "default"), default="late",
                        help="join a running game, start in a lobby, or use bare --dedicated on UDP 23513")
    args = parser.parse_args()
    for i, game in enumerate(args.games):
        with tempfile.TemporaryDirectory(prefix=f"console-{game}-") as tmp:
            check(game, Path(tmp), args.port + i * 4, args.startup)
