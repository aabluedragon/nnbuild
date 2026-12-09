#!/usr/bin/env bash
# Duke Nukem 3D (or Ion Fury, on the same runtime): players rejoin a running
# match into the slot an earlier player used, and pick up weapons. Everything
# runs on this computer, without a window.
#
#   NNB_GRP=/path/to/DUKE3D.GRP tests/duke/rejoin.sh [rounds]
#   DUKE_GAME=ionfury NNB_GRP="/path/to/Ion Fury/fury.grp" tests/duke/rejoin.sh [rounds]
#
# A dedicated host (-dedicated -startnow, late join) runs the whole time. Each
# round, one player joins; the host puts weapons in front of it (spawn
# <weapon> <slot>) while it walks forward, turns and fires; then the player
# leaves, at random: killed (-9), ended with SIGTERM, or it quits the game
# itself (menu: Quit, Y). The next round's player takes the same slot. With
# DUKE_KEEP=1 a second player stays in the match the whole time: a peer that is
# not the host sees every rejoin, and each joiner meets a player who was there
# before it, whose weapons run dry while it plays.
#
# Environment:
#   NNB_GRP      DUKE3D.GRP (the shareware one will do), or Ion Fury's fury.grp
#                (its fury.grpinfo next to it is used too)
#   DUKE_GAME    duke (default) or ionfury
#   NNB_BIN      the program (default: nnbuild in this source tree)
#   DUKE_PORT    UDP port of the host (default 31600); players use the next ports
#   DUKE_OPTS    game options of the host and players (default: -noffire -wstay
#                -y5 --skill 1, the options of the match the problem was seen in)
#   DUKE_DELAY   hold every packet this many ms each way (a relay, ../sw/udp_delay.py)
#   DUKE_LOSS    drop this percentage of packets each way (needs DUKE_DELAY)
#   DUKE_JITTER  hold packets up to this many ms longer, at random (reorders them)
#   DUKE_KEEP    1: a second player stays in the match for every round
#   DUKE_FILL    put this many more weapons about at the start (a bigger snapshot)
#   DUKE_HOST_OPTS  more options for the host only, for example --headless (a
#                server as the public ones run)
#   DUKE_LEVEL   the host's level (default: -v1 -l1). "-map /path/to/file.map"
#                plays a user map, which every joiner has to be sent first (not
#                with the shareware data, which takes no user maps)
#   DUKE_MAPCYCLE  map files, separated by spaces: before each round the host
#                changes to the next one (the console's "map"), and the second
#                player, if DUKE_KEEP=1, has to follow it
#   DUKE_KEYS_LIB  sdlkeys.so built from tests/menus/sdlkeys.c (default: built
#                into the work folder)
#   WORK         where the run's folder goes (default: $TMPDIR/nnb-duke-rejoin)
#
# Prints one line per round and the totals; status 0 only when no log has a
# line with "Desynchronized" or "Out Of Sync" and every round's player joined.
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
BIN="${NNB_BIN:-$ROOT/nnbuild}"
GRP="${NNB_GRP:?set NNB_GRP to DUKE3D.GRP}"
WORK="${WORK:-${TMPDIR:-/tmp}/nnb-duke-rejoin}"
PORT="${DUKE_PORT:-31600}"
OPTS="${DUKE_OPTS:--noffire -wstay -y5 --skill 1}"
DELAY="${DUKE_DELAY:-0}"
LOSS="${DUKE_LOSS:-0}"
JITTER="${DUKE_JITTER:-0}"
ROUNDS="${1:-30}"
GAME="${DUKE_GAME:-duke}"
case "$GAME" in
    duke)    GRPNAME=DUKE3D.GRP
             WEAPONS=(SHOTGUNSPRITE CHAINGUNSPRITE RPGSPRITE FREEZESPRITE DEVISTATORSPRITE SHRINKERSPRITE HBOMBAMMO TRIPBOMBSPRITE FIRSTGUNSPRITE);;
    ionfury) GRPNAME=fury.grp
             # I_SHOTGUN I_PLASMACROSSBOW I_MINIGUN I_SMG I_GRENADELAUNCHER I_CLUSTERPUCK and ammo (Ion Fury's names.con)
             WEAPONS=(224 220 221 230 231 222 225 227 218);;
    *) echo "DUKE_GAME: duke or ionfury"; exit 2;;
esac

[ -x "$BIN" ] || { echo "no program at $BIN (set NNB_BIN)"; exit 2; }
[ -f "$GRP" ] || { echo "no $GRP"; exit 2; }

