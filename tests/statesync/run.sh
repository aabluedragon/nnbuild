#!/usr/bin/env bash
# State sync (source/glue/nnbresync.h): the host's state of the match is the
# truth, in every game. A player whose state is not the host's gets the host's
# state and takes it in place; the match goes on. For each game a host runs a
# match and a player joins it, and then, one run per mode:
#
#   once    the player spoils its own random numbers once (NNB_DESYNC_AT). It
#           must be given the host's state, take it, and be in sync after it.
#   every   it spoils them every few seconds (NNB_DESYNC_EVERY): a game that
#           keeps going its own way. Every time it must be put right, the
#           later states as differences from the one before, and it must
#           still be in the match at the end.
#   reload  nothing is wrong, but the player asks for the state every second
#           and a half (NNB_RESYNC_TEST). Every load must leave it in sync:
#           this is the test of whether a state taken in place is the host's.
#   behind  the player's computer is too slow for the match for a while
#           (NNB_SLOW_TICK): it falls behind, asks for the state, jumps to
#           it, and must be in sync when it is fast again.
#   clean   nothing is wrong and nobody asks: no state may be sent.
#
# Since 1.0.40 a host sends its state to every player all the time (the state
# stream, tests/statestream), and none of this happens. The host here is told
# not to (--staterate=0), which is the match these runs are about.
#
#   NNB_DATA=$HOME/dev/build247/data tests/statesync/run.sh [game...] [mode...]
#
# Games: duke sw blood rr exhumed (default: all), and ionfury when NNB_FURY
# names a folder with fury.grp and fury.grpinfo. Modes: once every reload
# behind clean (default: all). Everything runs on this computer, with no window and
# no sound.
#
# Environment:
#   NNB_DATA  a folder with the free versions: duke3d-shareware/DUKE3D.GRP,
#             sw-shareware/SW.GRP, blood-shareware/, rr-demo/, exhumed-demo/
#   NNB_BIN   the program (default: nnbuild in this source tree)
#   WORK      where runs go (default $TMPDIR/nnb-statesync; a local disk is
#             better than a network one: the states are written to files)
#   SECS      how long the player stays (default 40)
#   HOSTOPT   more options for the host (--lockstep, say)
#   PORT_BASE the first UDP port used (default: a random one from 26000 on)
#   OTHERS    how many more players are in the match, with nothing wrong
#             (default 0). No state may be sent to them and they must stay in
#             sync: one player's repair is nobody else's business.
#   LINK      "<delay ms each way> [loss percent] [jitter ms]": the player
#             reaches the host through tests/sw/udp_delay.py, as over the
#             internet (LINK="60 2 20", say), not in no time at all
# Prints one line a run, PASS or FAIL, and exits 1 on a FAIL.
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
B="${NNB_BIN:-$ROOT/nnbuild}"
D="${NNB_DATA:?set NNB_DATA}"
WORK="${WORK:-${TMPDIR:-/tmp}/nnb-statesync}"
SECS="${SECS:-40}"
games=""; modes=""
for a in "$@"; do
    case $a in
        duke|sw|blood|rr|exhumed|ionfury) games="$games $a";;
        once|every|reload|behind|clean) modes="$modes $a";;
        *) echo "unknown: $a"; exit 2;;
    esac
done
games="${games:- duke sw blood rr exhumed}"
modes="${modes:- once every reload behind clean}"
fail=0
port=${PORT_BASE:-$((26000 + RANDOM % 2000))}
# A line that says a player's state differs from the host's.
SYNCRE='out of sync|desynchron|state differs'

