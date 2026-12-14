#!/usr/bin/env bash
# Blood: state sync (source/glue/nnbresync.h, network.cpp) in a match with
# monsters, with players that walk and fire, checked against the whole state.
#
# tests/statesync/run.sh tests every game the same way, by the game's own
# check of every eighth frame. In Blood that check covers the players and one
# stream of random numbers, and its match has no monsters. A state that a
# player takes in place has to be the host's in everything, though: what each
# monster is thinking, which frame of its animation it is at, how fast things
# fly. So here a co-op match runs with monsters, host and player walk and fire
# (scripted keys), both write checksums of the whole state after every tick
# (BLOOD_SYNCDUMP, see README.md), and the two files are compared.
#
#   BLOOD_DATA=/path/to/blood tests/blood/statesync.sh [mode...]
#
#   reload  nothing is wrong, but the player asks for the host's state every
#           second and a half (NNB_RESYNC_TEST). After every load the whole
#           state must be the host's at every tick (default)
#   every   the player spoils its random numbers every 2.5 seconds, those the
#           monsters and the weapons use (NNB_DESYNC_EVERY): its game really
#           goes another way. The host's state must put it right every time,
#           the later ones as differences from the one before
#   once    the player spoils them once (NNB_DESYNC_AT); one state must put
#           it right
#   behind  the player's computer is too slow for the match for a while
#           (NNB_SLOW_TICK): it falls behind, asks, and jumps to the host's
#           state, which is ahead of it. From there on its whole state must
#           be the host's. (Not with HOSTOPT=--lockstep: there the match
#           waits for the slow one, and nobody falls behind.)
#   clean   nothing is wrong and nobody asks: no state may be sent
#   leave   as reload, and the other player's program is killed on the way:
#           it leaves the match at a tick, and a state from before that tick
#           can not be played on from after it. Such a state may be refused
#           (the next one is whole); the player must be the host's again
#   all     all of them, and the three below
#
# Three machines play: the host, ALICE, who gets the host's states, and BOB,
# who gets none and must not notice: the host writes its state down while the
# match runs, and BOB's whole state must stay the host's all the same.
#
# Since 1.0.40 a host sends its state to every player all the time (the state
# stream, source/glue/nnbstream.h), and none of the above happens. For those
# modes the host is told not to (--staterate=0). These are about the stream:
#
#   stream        nothing is wrong. ALICE and BOB must take the host's state
#                 several times a second, and after every one of them the
#                 whole state must be the host's at every tick: a state taken
#                 in place ten times a second may change nothing
#   streamevery   as "every": ALICE's game really goes another way every 2.5
#                 seconds. The next state puts it right within a few ticks,
#                 nobody is told, and BOB does not notice
#   streambehind  as "behind": ALICE falls behind, jumps to the host's newest
#                 state, and from there on her whole state must be the host's
#
# Environment:
#   NNB_BIN     the program (default: nnbuild in this source tree)
#   BLOOD_DATA  a folder with the game's files (BLOOD.RFF ...); the shareware game will do
#   WORK        where runs go (default: a folder under $TMPDIR or /tmp)
#   BLOOD_PORT  the host's UDP port (default: a random one)
#   BLOOD_OPTS  the host's game options (default "-mp_mode 0 -mp_dudes 1 -mp_level 1 4":
#               co-op with monsters on the fourth level, where some are awake from the start)
#   HOSTOPT     more options for the host (--lockstep, say)
#   SECS        how long host and player play together (default 40)
# Prints one line a mode, PASS or FAIL, with the folder of the run. Exit status 1 on a FAIL.
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
B="${NNB_BIN:-$ROOT/nnbuild}"
DATA="${BLOOD_DATA:?set BLOOD_DATA to a folder with BLOOD.RFF (the shareware game will do)}"
WORK="${WORK:-${TMPDIR:-/tmp}/nnb-blood}"
PORT="${BLOOD_PORT:-$((31000 + RANDOM % 900))}"
OPTS="${BLOOD_OPTS:--mp_mode 0 -mp_dudes 1 -mp_level 1 4}"
SECS="${SECS:-40}"
LIMIT=$((SECS + 80))    # no game of a test lives longer than this many seconds, whatever happens to the script

