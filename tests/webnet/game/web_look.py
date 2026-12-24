#!/usr/bin/env python3
"""Exercise the browser's real look input and compare it with presented angles."""
import json
import math
import os
from pathlib import Path
import subprocess
import sys
import tempfile
from urllib.parse import parse_qs

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1] / "sw"))
import viewtrace


def run(steps):
    env = os.environ.copy()
    query = env.get("WEB_QUERY", "")
    params = parse_qs(query)
    if not params.get("join") or any(s.startswith("NNB_VIEWTRACE=") for s in params.get("env", [])):
        sys.exit("Set WEB_QUERY with join=host:port and leave NNB_VIEWTRACE to this test.")
    env["WEB_QUERY"] = query + "&env=NNB_VIEWTRACE%3D%2Fcamera.txt"
    env.setdefault("WEB_SECS", "375")
    work = Path(env.get("WORK") or Path(env.get("TMPDIR") or "/tmp") / "nnb-webnet-game")
    # One injection per animation callback. Keep timing in the page's clock
    # domain, which is also the time base for the WebAssembly camera trace.
    gestures = """(async()=>{let series=[];
        for(let dir of [1,-1]){
            for(let k=0;k<48;++k){
                await new Promise(r=>requestAnimationFrame(r));
                Module._nnb_web_look(dir*24,0);
                series.push([performance.now(),dir*24]);
            }
            await new Promise(r=>setTimeout(r,2400));
        }
        return series})()"""
    read = "Module.FS.readFile('/camera.txt',{encoding:'utf8'})"
    # Wait for actual held-key pictures, even with a slow software WebGL driver.
    held = f"({read}.match(/^F [^ ]+ (16|32) /gm)||[]).length>45"
    subprocess.run([
        "bash", str(HERE / "web_run.sh"), "look", "wait:match", "click:#canvas",
        "wait:!!document.pointerLockElement:10", "s3", *steps, "s2",
        "eval:" + " ".join(gestures.split()), "down:ArrowRight", f"wait:{held}:90",
        "up:ArrowRight", "eval:!!document.pointerLockElement", "eval:" + read,
    ], check=True, env=env)
    return Path((work / "run-last.txt").read_text().strip()) / "out" / "console.txt"


def result(lines, expression):
    values = [s.rsplit(" => ", 1)[1] for s in lines
              if s.startswith("[eval] " + expression) and " => " in s]
    if len(values) != 1:
        sys.exit(f"Expected one browser result for {expression}")
    return json.loads(values[0])


def check(frames, events):
    if not isinstance(events, list) or len(events) != 96:
        sys.exit("The page did not complete both look gestures")
    if any(b[0] <= a[0] for a, b in zip(events, events[1:])):
        sys.exit("Missing or repeated animation callbacks")
    total = 0
    for i, sign in enumerate((1, -1)):
        gesture = events[48*i:48*(i+1)]
        if any(delta != 24*sign or not math.isfinite(t) for t, delta in gesture):
            sys.exit("Invalid touch input log")
        start, stop = gesture[0][0], gesture[-1][0]
        rows = [f for f in frames if start-1000 <= f[0] <= stop+1900]
        if len(rows) < 8 or rows[0][0] > start or rows[-1][0] < stop+1200:
            sys.exit("Incomplete camera trace during movement or after release")
        moves = [(b[0], viewtrace.ang_deg(viewtrace.wrapdiff(a[5], b[5])))
                 for a, b in zip(rows, rows[1:]) if b[0] >= start]
        travel = sum(d for _, d in moves)
        back = sum(max(0, -sign*d) for _, d in moves)
        drift = sum(abs(d) for t, d in moves if t > stop+450)
        print(f"Gesture {i+1} covered {travel:.3f}°, reversed {back:.3f}°, drifted {drift:.3f}°")
        if sign*travel < 15 or back > 1 or drift > 1:
            sys.exit("Browser look was missing, reversed or drifted after release")
        total += travel
    if abs(total) > 2:
        sys.exit(f"Opposing gestures left {total:.3f}° of unwanted turn")
    print(f"PASS browser look, return error {abs(total):.3f}°")


def replay(console):
    lines = console.read_text(errors="replace").splitlines()
    if any(" => TIMED OUT" in s for s in lines if s.startswith("[wait] ")):
        sys.exit("A browser step timed out")
    if result(lines, "!!document.pointerLockElement") is not True:
        sys.exit("The page lost pointer lock")
    events = result(lines, "(async()=>{let series=")
    raw = result(lines, "Module.FS.readFile('/camera.txt'")
    if not isinstance(raw, str) or not any(s.startswith("F ") for s in raw.splitlines()):
        sys.exit("The game did not produce camera frames")
    with tempfile.TemporaryDirectory() as work:
        trace = Path(work) / "camera.txt"
        trace.write_text(raw)
        check(viewtrace.load(trace)[0], events)
        sys.stdout.flush()
        return subprocess.call([sys.executable, viewtrace.__file__, "--check-turn", str(trace), "browser"])


if __name__ == "__main__":
    if sys.argv[1:2] == ["--replay"]:
        if len(sys.argv) != 3:
            sys.exit("Usage: web_look.py --replay /path/to/out/console.txt")
        sys.exit(replay(Path(sys.argv[2])))
    sys.exit(replay(run(sys.argv[1:])))
