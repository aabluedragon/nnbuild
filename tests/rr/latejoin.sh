#!/usr/bin/env bash
# Redneck Rampage: joining a match that is already running, leaving it and
# coming back. Everything runs on this computer, without a window.
#
#   NNB_RR_DATA=/path/to/the/game/folder tests/rr/latejoin.sh [join|together|usermap|usermap-local|usermap-download|solo]
#
#   join      (the default) A host starts a match alone. Player A joins after
#             12 seconds, player B 25 seconds later. A's process is killed and
#             a new one joins. Everybody walks and fires on a script.
#   together  A host waits for one player; both enter the level together.
#   usermap   Start a custom map with one player who has it and one who needs it.
#             usermap-local and usermap-download run each case with just one client.
#   solo      One player, no network: the level starts and runs.
#   desync    A host starts alone and A joins, with RR_DESYNC_AT=300 in A's
#             environment: A spoils its random numbers at its 300th tick. The
#             test passes when the loss of sync is in the logs (it shows that
#             the check can fail).
#   levels    A host without a window ends the level every 15 seconds
#             (RR_ENDLEVEL_AT on every machine; the demo then starts its one
#             level again). A joins while the first level runs, B while the
#             score screen shows, A is killed in the second level, and the
#             third starts with the host and B.
#   all       join, the same through a delay of 120 ms, desync, levels,
#             together, solo
#
# Environment:
#   NNB_RR_DATA  folder with REDNECK.GRP (the free demo of 1997 will do)
#   NNB_RR_USER_MAP  a compatible .map file for 'usermap' (registered game data required)
#   NNB_BIN      the program (default: nnbuild in this source tree)
#   RR_PORT      UDP port of the host (default 32100); the relays use the next three
#   RR_DELAY     hold every packet of the players this many milliseconds each
#                way (a relay, udp_delay.py, between each player and the host)
#   RR_OPTS      game options of the host (default: --coop 1 --skill 2, a
#                match with enemies, so that things move from the first second)
#   RR_HEADLESS  1: in "join" the host has no window at all (--headless), as a
#                server that runs all day; its own player then stands still
#   RR_KEYS_LIB  sdlkeys.so, built from tests/menus/sdlkeys.c (default: built
#                into the work folder; without it the players stand still)
#   WORK         where the run's folders go (default: $TMPDIR/nnb-rr-latejoin)
#
# The result is printed and written to result.txt in the run's folder. The
# script ends with status 0 only when every check holds: each join and the
# leave are in the host's log, every player says it joined, the match went on
# after the leave, and no machine wrote an "Out of sync" line.
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
BIN="${NNB_BIN:-$ROOT/nnbuild}"
DATA="${NNB_RR_DATA:?set NNB_RR_DATA to the folder with REDNECK.GRP}"
WORK="${WORK:-${TMPDIR:-/tmp}/nnb-rr-latejoin}"
PORT="${RR_PORT:-32100}"
DELAY="${RR_DELAY:-0}"
OPTS="${RR_OPTS:---coop 1 --skill 2}"
mode="${1:-join}"

[ -x "$BIN" ] || { echo "no program at $BIN (set NNB_BIN)"; exit 2; }
[ -f "$DATA/REDNECK.GRP" ] || [ -f "$DATA/redneck.grp" ] || { echo "no REDNECK.GRP in $DATA"; exit 2; }

T="$WORK/$mode-$(date +%H%M%S)"
mkdir -p "$T"
pids=()
cleanup() { for p in "${pids[@]}"; do kill -9 "$p" 2>/dev/null; done; }
trap cleanup EXIT

# Scripted keys for the players (tests/menus/sdlkeys.c).
KEYS_LIB="${RR_KEYS_LIB:-$WORK/sdlkeys.so}"
if [ ! -f "$KEYS_LIB" ] && command -v sdl2-config > /dev/null; then
    mkdir -p "$(dirname "$KEYS_LIB")"
    ${CC:-gcc} -shared -fPIC -o "$KEYS_LIB" "$ROOT/tests/menus/sdlkeys.c" $(sdl2-config --cflags) -lSDL2 -lpthread 2> "$T/sdlkeys-build.txt"
