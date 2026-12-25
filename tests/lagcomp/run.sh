#!/usr/bin/env bash
# Lag compensation (source/glue/nnbrewind.h): a shot that hits at once is
# tried against where the shooter saw the other players, not where they have
# got to since. A host runs a deathmatch in one large empty room (room.py).
# One player runs in circles in it. Another reaches the host over a link with a
# delay, turns towards the first as it is drawn on its own screen and fires,
# with no aiming help. The host says of every shot whether it hit
# (NNB_REWINDLOG). Two runs: one as the game is, one with the host told
# --nolagcomp.
#
#   NNB_DUKE_FULL=<folder with the full DUKE3D.GRP> tests/lagcomp/run.sh
#
# (The free episode cannot load a map of its own, hence the full game.)
#
# Environment:
#   NNB_DUKE_FULL  a folder with the registered or Atomic DUKE3D.GRP
#   NNB_BIN    the program (default: nnbuild in this source tree)
#   WORK       where runs go (default $TMPDIR/nnb-lagcomp)
#   SECS       how long the shooter stays (default 60)
#   DELAY      milliseconds each way between the shooter and the host (default 60)
#   LOSS, JITTER  percent of packets lost, and milliseconds more at random (default 0)
#   TARGET_STALL  period:duration in ms to pause updates to the moving target
#   PORT_BASE  the first UDP port used (default: a random one from 38000 on)
#   HOSTOPT    more options for the host
#   MODES      "on off" (default), or one of them
# Counted are the shots fired while the other player was in sight and between
# 800 and 6000 units away. Prints a line a run and then PASS or FAIL: with lag
# compensation at least half of those shots must hit and at least twice as
# many as without, and nobody may have been told of a lost sync.
#
# What to expect (measured, Duke, 30 ticks a second): without lag compensation
# none of the shots hit at any delay, the runner is a body's width further on
# by the time the shot is played. With it: 96% at 20 ms each way, 79 to 86% at
# 60 ms, 100% at 100 ms, 77% at 150 ms, and 57 to 82% at 60 ms with LOSS=3
# JITTER=20. The log line of each shot also says how far beside the other
# player it was aimed, as that player stands now and as it was tried.
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
source "$HERE/links.sh"
B="${NNB_BIN:-$ROOT/nnbuild}"
F="${NNB_DUKE_FULL:?set NNB_DUKE_FULL to a folder with the full DUKE3D.GRP}"
WORK="${WORK:-${TMPDIR:-/tmp}/nnb-lagcomp}"
SECS="${SECS:-60}"
DELAY="${DELAY:-60}"
port=${PORT_BASE:-$((38000 + RANDOM % 1000))}
SYNCRE='out of sync|desynchron|state differs'
rate_on=; rate_off=; fail=0

