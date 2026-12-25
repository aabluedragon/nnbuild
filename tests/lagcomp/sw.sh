#!/usr/bin/env bash
# Lag compensation in Shadow Warrior (source/glue/nnbrewind.h): a shot that
# hits at once is tried against where the shooter saw the other players, not
# where they have got to since. A host runs a deathmatch in one large empty
# room (swroom.py). One player runs in circles in it. Another reaches the host
# over a link with a delay, picks up the Uzi it starts on, turns towards the
# first as it is drawn on its own screen and fires, with the aiming help off.
# The host says of every shot whether it hit (NNB_REWINDLOG). Two runs: one as
# the game is, one with the host told --nolagcomp.
#
#   NNB_SW_FULL=<folder with the full SW.GRP> tests/lagcomp/sw.sh
#
# (The free episode cannot load a map of its own, and a player starts with a
# sword, fists and shurikens only: the guns lie about its four levels. Hence
# the full game.)
#
# Environment:
#   NNB_SW_FULL  a folder with the registered SW.GRP
#   NNB_BIN    the program (default: nnbuild in this source tree)
#   WORK       where runs go (default $TMPDIR/nnb-lagcomp)
#   SECS       how long the shooter stays (default 60)
#   DELAY      milliseconds each way between the shooter and the host (default 60)
#   LOSS, JITTER  percent of packets lost, and milliseconds more at random (default 0)
#   TARGET_STALL  period:duration in ms to pause updates to the moving target
#   SW_LEVEL   0 to 3 to compare shot recovery on a built-in shareware level
#   PORT_BASE  the first UDP port used (default: a random one from 38000 on)
#   HOSTOPT    more options for the host
#   MODES      "on off" (default), or one of them
# Counted are the Uzi's shots fired while the other player was in sight and
# between 800 and 6000 units away. Prints a line a run and then PASS or FAIL:
# with lag compensation at least half of those shots must hit and at least
# twice as many as without, nobody may have been told of a lost sync, and the
# host must have counted few ticks in which a player's game differed from its
# own (at most DIFFER, default 10).
#
#   NNB_REWINDLOG  what the host is told to say (default 1: a line a shot; 2:
#              also, once a second, what each player's input claims and what
#              it is allowed)
#
# What to expect (measured, 40 ticks a second, about 280 shots counted a run):
#
#   delay each way   hit, with   hit, without   how old the views were
#        20 ms       94 to 96%    18 to 21%        4.8 ticks
#        60 ms       94 to 97%    12 to 16%        7.8 to 8.5
#       100 ms       93 to 98%     8 to 12%        9.9 to 10.4
#       130 ms       93 to 94%     7 to 9%        13.0
#       150 ms       91 to 93%     8 to 10%       13.8 to 14.2 (15 is the most an input can say)
#   60 ms, LOSS=3 JITTER=20:  80 to 86%, 7 to 10% without, views 12.3 to 12.4
#   140 ms, JITTER=40:        93 to 94%, 9% without, views 14.7 to 14.9
#
# Without, it is not nothing as in Duke's test: the runner's circle is small,
# and while it runs towards the shooter or away from it, a shot at where it
# was seen still finds it. The log line of each shot also says how far beside
# the other player it was aimed, as that player stands now (some 600 to 1300
# units with a delay) and as it was tried (some 6 to 9; a player is a few
# hundred units wide).
#
# TARGET_STALL checks recovery even if the two players spawn out of sight.
# On a built-in level, compare each shot with the host's result. The hit
# rate threshold only makes sense in the generated open room.
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
source "$HERE/links.sh"
B="${NNB_BIN:-$ROOT/nnbuild}"
map=(-map lagroom.map)
if [[ -n ${SW_LEVEL:-} ]]; then
    [[ $SW_LEVEL =~ ^[0-3]$ ]] || { echo "SW_LEVEL must be 0 to 3" >&2; exit 2; }
    F="${NNB_SW_DATA:?set NNB_SW_DATA to a folder with SW.GRP}"
    map=()
    export NNB_TESTGIVE=1
    TARGET_STALL=${TARGET_STALL:-2800:680}
    MODES=on
else
    F="${NNB_SW_FULL:?set NNB_SW_FULL to a folder with the full SW.GRP}"
fi
WORK="${WORK:-${TMPDIR:-/tmp}/nnb-lagcomp}"
SECS="${SECS:-60}"
DELAY="${DELAY:-60}"
DIFFER="${DIFFER:-10}"
UZI=1797    # the tile the host's line names for the Uzi (ICON_UZI)
port=${PORT_BASE:-$((38000 + RANDOM % 1000))}
SYNCRE='out of sync|desynchron|state differs'
rate_on=; rate_off=; fail=0

