#!/usr/bin/env bash
# Lag compensation in Exhumed (source/glue/nnbrewind.h, source/exhumed/src/
# nnbnet.cpp): a shot that hits at once is tried against where the shooter saw
# the other players, not where they have got to since. The same test as
# run.sh (Duke), on the free demo's level: a host that only watches, one
# player who runs in circles where the level starts, and another who reaches
# the host over a link with a delay, turns towards the first as it is drawn on
# its own screen and fires the M-60. The host says of every shot whether it
# hit (NNB_REWINDLOG). Two runs: one as the game is, one with the host told
# --nolagcomp.
#
#   NNB_DATA=<folder with exhumed-demo/> tests/lagcomp/exhumed.sh
#
# The classic game helps every shot of the pistol and the M-60 to a target:
# what is nearest the middle of the shooter's screen is named in its input and
# is hit without any trace, however old the view. NNB_TESTNOAIM=1 forces
# manual aim regardless of the shooter's settings so the shots are traced.
#
# Environment:
#   NNB_DATA   where the free game data is (default ~/dev/build247/data)
#   NNB_BIN    the program (default: nnbuild in this source tree)
#   WORK       where runs go (default $TMPDIR/nnb-lagcomp)
#   SECS       how long the shooter stays (default 60)
#   DELAY      milliseconds each way between the shooter and the host (default 60)
#   LOSS, JITTER  percent of packets lost, and milliseconds more at random (default 0)
#   TARGET_STALL  period:duration in ms to pause updates to the moving target
#   PORT_BASE  the first UDP port used (default: a random one from 38000 on)
#   HOSTOPT    more options for the host
#   MODES      "on off" (default), or one of them
#   WEAPON     the shooter's weapon key (default 3, the M-60; 2 is the pistol)
#              4 tests delayed flamethrower kill credit and respawn in a small arena
#   RESPAWN_DELAY  target waits this many ticks before use. At 75 check that
#                  a full death animation never turns the target into a mummy.
# Counted are the shots of that weapon fired while the other player was in
# sight and between 800 and 6000 units away (the shooter starts with the sword
# alone and swings it until the testing aid has given it the rest). Prints a
# line a run and then PASS or FAIL: with lag compensation at least half of
# those shots must hit and at least twice as many as without, and nobody may
# have been told of a lost sync.
#
# What to expect (measured, 30 ticks a second, a player runs about 250 units
# a tick): without lag compensation 0 to 1% of the shots hit, the runner is
# 1700 to 2000 units further on by the time the shot is played. With it: 95
# to 98% at 60 ms each way (views 7 to 8 ticks old), 89 to 97% at 100 ms
# (9 to 10 ticks). The misses are the first shots after the runner's new life:
# where it was before is forgotten then. The log line of each shot also says
# how far beside the other player it went, as that player stands now and as it
# was tried (0 for a shooter who has turned to its target).
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
source "$HERE/links.sh"
B="${NNB_BIN:-$ROOT/nnbuild}"
D="${NNB_DATA:-$HOME/dev/build247/data}"
WORK="${WORK:-${TMPDIR:-/tmp}/nnb-lagcomp}"
SECS="${SECS:-60}"
DELAY="${DELAY:-60}"
port=${PORT_BASE:-$((38000 + RANDOM % 1000))}
SYNCRE='out of sync|desynchron|state differs'
rate_on=; rate_off=; fail=0
[ -d "$D/exhumed-demo" ] || { echo "FAIL exhumed lag compensation: no exhumed-demo in $D (set NNB_DATA)"; exit 1; }

