#!/usr/bin/env python3
"""Reads a view trace (NNB_VIEWTRACE, source/build/include/viewtrace.h) and
prints how the drawn view followed the keys.

Usage: viewtrace.py [-v] [--steady-turn | --check-turn] [--check-menu] [--check-rest] [--check-mouse | --check-circle | --check-strafe] <trace file> [label] [key log]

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
  corrections  camera correction events reported by the movement predictor.

Prints one summary line; with -v also each stretch.
"""
import bisect, math, statistics, sys
from pathlib import Path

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
        if r >= q - 1:
            # A gap over 100 ms leaves no earlier velocity. Comparing a
            # step to its own negative classified every such gap as a turn.
            continue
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


def load(path, samples=None, contacts=None):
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
            elif p[0] == "T" and samples is not None and len(p) == 3 and len(frames) == len(samples) + 1:
                try:
                    if float(p[1]) == frames[-1][0]:
                        samples.append((float(p[2]),) + frames[-1][1:])
                except ValueError:
                    continue
            elif p[0] == "O" and contacts is not None and frames and len(p) == 5 and line.endswith("\n"):
                # Blood writes the second player's displayed position just
                # after the local camera. The two clocks can be preempted
                # between records, so pair them in order.
                contacts.append((frames[-1], int(p[2]), int(p[3])))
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


def analyse(frames, verbose=False, label="", keys=None, snap_counts=None):
    res = {"walk": [], "strafe": [], "turn": [], "mouse": [], "jump": [], "crouch": []}
    # A deliberate mouse turn can be several degrees in one presentation
    # interval at the game's input-tick rate. It is measured for smoothness
    # above; don't also report those intentional steps as prediction snaps.
    mouse_ranges = []
    mouse_start = None
    for t, action in (keys[1] if keys else []):
        if action == "start":
            mouse_start = t
        elif action == "stop" and mouse_start is not None:
            mouse_ranges.append((mouse_start, t))
            mouse_start = None
    if mouse_start is not None and frames:
        mouse_ranges.append((mouse_start, frames[-1][0]))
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
        if any(frames[q][0] < stop and frames[q + 1][0] > start for start, stop in mouse_ranges):
            continue
        around = [steps[r] for r in range(lo, hi) if r != q]
        if not around:
            continue
        mp = statistics.median(s[0] for s in around)
        ma = statistics.median(s[1] for s in around)
        moved = steps[q][0] > 24 and steps[q][0] > 3 * mp
        turned = steps[q][1] > 3 and steps[q][1] > 3 * ma
        if moved or turned:
            snaps += 1
            if snap_counts is not None:
                snap_counts["position"] += moved
                snap_counts["angle"] += turned
    dur = (frames[-1][0] - frames[0][0]) / 1000.0 if n > 1 else 0
    fps = (n - 1) / dur if dur else 0
    return res, snaps, fps, hitches


def med(xs):
    xs = [x for x in xs if x is not None]
    return statistics.median(xs) if xs else float("nan")


def repeated_walk(frames):
    """Find a held camera position between two steps in the same direction.

    The ordinary jitter measurement ends at the first slowdown, so a series
    of stalls can disappear into the wall cutoff. Check the whole gesture.
    Require enough speed on both sides for more than rounding error.
    """
    repeated = moving = 0
    for a, b, c, d in zip(frames, frames[1:], frames[2:], frames[3:]):
        if a[1] not in (FWD, BACK, SL, SR) or not a[1] == b[1] == c[1] == d[1]:
            continue
        before, elapsed, after = b[0] - a[0], c[0] - b[0], d[0] - c[0]
        if min(before, elapsed, after) <= 0 or max(before, elapsed, after) > 150:
            continue
        dx, dy = b[2] - a[2], b[3] - a[3]
        ex, ey = d[2] - c[2], d[3] - c[3]
        u, v = math.hypot(dx, dy), math.hypot(ex, ey)
        speed = min(u / before, v / after)
        if speed <= .75 or speed * elapsed < 3 or dx * ex + dy * ey <= .8 * u * v:
            continue
        moving += 1
        if b[2:4] == c[2:4]:
            repeated += 1
    return repeated, moving


def contact_jumps(contacts, frames, samples, radius=192):
    """Catch the eye skipping across a moving player between two valid pictures."""
    clock = {id(frame): sample[0] for frame, sample in zip(frames, samples)}
    crossings = abrupt = 0
    for (a, ax, ay), (b, bx, by) in zip(contacts, contacts[1:]):
        p = a[2] - ax, a[3] - ay
        q = b[2] - bx, b[3] - by
        if max(map(abs, p + q)) > 768:
            continue
        dt = clock[id(b)] - clock[id(a)] if id(a) in clock and id(b) in clock else b[0] - a[0]
        if not 1 <= dt <= 120:
            continue
        bound = max(128, 16 * dt) if radius == 192 else max(64, 12 * dt)
        if math.hypot(b[2] - a[2], b[3] - a[3]) > bound:
            abrupt += 1
        # A long frame can legitimately span a corner. On a short
        # frame, check a step longer than a diameter against both
        # slabs of the player's square in relative coordinates.
        if dt > 32 or math.hypot(q[0] - p[0], q[1] - p[1]) <= 2 * radius:
            continue
        lo, hi = 0.0, 1.0
        for start, end in zip(p, q):
            if start == end:
                if abs(start) >= radius:
                    hi = 0.0
                continue
            t0, t1 = sorted(((-radius - start) / (end - start), (radius - start) / (end - start)))
            lo, hi = max(lo, t0), min(hi, t1)
        if lo < hi:
            crossings += 1
    return crossings, abrupt


