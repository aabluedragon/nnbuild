#!/usr/bin/env python3
"""Check the launch guide and its no-display fallback without any game data."""
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import time


SWITCH = re.compile(r"(?:^| )(-{1,2}\?|--?[a-zA-Z][\w.-]*|/[np]\d?)")


def documented_switches():
    page = Path(__file__).resolve().parents[2] / "docs/src/reference/command-line.md"
    aliases = False
    for line in page.read_text(encoding="utf-8").splitlines():
        if not line.startswith("| "):
            continue
        cells = re.split(r"(?<!\\)\|", line)
        if cells[1].strip() in ("Option", "Word"):
            aliases = cells[2].strip() in ("Other spellings", "Alias")
        for cell in cells[1:3 if aliases else 2]:
            yield from re.findall(r"`(-{1,2}\?|--?[a-zA-Z][\w.-]*|/[np]\d?)", cell)


def check(binary):
    env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
    for key in ("DISPLAY", "WAYLAND_DISPLAY", "DBUS_SESSION_BUS_ADDRESS", "EDUKE32_LOGSTDOUT"):
        env.pop(key, None)
    with tempfile.TemporaryDirectory() as directory:
        env.update(HOME=directory, XDG_CONFIG_HOME=directory, XDG_DATA_HOME=directory)

        def run(*args):
            result = subprocess.run([binary, *args], env=env, cwd=directory, timeout=15,
                                    stdin=subprocess.DEVNULL, capture_output=True, check=True, text=True)
            assert "Launch options" in result.stdout, (args, result.stderr[-500:])
            return result.stdout[result.stdout.index("Launch options"):]

        listing = run("--help")
        for args in (["-h"], ["-?"], ["-help"], ["--game", "sw", "-h"], ["--game", "blood", "--help"]):
            assert run(*args) == listing, args
        assert not list(Path(directory).glob("*.cfg")), "Help started a game"
        assert not (Path(directory) / "imgui.ini").exists()

    assert "https://nnb.nukemnet.com/reference/command-line.html" in listing
    entries = re.split(r"(?m)^  (?=\S)", listing)[1:]
    names = {}
    for entry in entries:
        heading, description, *examples = entry.splitlines()
        assert description.startswith("    ") and description.strip(), heading
        assert examples and examples[0].startswith("    $ nnbuild "), heading
        for name in SWITCH.findall(heading):
            # Some games give the same option different meanings.
            names.setdefault(name, set()).add(examples[0].strip()[2:])
    required = set(documented_switches()) | {"--server-client", "--skin-template", "--skin-pack"}
    assert not required - names.keys(), sorted(required - names.keys())
    assert "    $ nnbuild --dedicated\n" in listing
    print(f"Launch help passed for {len(entries)} entries and {len(required)} documented switches")
    return names


def check_window(binary, names):
    """Use a private X display so keyboard events and clipboard reads stay in the test."""
    import tkinter

    def key(*args):
        subprocess.run(["xdotool", *args], check=True, timeout=5)
        time.sleep(0.15)

    clipboard = tkinter.Tk()
    clipboard.withdraw()
    with tempfile.TemporaryDirectory() as directory:
        env = dict(os.environ, HOME=directory, XDG_CONFIG_HOME=directory, XDG_DATA_HOME=directory,
                   SDL_VIDEODRIVER="x11", SDL_AUDIODRIVER="dummy", BROWSER="/bin/false")
        env.pop("NNB_HIDE_WINDOW", None)
        proc = subprocess.Popen([binary, "-h"], env=env, cwd=directory)
        try:
            window = subprocess.check_output(
                ["xdotool", "search", "--onlyvisible", "--sync", "--name", "^NNBuild - Launch options$"],
                text=True, timeout=15).strip()
            key("windowfocus", "--sync", window)
            for index, (name, examples) in enumerate(names.items(), 1):
                # Enter opens the best match. Enter again copies its first example.
                # A substring such as -v in --version must lose to the -v alias of --volume.
                clipboard.clipboard_clear()
                clipboard.update()
                key("key", "ctrl+f")
                key("key", "ctrl+a")
                key("type", "--delay", "18", "--", name)
                key("key", "Return")
                key("key", "Return")
                for _ in range(20):
                    clipboard.update()
                    try:
                        actual = clipboard.clipboard_get()
                        break
                    except tkinter.TclError:
                        time.sleep(0.05)
                else:
                    raise AssertionError(f"No example copied for {name}")
                assert actual in examples, (name, actual, examples)
                key("key", "Escape")
                if index % 25 == 0:
                    print(f"Checked {index}/{len(names)} spellings", flush=True)
            key("key", "Escape")
            if proc.poll() is None:
                key("key", "Escape")
            assert proc.wait(timeout=5) == 0
        finally:
            if proc.poll() is None:
                proc.kill()
                proc.wait()
            clipboard.destroy()
    print(f"Window search and copy passed for {len(names)} spellings")


if __name__ == "__main__":
    binary = Path(sys.argv[1] if len(sys.argv) > 1 else "./nnbuild").resolve()
    if sys.argv[2:] == ["--window"]:
        subprocess.run(["xvfb-run", "-a", sys.executable, __file__, binary, "--xvfb-worker"],
                       env={k: v for k, v in os.environ.items()
                            if k not in ("DISPLAY", "WAYLAND_DISPLAY", "DBUS_SESSION_BUS_ADDRESS")}, check=True)
    else:
        options = check(binary)
        if sys.argv[2:] == ["--xvfb-worker"]:
            check_window(binary, options)
