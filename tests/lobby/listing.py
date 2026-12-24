#!/usr/bin/env python3
"""Exercise the local nnbuild-lobby without publishing or using game files.

Run with python3 tests/lobby/listing.py [path/to/nnbuild-lobby].
"""
import json
import os
from pathlib import Path
import socket
import struct
import subprocess
import sys
import time
from urllib.request import build_opener, ProxyHandler


def registration(port, instance, game):
    fields = [b"HOST", b"LEVEL1", game]
    return (struct.pack("<4sBHBBI", b"NBMS", 0xB0, port, 0, 7, instance)
            + b"".join(bytes([len(s)]) + s for s in fields) + b"\0\0")


def check(program, override, limit):
    address = "127.0.0.1"
    with socket.socket() as reserve:
        reserve.bind((address, 0))
        port = reserve.getsockname()[1]
    env = dict(os.environ, NNB_LOBBY_MULTIHOST=override)
    service = subprocess.Popen([program, str(port)], env=env, stdout=subprocess.DEVNULL)
    opener = build_opener(ProxyHandler({}))

    def listing(matches, query=""):
        url = f"http://{address}:{port}/list.json{query}"
        deadline = time.monotonic() + 3
        rows = None
        while time.monotonic() < deadline:
            if service.poll() is not None:
                raise RuntimeError("Lobby stopped unexpectedly")
            try:
                with opener.open(url, timeout=1) as response:
                    rows = json.load(response)["servers"]
            except OSError:
                time.sleep(0.05)
                continue
            if matches(rows):
                return rows
            time.sleep(0.05)
        raise AssertionError(f"Unexpected listing for {url}: {rows}")

    try:
        listing(lambda rows: not rows)
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sender:
            sender.connect((address, port))
            for i in range(limit + 1):
                sender.send(registration(25000 + i, 100 + i, b"rr"))
            rows = listing(lambda rows: len(rows) == limit)
            assert len({row["address"] for row in rows}) == limit
            # A new process on the first game's port while the address is full.
            # Even a delayed shutdown of the old process must leave it listed.
            sender.send(registration(25000, 501, b"rr-demo"))
            sender.send(struct.pack("<4sBI", b"NBMS", 0xB1, 100))
            rows = listing(lambda rows: len(rows) == 1, "?game=rr-demo")
            assert rows[0]["address"] == f"{address}:25000"
            rows = listing(lambda rows: len(rows) == limit)
            assert len({row["address"] for row in rows}) == limit
            assert all(row["players"] == 0 and row["maxplayers"] == 7 for row in rows)
            sender.send(struct.pack("<4sBI", b"NBMS", 0xB1, 501))
            listing(lambda rows: len(rows) == limit - 1)
        print(f"PASS {limit} matches, replacement, edition filter and disconnect")
    finally:
        service.terminate()
        service.wait(timeout=5)


if __name__ == "__main__":
    binary = Path(sys.argv[1] if len(sys.argv) > 1 else "nnbuild-lobby").resolve()
    check(binary, "", 8)
    check(binary, "127.0.0.1", 16)