def walking_turns(path, presses):
    """Track world-space movement as the two sustained turns progress."""
    vectors = {}
    with open(path) as trace:
        for line in trace:
            p = line.split()
            if len(p) == 5 and p[0] == "V":
                # Blood can replay the same row on every state replacement.
                vectors.setdefault(int(p[2]), (float(p[1]), int(p[3]), int(p[4])))
    gestures = []
    for start, key in presses:
        if key != 26:  # W
            continue
        # Leave time for movement to accelerate, particularly in PowerSlave.
        directions = [(tick, math.atan2(y, x)) for tick, (t, x, y) in vectors.items()
                      if start + 850 <= t < start + 5900 and (x or y)]
        steps = [math.degrees(math.atan2(math.sin(b - a), math.cos(b - a)))
                 for (i, a), (j, b) in zip(directions, directions[1:]) if j == i + 1]
        if steps:
            step = statistics.median(steps)
            # A 0.1-degree turn between two 12-degree steps is also a
            # stall. This caught a continuous Blood turn that had no
            # identical vectors but was nearly still every third tick.
            uneven = sum(s * step <= 0 or abs(s) < .2 * abs(step) or abs(s) > 2 * abs(step)
                         for s in steps)
            gestures.append((step, sum(abs(s) < .01 for s in steps), len(steps),
                             max(abs(s - step) for s in steps), uneven))
    return gestures


def steady_turn(frames):
    """Measure sustained key turns within ticks and across authoritative replacements."""
    groups = {}
    deltas = {TL: [], TR: []}
    frame_rates = []
    started = frames[0][0]
    for a, b in zip(frames, frames[1:]):
        dt = b[0] - a[0]
        if a[1] != b[1] or b[1] not in (TL, TR):
            started = b[0]
            continue
        if b[0] - started < 450 or not 0 < dt <= 150:
            continue
        delta = ang_deg(wrapdiff(a[5], b[5]))
        # A reversal is visible across a long frame even when enough short
        # intervals exist to measure the steady rate inside individual ticks.
        deltas[b[1]].append(delta)
        frame_rates.append(1000 * abs(delta) / dt)
        if dt > 50 or a[8] != b[8]:
            continue
        key = (started, b[8])
        duration, angle = groups.get(key, (0, 0))
        groups[key] = (duration + dt, angle + abs(delta))
    rates = sorted(1000 * angle / duration for duration, angle in groups.values() if duration >= 10)
    unit = "ticks"
    # Software-backed WebGL can draw fewer pictures than simulation ticks.
    # In that case the observable interval is between two presented frames.
    if len(rates) < 20 and len(frame_rates) >= 20:
        rates = sorted(frame_rates)
        unit = "frame intervals"
    reverse = 0
    for changes in deltas.values():
        moving = [d for d in changes if d]
        if moving:
            direction = 1 if statistics.median(moving) > 0 else -1
            reverse += sum(d * direction < -2.5 for d in changes)
    return rates, reverse, unit


def menu_turns(frames, codes):
    """Measure actual view motion after Pause and again on leaving the menu."""
    # SDL scancodes for Pause, Left, Escape twice and Right.
    if [code for _, code in codes[:5]] != [72, 80, 41, 41, 79] or codes[3][0] - codes[2][0] < 5800:
        return []
    elapsed = []
    for (start, _), direction in ((codes[1], TL), (codes[4], TR)):
        held = [f for f in frames if start <= f[0] < start + 2800 and f[1] & direction]
        if not held or held[-1][0] - held[0][0] < 2000:
            return []
        delta = [abs(ang_deg(wrapdiff(a[5], b[5]))) for a, b in zip(held, held[1:])]
        if sum(delta) < 45:
            return []
        elapsed.append(next(b[0] - start for b, step in zip(held[1:], delta) if step > 0))
    return elapsed


def spawn_reversal(frames):
    """With no controls pressed, the scripted look should only turn toward center."""
    left = right = 0.0
    for a, b in zip(frames, frames[1:]):
        if b[0] - frames[0][0] >= 450 or a[1] or b[1]:
            break
        step = ang_deg(wrapdiff(a[5], b[5]))
        left += max(0, -step)
        right += max(0, step)
    return min(left, right)