run() {   # on|off
    local mode=$1 T opt="$HOSTOPT" d
    T="$WORK/sw-$mode-d$DELAY-$(date +%H%M%S)"; rm -rf "$T"
    [ $mode = off ] && opt="$opt --nolagcomp"
    port=$((port + 10))
    for d in host target shooter; do
        mkdir -p "$T/$d/home"
        ln -sf "$F/SW.GRP" "$T/$d/"
        [[ -n ${SW_LEVEL:-} ]] || python3 "$HERE/swroom.py" "$T/$d/lagroom.map"
    done
    # The aiming help is the host's to set for everybody.
    printf '[Options]\nAutoAim = 0\n' > "$T/host/voidsw.cfg"
    local -a links
    local target_port
    lagcomp_start_links
    local common=(--game sw --gamegrp SW.GRP -nosetup -nologo)
    ( cd "$T/host" && HOME="$T/host/home" SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout $((SECS + 22)) \
        env NNB_REWINDLOG=${NNB_REWINDLOG:-1} NNB_STREAMLOG=1 "$B" -usecwd -masteraddr 127.0.0.1:9 "${common[@]}" $opt --headless --startnow -name HOST \
        "${map[@]}" -autonet "0,${SW_LEVEL:-0},0,1,0,0,0,0,0,0" -net /p$port /n0:4 < /dev/null > out.txt 2>&1 ) &
    local hostjob=$!
    sleep 8
    ( cd "$T/target" && HOME="$T/target/home" SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout $((SECS + 8)) \
        env NNB_TESTWALK=4 NNB_TESTRESPAWN=1 NNB_STREAMLOG=1 NNB_REWINDLOG="${NNB_REWINDLOG:-${TARGET_STALL:+1}}" "$B" -usecwd -masteraddr 127.0.0.1:9 "${common[@]}" -name TARGET \
        -net /p$((port + 1)) /n0 127.0.0.1:$target_port < /dev/null > out.txt 2>&1 ) &
    local targetjob=$!
    sleep 6
    ( cd "$T/shooter" && HOME="$T/shooter/home" SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout $SECS \
        env NNB_TESTFACE=1 NNB_TESTWALK=3 NNB_TESTFIRE=1 NNB_TESTWEAPON=4 NNB_TESTRESPAWN=1 NNB_STREAMLOG=1 "$B" -usecwd -masteraddr 127.0.0.1:9 "${common[@]}" -name SHOOTER \
        -net /p$((port + 2)) /n0 127.0.0.1:$((port + 3)) < /dev/null > out.txt 2>&1 ) &
    wait $hostjob $targetjob $!
    lagcomp_finish_links
    # shots, hits, the sum of how old the views were, shots with players put back
    local counts
    counts=$(grep -a 'Lag compensation: tick' "$T/host/out.txt" | grep -a "shot tile $UZI," | awk '
        { for (i = 1; i <= NF; i++) { if ($i == "view") age = $(i + 1); if ($i == "nearest") dist = $(i + 1) }
          seen = ($0 ~ /in sight/); all++
          if (seen && dist >= 800 && dist <= 6000) { n++; ages += age; if ($0 ~ /: hit$/) h++; if ($0 !~ / 0 players put back/) back++ } }
        END { printf "%d %d %d %d %d", n, h, ages, back, all }')
    set -- $counts
    local n=${1:-0} h=${2:-0} ages=${3:-0} back=${4:-0} all=${5:-0} rate=0 lines differ
    [ "$n" -gt 0 ] && rate=$((h * 100 / n))
    lines=$(cat "$T"/*/out.txt | grep -aEic "$SYNCRE")
    differ=$(grep -a 'State stream: [0-9]* states (' "$T/host/out.txt" | tail -1 | sed -n 's/.*; \([0-9]*\) ticks of players differed.*/\1/p')
    echo "sw lag compensation $mode, ${DELAY} ms each way: $h of $n shots hit ($rate%), views $(awk -v a=$ages -v n=$n 'BEGIN { printf "%.1f", n ? a / n : 0 }') ticks old, $back with players put back; $all Uzi shots in all; ticks that differed on the host's count: ${differ:-?}; told of it: $lines lines ($T)"
    eval "rate_$mode=$rate; n_$mode=$n; back_$mode=$back; lines_$mode=$lines; differ_$mode=${differ:--1}"
}

for m in ${MODES:-on off}; do run $m; done
if [[ -n ${SW_LEVEL:-} ]]; then
    [[ $lines_on == 0 && $differ_on == 0 ]] || { echo "FAIL sw state checks" >&2; exit 1; }
    exit 0
fi
why=""
if [ -n "$rate_on" ]; then
    [ "${n_on:-0}" -ge 20 ] || why="$why; only ${n_on:-0} shots counted with lag compensation"
    [ "$rate_on" -ge 50 ] || why="$why; only $rate_on% hit with lag compensation"
    [ "${back_on:-0}" -gt 0 ] || why="$why; nobody was ever put back"
    [ "${lines_on:-0}" = 0 ] || why="$why; $lines_on lines about a lost sync"
    [ "${differ_on:--1}" -ge 0 ] && [ "$differ_on" -le "$DIFFER" ] || why="$why; ${differ_on} ticks differed on the host's count"
fi
if [ -n "$rate_off" ]; then
    [ "${n_off:-0}" -ge 20 ] || why="$why; only ${n_off:-0} shots counted with --nolagcomp"
    [ "${back_off:-0}" = 0 ] || why="$why; players were put back with --nolagcomp"
    [ "${lines_off:-0}" = 0 ] || why="$why; $lines_off lines about a lost sync with --nolagcomp"
    [ "${differ_off:--1}" -ge 0 ] && [ "$differ_off" -le "$DIFFER" ] || why="$why; ${differ_off} ticks differed on the host's count with --nolagcomp"
fi
if [ -n "$rate_on" ] && [ -n "$rate_off" ]; then
    [ "$rate_on" -ge $((rate_off * 2)) ] || why="$why; $rate_on% hit with it and $rate_off% without"
fi
if [ -n "$why" ]; then echo "FAIL sw lag compensation: ${why#; }"; exit 1; fi
echo "PASS sw lag compensation: ${rate_on:-?}% of the shots hit with it, ${rate_off:-?}% without"