T="$WORK/rejoin-$(date +%H%M%S)-$PORT"
mkdir -p "$T"
pids=()
cleanup() { exec 3>&- 2>/dev/null; for p in "${pids[@]}"; do kill -9 "$p" 2>/dev/null; done; }
trap cleanup EXIT

KEYS_LIB="${DUKE_KEYS_LIB:-$WORK/sdlkeys.so}"
if [ ! -f "$KEYS_LIB" ]; then
    mkdir -p "$(dirname "$KEYS_LIB")"
    ${CC:-gcc} -shared -fPIC -o "$KEYS_LIB" "$ROOT/tests/menus/sdlkeys.c" $(sdl2-config --cflags) -lSDL2 -lpthread \
        2> "$T/sdlkeys-build.txt" || { echo "could not build sdlkeys.so"; exit 2; }
fi

# game <name> <keys> <options...>: one game process in its own folder; sets PID
game() {
    local name="$1" keys="$2"; shift 2
    local d="$T/$name"
    mkdir -p "$d/home"
    ln -sf "$GRP" "$d/$GRPNAME"
    [ -f "${GRP%.*}.grpinfo" ] && ln -sf "${GRP%.*}.grpinfo" "$d/"
    (
        cd "$d" || exit 1
        export HOME="$d/home" SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy
        unset DISPLAY WAYLAND_DISPLAY
        [ -n "$keys" ] && export LD_PRELOAD="$KEYS_LIB" NNB_KEYS="$keys"
        # shellcheck disable=SC2086
        exec "$BIN" --game "$GAME" -usecwd --skip-menu --skip-cinema -gamegrp "$d/$GRPNAME" \
            -masteraddr 127.0.0.1:9 $OPTS "$@" > out.txt 2>&1
    ) < "${GAME_STDIN:-/dev/null}" &
    PID=$!
    pids+=("$PID")
}

# The address a player connects to: the host, or a relay of its own.
relays=0
address() {  # address <relay number>
    ADDR="127.0.0.1:$PORT"
    [ "$DELAY" -gt 0 ] || return 0
    local rp=$((PORT + 20 + $1))
    if [ ! -f "$T/relay$1.pid" ]; then
        python3 -I "$ROOT/tests/sw/udp_delay.py" "$rp" "$PORT" "$DELAY" 100000 "$LOSS" "$JITTER" > "$T/relay$1.txt" 2>&1 &
        pids+=($!); echo $! > "$T/relay$1.pid"
        sleep 0.3
    fi
    ADDR="127.0.0.1:$rp"
}

wait_for() {  # wait_for <file> <text> <seconds>
    for _ in $(seq 1 $(($3 * 5))); do
        grep -a -q -e "$2" "$1" 2>/dev/null && return 0
        sleep 0.2
    done
    return 1
}
count() { grep -a -c -i -E "$2" "$1" 2>/dev/null || true; }
DESYNC='Desynchronized|Out Of Sync'

# The host, its console fed from a pipe.
mkfifo "$T/console"
exec 3<> "$T/console"
# shellcheck disable=SC2086
GAME_STDIN="$T/console" game host "" -name SERVER -dedicated -startnow ${DUKE_HOST_OPTS:-} ${DUKE_LEVEL:--v1 -l1} -net "/p$PORT" /n0:4
wait_for "$T/host/out.txt" 'E1L[0-9]\|Starting\|joinable' 30
sleep 3
H="$T/host/out.txt"

walk() {  # random keys: walk, turn and fire for about <seconds>
    local s=0 k="s$1"
    while [ "$s" -lt "$2" ]; do
        case $((RANDOM % 6)) in
            0|1) k="$k hold:w:$((1 + RANDOM % 2))";;
            2) k="$k hold:Mouse1:1";;
            3) k="$k hold:Left:0.$((2 + RANDOM % 7))";;
            4) k="$k hold:Right:0.$((2 + RANDOM % 7))";;
            5) k="$k hold:w:1 key:$((RANDOM % 7 + 1))";;
        esac
        s=$((s + 1))
    done
    echo "$k"
}

if [ "${DUKE_KEEP:-0}" = 1 ]; then
    address 9
    # It fires a lot, so that its weapons run dry while the others join: the
    # game then picks its next weapon by its weapon order (wchoice). It gets
    # guns only (a rocket would kill it) and presses Space to come back.
    k="s6"; for _ in $(seq 1 150); do k="$k hold:w:0.6 hold:Mouse1:$((4 + RANDOM % 4)) hold:Left:0.$((1 + RANDOM % 3)) key:Space"; done
    game keep "$k" -name KEEPER -net "/p$((PORT + 9))" /n0 "$ADDR"
    wait_for "$T/keep/out.txt" 'Joined E\|Desync' 40 || echo "the second player did not join"
    keepslot=$(grep -a -o 'spawning local player [0-9]*' "$T/keep/out.txt" | tail -1 | grep -o '[0-9]*$')
    sleep 2