def check_circles(frames, keys, out, strafe_only=False, sweep=False):
    """Measure the displayed camera, including both sides of tick boundaries."""
    events = keys[1] if keys else []
    if [what for _, what in events] != ["start", "stop", "start", "stop"]:
        return False
    valid = True
    kind = "strafe" if strafe_only else "circle"
    for i, side in enumerate((SR, SL)):
        start, stop = events[2*i][0], events[2*i+1][0]
        run = [f for f in frames if start + 600 < f[0] < stop - 175]
        held = side if strafe_only else FWD | side
        if len(run) < 60 or any((f[1] & (FWD | BACK | SL | SR)) != held for f in run):
            return False
        # Compare each frame to the position and heading interpolated
        # between its neighbours, accounting for the actual frame times.
        interval = med([b[0] - a[0] for a, b in zip(run, run[1:])])
        if interval <= 0 or run[-1][0] <= run[0][0]:
            return False
        angle = sum(ang_deg(wrapdiff(a[5], b[5])) for a, b in zip(run, run[1:]))
        # A fast, steady sweep in SW at 60 fps travels about 151 units
        # per picture and turns 3.4 degrees. Even a perfect circle puts
        # the middle point 4.5 units off the chord. Use the mean turn
        # over the entire run so irregular individual steps still show up.
        omega = math.radians(angle) / (run[-1][0] - run[0][0]) if sweep else 0
        xy, turns = [], []
        for a, b, c in zip(run, run[1:], run[2:]):
            dt, next_dt = b[0] - a[0], c[0] - b[0]
            if not (.6 * interval <= min(dt, next_dt) and max(dt, next_dt) <= 1.6 * interval):
                continue
            k = dt / (dt + next_dt)
            dx, dy = c[2] - a[2], c[3] - a[3]
            bend = .5 * omega * k * next_dt
            xy.append(math.hypot(b[2] - a[2] - k * dx - bend * dy,
                                 b[3] - a[3] - k * dy + bend * dx))
            turns.append(abs(ang_deg(wrapdiff(a[5], b[5]) - k * wrapdiff(a[5], c[5]))))
        if len(turns) < len(run) / 2:
            return False
        distance = sum(math.hypot(b[2] - a[2], b[3] - a[3]) for a, b in zip(run, run[1:]))
        p90 = int(.90 * len(turns))
        yaw, motion = sorted(turns)[p90], sorted(xy)[p90]
        out.append(f"{kind} {'right' if side == SR else 'left'} {angle:.1f}deg, p90 {yaw:.3f}deg/{motion:.1f}u"
                   + (" from arc" if sweep else ""))
        direction = -1 if side == SR else 1
        if strafe_only:
            # At a high refresh rate even the 90th percentile angular
            # error can be zero if the view is frozen between reports.
            # Measure signed progress on every regular display interval.
            speeds = [direction * ang_deg(wrapdiff(a[5], b[5])) / (b[0] - a[0])
                      for a, b in zip(run, run[1:]) if .6 * interval <= b[0] - a[0] <= 1.6 * interval]
            avg = abs(angle) / (run[-1][0] - run[0][0])
            if not avg or not speeds:
                return False
            stopped = sum(v <= 0 for v in speeds)
            rate_error = sorted(abs(v / avg - 1) for v in speeds)[int(.90 * len(speeds))]
            out.append(f"aim held or reversed {stopped}/{len(speeds)}, p90 speed error {rate_error:.1%}")
            valid &= stopped <= .02 * len(speeds) and rate_error < .35
        # The default 250 Hz mouse and 120 FPS cap used to give 0.11
        # degrees on Duke. Slower frames cover longer angular steps.
        valid &= (angle * direction > (2 if strafe_only else 20) and distance > 6000 and
                  yaw < max(.045, .07 * abs(angle) / len(run)) and motion < (2 if sweep else 5))
    error = mouse_return(frames, keys)
    out.append(f"{kind} return {error:.2f}deg")
    return valid and error < 1


def mouse_turns(frames, keys):
    """Include the first frame after a late packet or a graphics stall."""
    events = keys[1] if keys else []
    starts = [t for t, action in events if action == "start"]
    stops = [t for t, action in events if action == "stop"]
    turns = []
    for start, stop in zip(starts, stops):
        samples = [f for f in frames if start + 200 <= f[0] <= stop]
        if len(samples) < 10 or samples[-1][0] - samples[0][0] < 500:
            continue
        deltas = [ang_deg(wrapdiff(a[5], b[5])) for a, b in zip(samples, samples[1:])]
        total = sum(deltas)
        direction = 1 if total >= 0 else -1
        turns.append((total, max(0, -min(d * direction for d in deltas))))
    return turns


