#!/usr/bin/env bash
# Blood: joining a match that is already running, leaving it and coming back.
# Runs the game with no display and reads its logs. See README.md.
#
#   NNB_BIN=/path/to/nnbuild BLOOD_DATA=/path/to/blood tests/blood/latejoin.sh [test] [delay]
#
#   test:   join     a host starts alone; A joins, B joins, A is killed and joins again (default)
#           lockstep repeat join with a lockstep host
#           first    a headless host starts with A; B joins the running match
#           desync   A spoils its random numbers after it joined: the loss of sync must be reported
#                    (by a host that does not send its state all the time, --staterate=0)
#           levels   a host with no window and nobody at it; the level ends every 3 seconds;
#                    A joins on the statistics screen, B some levels later
#           plain    a match that starts with both players present; nobody joins later
#           broadcast   a broadcast host and a player using the default mode
#           masterslave a running master/slave match and a player set to broadcast
#           single   a single-player game
#           quit     a host whose own player only watches (as the build247 servers);
#                    A joins and leaves with the menu's END GAME, B joins and QUITs
#           rename   A and B in a match; A changes its name in the console (name RENAMED):
#                    the host and B must show the new name at once, not at A's next spawn
#           all      all tests including join with 100 ms delay
#   delay:  for "join": milliseconds each way between every player and the host (default 0)
#
# Environment:
#   NNB_BIN     the program (default: nnbuild in this source tree)
#   BLOOD_DATA  a folder with the game's files (BLOOD.RFF ...); the shareware game will do
#   WORK        where runs go (default: a folder under $TMPDIR or /tmp)
#   BLOOD_PORT  the host's UDP port; the delays use the two ports after it (default: a random one)
#   BLOOD_OPTS  more options for the host of "join" and packet-mode tests (default: "-mp_dudes 1", monsters on)
# Prints a summary and the folder of the run. Exit status 0: everything was as expected.
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
B="${NNB_BIN:-$ROOT/nnbuild}"
DATA="${BLOOD_DATA:?set BLOOD_DATA to a folder with BLOOD.RFF (the shareware game will do)}"
WORK="${WORK:-${TMPDIR:-/tmp}/nnb-blood}"
PORT="${BLOOD_PORT:-$((31000 + RANDOM % 900))}"
HOSTOPTS="${BLOOD_OPTS:--mp_dudes 1}"
LIMIT=240       # no game of a test lives longer than this many seconds, whatever happens to the script

test="${1:-join}"; delay="${2:-0}"
if [ "$test" = all ]; then
    bad=0
    for t in "join 0" "lockstep 0" "join 100" "first" "desync" "levels" "plain" "broadcast" "masterslave" "single" "quit" "rename"; do
        "$0" $t || bad=1
    done
    exit $bad
fi

mkdir -p "$WORK"
[ "$WORK/sdlkeys.so" -nt "$HERE/../menus/sdlkeys.c" ] || gcc -shared -fPIC -O1 -o "$WORK/sdlkeys.so" "$HERE/../menus/sdlkeys.c" \
    $(sdl2-config --cflags 2>/dev/null || echo -I/usr/include/SDL2) -lSDL2 -lpthread || exit 1
T="$WORK/$test$delay-$(date +%H%M%S)-$PORT"    # the port keeps two runs started together apart
mkdir -p "$T"
pids=()
cleanup() { for p in "${pids[@]}"; do pkill -KILL -P "$p" 2>/dev/null; kill "$p" 2>/dev/null; done; }
trap cleanup EXIT

# Walk (W), fire (the left mouse button), turn, and press "use" (E) now and then, which
# brings a dead player back. These are the game's own keys when it has no
# settings file, as in a fresh folder.
KEYS=""
for i in 1 2 3 4 5 6 7 8 9 10; do
    KEYS="$KEYS hold:W:1.5 hold:Mouse1:1.2 hold:Right:0.5 hold:W:1 hold:E:0.3 hold:Mouse1:1 hold:Left:0.8 hold:W:1.2"
