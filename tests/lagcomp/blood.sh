#!/usr/bin/env bash
# Lag compensation in Blood (source/glue/nnbrewind.h, source/blood/src/network.cpp):
# a shot that hits at once is tried against where the shooter saw the other
# players, not where they have got to since. As run.sh does it for Duke: a
# host runs a bloodbath in one large empty room (blood_room.py), everybody
# with all weapons in hand. One player runs in circles in it. Another reaches
# the host over a link with a delay, takes the tommy gun, turns towards the
# first as it is drawn on its own screen and fires, with no aiming help. The
# host says of every shot whether it hit (NNB_REWINDLOG). Two runs: one as the
# game is, one with the host told --nolagcomp.
#
#   NNB_DATA=<folder with blood-shareware/> tests/lagcomp/blood.sh
#
# The free game will do: it loads a map of its own, and players can hurt each
# other in it.
#
# Environment:
#   NNB_DATA   a folder with blood-shareware/ in it (BLOOD.RFF ...); or
#   BLOOD_DATA the folder with the game's files itself
#   NNB_BIN    the program (default: nnbuild in this source tree)
#   WORK       where runs go (default $TMPDIR/nnb-lagcomp)
#   SECS       how long the shooter stays (default 60)
#   DELAY      milliseconds each way between the shooter and the host (default 60)
#   LOSS, JITTER  percent of packets lost, and milliseconds more at random (default 0)
#   TARGET_STALL  period:duration in ms to pause updates to the moving target
#   PORT_BASE  the first UDP port used (default: a random one from 38000 on)
#   HOSTOPT    more options for the host
#   MODES      "on off" (default), or one of them
#   WEAPON     the shooter's weapon (default 4, the tommy gun; 3 is the shotgun,
#              whose every pellet is a shot here). 5 (napalm), 8 (Tesla)
#              and 9 (life leech) compare actual launches on all peers.
#   ALTFIRE=1  check the charged Tesla shot or splitting napalm ball
#   AKIMBO=1   give players Guns Akimbo at their starts
#   BLOOD_CLIENT_DATA  optionally use another installation on the shooter
#   SHOT_FRAME_MS      add this much display time per frame on the shooter
#   AIM=1      the shooter keeps the game's aiming help, which is on unless a
#              player turns it off (default here: off, cl_autoaim 0)
# Counted are the shots fired while the other player was in sight and between
# 800 and 4000 units away (the shooter keeps 1300 to 2600 from it), up to the
# moment the shooter's program is stopped: for some ticks after it the host
# goes on holding its fire button, and nobody aims those shots. Prints a
# line a run and then PASS or FAIL: with lag compensation at least half of
# those shots must hit and at least twice as many as without, and nobody may
# have been told of a lost sync.
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
source "$HERE/links.sh"
B="${NNB_BIN:-$ROOT/nnbuild}"
F="${BLOOD_DATA:-${NNB_DATA:?set NNB_DATA to a folder with blood-shareware/ in it, or BLOOD_DATA to the folder with BLOOD.RFF}/blood-shareware}"
WORK="${WORK:-${TMPDIR:-/tmp}/nnb-lagcomp}"
SECS="${SECS:-60}"
DELAY="${DELAY:-60}"
port=${PORT_BASE:-$((38000 + RANDOM % 1000))}
SYNCRE='out of sync|desynchron|state differs'
rate_on=; rate_off=; fail=0
projectile=0
fire=1
case ${WEAPON:-4} in
    5) projectile=312; if [[ ${ALTFIRE:-0} == 1 ]]; then projectile=428; fire=2; export NNB_AHEADLOG=1; fi;;
    8) projectile=306; if [[ ${ALTFIRE:-0} == 1 ]]; then projectile=302; fire=2; fi;;
    9) projectile=315;;
esac
if (( projectile )); then
    export NNB_FIRELOG=${NNB_FIRELOG:-2}
    HOSTOPT="$HOSTOPT --zeroping=all"
    MODES=on
fi

