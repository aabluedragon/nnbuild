#!/bin/bash
# Measures how the local player's own view follows its keys in a network
# game, for Shadow Warrior and for Duke Nukem 3D under the same conditions.
#
#   NNB_SW_DATA=/folder/with/SW.GRP NNB_GRP=/path/to/DUKE3D.GRP tests/sw/prediction.sh [sw|duke|both]
#
# For each game and each delay a host with no player of its own on the screen
# (SW: --headless, Duke: -dedicated) starts a deathmatch on the first level,
# and one player joins it from 127.0.0.1 through tests/sw/udp_delay.py, with
# no display and no sound. The player walks, strafes and turns with keys and
# turns with the mouse on a script (tests/menus/sdlkeys.c) and writes every
# frame it draws to a view trace (NNB_VIEWTRACE). tests/sw/viewtrace.py reads
# the trace and prints one line: latency, jitter and snaps (see there).
#
# Environment:
#   PR_DELAYS   milliseconds each way, default "0 30 60 100" (RTT 0 60 120 200)
#   PR_JITTER   up to this many milliseconds more for each packet, default 0
#   PR_LOSS     percentage of packets dropped each way, default 0
#   PR_FPS      r_maxfps for both games, default 240 (0: as fast as possible)
#   PR_WORK     where runs go, default $TMPDIR/nnb-prediction
#   PR_ROLE     player (default), or host: the host plays and is measured,
#               a player with no keys joins it through the delay
#   PR_SW_LEVEL Shadow Warrior's level, 0 to 3 (default 3: room to walk)
#   PR_SW_RULES SW's whole -autonet rules instead (default 2,<level>,0,1,0,0,0,0,0,1:
#               co-operative, no monsters)
#   PR_BUSY     1: the host plays too and walks about (see script())
#   PR_SCRIPT   keys (default) or roam (see script() below)
#   PR_VERBOSE  1: also a line for every stretch of one key
#   PR_HOSTOPT  more options for the host, e.g. --lockstep (Duke and SW)
#   PR_PORT     the first UDP port used (default 30500; two runs at once need two)
#   NNB_BIN     the program, default nnbuild in this source tree
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
B="${NNB_BIN:-$ROOT/nnbuild}"
WORK="${PR_WORK:-${TMPDIR:-/tmp}/nnb-prediction}"
DELAYS="${PR_DELAYS:-0 30 60 100}"
JITTER="${PR_JITTER:-0}"
LOSS="${PR_LOSS:-0}"
FPS="${PR_FPS:-240}"
which="${1:-both}"
ROLE="${PR_ROLE:-player}"
P=${PR_PORT:-30500}

mkdir -p "$WORK"
KEYS_LIB="$WORK/sdlkeys.so"
[ "$KEYS_LIB" -nt "$ROOT/tests/menus/sdlkeys.c" ] || gcc -shared -fPIC -O1 -o "$KEYS_LIB" "$ROOT/tests/menus/sdlkeys.c" \
    $(sdl2-config --cflags 2>/dev/null || echo -I/usr/include/SDL2) -lSDL2 -lpthread || exit 2

pids=()
cleanup() { for p in "${pids[@]}"; do kill "$p" 2>/dev/null; done; pids=(); }
trap cleanup EXIT
pause() { timeout "$1" tail -f /dev/null; }

# The player's script: after <first> seconds, three rounds of walking,
# strafing and turning with keys, a pause after each so the view comes to
# rest, then a turn with the mouse each way, a jump, a crouch, and a walk
# with fire and weapon keys (2, then 1) pressed on the way. The keys
# are both games' defaults: W S A D, arrows to turn, Space, C, E, the left mouse button.
#
# PR_SCRIPT=roam instead: a minute of walking about the level, turning and
# opening doors, for snaps and corrections where
# there are stairs, slopes, doors and lifts.
script() { # first game
    local out="s$1" fw=W bk=S sl=A sr=D op=E ju=Space cr=C
    if [ "${PR_SCRIPT:-keys}" = roam ]; then
        for r in 1 2 3 4 5 6; do
            out="$out hold:$fw:2 key:$op hold:Left:0.5 hold:$fw:1.5 hold:$sl:0.8 key:$op"
            out="$out hold:Right:0.9 hold:$fw:2.5 key:$op hold:$sr:0.6 hold:$bk:0.8 mouse:900:0.6"
        done
        echo "$out s60"
        return
    fi
    for r in 1 2 3; do
        out="$out hold:$fw:1.6 s1 hold:$bk:1.6 s1 hold:$sl:1.4 s1 hold:$sr:1.4 s1"
        out="$out hold:Left:1.4 s1 hold:Right:1.4 s1 mouse:1500:1.2 s1 mouse:-1500:1.2 s1"
        out="$out hold:$ju:0.3 s1.5 hold:$cr:0.8 s1.5"
        out="$out down:$fw s0.5 key:Mouse1 s0.7 key:Mouse1 s0.5 key:2 s0.9 key:1 s0.9 key:Mouse1 s0.5 up:$fw s1"
    done
    echo "$out s60"
}
SECONDS_RUN=$((14 + 3 * 31 + 4))

