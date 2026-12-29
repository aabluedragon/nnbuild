#!/usr/bin/env python3
"""Play real matches on disposable game directories. See README.md."""
import argparse
import os
from pathlib import Path
import re
import shlex
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[2]
BIN = Path(os.environ.get("NNB_BIN", ROOT / "nnbuild")).resolve()
# Runtime, environment variable for a local copy, subfolder below NNB_DATA, main archive.
GAMES = {
    "duke": ("duke", "NNB_DUKE", "duke3d-shareware", "DUKE3D.GRP"),
    "sw": ("sw", "NNB_SW", "sw-shareware", "SW.GRP"),
    "blood": ("blood", "NNB_BLOOD", "blood-shareware", "BLOOD.RFF"),
    "rr": ("rr", "NNB_RR", "rr-demo", "REDNECK.GRP"),
    "exhumed": ("exhumed", "NNB_EXHUMED", "exhumed-demo", "STUFF.DAT"),
    "atomic": ("duke", "NNB_DUKE_FULL", None, "DUKE3D.GRP"),
    "nam": ("nam", "NNB_NAM", None, "NAM.GRP"),
    "ww2gi": ("ww2gi", "NNB_WW2GI", None, "WW2GI.GRP"),
    "ionfury": ("ionfury", "NNB_FURY", None, "fury.grp"),
    "aftershock": ("ionfury", "NNB_AFTERSHOCK", None, "fury.grp"),
}
MODES = ("dm", "tdm", "coop")


def prepare(game, folder):
    runtime, var, default, archive = GAMES[game]
    path = os.environ.get(var)
    if not path and default and os.environ.get("NNB_DATA"):
        path = Path(os.environ["NNB_DATA"]) / default
    if not path or not (Path(path) / archive).is_file():
        raise ValueError(f"set {var} to a directory containing {archive}")
    (folder / "home").mkdir(parents=True)
    for src in Path(path).resolve().iterdir():
        if not src.is_file():
            continue
        # Blood uses SURFACE.DAT to pick impact effects. Leaving it out
        # changes gameplay random numbers when shots hit the scenery.
        if (src.name == archive or
                (runtime == "blood" and (src.suffix.lower() in (".rff", ".art", ".ini") or
                                         src.name.upper() in ("SURFACE.DAT", "SHADE.DAT", "TABLES.DAT", "VOXEL.DAT"))) or
                (runtime in ("rr", "nam", "ww2gi") and src.suffix.lower() == ".con") or
                (runtime == "ionfury" and src.suffix.lower() == ".grpinfo")):
            (folder / src.name).symlink_to(src)
    if (ROOT / "eduke32.dat").is_file():
        (folder / "eduke32.dat").symlink_to(ROOT / "eduke32.dat")
    (folder / "autoexec.cfg").write_text("r_maxfps 60\n")
    cmd = [str(BIN), "-usecwd", "--game", runtime, "--skip-menu", "--skip-cinema", "-masteraddr", "127.0.0.1:9"]
    if runtime not in ("blood", "exhumed"):
        cmd += ["--gamegrp", archive]
    return cmd


def launch(folder, cmd, processes, active=False, every_input=False):
    env = dict(os.environ, HOME=str(folder / "home"), SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy",
               NNB_BOTLOG="2" if every_input else "1", NNB_BOTSEED=os.environ.get("NNB_BOTSEED", "0"), NNB_STREAMLOG="1")
    if active:
        # The games' normal test controls walk in a circle, fire in bursts
        # and press use to respawn. Only the guest uses these inputs.
        env.update(NNB_TESTWALK="4", NNB_TESTFIRE="1", NNB_TESTRESPAWN="1")
    env.pop("DISPLAY", None)
    env.pop("WAYLAND_DISPLAY", None)
    (folder / "command").write_text(shlex.join(cmd) + "\n")
    with (folder / "out.txt").open("wb") as stream:
        processes.append(subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=stream, stderr=subprocess.STDOUT,
                                          cwd=folder, env=env))