run() {   # on|off
    local mode=$1 T opt="$HOSTOPT" d f data="$F"
    local -a room=() display=()
    if [[ ${AKIMBO:-0} == 1 ]]; then room+=(--akimbo); fi
    T="$WORK/blood-$mode-d$DELAY-$(date +%H%M%S)"; rm -rf "$T"
    [ $mode = off ] && opt="$opt --nolagcomp"
    port=$((port + 10))
    for d in host target shooter; do
        mkdir -p "$T/$d/home"
        if [[ $d == shooter ]]; then data="${BLOOD_CLIENT_DATA:-$F}"; fi
        for f in "$data"/*; do ln -sf "$f" "$T/$d/"; done
        [ -f "$ROOT/eduke32.dat" ] && ln -sf "$ROOT/eduke32.dat" "$T/$d/"
        python3 "$HERE/blood_room.py" "$T/$d/lagroom.map" "${room[@]}"
    done
    if [[ ${SHOT_FRAME_MS:-0} != 0 ]]; then
        gcc -shared -fPIC -O1 -o "$T/delay.so" "$ROOT/tests/sw/frame_delay.c" $(sdl2-config --cflags) -ldl || exit 1
        display=(LD_PRELOAD="$T/delay.so" NNB_TEST_FRAME_MS="$SHOT_FRAME_MS" NNB_VIEWTRACE="$T/shooter/view.csv")
    fi
    # (Not -noaim: the settings are read after it and bring the aiming help back.)
    [ "${AIM:-0}" = 1 ] || echo "cl_autoaim 0" > "$T/shooter/autoexec.cfg"
    local -a links
    local target_port
    lagcomp_start_links
    local common=(--game blood -usecwd --skip-menu -quick) started shooterstarted
    started=$(date +%s.%N)
    # The host only watches (its name and -mp_spectating): two players are in the room.
    ( cd "$T/host" && HOME="$T/host/home" SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout $((SECS + 22)) \
        env NNB_REWINDLOG=${NNB_REWINDLOG:-1} NNB_STREAMLOG=1 "$B" "${common[@]}" $opt --headless --startnow -server 8 -port $port -pname spectator -mp_spectating \
        -mp_mode 1 -mp_dudes 0 -mp_protect 0 -mp_spawnweap 13 -mp_map lagroom.map < /dev/null > out.txt 2>&1 ) &
    local hostjob=$!
    sleep 8
    ( cd "$T/target" && HOME="$T/target/home" SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout $((SECS + 8)) \
        env NNB_TESTWALK=4 NNB_TESTRESPAWN=1 NNB_STREAMLOG=1 NNB_REWINDLOG="${NNB_REWINDLOG:-${TARGET_STALL:+1}}" "$B" "${common[@]}" -client 127.0.0.1 -port "$target_port" -pname TARGET \
        < /dev/null > out.txt 2>&1 ) &
    local targetjob=$!
    sleep 6
    shooterstarted=$(date +%s.%N)
    ( cd "$T/shooter" && HOME="$T/shooter/home" SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout $SECS \
        env "${display[@]}" NNB_TESTFACE=2 NNB_TESTWALK=3 NNB_TESTFIRE="$fire" NNB_TESTWEAPON=${WEAPON:-4} NNB_TESTRESPAWN=1 NNB_STREAMLOG=1 "$B" "${common[@]}" \
        -client 127.0.0.1 -port $((port + 3)) -pname SHOOTER < /dev/null > out.txt 2>&1 ) &
    # Nothing is stopped by hand here: the games and the link all end by
    # their own time limits, the link two seconds before the host.
    wait $hostjob $targetjob $!
    lagcomp_finish_links
    if (( projectile )); then
        python3 "$HERE/blood_launch.py" "$T" "$projectile" || fail=1
        return
    fi
    # shots, hits, the sum of how old the views were, shots with players put back
    # (a line of the host's begins with the seconds since it started)
    local counts
    counts=$(grep -a 'Lag compensation: tick' "$T/host/out.txt" | awk -v a="$started" -v b="$shooterstarted" -v secs="$SECS" '
        { for (i = 1; i <= NF; i++) { if ($i == "view") age = $(i + 1); if ($i == "nearest") dist = $(i + 1) }
          all++
          if ($1 + 0 > b - a + secs) next
          seen = ($0 ~ /in sight/)
          if (seen && dist >= 800 && dist <= 4000) { n++; ages += age; if ($0 ~ /: hit$/) h++; if ($0 !~ / 0 players put back/) back++ } }
        END { printf "%d %d %d %d %d", n, h, ages, back, all }')
    set -- $counts
    local n=${1:-0} h=${2:-0} ages=${3:-0} back=${4:-0} all=${5:-0} rate=0 lines differ
    [ "$n" -gt 0 ] && rate=$((h * 100 / n))
    lines=$(cat "$T"/*/out.txt | grep -aEic "$SYNCRE")
    differ=$(grep -a 'State stream: [0-9]* states (' "$T/host/out.txt" | tail -1 | sed -n 's/.*; \([0-9]*\) ticks of players differed.*/\1/p')
    echo "blood lag compensation $mode, ${DELAY} ms each way: $h of $n shots hit ($rate%), views $(awk -v a=$ages -v n=$n 'BEGIN { printf "%.1f", n ? a / n : 0 }') ticks old, $back with players put back; $all shots in all; ticks that differed on the host's count: ${differ:-?}; lines about a lost sync: $lines  ($T)"
    eval "rate_$mode=$rate; n_$mode=$n; back_$mode=$back; lines_$mode=$lines"
}

for m in ${MODES:-on off}; do run $m; done
if (( projectile )); then exit "$fail"; fi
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
if [ -n "$why" ]; then echo "FAIL blood lag compensation: ${why#; }"; exit 1; fi
echo "PASS blood lag compensation: ${rate_on:-?}% of the shots hit with it, ${rate_off:-?}% without"
