"""Native enemy appearances, local packs, live policy and late joins."""
import os
import re
import shlex
import shutil
import socket
import struct
import subprocess as sp
import sys
import time
import zipfile
from contextlib import ExitStack
from pathlib import Path
from urllib.parse import quote, urlencode


def install(path, voice):
    path.mkdir()
    # Broken candidates must not get a menu entry or a network identity.
    empty = struct.pack("<4I", 1, 1, 1094, 1094)
    (path / "BrokenEmpty.art").write_bytes(empty + bytes(8))
    (path / "BrokenSize.art").write_bytes(empty + struct.pack("<HHI", 640, 480, 0) + b"x")
    with zipfile.ZipFile(path / "BrokenPacked.zip", "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("truncated.art", empty + struct.pack("<HHI", 16, 16, 0) + bytes(256))
    bad = bytearray((path / "BrokenPacked.zip").read_bytes())
    # Corrupt the decoded length in the entry header.
    struct.pack_into("<I", bad, 22, 24)
    (path / "BrokenPacked.zip").write_bytes(bad)
    struct.pack_into("<I", bad, 22, 0x7FFFFFFF)
    (path / "BrokenLarge.zip").write_bytes(bad)
    if os.getenv("NNB_TEST_SKIN"):
        pack = Path(os.environ["NNB_TEST_SKIN"]).resolve(strict=True)
        if os.getenv("SKIN_LOOSE") == "1":
            # The same art can be installed directly or one folder down.
            if path.parent.name == "viewer":
                path = path / "Pack"
                path.mkdir()
            with zipfile.ZipFile(pack) as z:
                name, = [name for name in z.namelist() if name.lower().endswith(".art")]
                assert Path(name).stem == pack.stem
                (path / Path(name).name).write_bytes(z.read(name))
        else:
            (path / pack.name).symlink_to(pack)
        if os.getenv("NNB_SW_FULL"):
            (path / "SW.GRP").symlink_to(Path(os.environ["NNB_SW_FULL"]).resolve() / "SW.GRP")
        return pack.stem
    # Deliberately simple, original marker frames in a nested ZIP. No game ART.
    w, h, count = 13, 31, 256
    frames = bytes(255 if x == 0 or y == 0 else (x * 9 + y) % 254
                   for x in range(w) for y in range(h))
    art = struct.pack("<4I", 1, count, 1024, 1024 + count - 1)
    art += struct.pack("<H", w) * count + struct.pack("<H", h) * count
    files = {"Test pack.ART": art + bytes(count * 4) + frames * count}
    if voice:
        pcm = bytes(range(256)) * 4
        clip = struct.pack("<4sI8sIHHIIHH4sI", b"RIFF", 36 + len(pcm), b"WAVEfmt ", 16,
                           1, 1, 16000, 16000, 1, 8, b"data", len(pcm)) + pcm
        files.update({"voice.ini": f"OneLiners={voice}\n".encode(), "sounds/pain.wav": clip,
                      "sounds/ONELINER.WAV": clip})
    if voice and path.parent.name == "viewer":
        # A folder on one client and a nested compressed ZIP on another
        # must resolve to the same pack, regardless of iteration order.
        for name, data in reversed(files.items()):
            dest = path / "Pack" / name
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_bytes(data)
    else:
        with zipfile.ZipFile(path / "Test pack.zip", "w", zipfile.ZIP_DEFLATED) as z:
            for name, data in files.items():
                z.writestr("nested/" + name, data)
    return "Test pack"


def room(root, game, host):
    """Use a clear line of sight. A normal DM spawn can be several rooms away."""
    lag = Path(__file__).resolve().parents[1] / "lagcomp"
    name = "skinroom.map"
    script, opts = "room.py", ["--contact"]
    if game == "blood":
        script = "blood_room.py"
        if os.getenv("SKIN_ENEMY"):
            opts = []  # distinct starts for the wearer and the two observers
        host[host.index("-mp_level"):] = ["-mp_map", name, "-mp_dudes", "0", "-mp_protect", "0"]
    elif game == "rr":
        opts = ["--rr-contact"]
        host[host.index("--volume"):] = ["-map", name]
    elif game == "sw":
        if not os.getenv("NNB_SW_FULL"):
            # Shareware uses the built-in co-op starts near each other.
            host[host.index("-autonet") + 1] = "2,0,0,1,0,1,0,0,0,0"
            return
        script, opts = "swroom.py", []
        i = host.index("-autonet")
        host[i:i] = ["-map", name]
    elif game == "exhumed":
        return
    else:
        if game == "duke" and os.getenv("NNB_DUKE_FULL"):
            for role in ("host", "viewer", "player", "fallback"):
                grp = root / role / "DUKE3D.GRP"
                assert grp.is_symlink()
                grp.unlink()
                grp.symlink_to(Path(os.environ["NNB_DUKE_FULL"]).resolve() / grp.name)
        i = host.index("-v1")
        host[i:i + 2] = ["-map", name, "-monsters", "0"]
    sp.run([sys.executable, "-I", lag / script, root / "host" / name, *opts], check=True)
    for role in ("player", "viewer", "fallback"):
        shutil.copyfile(root / "host" / name, root / role / name)


def check_web(root, game, enemy, viewer, start, wait):
    """Run a real browser wearer against the native server and observer."""
    data = {"sw": "SW.GRP", "duke": "DUKE3D.GRP", "blood": "BLOOD.RFF",
            "rr": "REDNECK.GRP", "exhumed": "STUFF.DAT", "ionfury": "fury.grp",
            "nam": "NAM.GRP", "ww2gi": "WW2GI.GRP"}
    script = Path(__file__).resolve().parents[1] / "webnet/game/web_run.sh"
    option = "-pname" if game == "blood" else "-name"
    query = urlencode({"net": "wt", "join": "127.0.0.1:" + os.environ["SKIN_PORT"],
                       "args": f"{option} WEBPLAY --skin " + enemy.replace(" ", "-"),
                       "cmd": "listskins"}, quote_via=quote)
    work = root / "web"
    env = dict(os.environ, WORK=str(work), WEB_GAME=os.getenv("WEB_GAME", game), WEB_QUERY=query,
               NNB_GRP=str((root / "player" / data[game]).resolve(strict=True)), WEB_SECS="85", WEB_TAIL="4")
    if not env.get("WEB_PORT"):
        # Concurrent edition sweeps also have local HTTP servers. Ask
        # the OS for an unused port instead of guessing in a small range.
        with socket.socket() as sock:
            sock.bind(("127.0.0.1", 0))
            env["WEB_PORT"] = str(sock.getsockname()[1])
    with sp.Popen(["bash", script, "skins", "wait:match", "s5", "hold:Mouse0:1", "s9"], env=env) as browser:
        wait("host", r"(?i)WEBPLAY", seconds=55)
        time.sleep(1.7)
        start("viewer", viewer, NNB_TESTFACE="2", NNB_TESTWALK="3", NNB_TESTRESPAWN="1")
        wait("viewer", r"Enemy skin: slot 1, " + re.escape(enemy) + r", \S+, tile [1-9]\d*, size [1-9]\d*x[1-9]\d*")
        assert browser.wait() == 0, (game, "web_run failed", work)
    console = next(work.glob("run-skins-*/out/console.txt")).read_text(errors="replace")
    assert "* " + enemy + " (built-in " in console, (game, "browser did not select", enemy)
    assert "=> true" in console


def check_poses(root, game, enemy, player, viewer, start, wait, log):
    """Drive the wearer with SDL and inspect the other client's rendered body."""
    keys = root / "keys.so"
    helper = Path(__file__).resolve().parents[1] / "menus" / "sdlkeys.c"
    flags = shlex.split(sp.check_output(["sdl2-config", "--cflags"], text=True))
    sp.run(["cc", "-shared", "-fPIC", "-O1", "-o", keys, helper, *flags, "-lSDL2", "-lpthread"], check=True)
    env = dict(LD_PRELOAD=str(keys), NNB_TESTFACE="2", NNB_KEYLOG="keys.txt", NNB_SKINLOG="frames")
    # The observer takes the shot last. Leave the body in view instead of
    # immediately respawning the wearer. PowerSlave needs a ranged weapon.
    # Let the viewer finish loading before the first action, including
    # when Fury's large script/ART files take a while on a busy machine.
    ready = root / "both-ready"
    env["NNB_TEST_WAITVIEW"] = str(ready)
    burst = "0.24" if game == "sw" else "0.6"
    # Select the actual gun. The starting weapon in a WangBang room
    # can be a sword, whose synced attack correctly reports melee.
    ready_weapon = "key:4 s.95" if game == "sw" else "s.8"
    moves = f"waitview {ready_weapon} hold:C:1 down:C hold:Mouse1:{burst} up:C s.3 "
    moves += f"hold:Mouse1:{burst} s.3 key:Space s.5 hold:W:0.45 s.4 hold:D:0.25"
    shoot = "waitview s7.5 hold:Mouse1:9"
    observe = dict(NNB_TESTWALK="3", NNB_TESTRESPAWN="1")
    if game == "sw":
        # Short bursts are enough to see both Uzi frames. Keep the
        # observer on a ranged weapon even after a respawn.
        observe["NNB_TESTWEAPON"] = "4"
        shoot = "waitview s7 hold:Mouse1:4 s.4 hold:Mouse1:5"
        if enemy in ("Ninja", "Girl Ninja", "Guardian"):
            weapon = 1 if enemy == "Guardian" else 2
            moves += f" s.3 key:{weapon} s.9 hold:Mouse1:0.4"
            shoot = "waitview s10 hold:Mouse1:4 s.4 hold:Mouse1:5"
    if game == "exhumed":
        # Move into effective machine-gun range. The default starts
        # are 14,000 units apart and spread can miss a whole burst.
        observe.update(NNB_TESTGUNS="1", NNB_TESTWEAPON="3")
        shoot = "waitview s7 key:3 s.7 hold:Mouse1:18"
    start("player", player, NNB_KEYS=moves, **env)
    wait("player", r"\* " + re.escape(enemy), seconds=14)
    time.sleep(1.7)
    start("viewer", viewer, NNB_KEYS=shoot, **observe, **env)
    prefix = r"Enemy skin: slot 1, " + re.escape(enemy) + r", "
    wait("viewer", prefix + "stand,", seconds=25)
    ready.touch()
    end = prefix + r"dead, tile [1-9]\d*, .*foot 0,"
    pos = wait("viewer", end, seconds=38)
    wait("viewer", end, pos, 6)
    poses = {}
    dying_z = []
    for pose, tile, size, foot in re.findall(
            prefix + r"(\S+), tile (\d+), size (\d+x\d+), z -?\d+, foot (-?\d+)", log("viewer")):
        w, h = map(int, size.split("x"))
        assert w > 0 and h > 0
        poses.setdefault(pose, set()).add(int(tile))
        if pose == "dying":
            dying_z.append(int(foot))
        if game == "sw" and pose in ("crouch", "crouch-fire", "dead"):
            assert int(foot) == 0, (game, pose, foot)
    needed = {"stand", "crouch", "run", "dying", "dead"}
    assert needed <= poses.keys(), (game, needed - poses.keys(), poses)
    assert "fire" in poses or "melee" in poses, (game, poses)
    assert "jump" in poses or "fall" in poses, (game, poses)
    assert len(poses["dead"]) == 1, (game, poses)
    if game == "sw" and enemy == "Eel":
        # Exactly as in DoEelDeath, a single tile falls to the floor.
        assert poses["dying"] == poses["dead"] == {3795}, poses
        # Player knockback initially throws the body upwards. It then
        # drops out of hover and settles on the floor, without sinking.
        assert min(dying_z) < dying_z[-1] < 0 and max(dying_z) <= 0, dying_z
    else:
        assert len(poses["dying"]) > 1, (game, poses)
    if game == "blood":
        if enemy == "Bat":
            assert poses["dead"] == {2019} and poses["dying"] <= set(range(1975, 1980)), poses
        if enemy == "Beast":
            assert poses["crouch"] == {4008} and poses["dead"] == {3045}, poses
        if enemy == "Tiny Caleb":
            assert poses["crouch"] == {3927} and poses["dead"] == {3886}, poses
        if enemy in ("Tesla Cultist", "TNT Cultist", "Beast Cultist"):
            assert poses["crouch"] == {3375} and poses["crouch-fire"] <= {3395, 3400}, poses
    armed = {"Babe": 5023, "Wash Babe": 5032, "Car Babe": 4594, "Mechanic": 4590}
    if game == "sw" and enemy in armed:
        base = armed[enemy]
        shots = {base + 2, base + 3}
        assert poses.get("fire") == shots and poses.get("crouch-fire") and poses["crouch-fire"] <= shots, poses
        assert poses["run"] == {base, base + 1}, poses
        assert not poses["dead"] & (poses["stand"] | poses["dying"]), poses
    if game == "sw" and enemy == "Sailor":
        assert poses["fire"] == {4602}, poses
    if game == "sw" and enemy in ("Ninja", "Girl Ninja"):
        first, count = (4202, 9) if enemy == "Ninja" else (5246, 15)
        assert poses.get("throw") and poses["throw"] <= set(range(first, first + count)), poses
    if game == "sw" and enemy == "Guardian":
        assert poses["stand"] == {1489} and poses["dead"] == {1512}, poses
        assert poses["fire"] <= set(range(1513, 1519)), poses
        assert poses.get("melee") and poses["melee"] <= set(range(1489, 1498)), poses
    if game == "sw" and enemy == "Girl Ninja":
        assert 5212 in poses["crouch"] and 5213 in poses["crouch-fire"], poses
        assert poses["dying"] <= set(range(5197, 5205)), poses
    last = {("sw", "Girl Ninja"): 5205, ("sw", "Ninja"): 4226, ("duke", "Pig Cop"): 2060,
            ("ww2gi", "SS Officer"): 1678, ("rr", "Billy Ray"): 4146, ("rr", "Coot"): 5444,
            ("blood", "Axe Zombie"): 1209, ("ionfury", "Cultist"): 12227, ("exhumed", "Anubis"): 2373}
    if (game, enemy) in last:
        assert poses["dead"] == {last[game, enemy]}, poses
    print(game, enemy, {k: sorted(v) for k, v in poses.items()})


def main():
    root, binary = (Path(arg).resolve() for arg in sys.argv[1:3])
    game = sys.argv[3]
    a, b, c = map(sys.argv.index, ("--wearer", "--viewer", "--fallback"))
    host, player, viewer, fallback = sys.argv[4:a], sys.argv[a + 1:b], sys.argv[b + 1:c], sys.argv[c + 1:]
    cmd = "--cmd" if game in ("duke", "nam", "ww2gi", "ionfury") else "-cmd"
    room(root, game, host)
    enemies = [s.strip() for s in os.getenv("SKIN_ENEMY", "").split(",") if s.strip()]
    excluded = [s.strip() for s in os.getenv("SKIN_ABSENT", "").split(",") if s.strip()]
    enemy = enemies[0] if enemies else None
    other = os.getenv("SKIN_SECOND")
    poses = os.getenv("SKIN_POSES") == "1"
    web = os.getenv("SKIN_WEB") == "1"
    missing_tile = int(os.getenv("SKIN_MISSING_TILE", "0"))
    if missing_tile:
        # Simulate a client with just one incomplete actor. This must not
        # change the wire IDs of the actors after it in the menu.
        assert len(enemies) >= 2 and not web and not poses
        assert game != "sw" or os.getenv("NNB_SW_FULL"), "SW shareware ignores custom definitions"
        path = root / "fallback/partial.def"
        with path.open("x") as f:
            if game == "ionfury":
                info = (root / "fallback/fury.grpinfo").read_text(errors="replace")
                f.write('include "' + re.search(r'defname\s+"([^"]+)"', info, re.I)[1] + '"\n')
            f.write(f"undefinetile {missing_tile}\n")
        override = ["-h" + path.name] if game == "sw" else [path.name] if game in ("blood", "rr") else ["-h", path.name]
        fallback[:0] = override + [cmd, "listskins"]
    if other:
        assert enemy and other not in enemies and not web and not poses
        viewer[:0] = ["--skin", other, cmd, "listskins"]
    if web:
        assert len(enemies) == 1 and not poses, "SKIN_WEB requires one enemy without SKIN_POSES"
    if poses:
        assert len(enemies) == 1, "SKIN_POSES requires one SKIN_ENEMY"
        assert game != "sw" or os.getenv("NNB_SW_FULL"), "The SW deathmatch room requires NNB_SW_FULL"
        if game == "blood":
            host.extend(["-mp_spawnweap", "2"])
    voice = os.getenv("SKIN_VOICE")
    toggle = voice == "toggle"
    if toggle:
        # A vocal pack lets us distinguish listener preferences from voice.ini.
        voice = "on"
    if voice:
        assert game == "duke" and voice in ("on", "off") and not os.getenv("NNB_TEST_SKIN")
        assert os.getenv("SKIN_SOURCE") != "template"
        # Issue real sound events from the wearer only. Player 2 must hear
        # this voice, even though their own skin is the default.
        module = """gamevar voiceSlot 0 1
gamevar voiceTick 0 1
onevent EVENT_PROCESSINPUT
    getactor[THISACTOR].yvel voiceSlot
    ifvare voiceSlot 1
    {
        addvar voiceTick 1
        ifvare voiceTick 12 sound 33
        ifvare voiceTick 36 sound 274
        ifvarg voiceTick 48 setvar voiceTick 0
    }
endevent
"""
        for role, args in zip(("host", "player", "viewer", "fallback"), (host, player, viewer, fallback)):
            (root / role / "voice.con").write_text(module)
            args[0:0] = ["-mx", "voice.con"]
    blocked = os.getenv("SKIN_DISABLED") == "1"
    if blocked:
        host[0:0] = [cmd, 'sv_allow_custom_skins 0']
    source = os.environ.get("SKIN_SOURCE", "cvar")
    if enemy:
        assert not voice
        pack = enemy
        select = [cmd, 'skin "' + enemy + '"'] if source == "command" else ["--skin", enemy]
    elif source == "template":
        pack = "Starter"
        sp.run([binary, "--game", game, "--skin-template", pack], cwd=root / "viewer", check=True)
        select = [cmd, "skintemplate " + pack]
    else:
        pack = install(root / "player/skins", voice)
        install(root / "viewer/skins", voice)
        built_in = {"duke": "Pig Cop", "ionfury": "Cultist", "sw": "Blue",
                    "rr": "Green", "blood": "Cultist"}.get(game, "default")
        select = {
            "cvar": [cmd, 'cl_customskin "' + pack + '"'],
            "cli": ["--skin", pack],
            "command": ["--skin", built_in, cmd, 'skin "custom:' + pack + '"'],
        }[source]
    player[0:0] = select + [cmd, "listskins"]
    # Only the wearer selects it. A correct server needs no ART or local skin index.
    with ExitStack() as stack:
        def start(role, args, **extra):
            wd = root / role
            env = dict(os.environ, HOME=str(wd / "home"), SDL_VIDEODRIVER="dummy",
                       SDL_AUDIODRIVER="dummy", NNB_STREAMLOG="1", NNB_SKINLOG="1")
            env.update(extra)
            if poses and game == "sw":
                env["NNB_TESTGIVE"] = "1"  # identical inventory in every simulation
            if game in ("blood", "sw") and role in ("viewer", "fallback"):
                env["NNB_TESTFACE_SLOT"] = "1"
            if voice:
                env["NNB_SOUNDLOG"] = "1"
            log = stack.enter_context((wd / "out.txt").open("wb"))
            proc = sp.Popen([binary, "-usecwd", *args], env=env, cwd=wd,
                            stdin=sp.PIPE, stdout=log, stderr=sp.STDOUT)
            stack.callback(proc.wait)
            stack.callback(proc.kill)
            return proc

        def log(role):
            return (root / role / "out.txt").read_text(errors="replace")

        def wait(role, pattern, after=0, seconds=20):
            deadline = time.monotonic() + seconds
            while time.monotonic() < deadline:
                match = re.search(pattern, log(role)[after:])
                if match:
                    return after + match.end()
                time.sleep(0.1)
            raise AssertionError(f"{game} {role} missing {pattern!r} in {root}")

        server = start("host", host)
        time.sleep(4)
        if toggle:
            # Use the same player and channel throughout. The final phase
            # switches back to the native voice (pack zero) while muted.
            assert not blocked and not web and not poses
            start("player", player, NNB_TESTRESPAWN="1",
                  NNB_TESTOSD="4:cl_oneliners+0;8:cl_oneliners+1;12:cl_oneliners+0;12:skin+default")
            muted = wait("player", ">cl_oneliners 0")
            enabled = wait("player", ">cl_oneliners 1", muted)
            stock = wait("player", ">skin default", enabled)
            pos = wait("player", "Skin voice: slot 1, one-liner muted", stock)
            wait("player", "sound started: 274 ", pos)
            output = log("player")
            for section in (output[muted:enabled], output[stock:]):
                assert "Skin voice: slot 1, one-liner muted" in section
                assert "sound started: 33 " not in section and "sound started: 274 " in section
            assert "Skin voice: slot 1, pain, pain.wav" in output[muted:enabled]
            assert "Skin voice: slot 1, pain, pain.wav" not in output[stock:]
            assert "Skin voice: slot 1, oneliner, oneliner.wav" in output[enabled:stock]
            assert "sound started: 33 " in output[enabled:stock]
            return
        if web:
            return check_web(root, game, enemy, viewer, start, wait)
        if poses:
            return check_poses(root, game, enemy, player, viewer, start, wait, log)
        appearance = {"NNB_TESTFACE": "2"} if other else {}
        if len(enemies) > 1:
            # Cycle choices on the actual wearer after the join and policy
            # tests. Leave time for the late observer to load art and
            # render the original choice even on slow starts (e.g. Fury).
            appearance["NNB_TESTOSD"] = ";".join(
                f'{23 + i * 3}:skin+"{name}"' for i, name in enumerate(enemies[1:]))
        start("player", player, NNB_TESTRESPAWN="1", **appearance)
        wait("player", r"\* " + re.escape(pack), seconds=14)
        if not enemy and source == "command":
            expect = built_in if built_in != "default" else {"nam": "Marine", "ww2gi": "GI"}.get(game, "Default")
            assert "Player skin/profile: " + expect + " (" in log("player")
        assert not re.search(r"Broken(Empty|Size|Packed|Large)", log("player"))
        time.sleep(3)
        start("viewer", viewer, NNB_TESTFACE="2", NNB_TESTWALK="3", NNB_TESTRESPAWN="1")
        if enemy:
            # Matching game data is sufficient even with no skins folder.
            # Check the viewer's actual drawn sprites, not just command output.
            def available(role):
                return set(re.findall(r"(?:\||^)[ *]+([^|\n]+?) \(built-in \d+\)", log(role), re.M))

            listed = available("player")
            assert not set(excluded) & listed, (game, "wrong edition", set(excluded) & listed)
            assert not set(enemies) - listed, (game, "missing", set(enemies) - listed)

            def drawn(name, slot=1):
                return rf"Enemy skin: slot {slot}, " + re.escape(name) + r", \S+, tile [1-9]\d*, size [1-9]\d*x[1-9]\d*"

            skin = drawn(enemy)
            pos = wait("viewer", skin, seconds=32)
            if other:
                assert other in listed and f"* {other} (built-in " in log("viewer")
                wait("player", drawn(other, 2))
                assert not re.search(drawn(other), log("viewer")), "second player's appearance leaked to first"
            for enabled in ((1, 0) if blocked else (0, 1)):
                server.stdin.write(f"sv_allow_custom_skins {enabled}\n".encode())
                server.stdin.flush()
                pos = wait("viewer", skin, pos, 8)
            start("fallback", fallback, NNB_TESTFACE="2", NNB_TESTRESPAWN="1")
            if missing_tile:
                late = wait("fallback", "State stream:")
                assert available("fallback") == listed - {enemy}, available("fallback")
            else:
                late = wait("fallback", skin)
            for name in enemies[1:]:
                pos = wait("viewer", drawn(name), pos, 30)
                late = wait("fallback", drawn(name), late, 30)
            if missing_tile:
                assert not re.search(skin, log("fallback")), "incomplete skin drawn"
            if other:
                for name in enemies:
                    assert not re.search(drawn(name, 2), log("player") + log("fallback")), "first player's appearance leaked to second"
            for role in ("host", "viewer", "player", "fallback"):
                assert not re.search(r"[1-9]\d* ticks (of players )?differed", log(role))
            assert not re.search(r"Enemy skin: slot (0|2),", log("viewer"))
            return
        skin = r"Custom player skin: slot 1, " + re.escape(pack) + ", frame "
        if blocked:
            wait("viewer", "State stream:")
            time.sleep(2.5)
            assert not re.search(skin, log("viewer")), "server policy ignored on join"
            pos = len(log("viewer"))
        else:
            pos = wait("viewer", skin, seconds=32)
        for enabled in ((1, 0, 1) if blocked else (0, 1)):
            server.stdin.write(f"sv_allow_custom_skins {enabled}\n".encode())
            server.stdin.flush()
            pos = wait("viewer", f"Player skins: server policy {enabled}", pos, 8)
            if enabled:
                wait("viewer", skin, pos, 14)
            else:
                time.sleep(2.5)
                assert not re.search(skin, log("viewer")[pos:])
                if voice:
                    assert "Skin voice:" not in log("viewer")[pos:]
        if voice:
            quip = "oneliner, oneliner.wav" if voice == "on" else "one-liner muted"
            wait("viewer", "Skin voice: slot 1, " + quip, pos, 8)
            wait("viewer", "Skin voice: slot 1, pain, pain.wav", pos, 8)
            wait("viewer", "sound started: 274 ", pos, 8)
            if voice == "on":
                wait("viewer", "sound started: 33 ", pos, 8)
            else:
                assert "sound started: 33 " not in log("viewer")[pos:]
            assert "Skin voice: slot 1, " + quip in log("player")
            assert "Skin voice: slot 2," not in log("viewer")
        start("fallback", fallback, NNB_TESTFACE="2", NNB_TESTRESPAWN="1")
        wait("fallback", r"Player skins: default for slot 1, no local match")
        time.sleep(2)
        assert not re.search("Custom player skin:", log("fallback"))
        assert "Skin voice:" not in log("fallback")
        for role in ("host", "viewer", "player", "fallback"):
            assert not re.search(r"[1-9]\d* ticks (of players )?differed", log(role))
        assert not re.search(r"Custom player skin: slot (0|2),", log("viewer"))


if __name__ == "__main__":
    main()