done

# start <folder> <more environment or ""> <options...>
# One game with no display, scripted keys, and state checksums in syncdump.txt.
start() {
    local d="$T/$1" more="$2"; shift 2
    mkdir -p "$d/home"
    for f in "$DATA"/*.[Rr][Ff][Ff] "$DATA"/*.[Aa][Rr][Tt] "$DATA"/*.[Dd][Aa][Tt] "$DATA"/*.[Ii][Nn][Ii]; do
        [ -f "$f" ] && ln -sf "$f" "$d/"
    done
    # The key helper goes into the game only (the inner env), not into "timeout".
    ( cd "$d" && HOME="$d/home" exec env -u DISPLAY -u WAYLAND_DISPLAY SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy \
        timeout -s KILL "$LIMIT" env LD_PRELOAD="$WORK/sdlkeys.so" NNB_KEYS="s2 $KEYS" BLOOD_SYNCDUMP=1 $more \
        "$B" --game blood -usecwd -nosetup -quick "$@" < /dev/null > out.txt 2>&1 ) &
    echo $! > "$d/pid"
    pids+=($!)
}
# The game itself is the child of the "timeout" that start remembers.
killhard() { pkill -KILL -P "$(cat "$T/$1/pid")"; }
stopall()  { for p in "${pids[@]}"; do pkill -TERM -P "$p" 2>/dev/null; done; sleep 1; cleanup; }
# waitlog <folder> <text> <seconds> [times]: until the game's output has the text (that many times)
waitlog() {
    local n=0
    until [ "$(grep -a -c -e "$2" "$T/$1/out.txt" 2>/dev/null)" -ge "${4:-1}" ] 2>/dev/null; do
        sleep 0.25; n=$((n + 1))
        if [ $n -ge $(($3 * 4)) ]; then echo "  !! no \"$2\" from $1 after $3 s"; return 1; fi
    done
}
ticks()   { local n; n=$(grep -c '^L=' "$T/$1/syncdump.txt" 2>/dev/null); echo "${n:-0}"; }
desyncs() { local n; n=$(grep -a -i -c "out of sync" "$T/$1/out.txt" 2>/dev/null); echo "${n:-0}"; }
# The address a player connects to: the host, or a delay in front of it.
via() { # <number of the delay: 1 or 2>
    if [ "$delay" -gt 0 ]; then echo "-client 127.0.0.1 -port $((PORT + $1))"; else echo "-client 127.0.0.1 -port $PORT"; fi
}

fail=0
expect() { # <what> <got> <test, e.g. -eq 0>
    local what="$1" got="$2"; shift 2
    if [ "$got" "$@" ] 2>/dev/null; then echo "  ok    $what: $got"; else echo "  FAIL  $what: $got (expected $*)"; fail=1; fi
}
same() { # <folder> <folder>: the two machines' checksums for the level times both have
    local out; out=$(python3 "$HERE/syncdiff.py" "$T/$1/syncdump.txt" "$T/$2/syncdump.txt"); local rc=$?
    if [ $rc -eq 0 ]; then echo "  ok    state of $1 and $2: $out"; else echo "  FAIL  state of $1 and $2: $out"; fail=1; fi
}
moved() { # <folder> <player number>
    local out; out=$(python3 "$HERE/syncdiff.py" --moved "$T/$1/syncdump.txt" "$2"); local rc=$?
    if [ $rc -eq 0 ]; then echo "  ok    player $2 walked ($1): $out"; else echo "  FAIL  player $2 did not move ($1): $out"; fail=1; fi
}

case "$test" in
first)
    echo "== first: a headless host waits for A; B joins later; port $PORT"
    start host "" --headless --latejoin -server 4 -port "$PORT" -pname SERVER -mp_mode 1 -mp_dudes 0
    waitlog host "hosting 4 player slots" 15 || fail=1
    expect "levels started before the first client" "$(grep -a -c 'Blood net: level .* started' "$T/host/out.txt")" -eq 0
    start a "" -auto -client 127.0.0.1 -port "$PORT" -pname ALICE
    waitlog host "Blood net: level .* started" 20 || fail=1
    waitlog a "Blood net: level .* started" 20 || fail=1
    start b "" -auto -client 127.0.0.1 -port "$PORT" -pname BOB
    waitlog host "(BOB) is in the match" 30 || fail=1
    for _ in {1..20}; do
        [ "$(ticks b)" -gt 0 ] && break
        sleep 0.25
    done
    stopall
    for d in host a; do expect "levels started by $d" "$(grep -a -c 'Blood net: level .* started' "$T/$d/out.txt")" -eq 1; done
    for d in host a b; do
        expect "loss-of-sync lines of $d" "$(desyncs "$d")" -eq 0
        expect "ticks simulated by $d" "$(ticks "$d")" -gt 0
        expect "ticks with a server body on $d" "$(grep -ac ' p0=' "$T/$d/syncdump.txt" 2>/dev/null || true)" -eq 0
        expect "ticks with a player body on $d" "$(grep -acE ' p[1-7]=' "$T/$d/syncdump.txt" 2>/dev/null || true)" -gt 0
    done
    ;;
join|lockstep)
    if [ "$test" = lockstep ]; then
        HOSTOPTS="$HOSTOPTS --lockstep"
    fi
    echo "== $test: host alone, A joins, B joins, A is killed and joins again; delay $delay ms each way; port $PORT"
    if [ "$delay" -gt 0 ]; then
        python3 "$HERE/udp_delay.py" $((PORT + 1)) "$PORT" "$delay" "$LIMIT" > "$T/delay1.txt" & pids+=($!)
        python3 "$HERE/udp_delay.py" $((PORT + 2)) "$PORT" "$delay" "$LIMIT" > "$T/delay2.txt" & pids+=($!)
    fi
    start host "" -server 4 --startnow -port "$PORT" -pname HOST $HOSTOPTS
    waitlog host "level .* started" 20 || fail=1
    sleep 11                                    # the match runs alone, with things moving
    expect "ticks the host ran alone" "$(ticks host)" -ge 300
    start a "" $(via 1) -pname ALICE
    waitlog host "player 1 (ALICE) is in the match" 30 || fail=1
    sleep 20                                    # host and A play
    start b "" $(via 2) -pname BOB
    waitlog host "player 2 (BOB) is in the match" 30 || fail=1
    sleep 8                                     # host, A and B play
    killhard a
    echo "  A killed; the host has to notice and go on with B"
    waitlog host "player 1 (ALICE) left the game" 25 || fail=1
    waitlog b "player 1 (ALICE) left the game" 10 || fail=1
    n1=$(ticks host); sleep 4; n2=$(ticks host)
    expect "ticks the host ran in 4 s after A was gone" $((n2 - n1)) -ge 90
    start a2 "" $(via 1) -pname ALICE
    waitlog host "player 1 (ALICE) is in the match" 30 2 || fail=1
    sleep 10                                    # all three play
    stopall
    expect "joins the host completed" "$(grep -a -c "is in the match" "$T/host/out.txt")" -eq 3
    for d in host a b a2; do expect "loss-of-sync lines of $d" "$(desyncs $d)" -eq 0; done
    same host a; same host b; same host a2; same b a2
    moved a 1; moved b 2; moved a2 1; moved host 0
    ;;
desync)
    echo "== desync: A joins, then spoils its random numbers; the loss of sync must be reported; port $PORT"
    # (The host is told not to send its state all the time: with that state
    # stream, the default since 1.0.40, a difference is gone with the next
    # state and nothing is reported. See statesync.sh, "streamevery".)
    start host "" -server 4 --startnow -port "$PORT" -pname HOST $HOSTOPTS --staterate=0
    waitlog host "level .* started" 20 || fail=1
    sleep 6
    start a "BLOOD_DESYNC_AT=480" -client 127.0.0.1 -port "$PORT" -pname ALICE      # level time 480: 16 s into the level
    waitlog host "player 1 (ALICE) is in the match" 30 || fail=1
    waitlog a "BLOOD_DESYNC_AT" 30 || fail=1
    sleep 6
    stopall
    expect "loss-of-sync lines of the host" "$(desyncs host)" -ge 1
    expect "loss-of-sync lines of A" "$(desyncs a)" -ge 1
    out=$(python3 "$HERE/syncdiff.py" "$T/host/syncdump.txt" "$T/a/syncdump.txt"); rc=$?
    expect "the checksums differ too (status of syncdiff.py; $out)" $rc -eq 1
    ;;
levels)
    echo "== levels: a host with no window and no keys, the level ends every 3 s; A and B join on the way; port $PORT"
    END="BLOOD_ENDLEVEL_AT=90"                  # level time 90: three seconds; every machine gets it
    KEYS_ALL="$KEYS"; KEYS="s1"                 # nobody is at the host
    start host "$END" --headless -server 4 --startnow -port "$PORT" -pname spectator -mp_spectating
    KEYS="$KEYS_ALL"
    waitlog host "BLOOD_ENDLEVEL_AT" 30 || fail=1       # the first level has ended: the statistics screen is up
    start a "$END" -client 127.0.0.1 -port "$PORT" -pname ALICE
    waitlog host "player 1 (ALICE) is in the match" 40 || fail=1
    waitlog host "level e1m4 started" 60 || fail=1
    start b "$END" -client 127.0.0.1 -port "$PORT" -pname BOB
    waitlog host "player 2 (BOB) is in the match" 40 || fail=1
    waitlog host "level e1m1 started" 90 2 || fail=1    # past the last level of the episode, and round again
    sleep 2
    stopall
    expect "joins the host completed" "$(grep -a -c "is in the match" "$T/host/out.txt")" -eq 2
    expect "levels the host started" "$(grep -a -c "level .* started" "$T/host/out.txt")" -ge 8
    for d in host a b; do expect "loss-of-sync lines of $d" "$(desyncs $d)" -eq 0; done
    same host a; same host b; same a b
    ;;
plain|broadcast|masterslave)
    echo "== $test: check both players use the host's input format; port $PORT"
    hostmode=()
    playermode=()
    if [ "$test" = broadcast ]; then
        hostmode=(-broadcast)
    elif [ "$test" = masterslave ]; then
        hostmode=(-masterslave --startnow)
        playermode=(-broadcast)
    fi
    start host "" -server 2 -auto -port "$PORT" -pname HOST $HOSTOPTS "${hostmode[@]}"
    sleep 2
    start a "" -client 127.0.0.1 -port "$PORT" -pname ALICE "${playermode[@]}"
    waitlog host "level .* started" 30 || fail=1
    if [ "$test" = masterslave ]; then
        waitlog host "player 1 (ALICE) is in the match" 30 || fail=1
        waitlog a "using the host's master/slave packet mode" 10 || fail=1
    else
        waitlog a "level .* started" 30 || fail=1
    fi
    sleep 20
    stopall
    for d in host a; do expect "loss-of-sync lines of $d" "$(desyncs $d)" -eq 0; done
    expect "ticks the host ran" "$(ticks host)" -ge 450
    expect "ticks the client ran" "$(ticks a)" -ge 450
    same host a
    moved host 0; moved a 1
    ;;
single)
    echo "== single: a single-player game"
    start solo "" -nodemo -level 1 1
    sleep 10
    stopall
    expect "ticks the game ran" "$(ticks solo)" -ge 200
    moved solo 0
    ;;
quit)
    # A player who left a match where only the host's watching player remained
    # went on as if somebody else had left: no quit, and a view of its own
    # removed player (a weather.cpp or gameutil.cpp assertion), up to 1.0.29.
    echo "== quit: host watches; A joins and ends the game from the menu, B joins and quits; port $PORT"
    start host "" -server 8 --startnow -port "$PORT" -pname spectator -mp_spectating -mp_mode 1 -mp_dudes 0
    waitlog host "level .* started" 20 || fail=1
    # Escape opens the menu (NEW GAME, OPTIONS, SAVE GAME, LOAD GAME, HELP,
    # CREDITS, END GAME, QUIT); Y answers the question.
    menu() { local k="hold:W:2 hold:Mouse1:1 s1 key:Escape s1.5"; for _ in $(seq 1 "$1"); do k="$k key:Down s0.3"; done; echo "$k key:Enter s1.5 key:Y"; }
    KEYS="$(menu 6)" start a "" -client 127.0.0.1 -port "$PORT" -pname ALICE
    waitlog host "player 1 (ALICE) left the game" 40 || fail=1
    sleep 4
    expect "A still running at the menu after END GAME (1 = yes)" "$(pgrep -P "$(cat "$T/a/pid")" -c)" -eq 1
    KEYS="$(menu 7)" start b "" -client 127.0.0.1 -port "$PORT" -pname BOB
    waitlog host "player 1 (BOB) left the game" 40 || fail=1
    sleep 4
    expect "B gone after QUIT (0 = gone)" "$(pgrep -P "$(cat "$T/b/pid")" -c)" -eq 0
    stopall
    for d in a b; do expect "assertions in $d" "$(grep -a -c "Assertion failed" "$T/$d/out.txt")" -eq 0; done
    for d in host a b; do expect "loss-of-sync lines of $d" "$(desyncs $d)" -eq 0; done
    ;;
rename)
    # Up to 1.0.32 a new name counted only from the player's next spawn: the
    # host and the others went on showing the old one (the whole profile waited
    # for the spawn, as its game settings must).
    echo "== rename: A and B play; A renames itself in the console; port $PORT"
    start host "" -server 8 --startnow -port "$PORT" -pname spectator -mp_spectating -mp_mode 1 -mp_dudes 0
    waitlog host "level .* started" 20 || fail=1
    KEYS="hold:W:2 s1" start b "" -client 127.0.0.1 -port "$PORT" -pname BOB
    waitlog host "(BOB) is in the match" 40 || fail=1
    # Grave opens the console; the name; Enter; Grave closes it.
    KEYS="hold:W:2 s8 key:Grave s1 type:name key:Space type:RENAMED s0.3 key:Enter s1 key:Grave hold:W:1 s20" \
        start a "" -client 127.0.0.1 -port "$PORT" -pname ALICE
    waitlog host "(ALICE) is in the match" 40 || fail=1
    waitlog host "(ALICE) is now RENAMED" 30 || fail=1
    waitlog b "(ALICE) is now RENAMED" 5 || fail=1
    expect "A's own name (1 = changed)" "$(grep -a -c 'you are now "RENAMED"' "$T/a/out.txt")" -ge 1
    stopall
    for d in host a b; do expect "loss-of-sync lines of $d" "$(desyncs $d)" -eq 0; done
    ;;
*)
    echo "unknown test: $test"; exit 2
    ;;
esac

for d in "$T"/*/; do
    [ -f "$d/out.txt" ] || continue
    echo "-- $(basename "$d"):"
    sed 's/\x1b\[[0-9;]*m//g' "$d/out.txt" | grep -a -i "Blood net\|out of sync\|BLOOD_DESYNC\|Lost connection\|Client connected\|signal: SIG[SF]\|error" \
        | grep -a -v "OpenGL\|notblood.sf2" | cut -c1-170 | tail -n 14 | sed 's/^/   /'
done
[ $fail -eq 0 ] && echo "PASS $test $delay ($T)" || echo "FAIL $test $delay ($T)"
exit $fail