def released_turns(frames, keys):
    """Total angular travel after each keyboard or mouse turn ends."""
    if not keys:
        return []
    _, mouse, ups = keys
    drift = []
    for stop in ups + [t for t, action in mouse if action == "stop"]:
        # Leave time for the last partial tick. Measure absolute travel so
        # oscillations cannot cancel, ending before the next control press.
        idle = [f for f in frames if stop + 250 <= f[0] < stop + 1900 and not f[1]]
        if len(idle) >= 3 and idle[-1][0] - idle[0][0] > 1200:
            drift.append(sum(abs(ang_deg(wrapdiff(a[5], b[5]))) for a, b in zip(idle, idle[1:])))
    return drift


def mouse_return(frames, keys):
    """Equal, opposite sweeps should cancel even across multiple full turns."""
    events = keys[1] if keys else []
    if [what for _, what in events] != ["start", "stop", "start", "stop"]:
        return math.inf
    start, stop = events[0][0], events[-1][0]
    samples = [f for f in frames if start - 250 <= f[0] <= stop + 1900]
    if not samples or samples[0][0] > start or samples[-1][0] < stop + 1500:
        return math.inf
    return abs(sum(ang_deg(wrapdiff(a[5], b[5])) for a, b in zip(samples, samples[1:])))


def mouse_queue_delay(frames, keys, path):
    """Age of the oldest queued count absent from each picture of a sweep.

    An OS scheduling gap can delay both the SDL events and the game. Compare
    with events actually pushed by the test thread, not an ideal 250 Hz mouse.
    Calibrate each unidirectional sweep with its own settled sensitivity.
    This measures input waiting inside the game, not display latency.
    """
    events = []
    with open(path) as f:
        for line in f:
            p = line.split()
            if len(p) == 4 and p[0] == "D":
                events.append((float(p[1]), abs(int(p[3]))))
    if not events:
        return []

    lags = []
    for (start, action), (stop, end) in zip(keys[1], keys[1][1:]):
        if action != "start" or end != "stop":
            continue
        times, counts = [], []
        total = 0
        for t, dx in events:
            if start <= t <= stop:
                total += dx
                times.append(t)
                counts.append(total)
        samples = [f for f in frames if start - 250 <= f[0] <= stop + 250]
        if not total or len(samples) < 3 or samples[0][0] > start:
            continue
        steps = [ang_deg(wrapdiff(a[5], b[5])) for a, b in zip(samples, samples[1:])]
        gain = sum(steps) / total
        if not gain:
            continue
        displayed = 0
        for f, step in zip(samples[1:], steps):
            displayed += step / gain
            if start <= f[0] <= stop:
                # Integer sensitivity and angular quantization can differ
                # by a couple of counts between polls.
                idx = bisect.bisect_right(counts, displayed + 2)
                lags.append(max(0., f[0] - times[idx]) if idx < len(times) else 0.)
    return sorted(lags)


def check_chase(path, frames, keys, out):
    """Run in a circle, switch to third person and return to first person."""
    presses = [t for t, key in load_key_codes(keys) if key == 64]  # F7
    if len(presses) != 2:
        return False
    start, stop = presses
    previous = None
    offsets, distance = [], []
    ring_frames = set()
    bad_rings = 0
    repeated = moving = missing = 0
    t = None
    with open(path) as trace:
        for line in trace:
            p = line.split()
            if not p:
                continue
            if p[0] == "F" and len(p) >= 10:
                t, x, y = float(p[1]), int(p[3]), int(p[4])
                yaw = int(p[6]) * math.pi / (1024 * 65536)
            if p[0] == "RING" and len(p) == 10 and t is not None:
                ax, ay, bx, by, _, sector, feet_sector, _, _ = map(int, p[1:])
                bad_rings += t in ring_frames or (ax, ay, sector) != (bx, by, feet_sector)
                ring_frames.add(t)
            if p[0] != "H" or len(p) != 5 or t is None or not start + 600 < t < stop - 300:
                continue
            ax, ay, bx, by = map(int, p[1:])
            missing += (ax, ay) != (bx, by)
            dx, dy = ax - x, ay - y
            offsets.append(abs(dy * math.cos(yaw) - dx * math.sin(yaw)))
            distance.append(math.hypot(dx, dy))
            if previous and 0 < t - previous[0] < 30:
                moving += 1
                repeated += (x, y) == previous[1:]
            previous = t, x, y
    if moving < 150 or not frames or frames[-1][0] < stop + 500:
        return False
    out.append(f"chase camera {repeated}/{moving} repeats, {missing} misplaced bodies, "
               f"peak lateral error {max(offsets):.1f}")
    out.append(f"{len(ring_frames)} floor markers, {bad_rings} misplaced or duplicated")
    return (len(ring_frames) >= moving and not bad_rings and repeated <= .02 * moving and missing == 0 and max(offsets) < 6
            and statistics.median(distance) > 400 and max(distance) < 1030)