modes="$*"; modes="${modes:-reload}"
if [ "$modes" = all ]; then
    modes="reload every once behind clean leave stream streamevery streambehind"
    case " $HOSTOPT " in *" --lockstep "*) modes="reload every once clean leave stream streamevery";; esac
fi

# The list of AI states the state holds numbers of has to match the sources.
"$ROOT/source/blood/aistates.sh" --check || exit 1
mkdir -p "$WORK"
[ "$WORK/sdlkeys.so" -nt "$HERE/../menus/sdlkeys.c" ] || gcc -shared -fPIC -O1 -o "$WORK/sdlkeys.so" "$HERE/../menus/sdlkeys.c" \
    $(sdl2-config --cflags 2>/dev/null || echo -I/usr/include/SDL2) -lSDL2 -lpthread || exit 1
pids=()
cleanup() { for p in "${pids[@]}"; do pkill -KILL -P "$p" 2>/dev/null; kill "$p" 2>/dev/null; done; pids=(); }
trap cleanup EXIT

# Walk, fire, turn, and press "use" now and then (it opens doors and brings a
# dead player back): the game's own keys when it has no settings file.
KEYS=""
for i in $(seq 1 $((LIMIT / 8 + 1))); do
    KEYS="$KEYS hold:W:1.5 hold:Mouse1:1.2 hold:Right:0.5 hold:W:1 hold:E:0.3 hold:Mouse1:1 hold:Left:0.8 hold:W:1.2"
done

# start <folder> <more environment or ""> <options...>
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
stopall() { for p in "${pids[@]}"; do pkill -TERM -P "$p" 2>/dev/null; done; sleep 1; cleanup; }
# waitlog <folder> <text> <seconds>: until the game's output has the text
waitlog() {
    local n=0
    until grep -a -q -e "$2" "$T/$1/out.txt" 2>/dev/null; do
        sleep 0.25; n=$((n + 1))
        if [ $n -ge $(($3 * 4)) ]; then echo "  !! no \"$2\" from $1 after $3 s"; return 1; fi
    done
}
count() { local n; n=$(grep -a -c -i -E -e "$2" "$T/$1/out.txt" 2>/dev/null); echo "${n:-0}"; }
# streamnum <folder> <text after the number>: a count from the player's last line of the stream's own (NNB_STREAMLOG)
streamnum() {
    local n; n=$(grep -a 'State stream: [0-9]* states came' "$T/$1/out.txt" 2>/dev/null | tail -1 | grep -o "[0-9]* $2" | head -1 | grep -o '^[0-9]*')
    echo "${n:-0}"
}
expect() { # <what> <got> <test, e.g. -eq 0>
    local what="$1" got="$2"; shift 2
    if [ "$got" "$@" ] 2>/dev/null; then echo "  ok    $what: $got"; else echo "  FAIL  $what: $got (expected $*)"; fail=1; fi
}