run() {   # on|off
    local mode=$1 T opt="$HOSTOPT" d f
    T="$WORK/exhumed-$mode-d$DELAY-$(date +%H%M%S)"; rm -rf "$T"
    [ $mode = off ] && opt="$opt --nolagcomp"
    port=$((port + 10))
    for d in host target shooter; do
        mkdir -p "$T/$d/home"
        for f in "$D"/exhumed-demo/*; do
            # Keep generated maps out of the installation.
            [[ ${WEAPON:-3} == 4 && ${f##*/} == maps ]] && continue
            ln -sf "$f" "$T/$d/"
        done
    done
    local -a arena=()
    local target_walk=4 shooter_walk=3 respawn=${RESPAWN_DELAY:-1} shooter_respawn=1
    if [[ ${WEAPON:-3} == 4 ]]; then
        mkdir -p "$T/host/maps"
        python3 "$HERE/room.py" "$T/host/maps/fire.map" --exhumed-fire || exit 1
        arena=(-map maps/fire.map)
        target_walk=0 shooter_walk=0 respawn=85 shooter_respawn=85
    fi
    local -a links
    local target_port
    lagcomp_start_links
    local common=(-usecwd -masteraddr 127.0.0.1:9 --game exhumed --skip-menu)
    ( cd "$T/host" && HOME="$T/host/home" SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout $((SECS + 32)) \
        env NNB_REWINDLOG=1 NNB_STREAMLOG=1 "$B" "${common[@]}" $opt --headless -name HOST --startnow --latejoin \
        "${arena[@]}" -net /p$port /n0:4 < /dev/null > out.txt 2>&1 ) &
    local hostjob=$!
    sleep 8
    ( cd "$T/target" && HOME="$T/target/home" SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout $((SECS + 14)) \
        env NNB_TESTWALK=$target_walk NNB_TESTRESPAWN=$respawn NNB_STREAMLOG=1 NNB_REWINDLOG="${NNB_REWINDLOG:-${TARGET_STALL:+1}}" "$B" "${common[@]}" -name TARGET \
        -net /p$((port + 1)) /n0 127.0.0.1:$target_port < /dev/null > out.txt 2>&1 ) &
    local targetjob=$!
    sleep 10
    ( cd "$T/shooter" && HOME="$T/shooter/home" SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout $SECS \
        env NNB_TESTFACE=2 NNB_TESTWALK=$shooter_walk NNB_TESTFIRE=1 NNB_TESTRESPAWN=$shooter_respawn NNB_TESTGUNS=1 NNB_TESTWEAPON="${WEAPON:-3}" NNB_TESTNOAIM=1 \
        NNB_STREAMLOG=1 "$B" "${common[@]}" -name SHOOTER \
        -net /p$((port + 2)) /n0 127.0.0.1:$((port + 3)) < /dev/null > out.txt 2>&1 ) &
    wait $hostjob $targetjob $!
    lagcomp_finish_links
    if [[ ${WEAPON:-3} == 4 ]]; then
        local victim="$T/target/out.txt" attacker="$T/shooter/out.txt"
        # Check the first spawn after death, before nearby dropped weapons
        # can be picked up again. The same arena supplies real items at both starts.
        grep -aqE 'life: before map [0-9]+ weapons 3 ammo 66 items 1 selected 0 magic 100 keys 4096 clips 6,60' "$victim" &&
        ! grep -a 'life: spawn ' "$victim" | grep -qv 'weapons 1 ammo 0 items 0 selected -1 magic 0 keys 0 clips 6,0' &&
        [[ $(grep -ac 'life: spawn ' "$victim") -ge 3 ]] &&
        grep -aqE 'life: use action (17|18) weapon 9 mummy 0 score 0' "$victim" &&
        [[ $(grep -acE 'life: respawn hp [1-9][0-9]* weapon [0-7] mummy 0 score 0' "$victim") -ge 2 ]] &&
        grep -aqE 'life: score 2$' "$attacker" &&
        ! grep -aqE 'life: .*mummy 1|life: .*score -' "$victim" &&
        ! grep -aiqE "$SYNCRE" "$T"/*/out.txt ||
            { echo "FAIL delayed fire kill or respawn ($T)"; exit 1; }
        echo "PASS two delayed fire kills credited to the shooter and two respawns with fresh inventories ($T)"
        return
    fi
    # shots, hits, the sum of how old the views were, shots with players put back
    local counts
    counts=$(grep -a "Lag compensation: tick .* shot tile $((${WEAPON:-3} - 1))," "$T/host/out.txt" | awk '
        { for (i = 1; i <= NF; i++) { if ($i == "view") age = $(i + 1); if ($i == "nearest") dist = $(i + 1) }
          seen = ($0 ~ /in sight/); all++
          if (seen && dist >= 800 && dist <= 6000) { n++; ages += age; if ($0 ~ /: hit$/) h++; if ($0 !~ / 0 players put back/) back++ } }
        END { printf "%d %d %d %d %d", n, h, ages, back, all }')
    set -- $counts
    local n=${1:-0} h=${2:-0} ages=${3:-0} back=${4:-0} all=${5:-0} rate=0 lines differ
    [ "$n" -gt 0 ] && rate=$((h * 100 / n))
    lines=$(cat "$T"/*/out.txt | grep -aEic "$SYNCRE")
    differ=$(grep -a 'State stream: [0-9]* states (' "$T/host/out.txt" | tail -1 | sed -n 's/.*; \([0-9]*\) ticks of players differed.*/\1/p')
    echo "exhumed lag compensation $mode, ${DELAY} ms each way: $h of $n shots hit ($rate%), views $(awk -v a=$ages -v n=$n 'BEGIN { printf "%.1f", n ? a / n : 0 }') ticks old, $back with players put back; $all shots in all; ticks that differed on the host's count: ${differ:-?}; told of it: $lines lines ($T)"
    eval "rate_$mode=$rate; n_$mode=$n; back_$mode=$back; lines_$mode=$lines"
    if [[ $mode == on && ${RESPAWN_DELAY:-1} -ge 75 ]]; then
        local log="$T/target/out.txt"
        grep -aqE 'life: use action (17|18) weapon 9 mummy 0 score 0' "$log" &&
        grep -aqE 'life: respawn hp [1-9][0-9]* weapon [0-7] mummy 0 score 0' "$log" &&
        ! grep -aqE 'life: .*mummy 1' "$log" || { echo "FAIL delayed respawn in $log"; exit 1; }
    fi
}

if [[ ${WEAPON:-3} == 4 ]]; then run on; exit; fi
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
if [ -n "$why" ]; then echo "FAIL exhumed lag compensation: ${why#; }"; exit 1; fi
echo "PASS exhumed lag compensation: ${rate_on:-?}% of the shots hit with it, ${rate_off:-?}% without"
