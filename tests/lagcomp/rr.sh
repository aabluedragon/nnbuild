#!/usr/bin/env bash
# Lag compensation in Redneck Rampage (source/glue/nnbrewind.h; the same test
# as run.sh, which is Duke's): a shot that hits at once is tried against where
# the shooter saw the other players, not where they have got to since. A host
# without a window runs a match in the game's first level. One player runs in
# circles. Another reaches the host over a link with a delay, turns towards
# the first as it is drawn on its own screen and fires its pistol, with no
# aiming help. The host says of every shot whether it hit (NNB_REWINDLOG). Two
# runs: one as the game is, one with the host told --nolagcomp.
#
#   NNB_DATA=<folder with rr-demo in it> tests/lagcomp/rr.sh
#
# The free demo of 1997 will do. It takes no map of its own (-map is for the
# full game, and a level is read from the game's own group file only), so
# there is no empty room as in Duke's test: the match is in the demo's one
# level, Taylor Town. Its deathmatch starts are streets apart, out of sight of
# each other, and the players here cannot find their way. So the match is
# cooperative, without enemies and with friendly fire on (the game's default):
# everybody starts in the same yard, some 9000 by 20000 units of open ground,
# and a shot hurts another player exactly as in a deathmatch.
#
# Environment:
#   NNB_RR_DATA  the folder with REDNECK.GRP (default $NNB_DATA/rr-demo)
#   NNB_BIN    the program (default: nnbuild in this source tree)
#   WORK       where runs go (default $TMPDIR/nnb-lagcomp)
#   SECS       how long the shooter stays (default 60)
#   DELAY      milliseconds each way between the shooter and the host (default 60)
#   LOSS, JITTER  percent of packets lost, and milliseconds more at random (default 0)
#   TARGET_STALL  period:duration in ms to pause updates to the moving target
#   PORT_BASE  the first UDP port used (default: a random one from 38000 on)
#   HOSTOPT    more options for the host
#   MODES      "on off" (default), or one of them
#   TILE       what is shot, as the log names it (default 1764, the pistol's shot)
#   MAXDIFFER  how many ticks of players may differ on the host's count (default 30)
# Counted are the pistol's shots fired while the other player was in sight and
# between 800 and 6000 units away. Prints a line a run and then PASS or FAIL:
# with lag compensation at least half of those shots must hit and at least
# twice as many as without, nobody may have been told of a lost sync, and the
# host, which compares every player's game with its own (NNB_STREAMLOG), may
# have counted only a few ticks that differed.
#
# The pistol is the weapon to test with: with the crosshair on somebody its
# shot goes dead straight, and with nobody in it the shot scatters a little.
# So without lag compensation a few shots still hit by chance.
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
source "$HERE/links.sh"
B="${NNB_BIN:-$ROOT/nnbuild}"
F="${NNB_RR_DATA:-${NNB_DATA:?set NNB_DATA (the folder with rr-demo in it) or NNB_RR_DATA}/rr-demo}"
[ -f "$F/REDNECK.GRP" ] || [ -f "$F/redneck.grp" ] || { echo "no REDNECK.GRP in $F"; exit 2; }
WORK="${WORK:-${TMPDIR:-/tmp}/nnb-lagcomp}"
SECS="${SECS:-60}"
DELAY="${DELAY:-60}"
TILE="${TILE:-1764}"
port=${PORT_BASE:-$((38000 + RANDOM % 1000))}
SYNCRE='out of sync|desynchron|state differs'
rate_on=; rate_off=; fail=0

