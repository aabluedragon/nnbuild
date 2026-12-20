#!/usr/bin/env bash
# Demos (source/glue/nnbdemo.h, source/nnbuild/NETCODE.md 4e): a match is
# recorded, and what the player makes of it must be the match again, tick by
# tick. For each game, one run per mode:
#
#   play    recorded alone, with a change of level where the game has a console
#           command for it, then played at its own speed and compared with every
#           state in the demo (NNB_DEMOVERIFY).
#   jumps   the same demo played fast, with jumps forward and back, pauses and
#           other speeds.
#   live    the match is streamed to a web server (server.py) while it is played
#           (--stream-demo) and watched from there at the same time, by someone
#           who comes when a third of it is over, on into the next map.
#   endless the same, from a server that sends it as one answer without an end.
#   file    the file that is being recorded is watched, without a server.
#   late    once the match is over, the stream's first file is played from its
#           beginning and then from somewhere in it.
#
#   NNB_DATA=$HOME/dev/build247/data tests/demo/run.sh [game...] [mode...]
#
# Games: duke sw blood rr exhumed (default: all), and ionfury when NNB_FURY
# names a folder with fury.grp and fury.grpinfo. Modes: default all. One or
# two programs run at a time, with no window and no sound.
#
# Environment:
#   NNB_DATA, NNB_FURY, NNB_BIN, WORK   as for tests/statestream/run.sh
#   SECS      how long is recorded (default 30)
#   SERVER    options for server.py: "--rate 300" (a slow line), "--noranges"
# Prints one line a run, PASS or FAIL, and exits 1 on a FAIL.
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
B="${NNB_BIN:-$ROOT/nnbuild}"
D="${NNB_DATA:?set NNB_DATA}"
WORK="${WORK:-${TMPDIR:-/tmp}/nnb-demo}"
SECS="${SECS:-30}"
games=""; modes=""
for a in "$@"; do
    case $a in
        duke|sw|blood|rr|exhumed|ionfury) games="$games $a";;
        play|jumps|live|endless|file|late) modes="$modes $a";;
        *) echo "unknown: $a"; exit 2;;
    esac
done
games="${games:- duke sw blood rr exhumed}"
modes="${modes:- play jumps live endless file late}"
PORT="${PORT:-8799}"; URL="http://127.0.0.1:$PORT"; server=""
trap '[ -n "$server" ] && kill $server 2> /dev/null' EXIT
need_server() {
    [ -n "$server" ] && return
    python3 "$HERE/server.py" "$WORK" $PORT $SERVER > "$WORK/server.log" 2>&1 & server=$!
    sleep 1
}
fail=0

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

# record <game> <folder> <options...>: a match played by itself (NNB_TESTWALK)
record() {
    local g=$1 T=$2; shift 2
    local args level=$((SECS / 2)) limit=$((SECS + 60))
    [ $g = sw ] && limit=$((SECS + 12))     # (it has no command to quit)
    case $g in
        duke) args=(--game duke --skip-menu --skip-cinema -nologo -gamegrp DUKE3D.GRP -v1 -l1 -s2); level="$level:map e1l2;";;
        ionfury) args=(--game ionfury --skip-menu --skip-cinema -gamegrp fury.grp -v1 -l1 -s2); level="$level:map maps/z1a2.map;";;
        sw) args=(--game sw --gamegrp SW.GRP -nosetup -nologo -level1); level="$level:changelevel 2;";;
        blood) args=(--game blood --skip-menu -quick -level 1 1); level="$level:changelevel 1 2;";;
        rr) args=(--game rr -nosetup --volume 1 --level 1); level="";;
        exhumed) args=(--game exhumed --skip-menu -map LEV1.MAP); level="";;       # (between levels it waits for a key)
    esac
    rm -rf "$T"; mkdir -p "$T/home"; link_data $g "$T"
    ( cd "$T" && HOME="$T/home" SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout $limit \
        env NNB_TESTWALK=4 NNB_TESTFIRE=1 NNB_TESTRESPAWN=1 NNB_DEMORECSECS=$SECS NNB_DEMORECCMD="$level$((SECS + 2)):quit" \
        "$B" -usecwd "${args[@]}" "$@" < /dev/null > out.txt 2>&1 )
}

