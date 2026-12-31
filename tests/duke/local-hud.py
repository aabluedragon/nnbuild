#!/usr/bin/env python3
"""Check client-local CON state while joining a running dedicated Duke game."""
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


# A dedicated host never draws the HUD. A client must keep its own drawing
# counters across new states, like Duke64's slide-in clock. The NET controls
# also exercise column alignment for the next variable of each storage type.
PROBE = """
gamevar LOCAL_GLOBAL 0 GAMEVAR_NOMULTI
gamevar NET_GLOBAL 0 0
gamevar LOCAL_PLAYER 0 GAMEVAR_NOMULTI_PERPLAYER
gamevar NET_PLAYER 0 GAMEVAR_PERPLAYER
gamevar LOCAL_ACTOR 0 GAMEVAR_NOMULTI_PERACTOR
gamevar NET_ACTOR 0 GAMEVAR_PERACTOR
gamevar HUD_ID 0 GAMEVAR_NOMULTI
gamevar HUD_LEFT 0 GAMEVAR_NOMULTI
// This operand has the same bits as a flagged left brace. The compiler
// must keep the block and the correct offset of the HUD event after it.
gamevar BRACE_PAYLOAD 0 GAMEVAR_NOMULTI
onevent EVENT_NEXTWEAPON
    ifvare LOCAL_GLOBAL -1
    {
        setvar BRACE_PAYLOAD 1
    }
    else
    {
        setvar BRACE_PAYLOAD 0x80000020
    }
endevent
onevent EVENT_DISPLAYSBAR
    addvar LOCAL_GLOBAL 1
    addvar NET_GLOBAL 1
    addvar LOCAL_PLAYER 1
    addvar NET_PLAYER 1
    addvar LOCAL_ACTOR 1
    addvar NET_ACTOR 1
    addlogvar LOCAL_GLOBAL
    addlogvar NET_GLOBAL
    addlogvar LOCAL_PLAYER
    addlogvar NET_PLAYER
    addlogvar LOCAL_ACTOR
    addlogvar NET_ACTOR
    // A replacement HUD consumes the pickup and suppresses the built-in
    // line, then restores the quote after the stock HUD pass.
    getplayer[THISACTOR].fta HUD_LEFT
    getplayer[THISACTOR].ftq HUD_ID
    ifvarg HUD_LEFT 1 ifvare HUD_ID 87 addlogvar HUD_ID
    setplayer[THISACTOR].fta 0
endevent
onevent EVENT_DISPLAYREST
    setplayer[THISACTOR].fta HUD_LEFT
endevent
"""


def prepare(game, folder):
    cmd = match.prepare(game, folder)
    (folder / "HUDLOC.CON").write_text(PROBE)
    return cmd + ["-mx", "HUDLOC.CON"]


def wait(folder, processes, pattern):
    deadline = time.monotonic() + 25
    while True:
        log = (folder / "out.txt").read_text(errors="replace")
        if re.search(pattern, log):
            return log
        if any(p.poll() is not None for p in processes) or time.monotonic() > deadline:
            raise RuntimeError(f"Missing {pattern!r} in {folder.name}\n{log[-900:]}")
        time.sleep(.05)


def check(base, args):
    game = "atomic" if args.atomic else "duke"
    host, guest = base / "host", base / "guest"
    server = prepare(game, host) + ["--dedicated", "--monsters", "0", "--zeroping=all"]
    if args.host:
        server[0] = str(args.host.resolve())
    client = prepare(game, guest)
    match.connect("duke", server, client, 1, args.port)
    relay = Path(__file__).resolve().parents[1] / "sw" / "udp_delay.py"
    client[-1] = f"127.0.0.1:{args.port + 2}"
    # Fire starts world prediction even when the spawn has no nearby items.
    # The jump gives the same test quote in the predicted and confirmed tick.
    os.environ.update(NNB_TESTJUMP="60", NNB_TESTFIRE="1", NNB_TESTQUOTE="87",
                      NNB_FIRELOG="1", NNB_AHEADLOG="1")
    procs = []
    try:
        match.launch(host, server, procs)
        wait(host, procs, "Server console ready")
        procs.append(subprocess.Popen([sys.executable, str(relay), str(args.port + 2), str(args.port), "60"],
                                      stdin=subprocess.PIPE, stdout=subprocess.DEVNULL))
        match.launch(guest, client, procs)
        wait(guest, procs, "in the match as player")
        log = wait(guest, procs, r"states came .*in all [1-9]\d+ taken")
        log = wait(guest, procs, r"match message 87 at ")
    finally:
        match.stop(procs)
    assert not re.search(r"HUDLOC\.CON:\d+: empty 'else' branch", log)
    early = log.split("match message 87 at ", 1)[0]
    assert "ahead: message 87 " in early, "no predicted notice"
    assert re.search(r"CONLOGVAR: L=\d+ HUD_ID .*? =87\b", early), "predicted notice bypassed the mod HUD"
    for kind in ("GLOBAL", "PLAYER", "ACTOR"):
        for scope in ("LOCAL", "NET"):
            name = f"{scope}_{kind}"
            values = [int(x) for x in re.findall(rf"CONLOGVAR: L=\d+ {name} .*? =(\d+)", log)]
            assert len(values) >= 20, f"{name}: only {len(values)} frames"
            resets = sum(b != a + 1 for a, b in zip(values, values[1:]))
            if scope == "LOCAL":
                assert resets == 0, f"{name}: {resets} resets in {len(values)} frames"
            else:
                assert resets > 0, f"{name} unexpectedly kept client-only writes"
            print(f"{game} {name}: {len(values)} frames, {resets} resets")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--atomic", action="store_true")
    parser.add_argument("--host", type=Path, help="different server binary for compatibility checks")
    parser.add_argument("--port", type=int, default=39740)
    with tempfile.TemporaryDirectory(prefix="duke-local-hud-") as tmp:
        check(Path(tmp), parser.parse_args())
