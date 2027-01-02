#!/usr/bin/env python3
"""A host's console says whether players can reach it, as the lobby tells it.

Run with python3 tests/lobby/status.py <nnbuild> <folder with DUKE3D.GRP>.
The lobby is a stand-in on this computer: nothing is published.
"""
import os
from pathlib import Path
import socket
import struct
import subprocess
import sys
import tempfile
import time

STATUS = 0xBC
SAID = [(1, "the lobby is checking"), (3, "does not answer from the internet"), (2, "advertise: listed"), (4, "does not list this match")]


def main(program, data):
    with tempfile.TemporaryDirectory() as folder, socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as lobby:
        os.symlink(Path(data).resolve() / "DUKE3D.GRP", f"{folder}/DUKE3D.GRP")
        lobby.bind(("127.0.0.1", 0))
        lobby.settimeout(40)
        log = open(f"{folder}/out.txt", "w+")
        env = dict(os.environ, HOME=folder, SDL_AUDIODRIVER="dummy", SDL_VIDEODRIVER="dummy")
        host = subprocess.Popen([Path(program).resolve(), "-usecwd", "--game", "duke", "--headless", "--startnow", "--name", "STATUS", "--coop", "1",
                                 "--advertise", f"127.0.0.1:{lobby.getsockname()[1]}", "--net", "/p23690", "/n0:4"],
                                cwd=folder, env=env, stdin=subprocess.PIPE, stdout=log, stderr=subprocess.STDOUT)
        try:
            for state, text in SAID:
                report, sender = lobby.recvfrom(2048)
                assert report[:5] == b"NBMS\xb0", report[:5]
                server = struct.unpack_from("<I", report, 9)[0]
                lobby.sendto(struct.pack("<4sBIB", b"NBMS", STATUS, server ^ 1, 4 if state != 4 else 2), sender)   # another match's: left alone
                for _ in range(2):   # (said once)
                    lobby.sendto(struct.pack("<4sBIB", b"NBMS", STATUS, server, state), sender)
                deadline = time.monotonic() + 15
                while time.monotonic() < deadline and text not in Path(log.name).read_text(errors="replace"):
                    time.sleep(0.2)
                assert Path(log.name).read_text(errors="replace").count(text) == 1, (state, text)
            print("PASS the host says what the lobby found, once per change")
        finally:
            host.terminate()
            host.wait(timeout=10)


if __name__ == "__main__":
    main(*sys.argv[1:3])
