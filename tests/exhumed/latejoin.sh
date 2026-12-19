#!/usr/bin/env bash
# Exhumed (PowerSlave): players joining a running match, leaving it and coming
# back. Starts the native game several times on this computer with no display,
# feeds each copy scripted keys (tests/menus/sdlkeys.c) and reads their logs.
#
#   NNB_EX_DATA=/folder/with/STUFF.DAT tests/exhumed/latejoin.sh [what] [runs]
#
#   what: stagger  (default) the host waits with --startnow --latejoin;
#                  players A, B and C start 0, 1 and 2 seconds apart. The
#                  match starts with A, and B and C join it while it runs.
#                  Everybody walks and fires for about 20 seconds, then B
#                  quits from the console and joins again from the same port,
#                  and the match goes on.
#         together the same, with A, B and C starting at the same moment
#         crash    like stagger, but B is killed instead of quitting: the host
#                  has to notice the silence (12 seconds) and drop B, and B
#                  then comes back
#   runs: how many times to run it (default 1)
#
# A run passes when, in every copy's log:
#   - nobody is reported "Out Of Sync",
#   - nobody is dropped for silence ("timed out", "dropped silent"), except B
#     in the "crash" test, exactly once,
#   - A, B and C got into the match, and B again after it left,
#   - the match still runs at the end: two screenshots with a turn of the
#     player between them differ, in the host and in every player (not in a
#     host run with --headless, which sees nothing).
#
# Environment:
#   NNB_EX_DATA  the folder that holds STUFF.DAT
#   NNB_BIN      the program (default: nnbuild in this source tree)
#   EX_WORK      where runs go (default: a folder under $TMPDIR or /tmp)
#   EX_PORT      the host's UDP port (default 30500); players use the ports after it
#   EX_HOST_OPTS more options for the host, for example --headless
#   EX_DELAY     hold every packet between each player and the host this many
#                milliseconds each way (tests/rr/udp_delay.py, a relay per
#                player on the ports from EX_PORT+11)
#
# Prints one line per run and ends with PASS or FAIL (exit status 0 or 1). The
# folder of a run holds one folder per copy; out.txt in it is that copy's log.
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
B="${NNB_BIN:-$ROOT/nnbuild}"
DATA="${NNB_EX_DATA:?set NNB_EX_DATA to the folder that holds STUFF.DAT}"
WORK="${EX_WORK:-${TMPDIR:-/tmp}/nnb-exhumed-latejoin}"
what="${1:-stagger}"
runs="${2:-1}"
P="${EX_PORT:-30500}"
DELAY="${EX_DELAY:-0}"

[ -f "$DATA/STUFF.DAT" ] || { echo "no STUFF.DAT in $DATA"; exit 2; }
[ -x "$B" ] || { echo "no program at $B"; exit 2; }
case "$what" in stagger|together|crash) ;; *) echo "unknown test: $what"; exit 2;; esac

mkdir -p "$WORK"
[ "$WORK/sdlkeys.so" -nt "$ROOT/tests/menus/sdlkeys.c" ] || gcc -shared -fPIC -O1 -o "$WORK/sdlkeys.so" "$ROOT/tests/menus/sdlkeys.c" \
    $(sdl2-config --cflags 2>/dev/null || echo -I/usr/include/SDL2) -lSDL2 -lpthread || exit 2

# Walk, fire and turn for about <seconds>, after <first> seconds; then two
# screenshots with a turn between them: they differ only if the match runs.
walk() { # first seconds
    local out="s$1" t=0
    while [ "$t" -lt "$2" ]; do
        out="$out hold:W:1.5 hold:Mouse1:1 hold:Left:0.6 hold:W:1.5 hold:Space:0.2 hold:Mouse1:1 hold:Right:0.6"
        t=$((t + 7))
    done
    echo "$out"
}
keys() { echo "$(walk "$1" "$2") key:F12 hold:Left:1 key:F12 s30"; }

pids=()
cleanup() { for p in "${pids[@]}"; do pkill -KILL -P "$p" 2>/dev/null; kill -KILL "$p" 2>/dev/null; done; pids=(); }
trap cleanup EXIT

# start <folder> <name> <seconds to live> <keys> <options...>
start() {
    local d="$T/$1" name="$2" secs="$3" k="$4"; shift 4
    mkdir -p "$d/home"
    ln -sf "$DATA/STUFF.DAT" "$d/STUFF.DAT"
    ( cd "$d" && HOME="$d/home" exec env -u DISPLAY -u WAYLAND_DISPLAY SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy \
        timeout -s KILL "$secs" env LD_PRELOAD="$WORK/sdlkeys.so" NNB_KEYS="$k" \
        "$B" --game exhumed -usecwd --skip-menu -name "$name" "$@" \
        < /dev/null >> "$d/out.txt" 2>&1 ) &
    last=$!
    pids+=("$last")
}