fi

# DUKE_FILL=n: n more weapons lying about from the start, put in front of the
# second player (or the host's own place) as it turns: a bigger snapshot.
for _ in $(seq 1 "${DUKE_FILL:-0}"); do
    echo "spawn ${WEAPONS[$((RANDOM % ${#WEAPONS[@]}))]} ${keepslot:-0}" >&3
    sleep 0.01
done
[ "${DUKE_FILL:-0}" -gt 0 ] && sleep 2

joined=0; bad=0
for r in $(seq 1 "$ROUNDS"); do
    if [ -n "${DUKE_MAPCYCLE:-}" ]; then
        read -r -a cycle <<< "$DUKE_MAPCYCLE"
        next=${cycle[$(((r - 1) % ${#cycle[@]}))]}
        changes=$(count "$H" 'Changing server level')
        echo "map $next" >&3
        for _ in $(seq 1 100); do [ "$(count "$H" 'Changing server level')" -gt "$changes" ] && break; sleep 0.2; done
        sleep 4
    fi
    lefts=$(count "$H" 'left the game|timed out|dropp')
    address 1
    name="p$r"
    # How it leaves: killed (-9), SIGTERM, or it quits by itself (Escape, Quit, Y) after
    # walking for a while, which takes the game's own way out.
    case $((RANDOM % 3)) in 0) how=kill;; 1) how=term;; 2) how=quit;; esac
    if [ "$how" = quit ]; then keys="$(walk 4 14) key:Escape s0.7 key:Up s0.4 key:Enter s0.7 key:y"; else keys="$(walk 4 60)"; fi
    game "$name" "$keys" -name "PLAYER$((r % 3))" -net "/p$((PORT + 1))" /n0 "$ADDR"
    ppid=$PID
    if wait_for "$T/$name/out.txt" 'Joined E' 40; then
        joined=$((joined + 1))
        slot=$(grep -a -o 'spawning local player [0-9]*' "$T/$name/out.txt" | tail -1 | grep -o '[0-9]*$')
        # weapons in front of the player while it walks and fires
        n=$((3 + RANDOM % 4))
        for _ in $(seq 1 $n); do
            sleep "$((1 + RANDOM % 3)).$((RANDOM % 10))"
            echo "spawn ${WEAPONS[$((RANDOM % ${#WEAPONS[@]}))]} ${slot:-1}" >&3
            [ -n "$keepslot" ] && echo "spawn ${WEAPONS[$((RANDOM % 2))]} $keepslot" >&3
        done
        [ "$how" = quit ] || sleep $((2 + RANDOM % 4))
    fi
    wait_for_left() { for _ in $(seq 1 $(($1 * 5))); do [ "$(count "$H" 'left the game|timed out|dropp')" -gt "$lefts" ] && return 0; sleep 0.2; done; return 1; }
    case $how in
        quit) wait_for_left 60 || how=quit-failed-killed; kill -9 "$ppid" 2>/dev/null;;
        term) kill -TERM "$ppid" 2>/dev/null;;
        *) kill -9 "$ppid" 2>/dev/null;;
    esac
    wait "$ppid" 2>/dev/null
    wait_for_left 20
    sleep "0.$((RANDOM % 10))"
    d=$(count "$T/$name/out.txt" "$DESYNC")
    [ "$d" -gt 0 ] && bad=$((bad + 1))
    echo "round $r: slot ${slot:-?} joined=$(count "$T/$name/out.txt" 'Joined E') desync=$d left=$how host-desync-total=$(count "$H" "$DESYNC")${keepslot:+ second-player-desync-total=$(count "$T/keep/out.txt" "$DESYNC")}"
done

exec 3>&-
total=0
for f in "$T"/*/out.txt; do total=$((total + $(count "$f" "$DESYNC"))); done
{
    echo "run: $T   rounds: $ROUNDS   joined: $joined   rounds with a desync: $bad"
    echo "game: $GAME   options: $OPTS   delay: $DELAY ms   loss: $LOSS %   jitter: $JITTER ms   second player: ${DUKE_KEEP:-0}"
    echo "desync lines: $total (host $(count "$H" "$DESYNC")${DUKE_KEEP:+, second player $(count "$T/keep/out.txt" "$DESYNC")})"
} | tee "$T/result.txt"
[ "$total" = 0 ] && [ "$joined" = "$ROUNDS" ]
