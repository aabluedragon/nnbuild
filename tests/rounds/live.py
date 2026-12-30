#!/usr/bin/env python3
"""Play two consecutive rounds on a loopback host and guest. See README.md."""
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
sys.path.insert(0, str(ROOT / "tests/rounds"))
import run as match
from loading import check_loading


def web_guest(game, folder, args):
    runtime, _, _, archive = match.GAMES[game]
    web_game = {"atomic": "duke", "aftershock": "ionfury", "ionfury": "ionfury-base"}.get(game, game)
    dist = "web-" + runtime if runtime in ("sw", "rr", "blood", "exhumed") else "web"
    query = f"net=wt&env=NNB_LOADLOG=1&join=127.0.0.1%3A{args.port}&args=-name%20Guest&bits={args.web}"
    steps = []
    if args.away:
        # Hide across the countdown and the next level's handshake. A
        # lost first state used to cost the entire eight-second retry.
        query += "&env=NNB_ASYNCLOG=1&env=NNB_STREAMLOG=2"
        steps = ['wait:logLines.some(l=>l.includes("Welcome to ")):24',
                 'away:41', 'eval:logLines.push("back in foreground")',
                 'wait:logLines.slice(logLines.lastIndexOf("back in foreground")+1)'
                 '.some(l=>l.includes("State stream: took the state of tick")):4']
    env = dict(os.environ, WORK=str(folder / "browser"), WEB_GAME=web_game,
               NNB_GRP=str((folder / archive).resolve()), WEB_DIR=str((args.dist / dist).resolve()),
               WEB_QUERY=query, WEB_EXPECT_BITS=str(args.web), WEB_SECS="65")
    # Wait for the second result rather than just the loading screen.
    subprocess.run(["bash", ROOT / "tests/webnet/game/web_run.sh", "rounds", *steps,
                    "wait:logLines.filter(l=>/Round. client time limit/.test(l)).length>=2:55"],
                   env=env, check=True)
    run = Path((folder / "browser/run-last.txt").read_text().strip())
    return (run / "out/console.txt").read_text(errors="replace")


def check_welcome(server, client):
    if client.count("Server: Welcome to ") != 1 or "Server: Welcome to " in server:
        raise ValueError("missing, repeated or public greeting")


def check_solo(results):
    # A monster can kill the lone player on a campaign map (e.g. NAM).
    # Even on a negative score they must finish ahead of the empty slots.
    for result in results:
        if not re.fullmatch(r"time limit, winner guest \(-?\d+\), 1 at the top\.", result, re.I):
            raise ValueError(f"expected only the guest in the standings: {result}")


