#!/usr/bin/env python3
"""Exercise the real PowerSlave settings menu, including a clean relaunch."""

import os
import pathlib
import shlex
import subprocess
import tempfile
import time

root = pathlib.Path(__file__).resolve().parents[2]
game = pathlib.Path(os.getenv("NNB_BIN", root / "nnbuild")).resolve()
data = pathlib.Path(os.getenv("NNB_DATA", pathlib.Path.home() / "dev/build247/data")).resolve()
data = data / "exhumed-demo"


def launch(directory, name, sequence):
    keys = "s2.5 " + " ".join("key:" + k for k in sequence.split())
    log = directory / (name + ".log")
    keylog = directory / (name + ".keys")
    settings = directory / "kexhumed_cvars.cfg"
    old = settings.stat().st_mtime_ns if settings.exists() else 0
    args = [game, "--game", "exhumed", "--skip-menu", "-quick", "-nologo", "-usecwd",
            "-masteraddr", "127.0.0.1:9"]
    env = dict(os.environ, HOME=str(directory / "home"), SDL_AUDIODRIVER="dummy",
               SDL_VIDEODRIVER="dummy", NNB_KEYS=keys, NNB_KEYLOG=str(keylog),
               LD_PRELOAD=str(directory / "keys.so"))
    with log.open("wb") as stream, subprocess.Popen(
            args, cwd=directory, env=env, stdin=subprocess.DEVNULL,
            stdout=stream, stderr=stream) as client:
        try:
            until = time.monotonic() + 10 + len(sequence.split()) * .3
            while time.monotonic() < until and client.poll() is None:
                if (keylog.exists() and keylog.read_text().count(" up ") >= len(sequence.split())
                        and settings.exists() and settings.stat().st_mtime_ns != old):
                    time.sleep(.3)
                    break
                time.sleep(.1)
            else:
                raise RuntimeError(f"No settings save in {name}.\n" + log.read_text(errors="replace")[-1700:])
        finally:
            client.terminate()
            try:
                client.wait(timeout=3)
            except subprocess.TimeoutExpired:
                client.kill()
    return settings.read_text().splitlines(), (directory / "kexhumed.cfg").read_text().splitlines()


def check(inputs, config, second):
    # The first slot was cleared, leaving only J. A reload must preserve
    # the empty slot and must not silently restore W or steal J for it.
    expected = [
        'bind "J" "gamefunc_Move_Forward"', 'bind "S" "gamefunc_Move_Backward"',
        'bind "L" "gamefunc_Move_Backward"', 'cl_autoaim "0"', 'fov "95"',
        'in_mousebias "1"', 'snd_fxvolume "112"', 'mus_volume "112"', 'cl_oneliners "0"',
    ]
    if second:
        expected.append('bind "K" "gamefunc_Move_Forward"')
    for line in expected:
        assert line in inputs, f"setting missing after {'reload' if second else 'save'}: {line}"
    assert 'bind "W" "gamefunc_Move_Forward"' not in inputs
    assert "unbound Move_Forward" not in inputs
    for line in ['MouseButton4 = "Next_Weapon"', 'ControllerAnalogDead0 = 2100',
                 'Move_Forward = 36', 'Move_Backward = 38', 'PixelScale = 2']:
        assert line in config, "lost " + line


def test(directory):
    (directory / "home").mkdir()
    assert (data / "STUFF.DAT").is_file(), "Set NNB_DATA to a folder containing exhumed-demo/STUFF.DAT"
    for f in data.iterdir():
        if f.is_file() and f.suffix.lower() not in (".cfg", ".log"):
            (directory / f.name).symlink_to(f)
    # Force software to exercise pixel scaling without a display.
    (directory / "kexhumed.cfg").write_text(
        "[Screen Setup]\nScreenBPP = 8\nScreenMode = 0\nScreenWidth = 640\nScreenHeight = 480\n")
    flags = shlex.split(subprocess.check_output(["sdl2-config", "--cflags"], text=True))
    subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", directory / "keys.so",
                    root / "tests/menus/sdlkeys.c", *flags, "-lSDL2", "-lpthread"], check=True)
    # Reject the bound S before explicitly deleting the primary key.
    # Finish in Player Setup and turn off One-liners just below Skin.
    first = """S Enter
        Enter Down Right Down Down Down Right Escape
        Down Enter Enter Enter S Escape Delete Tab Enter J Down Enter L Escape Escape
        Down Enter Down Enter Down Down Down Down Down Enter End Up Up Up Up Up Enter
        Escape End Right Escape
        Down Enter Down Down Enter Down Down Down Down Right Escape Escape
        Down Enter End Up Right End Enter Escape
        Down Down Enter Down Left Down Down Left Escape
        Down Enter Down Down Down Down Enter Escape Escape"""
    check(*launch(directory, "initial", first), False)
    # On a clean launch, fill the empty primary slot and save again. If
    # the alternate migrated to primary, this would replace J.
    check(*launch(directory, "again", "S Enter Down Enter Enter Enter K Escape Escape Escape"), True)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="ps-settings-") as work:
        test(pathlib.Path(work))
    print("PASS PowerSlave settings, conflict cancellation and key slots across relaunch")