run() {   # on|off
    local mode=$1 T opt="$HOSTOPT" d f
    T="$WORK/rr-$mode-d$DELAY-$(date +%H%M%S)"; rm -rf "$T"
    [ $mode = off ] && opt="$opt --nolagcomp"
    port=$((port + 10))
    for d in host target shooter; do
        mkdir -p "$T/$d/home"
        for f in "$F"/*; do ln -sf "$f" "$T/$d/"; done
    done
    echo "cl_autoaim 0" > "$T/shooter/autoexec.cfg"
    local -a links
    local target_port
    lagcomp_start_links
    ( cd "$T/host" && HOME="$T/host/home" SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout $((SECS + 22)) \
        env NNB_REWINDLOG=1 NNB_STREAMLOG=1 "$B" -usecwd -masteraddr 127.0.0.1:9 --game rr -nosetup --headless $opt -name HOST -server -port $port \
        --startnow --latejoin --coop 2 --monsters 0 < /dev/null > out.txt 2>&1 ) &
    local hostjob=$!
    sleep 8
    ( cd "$T/target" && HOME="$T/target/home" SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout $((SECS + 8)) \
        env NNB_TESTWALK=4 NNB_TESTRESPAWN=1 NNB_STREAMLOG=1 NNB_REWINDLOG="${NNB_REWINDLOG:-${TARGET_STALL:+1}}" "$B" -usecwd -masteraddr 127.0.0.1:9 --game rr -nosetup -name TARGET \
        -connect 127.0.0.1:$target_port < /dev/null > out.txt 2>&1 ) &
    local targetjob=$!
    sleep 6
    ( cd "$T/shooter" && HOME="$T/shooter/home" SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout $SECS \
        env NNB_TESTFACE=2 NNB_TESTWALK=3 NNB_TESTFIRE=1 NNB_TESTRESPAWN=1 NNB_STREAMLOG=1 "$B" -usecwd -masteraddr 127.0.0.1:9 --game rr -nosetup -name SHOOTER \
        -connect 127.0.0.1:$((port + 3)) < /dev/null > out.txt 2>&1 ) &
    wait $hostjob $targetjob $!
    lagcomp_finish_links
    # shots, hits, the sum of how old the views were, shots with players put back
    local counts
    counts=$(grep -a "Lag compensation: tick [0-9]* player [0-9]* shot tile $TILE," "$T/host/out.txt" | awk '
        { for (i = 1; i <= NF; i++) { if ($i == "view") age = $(i + 1); if ($i == "nearest") dist = $(i + 1) }
          seen = ($0 ~ /in sight/); all++
          if (seen && dist >= 800 && dist <= 6000) { n++; ages += age; if ($0 ~ /: hit$/) h++; if ($0 !~ / 0 players put back/) back++ } }
        END { printf "%d %d %d %d %d", n, h, ages, back, all }')
    set -- $counts
    local n=${1:-0} h=${2:-0} ages=${3:-0} back=${4:-0} all=${5:-0} rate=0 lines differ
    [ "$n" -gt 0 ] && rate=$((h * 100 / n))
    lines=$(cat "$T"/*/out.txt | grep -aEic "$SYNCRE")
    differ=$(grep -a 'State stream: [0-9]* states (' "$T/host/out.txt" | tail -1 | sed -n 's/.*; \([0-9]*\) ticks of players differed.*/\1/p')
    echo "rr lag compensation $mode, ${DELAY} ms each way: $h of $n shots hit ($rate%), views $(awk -v a=$ages -v n=$n 'BEGIN { printf "%.1f", n ? a / n : 0 }') ticks old, $back with players put back; $all shots in all; ticks that differed on the host's count: ${differ:-?}; told of it: $lines lines ($T)"
    eval "rate_$mode=$rate; n_$mode=$n; back_$mode=$back; lines_$mode=$lines; differ_$mode=${differ:-0}"
}

for m in ${MODES:-on off}; do run $m; done
why=""
if [ -n "$rate_on" ]; then
    [ "${n_on:-0}" -ge 20 ] || why="$why; only ${n_on:-0} shots counted with lag compensation"
    [ "$rate_on" -ge 50 ] || why="$why; only $rate_on% hit with lag compensation"
    [ "${back_on:-0}" -gt 0 ] || why="$why; nobody was ever put back"
    [ "${lines_on:-0}" = 0 ] || why="$why; $lines_on lines about a lost sync"
    [ "${differ_on:-0}" -le "${MAXDIFFER:-30}" ] || why="$why; $differ_on ticks differed on the host's count"
fi
if [ -n "$rate_off" ]; then
    [ "${back_off:-0}" = 0 ] || why="$why; players were put back with --nolagcomp"
    [ "${lines_off:-0}" = 0 ] || why="$why; $lines_off lines about a lost sync with --nolagcomp"
fi
if [ -n "$rate_on" ] && [ -n "$rate_off" ]; then
    [ "$rate_on" -ge $((rate_off * 2)) ] || why="$why; $rate_on% hit with it and $rate_off% without"
fi
if [ -n "$why" ]; then echo "FAIL rr lag compensation: ${why#; }"; exit 1; fi
echo "PASS rr lag compensation: ${rate_on:-?}% of the shots hit with it, ${rate_off:-?}% without"