def check_swing(frames, out):
    # The opening door pushes the player west and north, against the
    # strafe key. Test the whole sweep and the hand-off after it stops.
    # Allow a full movement tick on a late frame, but never a jump from
    # one side of the door to the other in a single short frame.
    ys = [f[3] for f in frames]
    steps = [(math.hypot(b[2] - a[2], b[3] - a[3]), b[0] - a[0])
             for a, b in zip(frames, frames[1:])]
    excess = max(distance - max(100, 6 * elapsed + 40) for distance, elapsed in steps)
    out.append(f"door y {min(ys)}..{max(ys)}, largest step {max(steps)[0]:.1f} units")
    # RR can slide past the free edge once the swing is complete.
    # Only the direction of the initial push is fixed.
    pushed = next((i for i, y in enumerate(ys) if y < -400), None)
    return pushed is not None and max(ys[:pushed+1]) < -110 and frames[-1][2] < -2500 and excess <= 0


def check_boarding(path, out):
    # The train can move hundreds of units in a tick. Measure against
    # the path between the same two simulation samples, independent of
    # the renderer's choice of interpolation fraction.
    frames, positions, ridden = [], {}, set()
    with open(path) as trace:
        for line in trace:
            p = line.split()
            if not line.endswith("\n") or not p:
                continue
            if p[0] == "F" and len(p) == 10:
                frames.append((int(p[8]), int(p[9]), complex(int(p[3]), int(p[4]))))
            if p[0] == "B" and len(p) == 5:
                tick, x, y, riding = map(int, p[1:])
                positions[tick] = complex(x, y)
                if riding:
                    ridden.add(tick)
    errors = [[], [], []]
    for played, predicted, pos in frames:
        if played not in ridden and predicted not in ridden:
            continue
        if predicted - 1 not in positions or predicted not in positions:
            continue
        start = positions[predicted - 1]
        step = positions[predicted] - start
        fraction = min(1., max(0., ((pos - start) / step).real)) if step else 0.
        phase = 0 if played not in ridden else 1 if predicted in ridden else 2
        errors[phase].append(abs(pos - start - fraction * step))
    if any(len(part) < 3 for part in errors):
        out.append("missing boarding, riding or dismount samples")
        return False
    peaks = [max(part) for part in errors]
    out.append("boarding/ride/dismount error " + "/".join(f"{e:.1f}" for e in peaks) + " units")
    return max(peaks) <= 16


def check_pickup(path, out):
    # The fixture has one shotgun 6000 units down each lane. Check the
    # actual HUD quote against the last rendered frame, not the sim tick.
    x = None
    notices = []
    with open(path) as trace:
        for line in trace:
            p = line.split()
            if len(p) == 10 and p[0] == "F":
                x = int(p[3])
            if len(p) == 4 and p[:2] == ["Q", "57"] and x is not None:
                notices.append(x)
    if not notices:
        out.append("no shotgun notice")
        return False
    out.append(f"first shotgun notice at x={notices[0]} (pickup at 6000)")
    return abs(notices[0] - 6000) <= 844


def check_lift(path, out):
    # The generated trip is 96 units each way. Measure eye height against
    # the drawn floor, including the endpoints. Blood has a sprung camera.
    samples = []
    with open(path) as trace:
        for line in trace:
            if not line.endswith("\n"):
                break
            p = line.split()
            if len(p) == 5 and p[0] == "L" and int(p[2]) == 0:
                samples.append((float(p[1]), int(p[3]), int(p[3]) - int(p[4])))
    # Leave out the introductory stand-up and turn.
    samples = [s for s in samples if s[0] - samples[0][0] >= 800]
    if len(samples) < 60:
        out.append("too few samples of the elevator (SW requires the full game)")
        return False
    up = down = 0
    for a, b in zip(samples, samples[1:]):
        up += max(0, a[1] - b[1])
        down += max(0, b[1] - a[1])
    center = statistics.median(s[2] for s in samples)
    errors = sorted(abs(z - center) for _, floor, z in samples)
    p95 = errors[int(.95 * len(errors))]
    out.append(f"elevator up {up / 256:.0f} down {down / 256:.0f}, eye height {center / 256:.2f} "
               f"p95 error {p95 / 256:.2f} peak {max(errors) / 256:.2f}")
    return min(up, down) >= 90 * 256 and p95 <= 2 * 256 and max(errors) < 5 * 256