fi
[ -f "$KEYS_LIB" ] || echo "note: no sdlkeys.so, the players will stand still"

WALK="hold:W:3 hold:Mouse1:2 hold:Left:1 hold:W:3 hold:Mouse1:2 hold:Right:1 hold:W:2 hold:Mouse1:2"

# run <name> <seconds> <keys> <options...>: one game process in its own folder
run() {
    local name="$1" secs="$2" keys="$3"; shift 3
    local d="$T/$name"
    mkdir -p "$d/home"
    for f in "$DATA"/*; do ln -sf "$f" "$d/"; done
    (
        cd "$d" || exit 1
        export HOME="$d/home" SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy
        unset DISPLAY WAYLAND_DISPLAY
        [ -f "$KEYS_LIB" ] && export LD_PRELOAD="$KEYS_LIB" NNB_KEYS="$keys"
        # shellcheck disable=SC2086
        [ -n "$RUN_ENV" ] && export $RUN_ENV
        exec "$BIN" --game rr -usecwd -nosetup "$@" < /dev/null > out.txt 2>&1
    ) &
    local pid=$!
    pids+=("$pid")
    eval "pid_$name=$pid"
    ( sleep "$secs"; kill -9 "$pid" 2>/dev/null ) &
    pids+=($!)
}

# Sets ADDR to the address the next player connects to: the host, or a relay
# of its own that holds its packets.
relay=0
address() {
    ADDR="127.0.0.1:$PORT"
    [ "$DELAY" -gt 0 ] || return 0
    relay=$((relay + 1))
    python3 "$HERE/udp_delay.py" $((PORT + relay)) "$PORT" "$DELAY" 200 > "$T/relay$relay.txt" 2>&1 &
    pids+=($!)
    sleep 0.3
    ADDR="127.0.0.1:$((PORT + relay))"
}

# wait_for <file> <text> <seconds>
wait_for() {
    for _ in $(seq 1 $(($3 * 4))); do
        grep -a -q -e "$2" "$1" 2>/dev/null && return 0
        sleep 0.25
    done
    return 1
}

plain() { sed 's/\x1b\[[0-9;]*m//g' "$1"; }
count() { grep -a -c -e "$2" "$1" 2>/dev/null || true; }

fail=0
check() {  # check <what> <condition holds: 0 or 1>
    if [ "$2" = 1 ]; then echo "  ok    $1"; else echo "  FAIL  $1"; fail=1; fi
}

report() {  # report <name>...: the lines that matter and the two counts for each process
    for name in "$@"; do
        local f="$T/$name/out.txt"
        echo "== $name: $(count "$f" 'Out of sync') out-of-sync lines, $(count "$f" 'SIGSEGV\|SIGFPE\|SIGABRT\|SIGILL\|SIGBUS') crash lines"
        plain "$f" | grep -a -e 'Starting the match\|wants to join\|Pausing at tick\|joined the match\|Joined the match\|left the match\|connection of player\|Out of sync\|Cannot join\|Disconnected\|Could not\|did not get ready\|E[0-9]L[0-9]*:' | cut -c1-160 | head -24
    done
}

# moved <name>: 1 when the two pictures this process saved (F12) differ, which
# they do when the game ran between them
moved() {
    local a="$T/$1/screenshots/duke0000.png" b="$T/$1/screenshots/duke0001.png"
    [ -f "$a" ] && [ -f "$b" ] && ! cmp -s "$a" "$b" && echo 1
}
SHOT="hold:F12:0.3"

case "$mode" in
solo)
    run solo 30 "s8 $SHOT $WALK $SHOT s2" --volume 1 --level 1 --skill 2
    sleep 31
    {
        report solo
        check "the level started" "$([ "$(count "$T/solo/out.txt" 'E1L1:')" -ge 1 ] && echo 1)"
        [ -f "$KEYS_LIB" ] && check "the game ran (two pictures, 15 seconds apart, differ)" "$(moved solo)"
        check "no crash" "$([ "$(count "$T/solo/out.txt" 'SIGSEGV\|SIGFPE\|SIGABRT\|SIGILL\|SIGBUS')" = 0 ] && echo 1)"
    } | tee "$T/result.txt"
    ;;

together)
    # shellcheck disable=SC2086
    run host 60 "s14 $SHOT $WALK $WALK $SHOT s2" -name HOST -server -port "$PORT" --startnow --nplayers 2 --volume 1 --level 1 $OPTS
    sleep 4
    address
    run a 55 "s10 $SHOT $WALK $WALK $SHOT s2" -name ALICE -connect "$ADDR"
    sleep 57
    {
        report host a
        check "the host started the match with 2 players" "$([ "$(count "$T/host/out.txt" 'Starting the match with 2 players')" = 1 ] && echo 1)"
        check "both entered the level" "$([ "$(count "$T/host/out.txt" 'E1L1:')" -ge 1 ] && [ "$(count "$T/a/out.txt" 'E1L1:')" -ge 1 ] && echo 1)"
        [ -f "$KEYS_LIB" ] && check "the game ran on both (two pictures each, 35 seconds apart, differ)" "$([ "$(moved host)" = 1 ] && [ "$(moved a)" = 1 ] && echo 1)"
        check "no out-of-sync line on any machine" "$([ "$(count "$T/host/out.txt" 'Out of sync')" = 0 ] && [ "$(count "$T/a/out.txt" 'Out of sync')" = 0 ] && echo 1)"
        check "no crash" "$([ "$(cat "$T"/*/out.txt | grep -a -c 'SIGSEGV\|SIGFPE\|SIGABRT\|SIGILL\|SIGBUS')" = 0 ] && echo 1)"
    } | tee "$T/result.txt"
    ;;