def connect(runtime, host, client, count, port_number, wait=False, lockstep=False):
    host += ["--noweb"]
    if not wait or runtime in ("rr", "exhumed"):
        host += ["--startnow"]
    if wait and runtime in ("rr", "exhumed"):
        host += ["--nplayers", str(count + 2)]
    if lockstep:
        host += ["--lockstep"]
    port = str(port_number)
    slots = str(count + 2)
    if runtime == "blood":
        host += ["-auto", "-server", slots, "-port", port]
        client += ["-quick", "-client", "127.0.0.1", "-port", port, "-pname", "Guest"]
    elif runtime == "rr":
        host += (["--latejoin"] if not wait else []) + ["-server", "-port", port]
        client += ["-name", "Guest", "-connect", "127.0.0.1:" + port]
    else:
        if runtime == "exhumed":
            host += ["--latejoin"]
        host += ["-net", "/p" + port, "/n0:" + slots]
        client += ["-name", "Guest", "-net", "/p" + str(port_number+1), "/n0", "127.0.0.1:" + port]


def stop(processes):
    for p in reversed(processes):
        if p.poll() is None:
            p.terminate()
        try:
            p.wait(timeout=2)
        except subprocess.TimeoutExpired:
            p.kill()
            p.wait()
        p.stdin.close()


def play(game, mode, base, opt):
    runtime = GAMES[game][0]
    count = opt.bots or (2 if opt.wait else 3 if opt.join or opt.local or mode == "coop" else 4)
    host = prepare(game, base)
    if opt.local:
        host.remove("--skip-menu")
        host.remove("--skip-cinema")
    elif not opt.wait:
        host += ["--headless"]
    host += ["--bots", str(count)]
    if mode != "dm":  # test that the count alone starts a deathmatch
        host += ["--match", mode]
    yard = mode != "coop" and runtime in ("duke", "rr", "ionfury") and not opt.campaign
    if yard or opt.arsenal in ("airstrike", "garand", "colts", "eye"):
        # Keep combat checks independent of the time it takes to leave the spawn area.
        flags = ["--rr"] if runtime == "rr" else []
        if opt.arsenal:
            flags = [("--rr-bot-" if runtime == "rr" else "--bot-") + opt.arsenal]
        subprocess.run([sys.executable, ROOT / "tests/lagcomp/room.py", base / "yard.map"] + flags, check=True)
        host += ["-map", "yard.map"]
    if opt.arsenal in ("clear", "barrels", "cloak"):
        subprocess.run([sys.executable, ROOT / "tests/lagcomp/blood_room.py", base / "yard.map",
                        "--bot-" + opt.arsenal], check=True)
        host += ["-mp_map", "yard.map", "-mp_spawnweap", "4"]
    if opt.escort:
        prefix = runtime + "-" if runtime in ("blood", "rr", "exhumed") else ""
        extra = ["--" + name for name in ("obstacles", "lift", "locked") if getattr(opt, name)]
        subprocess.run([sys.executable, ROOT / "tests/lagcomp/room.py", base / "escort.map",
                        f"--{prefix}bot-escort", *extra], check=True)
        host += ["-mp_map" if runtime == "blood" else "-map", "escort.map"]
    if opt.level:
        number = str(opt.level)
        if runtime == "exhumed":
            host += ["-" + number]
        elif runtime == "sw":
            host += ["--level", number]
        elif runtime == "blood":
            host += ["-mp_level", str(opt.episode), number]
        else:
            host += ["--volume", str(opt.episode), "--level", number]
    if opt.join:
        client = prepare(game, base / "peer")
        connect(runtime, host, client, count, opt.port, opt.wait, opt.lockstep)
    processes = []
    try:
        launch(base, host, processes, every_input=bool(opt.arsenal or opt.keys) or opt.reach is not None or opt.lift)
        start = time.monotonic()
        rotate = opt.rotate
        recent = None
        while time.monotonic() - start < opt.seconds:
            if any(p.poll() is not None for p in processes):
                raise ValueError("the game exited early")
            # A stuck game can be alive and have passed every objective
            # before it froze. Look for actual decisions near the end too.
            if recent is None and opt.seconds >= 30 and time.monotonic() - start >= opt.seconds - 20:
                recent = (base / "out.txt").stat().st_size
            if opt.join and len(processes) == 1 and time.monotonic() - start >= 3:
                launch(base / "peer", client, processes, opt.active_peer)
            if rotate and time.monotonic() - start >= opt.seconds / 3:
                # RR's demo contains only one map. Restart that map.
                level = "1" if runtime == "rr" else "1 2" if runtime in ("blood", "ionfury", "nam", "ww2gi") else "2"
                processes[0].stdin.write(f"changelevel {level}\n".encode())
                processes[0].stdin.flush()
                rotate = False
            time.sleep(.15)
        if recent is not None:
            with (base / "out.txt").open("rb") as log:
                log.seek(recent)
                if not any(b"Bot input " in line for line in log):
                    raise ValueError("host produced no bot inputs in the last 20 seconds")
    finally:
        stop(processes)
    return check(base, count, mode, opt, yard, runtime)