def play(game, folder, args):
    runtime = match.GAMES[game][0]
    host = match.prepare(game, folder)
    guest = match.prepare(game, folder / "peer")
    # PowerSlave requires two occupied slots to start. A bot can play the
    # opening round alone on a dedicated host before the human arrives.
    bot_opener = args.countdown and runtime == "exhumed"
    bots = 3 if args.frags else 2 if args.spectator else int(bot_opener)
    if args.listen and not bot_opener:
        host += ["-pname" if runtime == "blood" else "-name", "Host"]
        if runtime in ("duke", "nam", "ww2gi", "ionfury", "rr"):
            host += ["-m"]  # Keep both idle players at zero frags.
        if runtime == "blood":
            host += ["-mp_dudes", "0"]
    else:
        host += ["--headless"]
    limit = str(args.minutes) if args.minutes else ("45s" if args.frags else "6s")
    if args.away:
        limit = "22s"
    host += ["--match", "tdm" if args.teams else "dm", "--timelimit", limit,
             "--fraglimit", "1" if args.frags else "20"]
    if bots:
        host += ["--bots", str(bots)]
    if args.frags:
        if runtime in ("duke", "rr", "blood"):
            room = "blood_room.py" if runtime == "blood" else "room.py"
            subprocess.run([sys.executable, ROOT / "tests/lagcomp" / room, folder / "yard.map"]
                           + (["--rr"] if runtime == "rr" else []), check=True)
            host += ["-mp_map" if runtime == "blood" else "-map", "yard.map"]
    if not bots or bot_opener:
        host += ["--server-js", str(args.script.resolve()), "--js-allow", "fs-read,console"]
    if args.spectator:
        match.connect(runtime, host, [], bots, args.port, lockstep=args.lockstep)
        guest += ["--spectator", f"127.0.0.1:{args.port}"]
    else:
        match.connect(runtime, host, guest, bots, args.port, lockstep=args.lockstep)
    if args.web:
        host.remove("--noweb")
    processes = []
    try:
        match.launch(folder, host, processes)
        if args.countdown:
            # The first competitor should already have won by the time the
            # guest appears. Check the original result, then the new roster.
            deadline = time.monotonic() + 16
            while "Round: host " not in (folder / "out.txt").read_text(errors="replace"):
                if time.monotonic() >= deadline or processes[0].poll() is not None:
                    raise ValueError("the playing host did not finish its first round")
                time.sleep(.1)
        else:
            time.sleep(args.delay)
        if args.web:
            client = web_guest(game, folder, args)
            server = (folder / "out.txt").read_text(errors="replace")
            published = re.findall(r"Round: host (.+)", server)
            seen = re.findall(r"Round: client (.+)", client)
            if len(seen) < 2 or seen != published[:len(seen)]:
                raise ValueError(f"browser {seen} disagrees with host {published}")
            if args.away:
                before, _, after = client.partition("[away] back")
                if ("Round: client " not in before or "State stream: took the state of tick" not in after
                        or "=> TIMED OUT" in client or "out of sync" in client.lower()):
                    raise ValueError("the background player did not promptly resume on the new level")
            check_solo(seen)
            check_welcome(server, client)
            title = check_loading(client.split("Round: client ", 2)[1])
            print(f"{game} WASM{args.web}: both rounds, private welcome and loading {title} passed", flush=True)
            return
        match.launch(folder / "peer", guest, processes)
        start = time.monotonic()
        results = []
        started = None
        seconds = args.minutes * 60
        while time.monotonic() - start < seconds + (105 if args.frags else 36):
            if any(p.poll() is not None for p in processes):
                raise ValueError("one game exited early")
            server, client = [(p / "out.txt").read_text(errors="replace") for p in (folder, folder / "peer")]
            if re.search("out of sync|desynchroni|script exception", server + client, re.I):
                raise ValueError("simulation or script error")
            published = re.findall(r"Round: host (.+)", server)
            seen = re.findall(r"Round: client (.+)", client)
            if args.minutes:
                # Check the literal, unsuffixed argument against elapsed
                # wall time, including the first rotation after the result.
                clocks = server.count(f"({seconds} seconds).")
                if clocks and started is None:
                    started = time.monotonic()
                if published and (started is None or time.monotonic() - started < seconds - 0.5):
                    raise ValueError("the host ended the round before the configured minute limit")
                if results and clocks == 2:
                    if time.monotonic() - start - results[0] < 6:
                        raise ValueError("no winner countdown before the new clock")
                    print(f"{game}: next timed round started", flush=True)
                    return
            if len(seen) > len(results):
                if seen != published[:len(seen)]:
                    raise ValueError(f"host {published} disagrees with guest {seen}")
                if not seen[-1].startswith("frag limit" if args.frags else "time limit"):
                    raise ValueError(f"wrong end condition: {seen[-1]}")
                if args.teams and "team" not in seen[-1].lower():
                    raise ValueError(f"individual result in team play: {seen[-1]}")
                results.append(time.monotonic() - start)
                if args.minutes and time.monotonic() - started > seconds + 3:
                    raise ValueError("the time limit did not reach the guest on time")
                print(f"{game} at {results[-1]:.1f}s: {seen[-1]}", flush=True)
                if len(seen) == 2:
                    if results[1] - results[0] < (7 if args.frags or args.countdown else 13):
                        raise ValueError("the countdown or the next round ended too soon")
                    if args.frags and "Bot input " not in server.split("Round: host ", 2)[1]:
                        raise ValueError("a stale score ended the next map before the bots played")
                    if args.spectator and ("Spectator connected" not in server or "Spectator synchronized" not in client):
                        raise ValueError("guest did not join as a spectator")
                    if not bots or bot_opener:
                        check_welcome(server, client)
                        opener = "rook" if bot_opener else "host"
                        if args.countdown and f"winner {opener} " not in seen[0].lower():
                            raise ValueError("late join changed the winner")
                        shared = seen[1:] if args.countdown else seen
                        if args.listen and not bot_opener and any("2 at the top" not in result for result in shared):
                            raise ValueError("the two playing peers did not share first place")
                        if not args.listen and not args.teams:
                            check_solo(seen)
                    return
            time.sleep(.1)
        raise ValueError("no second result after rotation")
    finally:
        match.stop(processes)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game", nargs="+", choices=match.GAMES)
    parser.add_argument("--teams", action="store_true")
    parser.add_argument("--frags", action="store_true", help="use bot combat to end rounds")
    parser.add_argument("--minutes", type=int, default=0, help="time a full round with a bare minute argument and a frag limit")
    parser.add_argument("--spectator", action="store_true", help="watch the bots without taking a slot")
    parser.add_argument("--listen", action="store_true", help="verify a draw and private welcome with a playing host")
    parser.add_argument("--countdown", action="store_true", help="join during the results screen")
    parser.add_argument("--web", type=int, choices=(32, 64), help="connect a browser guest over WebTransport")
    parser.add_argument("--away", action="store_true", help="switch tabs through a map change in Chrome")
    parser.add_argument("--dist", type=Path, default=ROOT / "dist", help="directory with the web builds")
    parser.add_argument("--lockstep", action="store_true")
    parser.add_argument("--delay", type=float, default=1.5, help="host warm-up in seconds")
    parser.add_argument("--port", type=int, default=36718)
    parser.add_argument("--script", type=Path, default=ROOT / "tests/scripts/build247/server.ts")
    args = parser.parse_args()
    if args.countdown:
        args.listen = True
    if args.minutes and (not 1 <= args.minutes <= 1440 or args.web or args.frags or args.listen or args.spectator):
        parser.error("--minutes requires a dedicated host with one native player and 1..1440 minutes")
    if args.listen and (args.frags or args.spectator or args.teams):
        parser.error("--listen is a two-player deathmatch test")
    if args.web and (args.frags or args.spectator or args.teams or args.listen):
        parser.error("--web checks timed rounds on a dedicated host")
    if args.away and (not args.web or args.lockstep):
        parser.error("--away requires --web and asynchronous netplay")
    for game in args.game:
        with tempfile.TemporaryDirectory(prefix="rounds-") as work:
            try:
                play(game, Path(work), args)
            except (ValueError, subprocess.CalledProcessError):
                for pattern in ("**/out.txt", "browser/run-*/out/console.txt"):
                    for log in Path(work).glob(pattern):
                        print(log, log.read_text(errors="replace")[-1500:], file=sys.stderr)
                raise


if __name__ == "__main__":
    main()