bad=0
for mode in $modes; do
    case $mode in
        reload) env="NNB_RESYNC_TEST=45";;
        every)  env="NNB_DESYNC_EVERY=75";;
        once)   env="NNB_DESYNC_AT=300";;       # its tick 300: ten seconds after the player came in
        behind) env="NNB_SLOW_TICK=70,200,560";; # 70 ms more a tick, from tick 200 to tick 560
        clean)  env="";;
        leave)  env="NNB_RESYNC_TEST=45";;
        stream) env="";;
        streamevery)  env="NNB_DESYNC_EVERY=75";;
        streambehind) env="NNB_SLOW_TICK=70,200,560";;
        *) echo "unknown mode: $mode"; exit 2;;
    esac
    # The state stream is the host's default; the modes about state sync alone
    # tell it not to. With it, every machine logs the stream's counts.
    case $mode in
        stream*) rate=""; log="NNB_STREAMLOG=1";;
        *)       rate="--staterate=0"; log="";;
    esac
    PORT=$((PORT + 1)); fail=0
    T="$WORK/statesync-$mode-$(date +%H%M%S)-$PORT"; mkdir -p "$T"
    echo "== $mode: co-op with monsters ($OPTS $rate $HOSTOPT), ${env:-nothing spoiled}; port $PORT"
    start host "$log" -server 4 --startnow -port "$PORT" -pname HOST $OPTS $rate $HOSTOPT
    waitlog host "level .* started" 20 || fail=1
    sleep 6                                     # the host plays alone: the monsters wake up
    start a "$log $env" -client 127.0.0.1 -port "$PORT" -pname ALICE
    waitlog host "player 1 (ALICE) is in the match" 30 || fail=1
    start b "$log" -client 127.0.0.1 -port "$PORT" -pname BOB
    waitlog host "player 2 (BOB) is in the match" 30 || fail=1
    if [ $mode = leave ]; then
        sleep $((SECS / 3))
        pkill -KILL -P "$(cat "$T/b/pid")"      # the host has to notice, and takes it out of the match at a tick
        wait "$(cat "$T/b/pid")" 2>/dev/null
        waitlog host "player 2 (BOB) left the game" 25 || fail=1
        waitlog a "player 2 (BOB) left the game" 10 || fail=1
        sleep $((SECS * 2 / 3))
    else
        sleep "$SECS"
    fi
    alive=$(pgrep -P "$(cat "$T/a/pid")" -c)
    stopall

    sent=$(count host 'State sync: .* gets the state of tick')
    took=$(count host 'State sync: .* took the state of tick')
    delta=$(count host 'State sync: .* as a difference')
    unused=$(( $(count host 'State sync: .*(could not use|never answered)') + $(count a 'State sync: .*could not be used') ))
    spoiled=$(count a 'NNB_DESYNC_AT|NNB_DESYNC_EVERY|DESYNC_AT')
    lost=$(( $(count host 'out of sync') + $(count a 'out of sync') ))
    out=$(python3 "$HERE/syncdiff.py" "$T/host/syncdump.txt" "$T/a/syncdump.txt")
    common=$(echo "$out" | sed -n 's/^\([0-9]*\) ticks in common.*/\1/p'); common=${common:-0}
    differ=$(echo "$out" | sed -n 's/.*, \([0-9]*\) different.*/\1/p'); differ=${differ:-$common}
    outb=$(python3 "$HERE/syncdiff.py" "$T/host/syncdump.txt" "$T/b/syncdump.txt"); rcb=$?
    # How many monsters were after somebody at once, at most, and for how many
    # ticks any was: a level where they all sleep would prove nothing.
    hunting=$(sed -n 's/.* monsters=[0-9]*,\([0-9]*\).*/\1/p' "$T/host/syncdump.txt" | sort -n | tail -1); hunting=${hunting:-0}
    hunted=$(grep -c ' monsters=[0-9]*,[1-9]' "$T/host/syncdump.txt")

    expect "ALICE still in the match at the end (1 = yes)" "$alive" -eq 1
    # (Each refusal is a line on the host and one on the player.)
    if [ $mode = leave ]; then expect "lines about a state that could not be used" "$unused" -le 4
    else expect "lines about a state that could not be used" "$unused" -eq 0; fi
    expect "ticks host and ALICE wrote checksums of" "$common" -ge $((SECS * 20))
    expect "the whole state of BOB, who gets no state, against the host's (status of syncdiff.py; $outb)" $rcb -eq 0
    expect "loss-of-sync lines of BOB" "$(count b 'out of sync')" -eq 0
    expect "states BOB took (state sync)" "$(count b "State sync: took the host's state")" -eq 0
    expect "monsters after somebody at once, at most" "$hunting" -ge 2
    expect "ticks with a monster after somebody" "$hunted" -ge $((SECS * 10))
    python3 "$HERE/syncdiff.py" --moved "$T/a/syncdump.txt" 1 > /dev/null || { echo "  FAIL  ALICE did not walk"; fail=1; }
    case $mode in
        reload|leave)
            expect "states taken" "$took" -ge 5
            expect "loss-of-sync lines" "$lost" -eq 0
            expect "ticks at which the whole state differs ($out)" "$differ" -eq 0;;
        every)
            expect "times the player spoiled its game" "$spoiled" -ge 3
            expect "states taken" "$took" -ge 3
            expect "states sent as differences" "$delta" -ge 1
            # It differs from each spoiling to the tick of the state that puts it right.
            expect "ticks at which the whole state differs, percent of $common ($out)" $((differ * 100 / (common + 1))) -le 40;;
        once)
            expect "times the player spoiled its game" "$spoiled" -ge 1
            expect "states taken" "$took" -ge 1
            expect "states taken" "$took" -le 2
            expect "ticks at which the whole state differs ($out)" "$differ" -ge 1
            expect "ticks at which the whole state differs" "$differ" -le 90;;
        behind)
            expect "states sent for falling behind" "$(count host 'gets the state of tick .*\(it fell behind\)')" -ge 1
            expect "states taken" "$took" -ge 1
            expect "loss-of-sync lines" "$lost" -eq 0
            expect "ticks at which the whole state differs ($out)" "$differ" -eq 0;;
        clean)
            expect "states sent" "$sent" -eq 0
            expect "loss-of-sync lines" "$lost" -eq 0
            expect "ticks at which the whole state differs ($out)" "$differ" -eq 0;;
        stream*)
            # What the stream counted itself: the last line of each player's.
            taken=$(grep -a 'State stream: [0-9]* states came' "$T/a/out.txt" | tail -1 | sed -n 's/.*in all \([0-9]*\) taken.*/\1/p'); taken=${taken:-0}
            takenb=$(grep -a 'State stream: [0-9]* states came' "$T/b/out.txt" | tail -1 | sed -n 's/.*in all \([0-9]*\) taken.*/\1/p'); takenb=${takenb:-0}
            expect "states of the stream ALICE took" "$taken" -ge $((SECS * 5))
            expect "states of the stream BOB took" "$takenb" -ge $((SECS * 5))
            expect "states of the stream that could not be used (ALICE, BOB)" $(( $(streamnum a bad) + $(streamnum b bad) )) -eq 0
            expect "lines about a key that could not be used" \
                $(( $(count host 'State stream: .*(could not be used|never answered)') + $(count a 'State stream: .*could not be used') + $(count b 'State stream: .*could not be used') )) -eq 0
            expect "states sent on asking (state sync)" "$sent" -eq 0
            expect "loss-of-sync lines" "$lost" -eq 0
            expect "ticks of BOB's that differed from the host's (the game's own check)" "$(streamnum b "ticks differed from the host's")" -eq 0
            case $mode in
                stream)
                    expect "ticks of ALICE's that differed from the host's (the game's own check)" "$(streamnum a "ticks differed from the host's")" -eq 0
                    expect "ticks at which the whole state differs ($out)" "$differ" -eq 0;;
                streamevery)
                    expect "times the player spoiled its game" "$spoiled" -ge 3
                    # It differs from each spoiling to the next state: a few ticks of 75.
                    expect "ticks at which the whole state differs, percent of $common ($out)" $((differ * 100 / (common + 1))) -le 10;;
                streambehind)
                    expect "times ALICE jumped to the host's newest state" "$(streamnum a jumps)" -ge 1
                    expect "ticks of ALICE's that differed from the host's (the game's own check)" "$(streamnum a "ticks differed from the host's")" -eq 0
                    expect "ticks at which the whole state differs ($out)" "$differ" -eq 0;;
            esac;;
    esac
    case $mode in
        stream*)
            sed 's/\x1b\[[0-9;]*m//g' "$T/a/out.txt" | grep -a "State stream: [0-9]* states came" | tail -1 | cut -c1-260 | sed 's/^/   ALICE /'
            sed 's/\x1b\[[0-9;]*m//g' "$T/host/out.txt" | grep -a "State stream: [0-9]* states (" | tail -1 | cut -c1-260 | sed 's/^/   host  /'
            if [ $fail -eq 0 ]; then echo "PASS blood statesync $mode: $taken states taken by ALICE, $takenb by BOB ($T)"
            else echo "FAIL blood statesync $mode ($T)"; bad=1; fi
            continue;;
    esac
    sed 's/\x1b\[[0-9;]*m//g' "$T/host/out.txt" | grep -a "State sync" | cut -c1-170 | sed -n '1,4p;$p' | sed 's/^/   /'
    if [ $fail -eq 0 ]; then echo "PASS blood statesync $mode: $sent states sent ($delta as differences), $took taken ($T)"
    else echo "FAIL blood statesync $mode ($T)"; bad=1; fi
done
exit $bad
