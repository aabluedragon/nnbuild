#!/usr/bin/env bash
# Shadow Warrior: joining a match that is already running, leaving it and
# coming back. Starts the native game several times on this computer with no
# display, feeds each copy scripted keys, and reads their logs.
#
#   NNB_SW_DATA=/folder/with/SW.GRP tests/sw/latejoin.sh [what]
#
#   what: join     (default) a host starts alone with --startnow; player ALPHA
#                  joins after 12 s; BRAVO joins later; ALPHA is killed and
#                  joins again. Everybody walks and fires.
#         fault    the same, and ALPHA changes its own random numbers some
#                  seconds after joining. The game's sync check has to notice:
#                  this run passes when "out of sync" IS reported.
#         classic  host and two players, all there from the start, no --startnow
#         single   one player, no network: starts a level, saves, loads
#
# Environment:
#   NNB_SW_DATA  the folder that holds SW.GRP (the shareware one will do)
#   NNB_BIN      the program (default: nnbuild in this source tree)
#   LJ_WORK      where runs go (default: a folder under $TMPDIR or /tmp)
#   LJ_PORT      the host's UDP port (default 30300); players use the ports after it
#   LJ_DELAY     hold every packet between a player and the host this many
#                milliseconds each way (default 0: no relay)
#   LJ_RULES     the -autonet rules (default 2,0,2,1,0,0,0,0,0,1: co-operative,
#                first level, monsters)
#   LJ_REJOIN    same (default): ALPHA comes back from the port it had;
#                other: from another port, as after a restart of its computer
#   LJ_OPTS      more options for every copy of the game (for example -allsync)
#
# Prints a summary and ends with PASS or FAIL (exit status 0 or 1). The folder
# of the run holds one folder per copy; out.txt in it is that copy's log.
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
B="${NNB_BIN:-$ROOT/nnbuild}"
DATA="${NNB_SW_DATA:?set NNB_SW_DATA to the folder that holds SW.GRP}"
WORK="${LJ_WORK:-${TMPDIR:-/tmp}/nnb-sw-latejoin}"
what="${1:-join}"
P="${LJ_PORT:-30300}"
DELAY="${LJ_DELAY:-0}"
RULES="${LJ_RULES:-2,0,2,1,0,0,0,0,0,1}"
[ -f "$DATA/SW.GRP" ] || { echo "no SW.GRP in $DATA"; exit 2; }
[ -x "$B" ] || { echo "no program at $B"; exit 2; }

mkdir -p "$WORK"
[ "$WORK/sdlkeys.so" -nt "$ROOT/tests/menus/sdlkeys.c" ] || gcc -shared -fPIC -O1 -o "$WORK/sdlkeys.so" "$ROOT/tests/menus/sdlkeys.c" \
    $(sdl2-config --cflags 2>/dev/null || echo -I/usr/include/SDL2) -lSDL2 -lpthread || exit 2

T="$WORK/$what-$(date +%H%M%S)"
mkdir -p "$T"
pids=()
cleanup() { for p in "${pids[@]}"; do kill "$p" 2>/dev/null; done; }
trap cleanup EXIT

wait_secs() { timeout "$1" tail -f /dev/null; }

# Walk, turn and fire for about <seconds>, after a pause of <first> seconds.
keys() { # first seconds
    local out="s$1" t=0
    while [ "$t" -lt "$2" ]; do
        out="$out hold:Up:2 hold:LCtrl:1 hold:Left:1 hold:Up:2 hold:LCtrl:1 hold:Right:1 s1"
        t=$((t + 9))
    done
    echo "$out s600"
}

# start <folder> <name> <seconds> <keys> <environment or -> <options...>
# One copy of the game, with no display and no sound. Sets $last to the
# process to wait for, and writes the game's own process number to <folder>/pid.
start() {
    local d="$T/$1" name="$2" secs="$3" k="$4" extra="$5"; shift 5
    [ "$extra" = "-" ] && extra=
    mkdir -p "$d/home"
    ln -sf "$DATA/SW.GRP" "$d/SW.GRP"
    ( cd "$d" && HOME="$d/home" exec env -u DISPLAY -u WAYLAND_DISPLAY SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy \
        NNB_SW_NETTRACE=120 $extra \
        timeout "$secs" env LD_PRELOAD="$WORK/sdlkeys.so" NNB_KEYS="$k" \
        "$B" --game sw -usecwd -nologo -nosetup -gamegrp "$d/SW.GRP" -name "$name" $LJ_OPTS "$@" \
        < /dev/null > "$d/out.txt" 2>&1 ) &
    last=$!
    pids+=("$last")
    ( for i in 1 2 3 4 5 6 7 8 9 10; do
          pgrep -P "$last" > "$d/pid" 2>/dev/null && [ -s "$d/pid" ] && break
          timeout 0.2 tail -f /dev/null
      done ) &
}

