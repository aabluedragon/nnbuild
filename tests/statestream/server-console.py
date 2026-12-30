#!/usr/bin/env python3
"""Exercise a dedicated server through stdin with stdout and stderr separated."""
import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "bots"))
import run as match


def wait(folder, processes, pattern, timeout=25):
    deadline = time.monotonic() + timeout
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


def choose_level(game, host, procs):
    admin = procs[0]
    if game in ("sw", "exhumed"):
        if game == "sw":
            wait(host, procs, r"Loading level \$bullet\.map")
        send(admin, "changelevel 2")
        wait(host, procs, r"Loading level \$dozer\.map" if game == "sw" else
             "Starting on level 2 when players join", timeout=6)
        return r"Loading level \$dozer\.map" if game == "sw" else "starting level 2"
    if game == "blood":
        wait(host, procs, "level e1m1 started")
        send(admin, "changelevel 1 2")
        wait(host, procs, "level e1m2 started")
        return "level e1m2"
    if game == "rr":
        # The demo only ships E1L1. Selecting it must not close the lobby.
        send(admin, "changelevel 1 1")
        wait(host, procs, "Map selected. Waiting for players")
        return "E1L1: TAYLORTOWN"

    wait(host, procs, r"\| E1L1: ")
    send(admin, "levels")
    send(admin, "echo listed")
    log = wait(host, procs, r"\| listed$")
    assert re.search(r"\| +E1L2  \S", log)
    if game == "duke":
        assert not re.search(r"\| +E[2-9]L\d+  ", log)
    send(admin, "changelevel 1 2" if game == "duke" else "map E1L2")
    wait(host, procs, r"\| E1L2: ")
    return "Joined E1L2: "


def check_player_window(host, procs, level, screen):
    from Xlib import X, display, protocol
    admin = procs[0]
    send(admin, "play")
    wait(host, procs, r"Opening player window for .* on 127\.0\.0\.1:23513")
    send(admin, "play")
    wait(host, procs, "a player window is already open")
    wait(host, procs, "gets the state of the match")
    send(admin, "listplayers")
    wait(host, procs, r"\| +1: ")
    send(admin, "tell 1 private hello")
    wait(host, procs, "Sent a private message to slot 1")
    deadline = time.monotonic() + 10
    log = host / "nnbuild-player.log"
    while not (log.exists() and "Server: private hello" in log.read_text(errors="replace")):
        if time.monotonic() > deadline:
            raise RuntimeError("The local player did not receive the message")
        time.sleep(.05)
    assert re.search(level, log.read_text(errors="replace"), re.I)
    # This display belongs only to the test. The dedicated host has no window.
    d = display.Display(screen)
    try:
        windows = [w for w in d.screen().root.query_tree().children
                   if w.get_attributes().map_state == X.IsViewable and w.get_geometry().width >= 300]
        assert len(windows) == 1
        window = windows[0]
        window.send_event(protocol.event.ClientMessage(
            window=window, client_type=d.intern_atom("WM_PROTOCOLS"),
            data=(32, [d.intern_atom("WM_DELETE_WINDOW"), X.CurrentTime, 0, 0, 0])))
        d.sync()
    finally:
        d.close()
    wait(host, procs, "Player window closed. The server is still running")
    send(admin, "echo still-online")
    wait(host, procs, r"\| still-online$")
    send(admin, "quit")
    assert admin.wait(timeout=10) == 0


def check(game, folder, port, startup):
    host, guest = folder / "host", folder / "guest"
    server = match.prepare(game, host) + ["--dedicated"]
    client = match.prepare(game, guest)
    runtime = match.GAMES[game][0]
    slot = 1
    if startup in ("bare", "play"):
        # Run the literal two-word command beside one game's data. No
        # setup, game, network or level flags can mask a launcher bug.
        program = host / match.BIN.name
        shutil.copy2(match.BIN, program)
        server = [str(program), "--dedicated"]
        match.connect(runtime, [], client, 0, 23513)
    elif startup == "default":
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
    xvfb = None
    try:
        if startup == "play":
            with (host / "xvfb.txt").open("wb") as errors:
                xvfb = subprocess.Popen(["Xvfb", "-displayfd", "1", "-nolisten", "tcp", "-noreset",
                                         "-screen", "0", "1280x800x24"], stdout=subprocess.PIPE, stderr=errors)
            number = xvfb.stdout.readline().strip()
            if not number.isdigit():
                raise RuntimeError((host / "xvfb.txt").read_text(errors="replace"))
            env.update(DISPLAY=f":{int(number)}", SDL_VIDEODRIVER="x11", LIBGL_ALWAYS_SOFTWARE="1")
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
        level = choose_level(game, host, procs) if startup in ("bare", "play") else None
        if startup == "play":
            check_player_window(host, procs, level, env["DISPLAY"])
            print(f"{game} (play): local join, messaging, window close and server console passed", flush=True)
            return
        match.launch(guest, client, procs)
        wait(host, procs, r"Guest Two gets the state of the match")
        if level:
            wait(guest, procs, level)
        send(admin, "listplayers")
        roster = wait(host, procs, rf"\b{slot}: Guest Two\b")
        assert not re.search(r"\| +0: .*\[host\]", roster), game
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
        if xvfb:
            xvfb.terminate()
            xvfb.wait(timeout=5)
            xvfb.stdout.close()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("games", nargs="+", choices=match.GAMES)
    parser.add_argument("--port", type=int, default=39480)
    parser.add_argument("--startup", choices=("late", "wait", "default", "bare", "play"), default="late",
                        help="join a running game, fill a lobby, use default networking, run only --dedicated or launch a local player")
    args = parser.parse_args()
    for i, game in enumerate(args.games):
        with tempfile.TemporaryDirectory(prefix=f"console-{game}-") as tmp:
            check(game, Path(tmp), args.port + i * 4, args.startup)
