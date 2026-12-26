"""Local player packs, live policy and a third client without the pack."""
import os
import re
import shutil
import struct
import subprocess as sp
import sys
import time
import zipfile
from contextlib import ExitStack
from pathlib import Path


def install(path):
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
    with zipfile.ZipFile(path / "Test pack.zip", "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("nested/actor.art", art + bytes(count * 4) + frames * count)
    return "Test pack"


def room(root, game, host):
    """Use a clear line of sight. A normal DM spawn can be several rooms away."""
    lag = Path(__file__).resolve().parents[1] / "lagcomp"
    name = "skinroom.map"
    script, opts = "room.py", ["--contact"]
    if game == "blood":
        script = "blood_room.py"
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


def main():
    root, binary = (Path(arg).resolve() for arg in sys.argv[1:3])
    game = sys.argv[3]
    a, b, c = map(sys.argv.index, ("--wearer", "--viewer", "--fallback"))
    host, player, viewer, fallback = sys.argv[4:a], sys.argv[a + 1:b], sys.argv[b + 1:c], sys.argv[c + 1:]
    cmd = "--cmd" if game in ("duke", "nam", "ww2gi", "ionfury") else "-cmd"
    room(root, game, host)
    blocked = os.getenv("SKIN_DISABLED") == "1"
    if blocked:
        host[0:0] = [cmd, 'sv_allow_custom_skins 0']
    source = os.environ.get("SKIN_SOURCE", "cvar")
    if source == "template":
        pack = "Starter"
        sp.run([binary, "--game", game, "--skin-template", pack], cwd=root / "viewer", check=True)
        select = [cmd, "skintemplate " + pack]
    else:
        pack = install(root / "player/skins")
        install(root / "viewer/skins")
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
                       SDL_AUDIODRIVER="dummy", NNB_STREAMLOG="1", NNB_SKINLOG="1", **extra)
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
        start("player", player, NNB_TESTRESPAWN="1")
        wait("player", r"\* " + re.escape(pack), seconds=14)
        if source == "command":
            expect = built_in if built_in != "default" else ("Default" if game == "exhumed" else "Duke")
            assert "Player skin/profile: " + expect + " (" in log("player")
        assert not re.search(r"Broken(Empty|Size|Packed|Large)", log("player"))
        time.sleep(3)
        start("viewer", viewer, NNB_TESTFACE="2", NNB_TESTWALK="3", NNB_TESTRESPAWN="1")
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
        start("fallback", fallback, NNB_TESTFACE="2", NNB_TESTRESPAWN="1")
        wait("fallback", r"Player skins: default for slot 1, no local match")
        time.sleep(2)
        assert not re.search("Custom player skin:", log("fallback"))
        for role in ("host", "viewer", "player", "fallback"):
            assert not re.search(r"[1-9]\d* ticks (of players )?differed", log(role))
        assert not re.search(r"Custom player skin: slot (0|2),", log("viewer"))


if __name__ == "__main__":
    main()
