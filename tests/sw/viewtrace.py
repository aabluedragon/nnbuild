#!/usr/bin/env python3
"""Reads a view trace (NNB_VIEWTRACE, source/build/include/viewtrace.h) and
prints how the drawn view followed the keys.

Usage: viewtrace.py [-v] <trace file> [label] [key log]

The key log (NNB_KEYLOG, tests/menus/sdlkeys.c) gives the time each key was
pressed; without it a key counts from the first frame that sees it, which in
a game that reads the keys only once a tick is late.

For each stretch of frames in which one key is held (walk, back, strafe,
turn; the mouse shows as a turn with no key):

  latency   milliseconds from the key press (or the start of the mouse
            movement) to the first frame whose view has moved (or turned).  Frames are
            the unit the eye gets, so this includes waiting for a frame.
  jitter    how far the view strays from steady motion while the key is held:
            the distance moved (build units) or turned (degrees) at each
            frame against the straight line between where the view was 20 ms
            before and 20 ms after, root mean square.  Smooth motion gives
            close to 0; a view that stands still for a frame and then jumps
            gives about a third of the jump.
  cv        the same as a spread of the speed from frame to frame: standard
            deviation over the mean.
  stalls    frames that show the same view as the one before while moving,
            in percent.
  snaps     frames that jump: a step larger than 24 units (or 3 degrees) and
            at least three times the median step of the six frames each side,
            anywhere in the trace, counted only where the frames come evenly
            (a frame late or early moves the view as far as the time asked);
            "hitches" counts frames more than four times the usual time after
            the one before.
  other     with another player drawn (the "O" lines; PR_BUSY=1 in
            prediction.sh makes it move): in what share of the frames that
            show it moving it steps back against its way ("back") or stands
            still ("stall").  The game moves it, not the prediction: this is
            the game's own smoothing from tick to tick.
  weapon    from a walking key's press to the first frame in which the
            weapon in the hand starts to sway ("start"), and from its release
            to the last frame in which it still moves before it rests
            ("stop"), medians, in ms ("W" lines).
  fire/switch  around each press of fire or a weapon key (800 ms after
            it): the largest step of the drawn weapon from one frame to the
            next, leaving out steps from or to out of sight (more than 200
            pixels to a side or 120 up or down) (largest over all presses, and
            the median press); the largest change of that step from one frame
            to the next, where frames come evenly ("step change": a fast but
            smooth move changes it little, a jump by the jump); and the
            largest step of what the drawing adds to the game's place for it
            (the predicted sway and the hand-over between the two).
  corrections  (SW only) ticks at which the prediction turned out wrong and
            was made again from the game's state.

Prints one summary line; with -v also each stretch.
"""
import math, statistics, sys

FWD, BACK, SL, SR, TL, TR, JUMP, CROUCH = 1, 2, 4, 8, 16, 32, 64, 128
KINDS = {FWD: "walk", BACK: "walk", SL: "strafe", SR: "strafe", TL: "turn", TR: "turn",
         JUMP: "jump", CROUCH: "crouch"}


def ang_deg(a):  # 16.16 build angle (2048 a turn) to degrees
    return a / 65536.0 * 360.0 / 2048.0


def wrapdiff(a, b):  # b - a in build angle 16.16, shortest way
    d = (b - a) % (2048 << 16)
    if d > (1024 << 16):
        d -= 2048 << 16
    return d


def load_other(path):
    """the O lines: another player as drawn, as frames (t, 0, x, y, z, 0, 0, 0, 0)"""
    out = []
    with open(path) as f:
        for line in f:
            p = line.split()
            if len(p) >= 5 and p[0] == "O":
                try:
                    out.append((float(p[1]), 0, int(p[2]), int(p[3]), int(p[4]), 0, 0, 0, 0))
                except ValueError:
                    pass    # the last line, cut short
    return out