link_data() {   # <game> <dir>
    case $1 in
        duke) ln -sf "$D/duke3d-shareware/DUKE3D.GRP" "$2/";;
        ionfury) ln -sf "${NNB_FURY:?set NNB_FURY}/fury.grp" "${NNB_FURY}/fury.grpinfo" "$2/";;
        sw) ln -sf "$D/sw-shareware/SW.GRP" "$2/";;
        blood) for f in "$D"/blood-shareware/*; do ln -sf "$f" "$2/"; done
               [ -f "$ROOT/eduke32.dat" ] && ln -sf "$ROOT/eduke32.dat" "$2/";;
        rr) for f in "$D"/rr-demo/*; do ln -sf "$f" "$2/"; done;;
        exhumed) for f in "$D"/exhumed-demo/*; do ln -sf "$f" "$2/"; done;;
    esac
}

# Lines of <file> after the last line matching <pattern> (all of it if none).
after_last() { awk -v pat="$1" '{ l[NR] = $0 } $0 ~ pat { last = NR } END { for (i = last + 1; i <= NR; i++) print l[i] }' "$2"; }

run() {   # <game> <mode>
    local g=$1 mode=$2 T host join env=""
    T="$WORK/$g-$mode-$(date +%H%M%S)"; rm -rf "$T"; mkdir -p "$T/host/home" "$T/player/home"
    link_data $g "$T/host"; link_data $g "$T/player"
    port=$((port + 12))
    local jp=$port relay=""
    if [ -n "$LINK" ]; then
        set -- $LINK
        jp=$((port + 2))
        python3 "$ROOT/tests/sw/udp_delay.py" $jp $port "$1" $((SECS + 20)) "${2:-0}" "${3:-0}" > "$T/relay.txt" 2>&1 &
        relay=$!
    fi
    local ma="-masteraddr 127.0.0.1:9"; [ $g = blood ] && ma=""
    # join_cmd <name> <own port> <host port>: sets join
    join_cmd() {
        case $g in
            duke)  join=(--game duke --skip-menu --skip-cinema -gamegrp DUKE3D.GRP -name $1 -net /p$2 /n0 127.0.0.1:$3);;
            ionfury) join=(--game ionfury --skip-menu --skip-cinema -gamegrp fury.grp -name $1 -net /p$2 /n0 127.0.0.1:$3);;
            sw)    join=(--game sw --gamegrp SW.GRP -nosetup -nologo -name $1 -net /p$2 /n0 127.0.0.1:$3);;
            blood) join=(--game blood --skip-menu -quick -client 127.0.0.1 -port $3 -pname $1);;
            rr)    join=(--game rr -nosetup -name $1 -connect 127.0.0.1:$3);;
            exhumed) join=(--game exhumed --skip-menu -name $1 -net /p$2 /n0 127.0.0.1:$3);;
        esac
    }
    case $g in
        duke)  host=(--game duke --skip-menu --skip-cinema -gamegrp DUKE3D.GRP -name SERVER -dedicated -startnow -v1 -l1 -net /p$port /n0:4);;
        ionfury) host=(--game ionfury --skip-menu --skip-cinema -gamegrp fury.grp -name SERVER -dedicated -startnow -v1 -l1 -net /p$port /n0:4);;
        sw)    host=(--game sw --gamegrp SW.GRP -nosetup -nologo --headless --startnow -name HOST
                     -autonet 0,0,0,1,0,0,0,3,0,1 -net /p$port /n0:4);;
        blood) host=(--game blood --skip-menu -quick --headless --startnow -server 8 -port $port -pname host
                     -mp_mode 1 -mp_level 1 1 -mp_dudes 0);;
        rr)    host=(--game rr -nosetup --headless -name HOST -server -port $port --startnow --latejoin --volume 1 --level 1);;
        exhumed) host=(--game exhumed --skip-menu --headless -name HOST --startnow --latejoin -net /p$port /n0:4);;
    esac
    case $mode in
        once) env="NNB_DESYNC_AT=${AT:-300}";;
        every) env="NNB_DESYNC_EVERY=${EVERY:-75}";;
        reload) env="NNB_RESYNC_TEST=${RELOAD:-45}";;
        behind) env="NNB_SLOW_TICK=${SLOW:-70,200,560}";;
    esac
    ( cd "$T/host" && HOME="$T/host/home" SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout $((SECS + 15)) \
        "$B" -usecwd $ma "${host[@]:0:2}" --staterate=0 $HOSTOPT "${host[@]:2}" < /dev/null > out.txt 2>&1 ) &
    local hostjob=$! jobs="" i
    sleep 8
    for i in $(seq 1 ${OTHERS:-0}); do
        mkdir -p "$T/other$i/home"; link_data $g "$T/other$i"
        join_cmd OTHER$i $((port + 3 + i)) $port
        ( cd "$T/other$i" && HOME="$T/other$i/home" SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout $((SECS + 6)) \
            "$B" -usecwd $ma "${join[@]}" < /dev/null > out.txt 2>&1; echo "exit $?" > "$T/other$i/status" ) &
        jobs="$jobs $!"
        sleep 6
    done
    join_cmd PLAYER $((port + 1)) $jp
    ( cd "$T/player" && HOME="$T/player/home" SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout $SECS \
        env $env "$B" -usecwd $ma "${join[@]}" < /dev/null > out.txt 2>&1; echo "exit $?" > "$T/player/status" ) &
    wait $hostjob $! $jobs
    [ -n "$relay" ] && kill $relay 2>/dev/null
    wait
    local H="$T/host/out.txt" P="$T/player/out.txt"
    local sent took tookP delta bad differH differP lateH lateP spoiled status
    sent=$(grep -ac 'State sync: .* gets the state of tick' "$H")
    took=$(grep -ac 'State sync: .* took the state of tick' "$H")
    tookP=$(grep -ac "State sync: took the host's state" "$P")
    delta=$(grep -ac 'State sync: .* as a difference' "$H")
    bad=$(( $(grep -aciE 'State sync: .*(could not use|never answered)' "$H") + $(grep -aciE 'State sync: .*could not be used' "$P") ))
    differH=$(grep -aciE "$SYNCRE" "$H"); differP=$(grep -aciE "$SYNCRE" "$P")
    lateH=$(after_last 'State sync: .* took the state of tick' "$H" | grep -aciE "$SYNCRE")
    lateP=$(after_last 'State sync: playing on from tick' "$P" | grep -aciE "$SYNCRE")
    spoiled=$(grep -ac 'NNB_DESYNC_AT\|NNB_DESYNC_EVERY\|DESYNC_AT' "$P")
    local behind; behind=$(grep -ac 'State sync: .* gets the state of tick .*(it fell behind)' "$H")
    status=$(cat "$T/player/status" 2>/dev/null)   # 124: it ran until the test ended it
    local why="" what="$sent states sent ($delta as differences), $took taken; differing: host $differH lines, player $differP"
    case $mode in
        once)
            [ "$spoiled" -eq 0 ] && why="the player never spoiled its game"
            [ -z "$why" ] && [ "$took" -lt 1 -o "$tookP" -lt 1 ] && why="the player was not given the host's state"
            [ -z "$why" ] && [ $((lateH + lateP)) -ne 0 ] && why="it differs again after taking the state";;
        every)
            [ "$spoiled" -lt 3 ] && why="the player spoiled its game only $spoiled times"
            [ -z "$why" ] && [ "$took" -lt 3 ] && why="only $took states were taken"
            [ -z "$why" ] && [ "$delta" -lt 1 ] && why="no state went as a difference";;
        reload)
            [ "$took" -lt 5 ] && why="only $took states were taken"
            [ -z "$why" ] && [ $((differH + differP)) -ne 0 ] && why="a state taken in place was not the host's";;
        behind)
            [ "$behind" -lt 1 ] && why="the player was not given the state for falling behind"
            [ -z "$why" ] && [ "$took" -lt 1 -o "$tookP" -lt 1 ] && why="the player did not take the state"
            [ -z "$why" ] && [ $((lateH + lateP)) -ne 0 ] && why="it differs after taking the state";;
        clean)
            [ "$sent" -ne 0 ] && why="a state was sent though nothing was wrong"
            [ -z "$why" ] && [ $((differH + differP)) -ne 0 ] && why="the match was not in sync";;
    esac
    [ -z "$why" ] && [ "$bad" -ne 0 ] && why="a state could not be used ($bad lines)"
    [ -z "$why" ] && [ "$status" != "exit 124" ] && why="the player left before the end ($status)"
    # The others: nothing sent to them, nothing differing on them, all there to the end.
    local o otherBad=0 otherDiffer=0
    for i in $(seq 1 ${OTHERS:-0}); do
        o=$(grep -aciE "$SYNCRE" "$T/other$i/out.txt"); otherDiffer=$((otherDiffer + o))
        [ "$(cat "$T/other$i/status" 2>/dev/null)" != "exit 124" ] && otherBad=$((otherBad + 1))
    done
    if [ ${OTHERS:-0} -gt 0 ]; then
        local toOthers; toOthers=$(grep -ac 'State sync: OTHER[0-9]* gets the state' "$H")
        what="$what; others: $toOthers states, $otherDiffer differing lines"
        [ -z "$why" ] && [ "$toOthers" -ne 0 ] && why="a state was sent to a player with nothing wrong"
        [ -z "$why" ] && [ "$otherDiffer" -ne 0 ] && why="another player lost sync"
        [ -z "$why" ] && [ "$otherBad" -ne 0 ] && why="another player left before the end"
    fi
    if [ -n "$why" ]; then echo "FAIL $g $mode: $why; $what ($T)"; fail=1
    else echo "PASS $g $mode: $what ($T)"; fi
}

for g in $games; do
    for m in $modes; do
        run $g $m
    done
done
exit $fail
