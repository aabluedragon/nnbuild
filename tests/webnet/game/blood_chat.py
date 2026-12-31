#!/usr/bin/env python3
"""Join a private Blood server, fill the gameplay key queue and send a multiline chat."""
import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time
from urllib.parse import urlencode

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
sys.path.insert(0, str(ROOT / "tests/bots"))
import run as match


def check(folder, args):
    host = match.prepare("blood", folder) + ["--dedicated", "-quick", "-mp_dudes", "0"]
    match.connect("blood", host, [], 0, args.port)
    host.remove("--noweb")
    query = urlencode(dict(net="wt", join=f"127.0.0.1:{args.port}", bits=args.bits,
                           jspi=int(args.jspi), args="-pname Sender -masteraddr 127.0.0.1:9"))
    env = dict(os.environ, WORK=str(folder), WEB_GAME="blood", WEB_QUERY=query,
               WEB_EXPECT_BITS=str(args.bits), WEB_SECS="120",
               NNB_GRP=str((folder / "BLOOD.RFF").resolve()), WEB_DIR=str(args.dist.resolve()))
    steps = [
        'wait:logLines.some(s=>s.includes("You joined the game")):30', 's0.5',
        # Blood reads gameplay scancodes while printable characters can
        # accumulate in a separate 64-byte FIFO. Do not toggle the console.
        "type:" + "ad" * 37, "key:t", "wait:Module._nnb_web_editing()===1:2",
        "type:abc", "chord:ShiftLeft+Enter", "type:def", "key:ArrowUp", "type:x",
        "wait:Module._nnb_web_editing()===1:2", "shot:draft",
        "key:Enter", "wait:Module._nnb_web_editing()===0:2", "s0.5", "shot:sent",
        "key:t", "wait:Module._nnb_web_editing()===1:2", "type:cancel", "chord:ShiftRight+Enter",
        "wait:Module._nnb_web_editing()===1:2", "key:Escape", "wait:Module._nnb_web_editing()===0:2",
    ]
    processes = []
    try:
        match.launch(folder, host, processes)
        time.sleep(1)
        subprocess.run(["bash", HERE / "web_run.sh", "chat", *steps], env=env, check=True)
        run = Path((folder / "run-last.txt").read_text().strip())
        console = (run / "out/console.txt").read_text(errors="replace")
        log = (folder / "out.txt").read_text(errors="replace")
        requests = (run / "server.txt").read_text(errors="replace")
        # A browser without JSPI can fall back to the portable 32-bit module.
        if args.jspi and requests.rfind("GET /nblood-jspi.wasm") <= requests.rfind("GET /nblood.wasm"):
            raise RuntimeError("The browser did not run the JSPI build")
        waits = sum(step.startswith("wait:") for step in steps)
        if ("TIMED OUT" in console or console.count("[wait]") != waits
                or log.count("Sender: ") != 1 or "Sender: abcx\ndef\n" not in log):
            raise RuntimeError(f"Expected a single two-line chat message\n{console[-1000:]}\n{log[-900:]}")
        print("PASS Blood browser chat after movement, Shift+Enter, vertical editing, send and cancel")
    finally:
        match.stop(processes)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", type=int, default=35306)
    parser.add_argument("--dist", type=Path, default=ROOT / "dist/web-blood")
    parser.add_argument("--bits", type=int, choices=(32, 64), default=32)
    parser.add_argument("--jspi", action="store_true")
    parser.add_argument("--work", type=Path, help="keep the logs and screenshots in a new directory")
    options = parser.parse_args()
    if options.jspi and options.bits != 32:
        parser.error("--jspi requires --bits 32")
    if options.work:
        check(options.work.resolve(), options)
    else:
        with tempfile.TemporaryDirectory() as work:
            check(Path(work), options)