# play <game> <folder> <demo> <steps>: one run of the player, in a folder of its own
play() {
    local g=$1 T=$2
    rm -rf "$T"; mkdir -p "$T/home"; link_data $g "$T"
    ( cd "$T" && HOME="$T/home" SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout $((SECS * 2 + 60)) \
        env NNB_DEMOVERIFY=$VERIFY NNB_DEMOTEST="$4" "$B" -usecwd "$3" < /dev/null > out.txt 2>&1; echo "exit $?" > status )
}

run() {   # <game> <mode>
    local g=$1 mode=$2 T="$WORK/$1-$2" R="$WORK/$1-match" demo steps VERIFY=0 why="" last ran differs least=$((SECS * 20)) recorder=""
    case $mode in
        play|jumps) [ -n "${recorded[$g]}" ] || { record $g "$R" --record; recorded[$g]=1; }
              demo="$R/demo0001.dmo";;
        late) R="$WORK/$g-live-match"; demo="$URL/$g-live-match/web/live.dmo"
              need_server
              [ -f "$R/web/live.dmo" ] || record $g "$R" --stream-demo "$URL/$g-live-match/web/live.dmo";;
        *)    R="$T-match"; least=$((SECS * 10))
              case $mode in
                  live) need_server; demo="$URL/$g-$mode-match/web/live.dmo";;
                  endless) need_server; demo="$URL/stream/$g-$mode-match/web/live.dmo";;
                  file) demo="$R/demo0001.dmo";;
              esac
              if [ $mode = file ]; then record $g "$R" --record & recorder=$!
              else record $g "$R" --stream-demo "$URL/$g-$mode-match/web/live.dmo" & recorder=$!; fi
              for i in $(seq 60); do [ -s "$R/demo0001.dmo" ] && break; sleep 0.5; done
              sleep $((SECS / 3));;
    esac
    case $mode in
        play) VERIFY=1; steps="wait:$((SECS * 1000 + 3000)),quit";;
        jumps) steps="wait:1000,seek:$((SECS * 2 / 3)),wait:500,seek:2,pause,wait:300,pause,speed:4,wait:1000,speed:32,wait:300,seek:$((SECS / 2)),wait:500,seek:1,speed:128,end,seek:$((SECS / 3)),speed:64,end,quit";;
        late) steps="wait:1000,seek:$((SECS / 4)),wait:500,seek:1,speed:64,wait:$((SECS * 150)),quit"; least=$((SECS * 10));;
        *) steps="wait:$((SECS * 1000)),quit";;
    esac
    if [ -z "$recorder" ] && ! ls "$R"/*.dmo > /dev/null 2>&1; then
        echo "FAIL $g $mode: nothing was recorded ($R)"; fail=1; return
    fi
    play $g "$T" "$demo" "$steps"
    [ -n "$recorder" ] && wait $recorder
    last=$(grep -a 'Demo: [0-9]* ticks run' "$T/out.txt" | tail -1 | sed 's/^.*Demo: //')
    ran=${last%% ticks run*}; differs=$(sed -n 's/^.* \([0-9]*\) ticks did not start.*$/\1/p' <<< "$last")
    [ "$(cat "$T/status")" != "exit 0" ] && why="the player ended with $(cat "$T/status")"
    [ -z "$why" ] && [ "${ran:-0}" -lt $least ] && why="only ${ran:-0} ticks were played"
    [ -z "$why" ] && [ "${differs:-1}" -ne 0 ] && why="what was played was not the match"
    if [ -n "$why" ]; then echo "FAIL $g $mode: $why; $last ($T)"; fail=1
    else echo "PASS $g $mode: $last"; fi
}

declare -A recorded
for g in $games; do
    for m in $modes; do
        run $g $m
    done
done
exit $fail