def check_marker(path, out):
    # Match the rendered sprite to the car wall from that picture, not
    # to the next tick or to the time spent drawing the rest of the scene.
    times, walls, sample = [], [], None
    with open(path) as trace:
        for line in trace:
            p = line.split()
            if len(p) == 3 and p[0] == "T":
                sample = float(p[2])
            if sample is not None and len(p) == 6 and p[:2] == ["E", "0"]:
                x, y, x1, y1 = map(int, p[2:])
                times.append(sample)
                walls.append((complex(x, y), complex(x1 - x, y1 - y)))
    release, picture, samples = None, None, []
    with open(Path(path).with_name("player") / "out.txt", errors="replace") as log:
        for line in log:
            if line.startswith("ahead: picture at "):
                picture = float(line.split()[3])
            elif line.startswith("ahead: sprite ") and "(tile 3190) let go" in line:
                release = float(line.split()[-2])
            elif picture is not None and line.startswith("tswatch: at "):
                k = bisect.bisect_left(times, picture - .25)
                if k < len(times) and abs(times[k] - picture) <= .25:
                    origin, edge = walls[k]
                    pos = complex(*map(int, line.split()[7:9]))
                    samples.append((picture, 6000 * (pos - origin) / edge))
    if (release is None or len(samples) < 100 or
            not any(-150 < t - release < 0 for t, _ in samples) or
            not any(0 <= t - release < 100 for t, _ in samples)):
        out.append("missing respawn marker handover")
        return False
    center = complex(statistics.median(z.real for _, z in samples), statistics.median(z.imag for _, z in samples))
    drift = max(abs(z - center) for _, z in samples)
    out.append(f"marker drift {drift:.1f} units in {len(samples)} frames")
    return drift < 14


def check_subway(path, out, host):
    # Compare against a wall as drawn. A smooth world-space trace alone
    # misses the player sliding off a car as it takes a bend.
    poses, riders, start, frame, wall = [], [], None, None, None
    with open(path) as trace:
        for line in trace:
            if not line.endswith("\n"):
                break
            p = line.split()
            if p and p[0] == "F" and len(p) == 10:
                frame = float(p[1]), complex(int(p[3]), int(p[4])), int(p[6]) / 65536
                wall = None
                if start is None:
                    start = frame[0]
            if wall and p and p[0] == "O" and len(p) == 5:
                t, origin, edge = wall
                relative = 6000 * (complex(int(p[2]), int(p[3])) - origin) / edge
                if not (0 < relative.real < 6000 and 0 < relative.imag < 6000):
                    out.append("visitor spawned outside the car")
                    return False
                riders.append((t, relative))
            if frame is None or not p or p[0] != "E" or len(p) != 6:
                continue
            t, pos, yaw = frame
            frame = None
            if t < start + 900:  # the initial scripted look up and turn
                continue
            sector, x, y, x1, y1 = map(int, p[1:])
            edge = complex(x1 - x, y1 - y)
            if sector or abs(edge) < 5000:
                out.append("lost the car or its wall")
                return False
            angle = math.atan2(edge.imag, edge.real) * 1024 / math.pi
            wall = t, complex(x, y), edge
            poses.append((t, 6000 * (pos - complex(x, y)) / edge, yaw - angle, angle))
    if len(poses) < 100 or poses[-1][0] - poses[0][0] < 8000:
        out.append("too few samples of the subway")
        return False
    steps = [(abs(b[1] - a[1]), abs((b[2] - a[2] + 1024) % 2048 - 1024))
             for a, b in zip(poses, poses[1:]) if b[0] - a[0] < 50]
    if not steps:
        return False
    distance, angle = map(max, zip(*steps))
    turn = max(abs((p[3] - poses[0][3] + 1024) % 2048 - 1024) for p in poses)
    # A sequence of small rounding errors can walk a rider off the car
    # without any large individual step.
    drift = max(abs(p[1] - poses[0][1]) for p in poses)
    out.append(f"subway peak relative step {distance:.1f} units, drift {drift:.1f}, yaw {angle*360/2048:.2f} deg")
    if host:
        travel = [abs(b[1] - a[1]) for a, b in zip(riders, riders[1:]) if b[0] - a[0] < 50]
        if len(travel) < 100:
            out.append("missing visitor")
            return False
        out.append(f"visitor peak step {max(travel):.1f} units")
        if max(travel) >= 12:
            return False
    return turn > 500 and drift < 14 and distance < 12 and angle < 2


def check_ride(frames, out):
    # WWII GI E1L1 puts the first player on a landing craft. Ignore both
    # ramps. At cruise the train moves 256 units in a 30 Hz tick, so a
    # stationary rider should advance ~7.68 units/ms even during a key load.
    start = frames[0][0]
    ride = [f for f in frames if f[0] < start + 4500]
    span = ride[-1][2] - ride[0][2]
    if span < 12000:
        out.append(f"incomplete landing craft ride ({span} units)")
        return False
    cruise = [f for f in ride if span * .20 < f[2] - ride[0][2] < span * .78]
    speeds = [(b[2] - a[2]) / (b[0] - a[0]) for a, b in zip(cruise, cruise[1:]) if 3 < b[0] - a[0] < 40]
    updates = [b[0] for a, b in zip(ride, ride[1:]) if b[7] > a[7]]
    if len(speeds) < 20 or len(updates) < 50:
        out.append("too few samples of vehicle movement or server ticks")
        return False
    gap = max(b - a for a, b in zip(updates, updates[1:]))
    stalls = sum(v <= 0 for v in speeds)
    out.append(f"landing craft median {statistics.median(speeds):.2f} peak {max(speeds):.2f} units/ms, "
               f"{stalls}/{len(speeds)} stopped or reversed, longest tick gap {gap:.0f} ms")
    return (5 < statistics.median(speeds) < 11 and min(speeds) >= 0 and max(speeds) < 20
            and stalls <= len(speeds) * .03 and gap < 120)