def other_motion(of):
    """How smoothly another player is drawn while it moves: the share of the
    frames that move it (in percent) in which it steps back against the way
    it has been going over the last 100 ms ("back"), and the share in which
    it stands still between two that move it ("stall").  An object drawn
    between its last two ticks steps back only when it turns round."""
    moving = back = stall = 0
    r = 0
    for q in range(2, len(of)):
        while of[q][0] - of[r][0] > 100:
            r += 1
        vx, vy = of[q - 1][2] - of[r][2], of[q - 1][3] - of[r][3]
        sx, sy = of[q][2] - of[q - 1][2], of[q][3] - of[q - 1][3]
        if math.hypot(vx, vy) < 32:     # not moving
            continue
        moving += 1
        if sx == 0 and sy == 0:
            stall += 1
        elif sx * vx + sy * vy < 0 and math.hypot(sx, sy) > 4:
            back += 1
    if moving < 100:
        return None
    return 100.0 * back / moving, 100.0 * stall / moving


def load(path):
    frames, corrections = [], 0
    with open(path) as f:
        for line in f:
            p = line.split()
            if not p:
                continue
            if p[0] == "F" and len(p) >= 10:
                try:
                    t = float(p[1])
                    k, x, y, z, a, h, tic, ptic = (int(v) for v in p[2:10])
                except ValueError:
                    continue    # the last line, cut short
                frames.append((t, k, x, y, z, a, h, tic, ptic))
            elif p[0] == "C":
                corrections += 1
    return frames, corrections


def load_keys(path):
    downs, mouse, ups = [], [], []
    try:
        with open(path) as f:
            for line in f:
                p = line.split()
                if len(p) >= 3 and p[0] == "K" and p[2] == "down":
                    downs.append(float(p[1]))
                elif len(p) >= 3 and p[0] == "K" and p[2] == "up":
                    ups.append(float(p[1]))
                elif len(p) >= 3 and p[0] == "M":
                    mouse.append((float(p[1]), p[2]))
    except OSError:
        pass
    return downs, mouse, ups


def load_weapon(path):
    """the W lines: (time, dx, dy, game's dx, game's dy, sprite)"""
    out = []
    with open(path) as f:
        for line in f:
            p = line.split()
            if len(p) >= 4 and p[0] == "W":
                try:
                    if len(p) >= 7:
                        out.append((float(p[1]), int(p[2]), int(p[3]), int(p[4]), int(p[5]), int(p[6])))
                    else:
                        out.append((float(p[1]), int(p[2]), int(p[3]), int(p[2]), int(p[3]), 0))
                except ValueError:
                    pass
    return out


def load_key_codes(path):
    """(time, scancode) of each key press in the key log"""
    out = []
    try:
        with open(path) as f:
            for line in f:
                p = line.split()
                if len(p) >= 4 and p[0] == "K" and p[2] == "down":
                    out.append((float(p[1]), int(p[3])))
    except (OSError, ValueError):
        pass
    return out


FIRE_KEYS = {228, 513}                  # RCtrl, the left mouse button (sdlkeys.c MOUSE1_SC)
WEAPON_KEYS = set(range(30, 40))        # 1 to 0