run() {   # on|off
    local mode=$1 T opt="$HOSTOPT" d
    T="$WORK/duke-$mode-d$DELAY-$(date +%H%M%S)"; rm -rf "$T"
    [ $mode = off ] && opt="$opt --nolagcomp"
    port=$((port + 10))
    for d in host target shooter; do
        mkdir -p "$T/$d/home"
        ln -sf "$F/DUKE3D.GRP" "$T/$d/"
        python3 "$HERE/room.py" "$T/$d/lagroom.map"
    done
    echo "cl_autoaim 0" > "$T/shooter/autoexec.cfg"
    local -a links
    local target_port
    lagcomp_start_links
    local common=(--game duke --skip-menu --skip-cinema -gamegrp DUKE3D.GRP)
    ( cd "$T/host" && HOME="$T/host/home" SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout $((SECS + 22)) \
        env NNB_REWINDLOG=1 NNB_STREAMLOG=1 "$B" -usecwd -masteraddr 127.0.0.1:9 "${common[@]}" $opt -name SERVER -dedicated -startnow \
        -map lagroom.map -net /p$port /n0:4 < /dev/null > out.txt 2>&1 ) &
    local hostjob=$!
    sleep 8
    ( cd "$T/target" && HOME="$T/target/home" SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout $((SECS + 8)) \
        env NNB_TESTWALK=4 NNB_TESTRESPAWN=1 NNB_STREAMLOG=1 NNB_REWINDLOG="${NNB_REWINDLOG:-${TARGET_STALL:+1}}" "$B" -usecwd -masteraddr 127.0.0.1:9 "${common[@]}" -name TARGET \
        -net /p$((port + 1)) /n0 127.0.0.1:$target_port < /dev/null > out.txt 2>&1 ) &
    local targetjob=$!
    sleep 6
    ( cd "$T/shooter" && HOME="$T/shooter/home" SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout $SECS \
        env NNB_TESTFACE=2 NNB_TESTWALK=3 NNB_TESTFIRE=1 NNB_TESTRESPAWN=1 NNB_STREAMLOG=1 "$B" -usecwd -masteraddr 127.0.0.1:9 "${common[@]}" -name SHOOTER \
        -net /p$((port + 2)) /n0 127.0.0.1:$((port + 3)) < /dev/null > out.txt 2>&1 ) &
    wait $hostjob $targetjob $!
    lagcomp_finish_links
    # shots, hits, the sum of how old the views were, shots with players put back
    local counts
    counts=$(grep -a 'Lag compensation: tick' "$T/host/out.txt" | awk '
        { for (i = 1; i <= NF; i++) { if ($i == "view") age = $(i + 1); if ($i == "nearest") dist = $(i + 1); if ($i == "ticks" && $(i + 2) == "") ; }
          seen = ($0 ~ /in sight/); all++
          if (seen && dist >= 800 && dist <= 6000) { n++; ages += age; if ($0 ~ /: hit$/) h++; if ($0 !~ / 0 players put back/) back++ } }
        END { printf "%d %d %d %d %d", n, h, ages, back, all }')
    set -- $counts
    local n=${1:-0} h=${2:-0} ages=${3:-0} back=${4:-0} all=${5:-0} rate=0 lines differ
    [ "$n" -gt 0 ] && rate=$((h * 100 / n))
    lines=$(cat "$T"/*/out.txt | grep -aEic "$SYNCRE")
    differ=$(grep -a 'State stream: [0-9]* states (' "$T/host/out.txt" | tail -1 | sed -n 's/.*; \([0-9]*\) ticks of players differed.*/\1/p')
    echo "duke lag compensation $mode, ${DELAY} ms each way: $h of $n shots hit ($rate%), views $(awk -v a=$ages -v n=$n 'BEGIN { printf "%.1f", n ? a / n : 0 }') ticks old, $back with players put back; $all shots in all; ticks that differed on the host's count: ${differ:-?}; told of it: $lines lines ($T)"
    eval "rate_$mode=$rate; n_$mode=$n; back_$mode=$back; lines_$mode=$lines"
}

for m in ${MODES:-on off}; do run $m; done
why=""
if [ -n "$rate_on" ]; then
    [ "${n_on:-0}" -ge 20 ] || why="$why; only ${n_on:-0} shots counted with lag compensation"
    [ "$rate_on" -ge 50 ] || why="$why; only $rate_on% hit with lag compensation"
    [ "${back_on:-0}" -gt 0 ] || why="$why; nobody was ever put back"
    [ "${lines_on:-0}" = 0 ] || why="$why; $lines_on lines about a lost sync"
fi
if [ -n "$rate_off" ]; then
    [ "${back_off:-0}" = 0 ] || why="$why; players were put back with --nolagcomp"
    [ "${lines_off:-0}" = 0 ] || why="$why; $lines_off lines about a lost sync with --nolagcomp"
fi
if [ -n "$rate_on" ] && [ -n "$rate_off" ]; then
    [ "$rate_on" -ge $((rate_off * 2)) ] || why="$why; $rate_on% hit with it and $rate_off% without"
fi
if [ -n "$why" ]; then echo "FAIL duke lag compensation: ${why#; }"; exit 1; fi
echo "PASS duke lag compensation: ${rate_on:-?}% of the shots hit with it, ${rate_off:-?}% without"