def main():
    args = [a for a in sys.argv[1:] if a not in ("-v", "--steady-turn", "--check-turn", "--check-menu", "--check-rest",
                                                "--check-mouse", "--check-walk", "--check-arc", "--check-circle", "--check-strafe", "--fixed-turn", "--check-contact",
                                                "--check-ride", "--check-subway", "--check-marker", "--check-riders", "--check-sway", "--check-boarding",
                                                "--check-swing", "--check-lift", "--check-pickup", "--check-charge", "--check-chase")]
    verbose = "-v" in sys.argv
    path = args[0]
    label = args[1] if len(args) > 1 else path
    samples = []
    charge = "--check-charge" in sys.argv
    contacts = [] if charge or "--check-contact" in sys.argv else None
    frames, corr = load(path, samples, contacts)
    keys = load_keys(args[2]) if len(args) > 2 else None
    if len(frames) < 50:
        print(f"{label}: only {len(frames)} frames")
        return 1
    snap_counts = {"position": 0, "angle": 0} if contacts is not None else None
    res, snaps, fps, hitches = analyse(frames, verbose, label, keys, snap_counts)
    out = [f"{label}: fps {fps:5.0f}"]
    repeated, moving = repeated_walk(frames)
    if moving or "--check-walk" in sys.argv:
        out.append(f"repeated positions {repeated}/{moving}")
    if contacts is not None:
        # Build uses square clip bounds. Blood's radius is 192 and the
        # charging players' radius is 256. The two clocks can differ slightly,
        # but driving the camera inside the opponent's own radius is a
        # visible pass through the other player.
        close = 0
        nearest = math.inf
        for f, ox, oy in contacts:
            distance = max(abs(f[2] - ox), abs(f[3] - oy))
            nearest = min(nearest, distance)
            # Shadow Warrior stops one unit outside the combined radius.
            if distance <= 513 and f[1] & 1:
                close += 1
        travelled = max((max(abs(x - contacts[0][1]), abs(y - contacts[0][2]))
                         for _, x, y in contacts), default=0)
        out.append(f"contact {close} forward frames, nearest {nearest} units, opponent moved {travelled}")
        # TestFace instantly aims at the other player. Distinguish those
        # rotations from sudden changes in the camera's position.
        out.append(f"position flags {snap_counts['position']}, angle flags {snap_counts['angle']}")
        radius = 256 if charge else 192
        crossings, abrupt = contact_jumps(contacts, frames, samples, radius)
        # This test stays on one level. A replay of an old state must
        # finish before drawing, even when both positions look plausible.
        rewinds = sum(b[7] < a[7] for a, b in zip(frames, frames[1:]))
        out.append(f"short crossings {crossings}, abrupt moves {abrupt}, visible rewinds {rewinds}")
        if (close < 30 or not radius <= nearest <= (513 if charge else 400)
                or travelled < 1024 or crossings or abrupt or rewinds):
            print(" | ".join(out))
            return 1
    if "--check-menu" in sys.argv:
        reversal = spawn_reversal(frames)
        if reversal > 3:
            print(f"{label}: view reversed by {reversal:.1f} degrees at spawn with no input")
            return 1
        timings = menu_turns(frames, load_key_codes(args[2])) if len(args) > 2 else []
        if not timings or max(timings) > 250:
            print(f"{label}: missing or delayed turn after Pause or menu close ({timings} ms)")
            return 1
        out.append(f"turn response after Pause {timings[0]:.1f}ms, after menu {timings[1]:.1f}ms")
    for kind in ("walk", "strafe", "turn", "mouse", "jump", "crouch"):
        r = res[kind]
        if not r:
            continue
        if kind in ("jump", "crouch"):
            out.append(f"{kind} lat {med(x[0] for x in r):5.1f}ms")
            continue
        unit = "deg" if kind in ("turn", "mouse") else "u"
        lat = med(x[0] for x in r)
        if contacts is not None and not math.isfinite(lat):
            continue
        out.append(f"{kind} lat {lat:5.1f}ms jit {med(x[1] for x in r):5.2f}{unit} cv {med(x[2] for x in r):4.2f} stall {med(x[3] for x in r):4.1f}%")
    wl = load_weapon(path)
    if "--check-sway" in sys.argv:
        # A previous interpolation sample can outlive its actual sprite in
        # the trace. Compare the gun's walking offsets before interpolation.
        wl = [(t, x, y, x, y, pic) for t, _, _, x, y, pic in wl]
    ws, wt = weapon_response(wl, frames, keys)
    failed_sway = "--check-sway" in sys.argv and (len(ws) < 3 or med(ws) > 200)
    if ws or wt:
        out.append(f"weapon start {med(ws):5.1f}ms stop {med(wt):5.1f}ms")
    wj, wa, wk = weapon_jumps(wl, load_key_codes(args[2]) if len(args) > 2 else [])
    if wj:
        out.append(f"fire/switch step max {max(wj)}px med {med(wj):.0f}px, step change max {max(wk)}px med {med(wk):.0f}px, drawing's part max {max(wa)}px")
    om = other_motion(load_other(path))
    if om:
        out.append(f"other back {om[0]:4.1f}% stall {om[1]:4.1f}%")
    failed_turn = "--check-circle" in sys.argv and not check_circles(frames, keys, out)
    if "--check-strafe" in sys.argv:
        failed_turn |= not check_circles(frames, keys, out, strafe_only=True)
    if "--check-arc" in sys.argv:
        arcs = walking_turns(path, load_key_codes(args[2]) if len(args) > 2 else [])
        out.append("movement heading " + (", ".join(
            f"{step:.2f}deg/tick, {stops}/{count} held, max deviation {error:.2f}deg, {uneven} uneven"
            for step, stops, count, error, uneven in arcs) or "missing"))
        # Duke, Fury and RR produce a fixed turn per local input tick.
        # Counting only identical directions missed reversals and bursts
        # when the camera included turns that the movement vector lacked.
        failed_turn |= len(arcs) != 2 or arcs[0][0] * arcs[1][0] >= 0 or any(
            count < 30 or abs(step) < .5 or uneven * 20 > count or ("--fixed-turn" in sys.argv and error > .5)
            for step, _, count, error, uneven in arcs)
    if "--steady-turn" in sys.argv or "--check-turn" in sys.argv:
        rates, reversals, unit = steady_turn(frames)
        if not rates or med(rates) <= 0:
            print(f"{label}: no sustained turn measured")
            return 1
        if "--check-turn" in sys.argv and len(rates) < 20:
            print(f"{label}: only {len(rates)} sustained turn {unit}, need 20")
            return 1
        out.append(f"held turn median {med(rates):.0f} p99 {rates[math.ceil(.99*len(rates))-1]:.0f} peak {rates[-1]:.0f} deg/s ({len(rates)} {unit})")
        out.append(f"reverse turn steps {reversals}")
        # A stall between polling and drawing can bunch two pictures
        # together. Keep the visible result and also show the input clock.
        if samples:
            sampled, _, _ = steady_turn(samples)
            if sampled:
                out.append(f"input clock median {med(sampled):.0f} peak {sampled[-1]:.0f} deg/s")
        # A held key on an unobstructed spawn cannot reverse the view or
        # produce the sixfold input bursts observed during packet stalls.
        failed_turn |= "--check-turn" in sys.argv and (reversals > 0 or rates[-1] > 3.5 * med(rates))
    if "--check-rest" in sys.argv:
        drift = released_turns(frames, keys)
        out.append("post-release drift " + ", ".join(f"{d:.2f}deg" for d in drift))
        failed_turn |= len(drift) != 3 or max(drift) > 1
    if "--check-mouse" in sys.argv:
        turns = mouse_turns(frames, keys)
        drift = released_turns(frames, keys)
        error = mouse_return(frames, keys)
        out.append("mouse travel/back " + ", ".join(f"{angle:.2f}/{back:.2f}deg" for angle, back in turns))
        out.append("post-release drift " + ", ".join(f"{d:.2f}deg" for d in drift))
        out.append(f"return error {error:.2f}deg")
        if len(args) > 2:
            ages = mouse_queue_delay(frames, keys, args[2])
            if ages:
                out.append(f"unshown mouse input median {med(ages):.1f} p95 {ages[int(.95*(len(ages)-1))]:.1f} max {ages[-1]:.1f} ms")
        failed_turn |= len(drift) != 2 or max(drift) > 1 or error > 1
        failed_turn |= len(turns) != 2 or turns[0][0] * turns[1][0] >= 0 or any(
            abs(angle) < 30 or back > 2.5 for angle, back in turns)
    failed_ride = "--check-ride" in sys.argv and not check_ride(frames, out)
    failed_ride |= "--check-boarding" in sys.argv and not check_boarding(path, out)
    failed_ride |= "--check-pickup" in sys.argv and not check_pickup(path, out)
    failed_ride |= "--check-marker" in sys.argv and not check_marker(path, out)
    failed_ride |= "--check-lift" in sys.argv and not check_lift(path, out)
    failed_ride |= "--check-swing" in sys.argv and not check_swing(frames, out)
    failed_ride |= "--check-chase" in sys.argv and not check_chase(path, frames, args[2], out)
    failed_subway = "--check-subway" in sys.argv and not check_subway(path, out, "--check-riders" in sys.argv)
    out.append(f"snaps {snaps} corrections {corr} hitches {hitches}")
    print(" | ".join(out))
    failed_walk = "--check-walk" in sys.argv and (not moving or repeated > 0)
    return 1 if failed_turn or failed_walk or failed_ride or failed_subway or failed_sway else 0


if __name__ == "__main__":
    sys.exit(main())
