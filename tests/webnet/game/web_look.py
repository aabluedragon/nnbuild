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


def circle_steps(strafe_only=False, batched=False):
    # Keep the pace in display time even when browser callbacks run late.
    # A slow strafe has more pictures than mouse counts, even at 60 Hz.
    motion = """document.pointerLockElement.dispatchEvent(
        new MouseEvent('mousemove', {bubbles:true, movementX:dx}))""" if strafe_only or batched else "Module._nnb_web_look(dx,0)"
    rate = 28 if strafe_only else 1350 if batched else 120
    for sign, side in ((-1, "d"), (1, "a")):
        sweep = """(async()=>{const sign=SIGN, rate=RATE, frames=[];
            let count=0;
            while(count<4*rate){
                const ms=await new Promise(r=>requestAnimationFrame(r));
                frames.push(ms);
                const elapsed=ms-frames[0];
                const next=Math.min(4*rate,Math.round(SAMPLE*rate/1000));
                const dx=sign*(next-count);
                if(dx) MOTION;
                count=next;
            }
            return {frames,rate}})()"""
        # A 125 Hz mouse gives us only the counts up to its last 8 ms report.
        sample = "(Math.floor(elapsed/8)*8)" if batched else "elapsed"
        sweep = sweep.replace("SIGN", str(sign)).replace("RATE", str(rate)).replace("MOTION", motion).replace("SAMPLE", sample)
        if not strafe_only:
            yield "down:w"
        yield from ("down:" + side, "s0.35", "eval:" + " ".join(sweep.split()), "up:" + side)
        if not strafe_only:
            yield "up:w"
        yield "s1"


def run(steps):
    if steps and steps[0] in ("--circle", "--strafe", "--sweep"):
        steps = [*steps[1:], *circle_steps(strafe_only=steps[0] == "--strafe", batched=steps[0] == "--sweep")]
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
    # Late join can announce the match before the game has drawn a
    # picture and started capturing the mouse. Wait for a camera sample
    # so the first click reaches the game, including on slow refreshes.
    ready = "(()=>{try{return Module.FS.stat('/camera.txt').size>0}catch{return false}})()"
    # steady_turn() skips the initial 450 ms. Counting that ramp toward
    # the 45 pictures can end the test before it has 20 sustained samples.
    held = f"""(()=>{{
        const rows = [...{read}.matchAll(/^F ([^ ]+) (16|32) /gm)];
        return rows.length > 45 && +rows[rows.length-46][1] - +rows[0][1] >= 450;
    }})()"""
    held = " ".join(held.split())
    subprocess.run([
        "bash", str(HERE / "web_run.sh"), "look", "wait:match", f"wait:{ready}:20", "click:#canvas",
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


def check_circles(lines, samples):
    events = []
    rates = set()
    for sign in (-1, 1):
        sweep = result(lines, "(async()=>{const sign=" + str(sign) + ",")
        # Older --circle recordings returned just the frame timestamps.
        refreshes = sweep if isinstance(sweep, list) else sweep["frames"]
        rates.add(120 if isinstance(sweep, list) else sweep["rate"])
        start, stop = refreshes[0], refreshes[-1]
        events.extend(((start, "start"), (stop, "stop")))
        # A camera can move at perfectly constant speed on the polling
        # clock and still stutter on screen. Check the timestamps as well.
        times = [s[0] for s in samples if start <= s[0] <= stop]
        aligned = sum(any(abs(t - ms) < .002 for ms in refreshes) for t in times)
        if not times or aligned < .9 * len(times):
            sys.exit(f"Only {aligned}/{len(times)} camera samples followed display refreshes")
    report = []
    if rates not in ({28}, {120}, {1350}):
        sys.exit(f"Unexpected or mismatched turn rates {rates}")
    ok = viewtrace.check_circles(samples, ([], events, []), report,
                                 strafe_only=rates == {28}, sweep=rates == {1350})
    print(", ".join(report))
    if not ok:
        sys.exit("Uneven movement or aim while strafing")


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
        samples = []
        frames = viewtrace.load(trace, samples)[0]
        if any(s.startswith("[eval] (async()=>{const sign=") for s in lines):
            check_circles(lines, samples)
        check(frames, events)
        sys.stdout.flush()
        return subprocess.call([sys.executable, viewtrace.__file__, "--check-turn", str(trace), "browser"])


if __name__ == "__main__":
    if sys.argv[1:2] == ["--replay"]:
        if len(sys.argv) != 3:
            sys.exit("Usage: web_look.py --replay /path/to/out/console.txt")
        sys.exit(replay(Path(sys.argv[2])))
    sys.exit(replay(run(sys.argv[1:])))