# With EX_DELAY, a relay for each player that holds its packets (a player who
# comes back uses its relay again).
relays() {
    [ "$DELAY" -gt 0 ] || return 0
    for n in 1 2 3; do
        python3 "$ROOT/tests/rr/udp_delay.py" $((P + 10 + n)) "$P" "$DELAY" 220 > "$T/relay$n.txt" 2>&1 &
        pids+=($!)
    done
    sleep 0.3
}
# addr <player number>: the address that player connects to.
addr() {
    if [ "$DELAY" -gt 0 ]; then echo "127.0.0.1:$((P + 10 + $1))"; else echo "127.0.0.1:$P"; fi
}

waitlog() { # <file> <text> <seconds>
    local n=0
    until grep -a -q -e "$2" "$1" 2>/dev/null; do
        sleep 0.25; n=$((n + 1)); [ $n -ge $(($3 * 4)) ] && return 1
    done
    return 0
}
count() { local n; n=$(grep -a -c -e "$2" "$1" 2>/dev/null); echo "${n:-0}"; }
# The two screenshots at the end differ: the match was still running.
moving() { # <folder>
    local s; s=$(ls "$1"/screenshots/*.png 2>/dev/null | tail -2)
    [ "$(echo "$s" | wc -w)" -eq 2 ] && ! cmp -s $s
}

total_fail=0
for run in $(seq 1 "$runs"); do
    T="$WORK/$what-$(date +%H%M%S)-$run"
    mkdir -p "$T"
    fail=""

    # The host lives longest; everybody's last keys are the two screenshots.
    start host HOST 150 "$(keys 6 52)" $EX_HOST_OPTS --startnow --latejoin -net "/p$P" /n0:4
    waitlog "$T/host/out.txt" "waiting for players" 30 || fail="$fail host-did-not-start"
    relays
    gap=1; [ "$what" = together ] && gap=0
    start a ALPHA 150 "$(keys 4 48)" -color 2 -net "/p$((P + 1))" /n0 "$(addr 1)"
    sleep $gap
    if [ "$what" = crash ]; then
        start b BRAVO 22 "$(keys 4 30)" -color 4 -net "/p$((P + 2))" /n0 "$(addr 2)"
    else
        # play, then quit from the console (Grave opens it)
        start b BRAVO 150 "$(walk 4 14) key:Grave s0.5 type:quit key:Enter s30" \
            -color 4 -net "/p$((P + 2))" /n0 "$(addr 2)"
    fi
    sleep $gap
    start c CHARLIE 150 "$(keys 4 44)" -color 6 -net "/p$((P + 3))" /n0 "$(addr 3)"

    # B comes back from the same port once it has left
    if [ "$what" = crash ]; then
        waitlog "$T/host/out.txt" "player 2 timed out\|timed out, dropping" 60
    else
        waitlog "$T/host/out.txt" "leaves at tick" 60
    fi
    sleep 2
    start b BRAVO 150 "$(keys 4 24)" -color 4 -net "/p$((P + 2))" /n0 "$(addr 2)"

    # Everybody takes its two last screenshots; then the host goes first
    # (cleanup kills in starting order), so nobody is dropped for silence at
    # the end of the test.
    for c in host a b c; do
        n=0
        until [ "$(ls "$T/$c"/screenshots/*.png 2>/dev/null | wc -l)" -ge 2 ] || [ $n -ge 400 ]; do
            sleep 0.25; n=$((n + 1))
        done
    done
    cleanup
    sleep 1

    for c in host a b c; do
        f="$T/$c/out.txt"
        [ "$(count "$f" 'Out Of Sync')" = 0 ] || fail="$fail $c:out-of-sync"
    done
    drops=$(cat "$T"/*/out.txt | grep -a -c -e "timed out, dropping\|dropped silent")
    if [ "$what" = crash ]; then
        # B, and only B (transport slot 2), is dropped for its silence
        hostdrops=$(count "$T/host/out.txt" "timed out, dropping")
        [ "$hostdrops" = 1 ] && grep -a -q "player 2 timed out" "$T/host/out.txt" || fail="$fail host-drops:$hostdrops"
    else
        [ "$drops" = 0 ] || fail="$fail drops:$drops"
    fi
    # In the match: from the start ("multiplayer up") or let in ("promoted ...
    # lockstep rebased" in its own log). B's log holds both of its lives.
    for c in a b c; do
        grep -a -q "multiplayer up\|late-join client staged" "$T/$c/out.txt" || fail="$fail $c:never-in"
    done
    blast=$(awk '/Game selector: launching/{n++} n==2' "$T/b/out.txt")
    echo "$blast" | grep -a -q "lockstep rebased" || fail="$fail b:not-back"
    promoted=$(count "$T/host/out.txt" "promoted transport slot")
    # A host without a window has no body in the match, so nothing to look
    # from: its pictures are black. The players' show that its match runs.
    case " $EX_HOST_OPTS " in *" --headless "*) seers="a b c" ;; *) seers="host a b c" ;; esac
    for c in $seers; do moving "$T/$c" || fail="$fail $c:not-running"; done

    if [ -z "$fail" ]; then
        echo "run $run: ok    ($promoted admissions, 0 out of sync)  $T"
    else
        echo "run $run: FAIL $fail  $T"
        total_fail=1
    fi
done

if [ $total_fail = 0 ]; then echo PASS; else echo FAIL; fi
exit $total_fail