def check(base, count, mode, opt, yard, runtime):
    teams, distance, contacts, sectors = {}, {}, [], {}
    fire, respawns, arrived = set(), set(), set()
    levels, restarted = 0, set()
    trail, ride, keys = [], [], []
    collected = set()
    history = {}
    opening = {}
    hz = 0
    for line in (base / "out.txt").read_text(errors="replace").splitlines():
        if "Bot map " in line:
            levels += 1
            history.clear()
            hz = int(line.split("hz=")[1].split()[0])
        if "Bot input " not in line and "Bot contact " not in line:
            continue
        v = {k: int(n) for k, n in re.findall(r"(\w+)=(-?\d+)", line)}
        slot = v["slot"]
        if "Bot contact " in line:
            contacts.append(v)
            history.pop(slot, None)
            continue
        if opt.escort:
            x, y = map(int, line.split("pos=")[1].split()[0].split(","))
            if opt.locked:
                keys.append(v["keys"])
            if opt.lift and v["sector"] == 1:
                ride.append((v["use"], v["z"]))
            if not opt.lift or v["tick"] == 1 or v["tick"] % hz == 0:
                trail.append((v["sector"], x, y))
        if opt.max_stall:
            # Crossing several little lighting sectors in one corner
            # looks like exploring if we count only sector changes.
            if v["tick"] == 1 or v["target"] >= 0:
                history.pop(slot, None)
            if v["target"] < 0 and v["tick"] % hz == 0:
                samples = history.setdefault(slot, [])
                samples.append(tuple(map(int, line.split("pos=")[1].split()[0].split(","))))
                if len(samples) > opt.max_stall:
                    x, y = samples.pop(0)
                    if all(abs(a-x) + abs(b-y) < 2100 for a, b in samples):
                        raise ValueError(f"slot {slot} stayed near {x},{y} for {opt.max_stall}s without contact")
        if v["mode"] != MODES.index(mode):
            raise ValueError(f"wrong game rules for slot {slot}")
        if levels > 1:
            restarted.add(slot)
        elif v["tick"] == 1 and slot in teams:
            respawns.add(slot)
        if v["keys"] & opt.keys == opt.keys:
            collected.add(slot)
        if v["sector"] == opt.reach and slot not in respawns:
            arrived.add(slot)
        if opt.arsenal:
            frames = opening.setdefault(slot, [])
            if len(frames) < (3 if opt.arsenal in ("supply", "ally", "airstrike", "eye") else 1) * hz:
                frames.append(v)
        teams[slot] = v["team"]
        sectors.setdefault(slot, set()).add(v["sector"])
        distance[slot] = max(distance.get(slot, 0), v["travel"])
        if v["fire"]:
            fire.add(slot)
    if set(teams) != set(range(1, count+1)):
        raise ValueError(f"expected {count} bots, saw slots {list(teams)}")
    if mode == "tdm" and count >= 2 and len(set(teams.values())) != 2:
        raise ValueError(f"expected two teams, got {teams}")
    for v in contacts:
        enemy = v["opponent"]
        if (enemy < 0) != (mode == "coop") or (enemy == 0 and not (opt.local or opt.wait)) or enemy == v["slot"]:
            raise ValueError(f"invalid opponent {v}")
        if mode == "tdm" and v["team"] == teams[v["slot"]]:
            raise ValueError(f"targeted a teammate {v}")
    if min(distance.values()) < 400:
        raise ValueError(f"a bot did not move, travel {distance}")
    visited = [len(sectors[slot]) for slot in sorted(sectors)]
    if min(visited) < opt.min_sectors:
        raise ValueError(f"expected each bot to reach {opt.min_sectors} sectors, saw {visited}")
    if opt.reach is not None and not any(opt.reach in path for path in sectors.values()):
        raise ValueError(f"no bot reached sector {opt.reach}")
    if opt.keys and not collected:
        raise ValueError(f"no bot held all the requested keys ({opt.keys:#x})")
    if opt.first_life and arrived != set(teams):
        raise ValueError(f"slots {sorted(set(teams) - arrived)} missed sector {opt.reach} on their first life")
    if opt.rotate and restarted != set(teams):
        raise ValueError(f"lost bots at map change, saw {restarted}")
    if opt.escort:
        if len(trail) < 5 or trail[0][0] != 2 or fire or contacts:
            raise ValueError(f"expected a quiet co-op start in the far passage, saw {trail[:2]}")
        if opt.locked and (keys[0] or not keys[-1]):
            raise ValueError(f"expected a new key, saw {keys[0]} to {keys[-1]}")
        if opt.lift:
            if not ride or ride[0][1] - ride[-1][1] < (75 << 8):
                raise ValueError(f"expected an upward ride, saw {ride[:1]} to {ride[-1:]}")
            if runtime != "exhumed" and (not ride[0][0] or ride[-1][0] < 2):
                raise ValueError(f"expected a lift call and a ride, saw {ride[0]} to {ride[-1]}")
        for room, x, y in trail[-3:]:
            if room != 0 or not 640**2 <= (12500-x)**2 + y*y <= 2750**2:
                raise ValueError(f"did not settle near the player, last samples {trail[-3:]}")
    if not opt.smoke and (not contacts or not fire):
        raise ValueError("no combat, inspect the route or increase --seconds")
    if opt.arsenal in ("boost", "holo"):
        key = 12 if opt.arsenal == "boost" else 24
        for slot, frames in opening.items():
            pressed = [v for v in frames if v.get("item") == key]
            if len(pressed) != 1 or pressed[0]["target"] < 0 or pressed[0]["select"] >= 0:
                raise ValueError(f"slot {slot} did not deploy {opt.arsenal} exactly once on contact")
    elif opt.arsenal == "eye":
        users = [s for s, frames in opening.items() if any(v.get("item") == 4 for v in frames)]
        if len(users) != 1:
            raise ValueError(f"expected one Unseen Eye activation, got {users}")
        hidden = {v["tick"] for v in opening[users[0]] if v["hidden"]}
        watcher = opening[3-users[0]]
        if len(hidden) < hz or not any(v["target"] >= 0 for v in watcher):
            raise ValueError("the two players did not meet or the Unseen Eye did not take effect")
        if any(v["tick"] in hidden and (v["target"] >= 0 or v["shoot"]) for v in watcher):
            raise ValueError("tracked an invisible player")
    elif opt.arsenal == "cloak":
        # Identical to the clear lane except for the powerups. After
        # collecting the cloaks neither player should track the distant
        # silhouette. They can still hear each other and close in.
        for slot, frames in opening.items():
            distant = [v for v in frames if hz//5 <= v["tick"] <= hz//2]
            if any(v["target"] >= 0 or v["shoot"] for v in distant):
                raise ValueError(f"slot {slot} tracked a distant cloaked enemy")
            if not distant or not all(v.get("cloak") for v in distant):
                raise ValueError(f"slot {slot} never used the cloak")
    elif opt.arsenal in ("clear", "barrels"):
        # With the default seed both players see each other immediately.
        # A nearby row of barrels warrants a sidestep or a jump first.
        shots = [v for frames in opening.values() for v in frames if v["style"] == 5 and v["shoot"]]
        if not shots:
            raise ValueError("no napalm shot in the first second")
        early = any(v["tick"] <= hz//2 for v in shots)
        if early != (opt.arsenal == "clear"):
            raise ValueError(f"unexpected opening shot timing in {opt.arsenal} lane")
    elif opt.arsenal in ("garand", "colts"):
        for slot, frames in opening.items():
            garand = opt.arsenal == "garand"
            if garand and not any(row["style"] == 5 and row["select"] == 1 for row in frames):
                raise ValueError(f"slot {slot} did not switch away from the Rocket Garand")
            if not garand and any(row["style"] == 5 or row["select"] == 1 for row in frames):
                raise ValueError(f"slot {slot} treated the Colts as a launcher")
            safe = 3 if garand else 1  # Thompson or Colts
            if (not any(row["style"] == safe and row["shoot"] for row in frames) or
                    any(row["style"] == 5 and row["shoot"] for row in frames)):
                raise ValueError(f"slot {slot} did not use the safe weapon at close range")
    elif opt.arsenal == "airstrike":
        frames = opening[1]
        if (len(frames) < 2*hz or frames[hz-1]["pos"] > -900 or respawns or
                min(row["hp"] for row in frames[:2*hz]) < frames[0]["hp"]):
            raise ValueError("the bot did not back away from the falling bomb in time")
    elif opt.arsenal == "ally":
        frames = opening[2]
        if (len(frames) < 3*hz or not any(v["slot"] == 2 and v["opponent"] == 1 for v in contacts)
                or not any(v["style"] == 1 and v["shoot"] for v in frames)):
            raise ValueError("the teammate did not find a safe pistol shot")
        if any(v["select"] == 4 or (v["style"] == 5 and v["shoot"]) for v in frames):
            raise ValueError("the teammate chose or fired a rocket next to an ally")
    elif opt.arsenal == "supply":
        for slot, frames in opening.items():
            if not any(row["target"] >= 0 and row["style"] == 1 for row in frames[:hz]):
                raise ValueError(f"slot {slot} did not face an opponent with the pistol")
            if not any(row["style"] == 2 for row in frames):
                raise ValueError(f"slot {slot} did not equip the nearby shotgun within three seconds")
    elif opt.arsenal:
        close = opt.arsenal == "close"
        before, key, after = (5, 2, 2) if close else (2, 4, 5)
        # Separate the input from the actual weapon in the next few ticks.
        if not any(row["style"] == before and row["select"] == key and
                   any(next_row["style"] == after for next_row in frames[i+1:])
                   for frames in opening.values() for i, row in enumerate(frames)):
            raise ValueError(f"no successful {opt.arsenal}-range switch in the opening second")
        if close and any(row["shoot"] and row["style"] == 5 for frames in opening.values() for row in frames[:hz//2]):
            raise ValueError("fired an explosive at point blank")
    elif not opt.smoke and yard and count >= 2 and (len(fire) < 2 or not respawns):
        raise ValueError("expected at least two shooters and one respawn in the test arena")
    against_guest = sum(v["opponent"] == count + 1 for v in contacts)
    if opt.active_peer and yard and count >= 2 and not opt.smoke and not against_guest:
        raise ValueError("the bots never engaged the guest")
    result = f"{count} bot{'s' if count != 1 else ''}, {len(contacts)} contacts, {len(fire)} fired, {len(respawns)} respawned"
    if opt.campaign or mode == "coop":
        result += f", sectors {visited}"
    if opt.active_peer:
        result += f", {against_guest} guest contacts"
    if opt.join:
        peer = (base / "peer/out.txt").read_text(errors="replace")
        if "Bot input " in peer or "Bot contact " in peer:
            raise ValueError("the client ran a second brain")
        samples = re.findall(r"in all (\d+) taken, .*?(\d+) ticks differed", peer)
        if not samples or int(samples[-1][0]) < 10 or any(int(n) for _, n in samples):
            raise ValueError(f"client sync samples {samples[-3:]}")
        # A client that stopped getting updates during a change of map
        # can still report a perfect sync score for the old map.
        if opt.rotate:
            updates = re.findall(r"([0-9.]+)s [^\n]*? (\d+) were taken in [^\n]*?ticks differed", peer)
            if sum(int(n) for t, n in updates if float(t) > opt.seconds * .6) < 10:
                raise ValueError("no fresh client updates after the change of map")
        if re.search(r"removed by the host|Disconnected from the host|lost the connection", peer, re.I):
            raise ValueError("client disconnected")
        result += f", {samples[-1][0]} states, no differing ticks"
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("games", nargs="*", default=list(GAMES)[:5])
    parser.add_argument("--mode", action="append", choices=MODES)
    parser.add_argument("--bots", type=int, help="override the default bot count, subject to the game's slot limit")
    parser.add_argument("--seconds", type=int, default=65)
    parser.add_argument("--port", type=int, default=39670)
    parser.add_argument("--smoke", action="store_true", help="check movement and rules without requiring combat")
    parser.add_argument("--campaign", action="store_true", help="use built-in levels even for deathmatch")
    parser.add_argument("--arsenal", choices=("close", "far", "supply", "ally", "clear", "barrels", "cloak",
                                               "airstrike", "garand", "colts", "eye", "boost", "holo"),
                        help="check weapon choice or blast safety in a small test map")
    parser.add_argument("--escort", action="store_true", help="check co-op regrouping around a blind corner")
    path = parser.add_mutually_exclusive_group()
    path.add_argument("--obstacles", action="store_true", help="add two barriers to the escort test")
    path.add_argument("--locked", action="store_true", help="find a key and unlock a door in the escort test")
    path.add_argument("--lift", action="store_true", help="call and ride an elevator to regroup in the escort test")
    parser.add_argument("--episode", type=int, default=1, help="episode for --level in games with episodes")
    parser.add_argument("--level", type=int, help="start on this built-in level (implies --campaign)")
    parser.add_argument("--min-sectors", type=int, default=1, help="minimum distinct sectors logged per bot")
    parser.add_argument("--reach", type=int, help="require at least one bot to enter this sector, sampling every tick")
    parser.add_argument("--keys", type=lambda x: int(x, 0), default=0, help="require one bot to collect this key mask")
    parser.add_argument("--first-life", action="store_true", help="require every bot to reach the sector before dying")
    parser.add_argument("--max-stall", type=int, help="fail if a bot stays near one spot this many seconds without contact")
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--local", action="store_true", help="play alongside the bots as an idle human")
    group.add_argument("--join", action="store_true", help="start a second copy as a joining player")
    parser.add_argument("--active-peer", action="store_true", help="have the guest walk, shoot and respawn")
    parser.add_argument("--lockstep", action="store_true", help="use --lockstep for a joining test")
    parser.add_argument("--wait", action="store_true", help="with --join, play as the host and wait for the guest")
    parser.add_argument("--rotate", action="store_true", help="with --join, change the map on the dedicated host")
    opt = parser.parse_args()
    if not set(opt.games) <= GAMES.keys():
        parser.error(f"choose from {', '.join(GAMES)}")
    if opt.bots is not None and not 1 <= opt.bots <= 16:
        parser.error("--bots must be between 1 and 16")
    if opt.seconds < 1:
        parser.error("--seconds must be positive")
    if (opt.wait or opt.lockstep or opt.rotate or opt.active_peer) and not opt.join:
        parser.error("--rotate, --wait, --active-peer and --lockstep require --join")
    if opt.rotate and (opt.wait or opt.seconds < 40):
        parser.error("--rotate needs a dedicated host and at least 40 seconds")
    if opt.max_stall is not None and not 1 <= opt.max_stall < opt.seconds:
        parser.error("--max-stall must be positive and shorter than --seconds")
    if opt.reach is not None and (opt.reach < 0 or opt.rotate):
        parser.error("--reach needs a nonnegative sector number on a single map")
    if opt.keys < 0 or (opt.keys and opt.rotate):
        parser.error("--keys needs a positive key mask on a single map")
    if opt.first_life and opt.reach is None:
        parser.error("--first-life requires --reach")
    if opt.min_sectors < 1:
        parser.error("--min-sectors must be positive")
    if opt.level is not None and (not 1 <= opt.level <= 99 or opt.rotate):
        parser.error("--level requires a number from 1 to 99 and cannot be combined with --rotate")
    if opt.episode < 1 or (opt.episode != 1 and (not opt.level or {"sw", "exhumed"} & set(opt.games))):
        parser.error("choose a positive --episode with --level for a game with episodes")
    if opt.rotate or opt.level:
        opt.campaign = True
    if (opt.obstacles or opt.lift or opt.locked) and not opt.escort:
        parser.error("--obstacles, --lift and --locked require --escort")
    if opt.locked and not set(opt.games) <= {"blood", "exhumed"}:
        parser.error("--locked requires Blood or PowerSlave")
    if opt.escort:
        if ("sw" in opt.games or opt.campaign or opt.join or opt.arsenal or opt.mode not in (None, ["coop"]) or
                opt.bots not in (None, 1) or opt.max_stall or opt.seconds < 10):
            parser.error("--escort needs one local co-op bot and at least 10 seconds, excluding Shadow Warrior")
        opt.bots, opt.mode, opt.local, opt.smoke = 1, ["coop"], True, True
    if opt.arsenal:
        ally = opt.arsenal == "ally"
        mode = ["tdm" if ally else "dm"]
        if opt.seconds < 5:
            parser.error("--arsenal needs at least 5 seconds")
        games = {"blood"} if opt.arsenal in ("clear", "barrels", "cloak") else {"duke", "atomic"}
        bots = 2
        if opt.arsenal == "airstrike":
            games, bots, opt.smoke = {"nam", "ww2gi"}, 1, True
        elif opt.arsenal == "boost":
            games = {"duke", "atomic", "rr"}
        elif opt.arsenal == "eye":
            games, opt.smoke = {"exhumed"}, True
        elif opt.arsenal in ("garand", "colts"):
            games = {"ww2gi"}
        if (not set(opt.games) <= games or opt.campaign or opt.local or opt.join or
                opt.mode not in (None, mode) or opt.bots not in (None, bots) or opt.max_stall):
            parser.error(f"--arsenal {opt.arsenal} sets up its own {bots}-bot match for {sorted(games)}")
        opt.bots, opt.mode, opt.local = bots, mode, ally
    work = Path(tempfile.mkdtemp(prefix="nnb-bots-", dir=os.environ.get("WORK")))
    print(f"Logs in {work}", flush=True)
    failed = False
    for game in opt.games:
        for mode in opt.mode or MODES:
            base = work / f"{game}-{mode}"
            try:
                result = play(game, mode, base, opt)
                print(f"PASS {game} {mode}  {result}", flush=True)
            except (OSError, ValueError, KeyError) as error:
                print(f"FAIL {game} {mode}  {error}  {base}", flush=True)
                failed = True
    return int(failed)


if __name__ == "__main__":
    sys.exit(main())