usermap|usermap-local|usermap-download)
    map_source="${NNB_RR_USER_MAP:?set NNB_RR_USER_MAP to a compatible .map file}"
    map="nnlinks/Room Test.map"
    mkdir -p "$T/host/nnlinks" "$T/a/nnlinks" "$T/b"
    cp -- "$map_source" "$T/host/$map" || exit 2
    # Alice has the exact file in the root but a conflicting one under the
    # host's path. Bob has his own version in the root and needs a download.
    printf 'A different map on this computer\n' > "$T/original.map"
    cp -- "$map_source" "$T/a/Room Test.map" || exit 2
    cp "$T/original.map" "$T/a/$map" || exit 2
    cp "$T/original.map" "$T/b/Room Test.map" || exit 2

    players=(host)
    [[ $mode == usermap-download ]] || players+=(a)
    [[ $mode == usermap-local ]] || players+=(b)
    run host 50 "" -nologo -ns -nm -name HOST -server -port "$PORT" --startnow --nplayers "${#players[@]}" -map "$map"
    sleep 3
    if [[ $mode != usermap-download ]]; then
        address
        run a 45 "" -nologo -ns -nm -name ALICE -connect "$ADDR" -map "Room Test.map"
    fi
    if [[ $mode != usermap-local ]]; then
        address
        run b 45 "" -nologo -ns -nm -name BOB -connect "$ADDR"
    fi

    for player in "${players[@]}"; do
        wait_for "$T/$player/out.txt" 'User Map:' 10
    done
    {
        check "the host started with all players" "$(wait_for "$T/host/out.txt" "Starting the match with ${#players[@]} players" 1 && echo 1)"
        for player in "${players[@]}"; do
            check "$player entered Room Test.map" "$(wait_for "$T/$player/out.txt" 'User Map: .*Room Test\.map' 1 && echo 1)"
        done
        if [[ $mode != usermap-download ]]; then
            check "Alice reused the verified local map" "$(grep -aqF 'already have Room Test.map' "$T/a/out.txt" && echo 1)"
            check "Alice's other map is intact" "$(cmp -s "$T/original.map" "$T/a/$map" && echo 1)"
        fi
        if [[ $mode != usermap-local ]]; then
            check "Bob received the host's map" "$(cmp -s "$map_source" "$T/b/netcache"/*/"Room Test.map" && echo 1)"
            check "Bob's own map is intact" "$(cmp -s "$T/original.map" "$T/b/Room Test.map" && echo 1)"
        fi
    } | tee "$T/result.txt"
    ;;

join)
    hostkind="-server --startnow"
    [ "${RR_HEADLESS:-0}" = 1 ] && hostkind="--headless"
    # shellcheck disable=SC2086
    run host 130 "s16 $WALK $WALK $WALK $WALK $WALK $WALK" -name HOST $hostkind -port "$PORT" --latejoin --volume 1 --level 1 $OPTS
    wait_for "$T/host/out.txt" 'E1L1:' 30 || echo "the host did not start a level"
    sleep 12                                  # the match runs alone, with things moving

    address
    run a 60 "s5 $SHOT $WALK $SHOT $WALK $WALK" -name ALICE -connect "$ADDR"
    wait_for "$T/a/out.txt" 'Joined the match' 30
    sleep 25                                  # the host and A play

    address
    run b 100 "s5 $SHOT $WALK $SHOT $WALK $WALK $WALK $WALK" -name BOB -connect "$ADDR"
    wait_for "$T/b/out.txt" 'Joined the match' 30
    sleep 12                                  # all three play

    eval "kill -9 \$pid_a"                    # A's process dies
    wait_for "$T/host/out.txt" 'left the match' 30
    sleep 10                                  # the host and B go on

    address
    run a2 40 "s5 $WALK $WALK" -name ALICE -connect "$ADDR"
    wait_for "$T/a2/out.txt" 'Joined the match' 30
    sleep 22                                  # all three play again

    {
        echo "run: $T   mode: join   delay: $DELAY ms each way   host: $hostkind --latejoin $OPTS"
        report host a b a2
        h="$T/host/out.txt"
        players=1
        [ "${RR_HEADLESS:-0}" = 1 ] && players=0
        check "the host started the match alone" "$([ "$(count "$h" "Starting the match with $players player")" = 1 ] && echo 1)"
        check "three joins in the host's log (A, B, A again)" "$([ "$(count "$h" 'joined the match')" = 3 ] && echo 1)"
        check "A's leave in the host's log" "$([ "$(count "$h" 'left the match')" = 1 ] && echo 1)"
        for p in a b a2; do
            check "$p says it joined" "$([ "$(count "$T/$p/out.txt" 'Joined the match')" = 1 ] && echo 1)"
        done
        [ -f "$KEYS_LIB" ] && check "A and B played (two pictures each, taken 16 seconds apart, differ)" "$([ "$(moved a)" = 1 ] && [ "$(moved b)" = 1 ] && echo 1)"
        check "B saw A leave and come back" "$([ "$(count "$T/b/out.txt" 'left the match')" = 1 ] && [ "$(count "$T/b/out.txt" 'joined the match')" = 2 ] && echo 1)"
        # The match went on after A left: the leave was at some tick, and the
        # next pause (for A's second join) at a tick at least 5 seconds later.
        left=$(plain "$h" | sed -n 's/.*left the match at tick \([0-9]*\).*/\1/p' | tail -1)
        again=$(plain "$h" | sed -En 's/.*(ALICE comes into the match|Pausing) at tick ([0-9]+).*/\2/p' | tail -1)
        counts=$(plain "$h" | sed -n 's/.*Players now: \([0-9]*\).*/\1/p' | paste -sd, -)
        small=$((players + 1)); large=$((players + 2))
        check "player counts follow A joining, B joining, A leaving and A returning" \
              "$([ "$counts" = "$small,$large,$small,$large" ] && echo 1)"
        check "the match went on after A left (tick ${left:-?} to tick ${again:-?})" "$([ -n "$left" ] && [ -n "$again" ] && [ "$again" -ge $((left + 150)) ] && echo 1)"
        for p in host a b a2; do
            check "$p: no out-of-sync line" "$([ "$(count "$T/$p/out.txt" 'Out of sync')" = 0 ] && echo 1)"
        done
        check "no crash" "$([ "$(cat "$T"/*/out.txt | grep -a -c 'SIGSEGV\|SIGFPE\|SIGABRT\|SIGILL\|SIGBUS')" = 0 ] && echo 1)"
        [ "$DELAY" -gt 0 ] && cat "$T"/relay*.txt 2>/dev/null
    } | tee "$T/result.txt"
    ;;

desync)
    # shellcheck disable=SC2086
    run host 60 "s16 $WALK $WALK $WALK" -name HOST -server --startnow -port "$PORT" --latejoin --volume 1 --level 1 $OPTS
    wait_for "$T/host/out.txt" 'E1L1:' 30 || echo "the host did not start a level"
    sleep 5
    address
    RUN_ENV="RR_DESYNC_AT=300" run a 45 "s5 $WALK $WALK" -name ALICE -connect "$ADDR"
    wait_for "$T/a/out.txt" 'Joined the match' 30
    sleep 25
    {
        echo "run: $T   mode: desync (A spoils its random numbers at its tick 300)"
        report host a
        check "A joined" "$([ "$(count "$T/a/out.txt" 'Joined the match')" = 1 ] && echo 1)"
        check "A spoiled its random numbers" "$([ "$(count "$T/a/out.txt" 'RR_DESYNC_AT: spoiling')" = 1 ] && echo 1)"
        check "the host wrote the loss of sync" "$([ "$(count "$T/host/out.txt" 'Out of sync')" -ge 1 ] && echo 1)"
        check "A wrote the loss of sync" "$([ "$(count "$T/a/out.txt" 'Out of sync')" -ge 1 ] && echo 1)"
    } | tee "$T/result.txt"
    ;;

levels)
    END="RR_ENDLEVEL_AT=450"
    # shellcheck disable=SC2086
    RUN_ENV="$END" run host 95 "" -name HOST --headless -port "$PORT" --latejoin --volume 1 --level 1 $OPTS
    wait_for "$T/host/out.txt" 'E1L1:' 30 || echo "the host did not start a level"
    sleep 5
    address
    RUN_ENV="$END" run a 60 "s3 $WALK $WALK $WALK" -name ALICE -connect "$ADDR"
    wait_for "$T/host/out.txt" 'RR_ENDLEVEL_AT' 30
    sleep 3                                   # the score screen shows
    address
    RUN_ENV="$END" run b 80 "s3 $WALK $WALK $WALK $WALK" -name BOB -connect "$ADDR"
    wait_for "$T/b/out.txt" 'Joined the match' 40
    sleep 6
    eval "kill -9 \$pid_a"                    # A's process dies in the second level
    wait_for "$T/host/out.txt" 'left the match' 30
    sleep 40                                  # the second level ends, the third runs
    {
        echo "run: $T   mode: levels (the level ends 450 ticks after it starts)"
        report host a b
        h="$T/host/out.txt"
        check "the host started the level at least 3 times" "$([ "$(count "$h" 'E1L1:')" -ge 3 ] && echo 1)"
        check "the level was ended at least twice" "$([ "$(count "$h" 'RR_ENDLEVEL_AT: ending')" -ge 2 ] && echo 1)"
        check "two joins in the host's log" "$([ "$(count "$h" 'joined the match')" = 2 ] && echo 1)"
        check "a and b say they joined" "$([ "$(count "$T/a/out.txt" 'Joined the match')" = 1 ] && [ "$(count "$T/b/out.txt" 'Joined the match')" = 1 ] && echo 1)"
        check "A's leave in the host's log" "$([ "$(count "$h" 'left the match')" = 1 ] && echo 1)"
        check "B went through a level start after A left" "$(plain "$T/b/out.txt" | sed -n '/left the match/,$p' | grep -a -q 'E1L1:' && echo 1)"
        for p in host a b; do
            check "$p: no out-of-sync line" "$([ "$(count "$T/$p/out.txt" 'Out of sync')" = 0 ] && echo 1)"
        done
        check "no crash" "$([ "$(cat "$T"/*/out.txt | grep -a -c 'SIGSEGV\|SIGFPE\|SIGABRT\|SIGILL\|SIGBUS')" = 0 ] && echo 1)"
    } | tee "$T/result.txt"
    ;;

all)
    st=0
    "$0" join || st=1
    RR_DELAY=120 "$0" join || st=1
    "$0" desync || st=1
    "$0" levels || st=1
    "$0" together || st=1
    "$0" solo || st=1
    [ $st = 0 ] && echo "all passed" || echo "some FAILED"
    exit $st ;;

*)
    echo "usage: $0 [join|together|usermap|usermap-local|usermap-download|solo|desync|levels|all]"; exit 2 ;;
esac

if grep -q "FAIL" "$T/result.txt"; then echo "FAILED ($T)"; exit 1; fi
echo "passed ($T)"