run() { # game delay
    local game="$1" delay="$2" who T="$WORK/$1-$ROLE-${PR_SCRIPT:-keys}-d$2-j$JITTER-l$LOSS-f$FPS${PR_HOSTOPT:+-${PR_HOSTOPT//[^a-z]/}}"
    rm -rf "$T"; mkdir -p "$T/host/home" "$T/player/home"
    local addr="127.0.0.1:$P"
    if [ "$delay" -gt 0 ] || [ "$JITTER" != 0 ] || [ "$LOSS" != 0 ]; then
        python3 -I "$HERE/udp_delay.py" $((P + 50)) "$P" "$delay" $((SECONDS_RUN + 30)) "$LOSS" "$JITTER" > "$T/relay.txt" 2>&1 &
        pids+=($!)
        addr="127.0.0.1:$((P + 50))"
    fi
    local common=(-usecwd -nologo -nosetup)
    # The measured side (the player, or with PR_ROLE=host the host) gets the
    # keys, the trace and the frame rate limit, read at start by either game.
    local me=player
    [ "$ROLE" = host ] && me=host
    echo "r_maxfps $FPS" > "$T/$me/autoexec.cfg"
    cp "$T/$me/autoexec.cfg" "$T/$me/voidsw_autoexec.cfg"
    local hostenv=() hostkeys=() playerenv=() playerkeys=()
    local -n menv="${me}env" mkeys="${me}keys"
    menv=(NNB_VIEWTRACE="$T/trace.txt" NNB_KEYLOG="$T/keys.txt")
    mkeys=(LD_PRELOAD="$KEYS_LIB" NNB_KEYS="$(script 14 "$game")")
    # PR_BUSY=1: the host plays too and walks about (PR_SCRIPT=roam), so that
    # the measured player meets a player that moves
    if [ "${PR_BUSY:-0}" = 1 ] && [ "$ROLE" != host ]; then
        hostkeys=(LD_PRELOAD="$KEYS_LIB" NNB_KEYS="$(PR_SCRIPT=roam script 10 "$game")")
    fi
    if [ "$game" = sw ]; then
        local data="${NNB_SW_DATA:?set NNB_SW_DATA}"
        for who in host player; do ln -sf "$data/SW.GRP" "$T/$who/SW.GRP"; done
        local rules="${PR_SW_RULES:-2,${PR_SW_LEVEL:-3},0,1,0,0,0,0,0,1}"
        local hostopt=--headless
        [ "$ROLE" = host ] || [ "${PR_BUSY:-0}" = 1 ] && hostopt=
        ( cd "$T/host" && HOME="$T/host/home" exec env -u DISPLAY -u WAYLAND_DISPLAY SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy \
            ${hostenv[@]+"${hostenv[@]}"} timeout $((SECONDS_RUN + 20)) env ${hostkeys[@]+"${hostkeys[@]}"} \
            "$B" --game sw "${common[@]}" -gamegrp SW.GRP -name HOST $hostopt ${PR_HOSTOPT:-} --startnow \
            -autonet "$rules" -net "/p$P" /n0:4 < /dev/null > out.txt 2>&1 ) &
        pids+=($!)
        pause 4
        ( cd "$T/player" && HOME="$T/player/home" exec env -u DISPLAY -u WAYLAND_DISPLAY SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy \
            ${playerenv[@]+"${playerenv[@]}"} timeout "$SECONDS_RUN" env ${playerkeys[@]+"${playerkeys[@]}"} \
            "$B" --game sw "${common[@]}" -gamegrp SW.GRP -name PLAYER \
            -autonet "$rules" -net "/p$((P + 1))" /n0 "$addr" < /dev/null > out.txt 2>&1 ) &
        pids+=($!)
    else
        local grp="${NNB_GRP:?set NNB_GRP}"
        for who in host player; do ln -sf "$grp" "$T/$who/DUKE3D.GRP"; done
        local hostopt=-dedicated
        [ "$ROLE" = host ] || [ "${PR_BUSY:-0}" = 1 ] && hostopt=
        ( cd "$T/host" && HOME="$T/host/home" exec env -u DISPLAY -u WAYLAND_DISPLAY SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy \
            ${hostenv[@]+"${hostenv[@]}"} timeout $((SECONDS_RUN + 20)) env ${hostkeys[@]+"${hostkeys[@]}"} \
            "$B" --game duke "${common[@]}" --skip-menu --skip-cinema -gamegrp DUKE3D.GRP \
            -masteraddr 127.0.0.1:9 -name SERVER $hostopt ${PR_HOSTOPT:-} -startnow -monsters 0 -v1 -l1 -net "/p$P" /n0:4 < /dev/null > out.txt 2>&1 ) &
        pids+=($!)
        pause 4
        ( cd "$T/player" && HOME="$T/player/home" exec env -u DISPLAY -u WAYLAND_DISPLAY SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy \
            ${playerenv[@]+"${playerenv[@]}"} timeout "$SECONDS_RUN" env ${playerkeys[@]+"${playerkeys[@]}"} \
            "$B" --game duke "${common[@]}" --skip-menu --skip-cinema -gamegrp DUKE3D.GRP -masteraddr 127.0.0.1:9 \
            -name PLAYER -net "/p$((P + 1))" /n0 "$addr" < /dev/null > out.txt 2>&1 ) &
        pids+=($!)
    fi
    wait "${pids[-1]}"
    cleanup
    pause 1
    local label
    label=$(printf "%-4s rtt %3d" "$game" $((2 * delay)))
    python3 -I "$HERE/viewtrace.py" $([ "${PR_VERBOSE:-0}" = 1 ] && echo -v) "$T/trace.txt" "$label" "$T/keys.txt"
    local ds
    ds=$(cat "$T"/*/out.txt | sed 's/\x1b\[[0-9;]*m//g' | grep -a -c -i -E 'out of sync|desync')
    [ "$ds" = 0 ] || echo "   ($ds lines about lost sync in the logs, $T)"
}

for d in $DELAYS; do
    case "$which" in
    sw|both) run sw "$d" ;;
    esac
    case "$which" in
    duke|both) run duke "$d" ;;
    esac
done