# The address a player gives for the host: the host itself, or a relay that
# holds its packets (one relay per player).
host_for() { # player's own port
    if [ "$DELAY" -gt 0 ]; then
        local rp=$(($1 + 50))
        if ! ss -uln 2>/dev/null | grep -q ":$rp "; then
            python3 -I "$HERE/udp_delay.py" "$rp" "$P" "$DELAY" 400 > "$T/relay-$rp.txt" 2>&1 &
            pids+=($!)
            wait_secs 0.5
        fi
        echo "127.0.0.1:$rp"
    else
        echo "127.0.0.1:$P"
    fi
}

plain() { sed 's/\x1b\[[0-9;]*m//g' "$1"; }
count() { plain "$2" | grep -a -c -i -E "$1"; }

fail=0
note() { echo "   $*"; }
bad()  { echo "   FAILED: $*"; fail=1; }

report() { # folder  title
    local f="$T/$1/out.txt"
    echo "== $2 ($1)"
    plain "$f" | grep -a -i -E 'can be joined|Match starts|Late join|joined the match|left the match|taking it out|out of sync|dropped|Test:|Loading level|error' \
        | grep -a -v -E 'OpenGL|RTS file' | cut -c1-150 | awk '!seen[$0]++' | head -24
    local desync crash checks
    desync=$(count 'out of sync' "$f")
    crash=$(count 'SIGSEGV|SIGABRT|SIGBUS|SIGILL|Assertion|fatal error' "$f")
    checks=$(plain "$f" | grep -a 'net trace' | tail -1 | sed 's/.*checks //')
    note "out of sync lines: $desync   crash lines: $crash   sync checks compared: ${checks:-none}"
    [ "$crash" = 0 ] || bad "$1 crashed"
    eval "desync_$1=$desync"
}