def weapon_jumps(weapon, codes):
    """For each press of fire or of a weapon key: the largest step of the
    drawn weapon from one frame to the next in the 800 ms after it (the same
    weapon sprite in both frames), and the largest step of the difference
    between where it is drawn and where the game has it (what the drawing
    adds: the predicted sway and the hand-over to the game's position).
    Returns (steps, drawing steps), one of each per press."""
    import bisect
    ts = [w[0] for w in weapon]
    steps, adds, jerks = [], [], []
    dts = sorted(ts[q] - ts[q - 1] for q in range(1, len(ts)))
    mdt = dts[len(dts) // 2] if dts else 0
    for t, code in codes:
        if code not in FIRE_KEYS and code not in WEAPON_KEYS:
            continue
        a = bisect.bisect_left(ts, t)
        b = bisect.bisect_right(ts, t + 800)
        m = d = 0
        for q in range(max(a, 1), b):
            u, v = weapon[q - 1], weapon[q]
            if u[5] != v[5]:
                continue
            # out of sight (a sword swung off the screen comes back to rest)
            if any(abs(w[1]) > 200 or abs(w[2]) > 120 for w in (u, v)):
                continue
            m = max(m, abs(v[1] - u[1]), abs(v[2] - u[2]))
            d = max(d, abs((v[1] - v[3]) - (u[1] - u[3])), abs((v[2] - v[4]) - (u[2] - u[4])))
        # the change of the step from one frame to the next, where three
        # frames come evenly: a move that goes on smoothly changes it little,
        # however fast; a jump changes it by the jump
        j = 0
        for q in range(max(a, 2), b):
            u, v, w = weapon[q - 2], weapon[q - 1], weapon[q]
            if not (u[5] == v[5] == w[5]):
                continue
            if any(abs(z[1]) > 200 or abs(z[2]) > 120 for z in (u, v, w)):
                continue
            if not all(0.5 * mdt <= dt <= 1.5 * mdt for dt in (v[0] - u[0], w[0] - v[0])):
                continue
            j = max(j, abs((w[1] - v[1]) - (v[1] - u[1])), abs((w[2] - v[2]) - (v[2] - u[2])))
        if b > a:
            steps.append(m)
            adds.append(d)
            jerks.append(j)
    return steps, adds, jerks


def load(path):
    frames, corrections = [], 0
    with open(path) as f:
        for line in f:
            p = line.split()
            if not p:
                continue
            if p[0] == "F" and len(p) >= 10:
                try:
                    t = float(p[1])
                    k, x, y, z, a, h, tic, ptic = (int(v) for v in p[2:10])
                except ValueError:
                    continue    # the last line, cut short
                frames.append((t, k, x, y, z, a, h, tic, ptic))
            elif p[0] == "C":
                corrections += 1
    return frames, corrections


def load_keys(path):
    downs, mouse, ups = [], [], []
    try:
        with open(path) as f:
            for line in f:
                p = line.split()
                if len(p) >= 3 and p[0] == "K" and p[2] == "down":
                    downs.append(float(p[1]))
                elif len(p) >= 3 and p[0] == "K" and p[2] == "up":
                    ups.append(float(p[1]))
                elif len(p) >= 3 and p[0] == "M":
                    mouse.append((float(p[1]), p[2]))
    except OSError:
        pass
    return downs, mouse, ups


def load_weapon(path):
    """the W lines: (time, dx, dy, game's dx, game's dy, sprite)"""
    out = []
    with open(path) as f:
        for line in f:
            p = line.split()
            if len(p) >= 4 and p[0] == "W":
                try:
                    if len(p) >= 7:
                        out.append((float(p[1]), int(p[2]), int(p[3]), int(p[4]), int(p[5]), int(p[6])))
                    else:
                        out.append((float(p[1]), int(p[2]), int(p[3]), int(p[2]), int(p[3]), 0))
                except ValueError:
                    pass
    return out


def weapon_response(weapon, frames, keys):
    """For each stretch of walking (W or S held) with the weapon at rest
    before it: milliseconds from the key press to the first frame whose
    weapon has moved ("start"), and from the key's release to the last frame
    in which the weapon still moves before it comes to rest ("stop")."""
    starts, stops = [], []
    if not weapon or not keys or not keys[0]:
        return starts, stops
    ts = [w[0] for w in weapon]
    import bisect
    i, n = 0, len(frames)
    while i < n:
        k = frames[i][1]
        j = i
        while j + 1 < n and frames[j + 1][1] == k:
            j += 1
        if k in (FWD, BACK) and i > 0:
            t0 = frames[i][0]
            near = [t for t in keys[0] if t0 - 300 <= t <= t0 + 1]
            tk = near[-1] if near else t0
            ups = [t for t in keys[2] if t >= tk]
            tu = ups[0] if ups else frames[j][0]
            a = bisect.bisect_right(ts, tk)
            if a > 0:
                rest = weapon[a - 1][1:]
                still = all(w[1:] == rest for w in weapon[bisect.bisect_left(ts, tk - 150):a])
                if still:
                    for w in weapon[a:]:
                        if w[0] > tu + 1000:
                            break
                        if w[1:] != rest:
                            starts.append(w[0] - tk)
                            break
            # stop: the last change before 300 ms without one, after release
            b = bisect.bisect_right(ts, tu)
            last = None
            for q in range(max(b, 1), len(weapon)):
                if weapon[q][0] > tu + 2000:
                    break
                if weapon[q][1:] != weapon[q - 1][1:]:
                    last = weapon[q][0]
                elif last is not None and weapon[q][0] - last > 300:
                    break
                elif last is None and weapon[q][0] - tu > 300:
                    last = tu
                    break
            if last is not None:
                stops.append(last - tu)
        i = j + 1
    return starts, stops


def linfit_resid(ts, vs):
    n = len(ts)
    mt, mv = sum(ts) / n, sum(vs) / n
    stt = sum((t - mt) ** 2 for t in ts)
    if stt == 0:
        return 0.0
    b = sum((t - mt) * (v - mv) for t, v in zip(ts, vs)) / stt
    return math.sqrt(sum((v - (mv + b * (t - mt))) ** 2 for t, v in zip(ts, vs)) / n)


def motion(fr, turn, cut=True):
    """jitter, cv, stalls of the frames <fr> while a key moves the view: from
    the first frame that moved to the last, leaving out the first 150 ms
    (the speed is still rising) and what comes after the view slows to half
    its speed (a wall); None when that leaves less than 100 ms."""
    def val(f):
        return f[5] if turn else None
    mv = [q for q in range(1, len(fr)) if (abs(wrapdiff(fr[q - 1][5], fr[q][5])) > 0 if turn
                                          else (fr[q - 1][2], fr[q - 1][3]) != (fr[q][2], fr[q][3]))]
    if len(mv) < 10:
        return None, None, None
    t0 = fr[mv[0]][0]
    st = [f for f in fr[mv[0]:mv[-1] + 1] if f[0] >= t0 + 150]
    # end where the view slows to less than half its best speed (a wall)
    def dist(a, b):
        return abs(ang_deg(wrapdiff(a[5], b[5]))) if turn else math.hypot(b[2] - a[2], b[3] - a[3])
    best, r = 0.0, 0
    for q in range(len(st) if cut else 0):
        while r < q and st[q][0] - st[r + 1][0] >= 25:
            r += 1
        if st[q][0] - st[r][0] < 25:
            continue
        sp = dist(st[r], st[q]) / (st[q][0] - st[r][0])
        best = max(best, sp)
        if sp < best / 2:
            st = st[:max(r, 1)]
            break
    if len(st) < 10 or st[-1][0] - st[0][0] < 100:
        return None, None, None
    ts = [f[0] for f in st]
    if turn:
        vs, acc = [0.0], 0
        for q in range(1, len(st)):
            acc += wrapdiff(st[q - 1][5], st[q][5])
            vs.append(ang_deg(acc))
    else:
        # the distance along the way the stretch goes, so that a step back
        # counts as one
        dx, dy = st[-1][2] - st[0][2], st[-1][3] - st[0][3]
        L = math.hypot(dx, dy)
        if L < 1:
            return None, None, None
        vs = [((f[2] - st[0][2]) * dx + (f[3] - st[0][3]) * dy) / L for f in st]
    # each frame against the straight line between the view 20 ms before and
    # 20 ms after it
    devs = []
    lo = hi = 0
    for q in range(len(st)):
        t = ts[q]
        if t - 20 < ts[0] or t + 20 > ts[-1]:
            continue
        while ts[lo + 1] <= t - 20:
            lo += 1
        while ts[hi] < t + 20:
            hi += 1
        def at(tt, r):
            if ts[r + 1] == ts[r]:
                return vs[r]
            return vs[r] + (vs[r + 1] - vs[r]) * (tt - ts[r]) / (ts[r + 1] - ts[r])
        a = at(t - 20, lo)
        b = at(t + 20, hi - 1)
        devs.append(vs[q] - (a + b) / 2)
    jit = math.sqrt(sum(d * d for d in devs) / len(devs)) if devs else None
    speeds = [(vs[q] - vs[q - 1]) / (ts[q] - ts[q - 1]) for q in range(1, len(vs)) if ts[q] > ts[q - 1]]
    m = statistics.mean(speeds) if speeds else 0
    cv = statistics.pstdev(speeds) / abs(m) if m else None
    stall = 100.0 * sum(1 for q in range(1, len(vs)) if vs[q] == vs[q - 1]) / (len(vs) - 1)
    return jit, cv, stall


def analyse(frames, verbose=False, label="", keys=None):
    res = {"walk": [], "strafe": [], "turn": [], "mouse": [], "jump": [], "crouch": []}
    # stretches of one key
    i, n = 0, len(frames)
    segs = []
    while i < n:
        k = frames[i][1]
        j = i
        while j + 1 < n and frames[j + 1][1] == k:
            j += 1
        segs.append((i, j, k))
        i = j + 1
    # mouse turns: frames with no key in which the angle moves; found as
    # stretches of no key where the angle keeps changing (handled below)
    for (i, j, k) in segs:
        if k not in KINDS or i == 0:
            continue
        kind = KINDS[k]
        t0 = frames[i][0]
        tk = t0
        if keys and keys[0]:
            near = [t for t in keys[0] if t0 - 300 <= t <= t0 + 1]
            if near:
                tk = near[-1]
        base = frames[i - 1]
        # the view must have been still for the 150 ms before
        still = True
        q = i - 1
        while q > 0 and frames[q][0] > t0 - 150:
            a, b = frames[q - 1], frames[q]
            if (a[2], a[3]) != (b[2], b[3]) or abs(wrapdiff(a[5], b[5])) > 0 or abs(a[4] - b[4]) > 64:
                still = False
                break
            q -= 1
        lat = None
        if still:
            for q in range(i, j + 1):
                f = frames[q]
                if kind == "turn":
                    moved = abs(wrapdiff(base[5], f[5])) > (1 << 16) // 2
                elif kind in ("jump", "crouch"):
                    moved = abs(f[4] - base[4]) > 256
                else:
                    moved = math.hypot(f[2] - base[2], f[3] - base[3]) > 4
                if moved:
                    lat = f[0] - tk
                    break
        jit = cv = stall = None
        if kind in ("walk", "strafe", "turn"):
            jit, cv, stall = motion(frames[i:j + 1], kind == "turn")
        res[kind].append((lat, jit, cv, stall))
        if verbose:
            print(f"  {label} {kind:6s} t={t0/1000:8.2f}s frames={j-i+1:4d} latency={lat} jitter={jit} cv={cv} stalls={stall}")
    # mouse, from the key log: from each start to its stop
    starts = [t for (t, w) in (keys[1] if keys else []) if w == "start"]
    stops = [t for (t, w) in (keys[1] if keys else []) if w == "stop"]
    for ts0, ts1 in zip(starts, stops):
        fr = [f for f in frames if ts0 - 200 <= f[0] <= ts1 + 300]
        before = [f for f in fr if f[0] <= ts0]
        after = [f for f in fr if f[0] > ts0]
        if not before or len(after) < 20:
            continue
        base = before[-1]
        lat = None
        for f in after:
            if abs(wrapdiff(base[5], f[5])) > (1 << 16) // 2:
                lat = f[0] - ts0
                break
        jit, cv, stall = motion([base] + [f for f in after if f[0] <= ts1 + 100], True)
        res["mouse"].append((lat, jit, cv, stall))
        if verbose:
            print(f"  {label} mouse  t={ts0/1000:8.2f}s latency={lat} jitter={jit} cv={cv} stalls={stall}")
    # mouse: stretches with no key in which the angle turns for a while
    for (i, j, k) in ([] if starts else segs):
        if k != 0 or j - i < 20 or i == 0:
            continue
        fr = frames[i:j + 1]
        mov = [q for q in range(1, len(fr)) if abs(wrapdiff(fr[q - 1][5], fr[q][5])) > (1 << 16) // 4]
        if len(mov) < 20 or fr[mov[-1]][0] - fr[mov[0]][0] < 500:
            continue
        jit, cv, stall = motion(fr[mov[0]:mov[-1] + 1], True)
        res["mouse"].append((None, jit, cv, stall))
        if verbose:
            print(f"  {label} mouse  t={fr[mov[0]][0]/1000:8.2f}s frames={len(mov):4d} jitter={jit} cv={cv} stalls={stall}")
    # snaps anywhere
    snaps = 0
    steps = []
    for q in range(1, n):
        a, b = frames[q - 1], frames[q]
        steps.append((math.hypot(b[2] - a[2], b[3] - a[3]), abs(ang_deg(wrapdiff(a[5], b[5])))))
    dts = [frames[q][0] - frames[q - 1][0] for q in range(1, n)]
    mdt = statistics.median(dts) if dts else 0
    hitches = sum(1 for d in dts if d > 4 * mdt and d > 20)
    # only where the frames come evenly: a frame late or early (the computer
    # was busy) moves the view as far as the time asked, which is no snap
    for q in range(len(steps)):
        lo, hi = max(0, q - 6), min(len(steps), q + 7)
        if any(not (0.5 * mdt <= dts[r] <= 1.5 * mdt) for r in range(max(0, q - 1), min(len(steps), q + 2))):
            continue
        around = [steps[r] for r in range(lo, hi) if r != q]
        if not around:
            continue
        mp = statistics.median(s[0] for s in around)
        ma = statistics.median(s[1] for s in around)
        if (steps[q][0] > 24 and steps[q][0] > 3 * mp) or (steps[q][1] > 3 and steps[q][1] > 3 * ma):
            snaps += 1
    dur = (frames[-1][0] - frames[0][0]) / 1000.0 if n > 1 else 0
    fps = (n - 1) / dur if dur else 0
    return res, snaps, fps, hitches


def med(xs):
    xs = [x for x in xs if x is not None]
    return statistics.median(xs) if xs else float("nan")


def main():
    args = [a for a in sys.argv[1:] if a != "-v"]
    verbose = "-v" in sys.argv
    path = args[0]
    label = args[1] if len(args) > 1 else path
    frames, corr = load(path)
    keys = load_keys(args[2]) if len(args) > 2 else None
    if len(frames) < 50:
        print(f"{label}: only {len(frames)} frames")
        return 1
    res, snaps, fps, hitches = analyse(frames, verbose, label, keys)
    out = [f"{label}: fps {fps:5.0f}"]
    for kind in ("walk", "strafe", "turn", "mouse", "jump", "crouch"):
        r = res[kind]
        if not r:
            continue
        if kind in ("jump", "crouch"):
            out.append(f"{kind} lat {med(x[0] for x in r):5.1f}ms")
            continue
        unit = "deg" if kind in ("turn", "mouse") else "u"
        lat = med(x[0] for x in r)
        out.append(f"{kind} lat {lat:5.1f}ms jit {med(x[1] for x in r):5.2f}{unit} cv {med(x[2] for x in r):4.2f} stall {med(x[3] for x in r):4.1f}%")
    wl = load_weapon(path)
    ws, wt = weapon_response(wl, frames, keys)
    if ws or wt:
        out.append(f"weapon start {med(ws):5.1f}ms stop {med(wt):5.1f}ms")
    wj, wa, wk = weapon_jumps(wl, load_key_codes(args[2]) if len(args) > 2 else [])
    if wj:
        out.append(f"fire/switch step max {max(wj)}px med {med(wj):.0f}px, step change max {max(wk)}px med {med(wk):.0f}px, drawing's part max {max(wa)}px")
    om = other_motion(load_other(path))
    if om:
        out.append(f"other back {om[0]:4.1f}% stall {om[1]:4.1f}%")
    out.append(f"snaps {snaps} corrections {corr} hitches {hitches}")
    print(" | ".join(out))
    return 0


if __name__ == "__main__":
    sys.exit(main())
