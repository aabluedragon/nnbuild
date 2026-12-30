#!/usr/bin/env python3
"""Check the launch guide and its no-display fallback without any game data."""
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile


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
    names = set()
    for entry in entries:
        heading, description, *examples = entry.splitlines()
        assert description.startswith("    ") and description.strip(), heading
        assert examples and examples[0].startswith("    $ nnbuild "), heading
        names.update(re.findall(r"(?:^| )(-{1,2}\?|--?[a-zA-Z][\w.-]*|/[np]\d?)", heading))
    required = set(documented_switches()) | {"--server-client", "--skin-template", "--skin-pack"}
    assert not required - names, sorted(required - names)
    assert "    $ nnbuild --dedicated\n" in listing
    print(f"Launch help passed for {len(entries)} entries and {len(required)} documented switches")


if __name__ == "__main__":
    check(Path(sys.argv[1] if len(sys.argv) > 1 else "./nnbuild").resolve())