# Every "net trace" line is a set of sums over the state of the game at one
# move. Two copies in the same match must print the same sums for the same
# move.
compare_traces() {
    local n=0 diff=0
    for d in "$@"; do
        plain "$T/$d/out.txt" | grep -a 'net trace: move' | sed 's/.*net trace: move //; s/ checks .*//' > "$T/$d/trace.txt"
    done
    local all="$T/trace-all.txt"; : > "$all"
    for d in "$@"; do awk -v who="$d" '{ print $1, who, $0 }' "$T/$d/trace.txt" >> "$all"; done
    n=$(awk '{ c[$1]++ } END { k = 0; for (m in c) if (c[m] > 1) k++; print k }' "$all")
    diff=$(awk '{ m = $1; who = $2; $1 = $2 = ""; if (m in line && line[m] != $0) bad[m] = 1; line[m] = $0 }
                END { k = 0; for (m in bad) k++; print k }' "$all")
    note "moves at which two or more copies printed their sums: $n   moves at which the sums differ: $diff"
    [ "$n" -gt 0 ] || bad "no move to compare the copies at"
    [ "$diff" = 0 ] || { [ "$what" = fault ] || bad "the state of the game differs between copies (see $all)"; }
}

has() { # folder pattern what
    plain "$T/$1/out.txt" | grep -a -q -E "$2" || bad "$3"
}

case "$what" in
join|fault)
    fault=-
    [ "$what" = fault ] && fault="NNB_SW_DESYNC_AT=320"
    REJOIN="${LJ_REJOIN:-same}"
    PA=$((P + 1)); PB=$((P + 2)); PA2=$PA; [ "$REJOIN" = other ] && PA2=$((P + 3))

    # The host: alone at first, four places.
    start host HOST 100 "$(keys 5 90)" - --startnow -autonet "$RULES" -net "/p$P" /n0:4
    wait_secs 12
    # ALPHA joins a match that has run for twelve seconds.
    start alpha ALPHA 80 "$(keys 5 70)" "$fault" -autonet "$RULES" -net "/p$PA" /n0 "$(host_for $PA)"
    wait_secs 28
    # BRAVO joins later still.
    start bravo BRAVO 60 "$(keys 5 50)" - -autonet "$RULES" -net "/p$PB" /n0 "$(host_for $PB)"
    wait_secs 14
    # ALPHA is killed, with no word to anybody ...
    kill -9 "$(cat "$T/alpha/pid")" 2>/dev/null
    wait_secs 4
    # ... and joins again. The match went on for the host and BRAVO meanwhile.
    start alpha2 ALPHA 34 "$(keys 5 30)" - -autonet "$RULES" -net "/p$PA2" /n0 "$(host_for $PA2)"
    wait_secs 30
    cleanup; wait 2>/dev/null

    echo "run: $T   rules: $RULES   delay: $DELAY ms each way   ALPHA came back from: $REJOIN port"
    report host "the host"; report alpha "ALPHA, first time"; report bravo "BRAVO"; report alpha2 "ALPHA, second time"
    echo "== together"
    compare_traces host alpha bravo alpha2
    has host 'ALPHA joined the match in progress' "ALPHA did not get into the match"
    has host 'BRAVO joined the match in progress' "BRAVO did not get into the match"
    has host 'ALPHA left the match' "the host did not take the killed ALPHA out of the match"
    [ "$(count 'ALPHA joined the match in progress' "$T/host/out.txt")" -ge 2 ] || bad "ALPHA did not get into the match a second time"
    has alpha 'in the match as player' "ALPHA did not enter"
    has bravo 'in the match as player' "BRAVO did not enter"
    has alpha2 'in the match as player' "ALPHA did not enter the second time"
    has bravo 'ALPHA joined the match in progress' "BRAVO did not see ALPHA come back"
    total=$((desync_host + desync_alpha + desync_bravo + desync_alpha2))
    if [ "$what" = fault ]; then
        has alpha 'Test: the random seed was changed' "the fault was not made"
        [ "$total" -gt 0 ] || bad "ALPHA's random numbers were changed and nobody reported a loss of sync"
        [ "$total" -gt 0 ] && note "the loss of sync that was made on purpose was reported ($total lines)"
    else
        [ "$total" = 0 ] || bad "$total out of sync lines"
    fi
    ;;

classic)
    PA=$((P + 1)); PB=$((P + 2))
    start host HOST 45 "$(keys 8 30)" - -autonet "$RULES" -net "/p$P" /n0:3
    wait_secs 2
    start alpha ALPHA 42 "$(keys 8 30)" - -autonet "$RULES" -net "/p$PA" /n0 "$(host_for $PA)"
    wait_secs 1
    start bravo BRAVO 41 "$(keys 8 30)" - -autonet "$RULES" -net "/p$PB" /n0 "$(host_for $PB)"
    wait_secs 40
    cleanup; wait 2>/dev/null

    echo "run: $T   rules: $RULES   delay: $DELAY ms each way"
    report host "the host"; report alpha "ALPHA"; report bravo "BRAVO"
    echo "== together"
    compare_traces host alpha bravo
    for d in host alpha bravo; do has $d 'Loading level' "$d did not load a level"; done
    total=$((desync_host + desync_alpha + desync_bravo))
    [ "$total" = 0 ] || bad "$total out of sync lines"
    ;;

single)
    # A level on its own; F6 saves (the first time it asks for a place: Enter
    # takes the first, Enter again accepts the name), F9 and Y load that save.
    start solo SOLO 40 "s6 hold:Up:2 hold:LCtrl:1 key:F6 s1 hold:Enter:0.3 s1 hold:Enter:0.3 s2 hold:Up:3 hold:LCtrl:1 key:F9 s1 hold:Y:0.3 s3 hold:Up:2 s600" - -level1 -nodemo
    wait_secs 26
    cleanup; wait 2>/dev/null
    echo "run: $T"
    report solo "one player"
    has solo 'Loading level' "no level was loaded"
    if ls "$T"/solo/game*.sav > /dev/null 2>&1; then note "saved game written: $(cd "$T/solo" && ls game*.sav | tr '\n' ' ')"; else bad "no saved game was written"; fi
    ;;

*)
    echo "unknown test: $what"; exit 2 ;;
esac

if [ "$fail" = 0 ]; then echo "PASS"; else echo "FAIL"; fi
exit "$fail"
