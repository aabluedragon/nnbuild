#!/bin/bash
# Measures how the local player's own view follows its keys in a network
# game under the same conditions in each supported game.
#
#   NNB_SW_DATA=/folder/with/SW.GRP NNB_GRP=/path/to/DUKE3D.GRP tests/sw/prediction.sh [sw|duke|both]
#
#   NNB_DATA=/path/to/build247/data tests/sw/prediction.sh [rr|blood|exhumed]
#   NNB_FURY="/path/to/Ion Fury" PR_MAP=/path/to/map.map tests/sw/prediction.sh ionfury
#   NNB_NAM=/folder/with/NAM.GRP/and/GAME.CON tests/sw/prediction.sh nam
#   NNB_WW2GI=/folder/with/WW2GI.GRP tests/sw/prediction.sh ww2gi
# Select Aftershock by pointing NNB_FURY at its installation.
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
#   PR_FPS      r_maxfps on the measured side, default 240 (0: uncapped)
#   PR_THROW_LEVEL 1: use E1L1 instead of the open firing lane for Duke or Redneck
#   PR_TAPS     use 5 ms presses for the Duke wall test and require one shot per press
#   PR_TAP_GAP seconds between releasing and pressing again in the Duke wall test (default 1)
#   PR_MAP      path to a user map for Blood, Duke, Ion Fury or Redneck
#   NNB_RR_DATA Redneck retail directory with REDNECK.GRP (defaults to the demo)
#   PR_VOICES   count successful local pistol sounds in the wall test (needs audio)
#   PR_ARC_WAIT seconds before the first turn in the arc test (default 1)
#   PR_MOUSE_RATE counts per second for each sweep (circle 600, strafe 28)
#   PR_MOUSE_HZ mouse reports per second, independent of PR_FPS (default 250)
#   PR_MOUSE_SMOOTH set cl_mousesmooth to 0 or 1 on the measured side
#   PR_LOAD_MS  extra milliseconds per loading picture before the view opens
#   PR_FRAME_MS extra milliseconds per presented frame on the measured side (default 0)
#   PR_HITCH_MS one extra frame delay after the first control event
#   PR_HITCH_AT_MS when to start that delay, in ms after the event (default 2700)
#   PR_CHECK_LATE=1 also accept a launch first drawn on confirmation during a forced stall
#   PR_WORK     where runs go, default $TMPDIR/nnb-prediction
#   PR_ROLE     player (default), or host: the host plays and is measured,
#               a player with no keys joins it through the delay
#   PR_SW_LEVEL Shadow Warrior's level, 0 to 3 (default 3: room to walk)
#   PR_SW_RULES SW's whole -autonet rules instead (default 2,<level>,0,1,0,0,0,0,0,1:
#               co-operative, no monsters)
#   PR_BUSY     1: the host plays too and walks about (see script())
#   PR_VISITOR  1: join a second client during the first held turn (PR_SCRIPT=turn)
#   PR_SCRIPT   keys (default), roam, recovery, arc, circle, strafe, mouse, turn, wall/card (Duke), pickup (Duke or RR),
#               inventory (SW, browse with a different HUD size from the host),
#               stairs, cobra or wheel (Exhumed, weapon sway, sound or switching),
#               switch (full SW.GRP, pickup lifetime and weapon switch response),
#               toycar or lamps (Seppuku Station control and breakable fixtures),
#               vase (Blood, shotgun spread and breakable scenery in E1M1),
#               hud (Ion Fury with a different HUD size from the host),
#               furyshots (Ion Fury player impacts with autoaim off),
#               furyglass (Ion Fury glass and local bullet trails),
#               history (chat still visible in the console after HUD expiry),
#               launch (Duke RPG or SW stars), seek (Duke64), throw (Duke or RR),
#               contact (all games, SW requires the full game), ride (WWII GI), boarding (SW),
#               lift (all games, SW requires the full game), subway/swing (Duke or RR), marker (Duke), sway (Ion Fury), chase (Exhumed, host or player)
#               or menu (pause and resume)
#   PR_SECONDS  client duration in seconds (default 50 for menu and 111 otherwise)
#   PR_VERBOSE  1: also a line for every stretch of one key
#   PR_HOSTOPT  more options for the host, e.g. --lockstep (Duke and SW)
#   PR_DUKE64   path to duke64_nd32_beta3.pk3 for Duke's launch and seek tests
#   PR_SEEK_ALLY  1: the late joiner must ignore a co-op teammate in the seek test
#   PR_PORT     the first UDP port used (default 30500; two runs at once need two)
#   NNB_BIN     the program, default nnbuild in this source tree
#   NNB_HOST_BIN  optional different host build to check version compatibility
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
B=$(realpath "${NNB_BIN:-$ROOT/nnbuild}") || exit 2
HOST_BIN=$(realpath "${NNB_HOST_BIN:-$B}") || exit 2
WORK="${PR_WORK:-${TMPDIR:-/tmp}/nnb-prediction}"
DELAYS="${PR_DELAYS:-0 30 60 100}"
JITTER="${PR_JITTER:-0}"
LOSS="${PR_LOSS:-0}"
FPS="${PR_FPS:-240}"
which="${1:-both}"
ROLE="${PR_ROLE:-player}"
P=${PR_PORT:-30500}

mkdir -p "$WORK" || exit 2
WORK=$(realpath "$WORK") || exit 2
KEYS_LIB="$WORK/sdlkeys.so"
if [[ ! ${PR_FRAME_MS:-0} =~ ^(0|[1-9][0-9]{0,2})$ ]]; then
    echo "PR_FRAME_MS must be between 0 and 999 ms" >&2
    exit 2
fi
if [[ ! ${PR_LOAD_MS:-0} =~ ^(0|[1-9][0-9]{0,2})$ ]]; then
    echo "PR_LOAD_MS must be between 0 and 999 ms" >&2
    exit 2
fi
if [[ ! ${PR_HITCH_MS:-0} =~ ^(0|[1-9][0-9]{0,2})$ ]]; then
    echo "PR_HITCH_MS must be between 0 and 999 ms" >&2
    exit 2
fi
if [[ ! ${PR_HITCH_AT_MS:-2700} =~ ^(0|[1-9][0-9]{0,5})$ ]]; then
    echo "PR_HITCH_AT_MS must be between 0 and 999999 ms" >&2
    exit 2
fi
if [[ ! ${PR_ARC_WAIT:-1} =~ ^[1-9][0-9]?$ ]]; then
    echo "PR_ARC_WAIT must be between 1 and 99 seconds" >&2
    exit 2
fi
if [[ ! ${PR_MOUSE_RATE:-600} =~ ^[1-9][0-9]{0,3}$ ]]; then
    echo "PR_MOUSE_RATE must be between 1 and 9999 counts per second" >&2
    exit 2
fi
if [[ ! ${PR_MOUSE_HZ:-250} =~ ^[1-9][0-9]{0,3}$ || ${PR_MOUSE_HZ:-250} -gt 8000 ]]; then
    echo "PR_MOUSE_HZ must be between 1 and 8000 reports per second" >&2
    exit 2
fi
if [[ ! ${PR_MOUSE_SMOOTH:-0} =~ ^[01]$ ]]; then
    echo "PR_MOUSE_SMOOTH must be 0 or 1" >&2
    exit 2
fi
if [[ ! ${PR_TAP_GAP:-1} =~ ^[0-9]+([.][0-9]+)?$ ]]; then
    echo "PR_TAP_GAP must be a nonnegative number of seconds" >&2
    exit 2
fi
if [[ ! -f $KEYS_LIB || $ROOT/tests/menus/sdlkeys.c -nt $KEYS_LIB || $HERE/frame_delay.c -nt $KEYS_LIB ]]; then
    gcc -shared -fPIC -O1 -o "$KEYS_LIB" "$ROOT/tests/menus/sdlkeys.c" "$HERE/frame_delay.c" \
        $(sdl2-config --cflags 2>/dev/null || echo -I/usr/include/SDL2) -lSDL2 -lpthread -ldl || exit 2
fi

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
    if [[ ${PR_SCRIPT:-keys} == toycar ]]; then
        echo "waitview s1 key:E s1 hold:W:.75 s.3 down:W hold:Right:.65 s.25 up:W s.4 down:S hold:Left:.65 s.25 up:S s.5 key:E s2"
        return
    fi
    if [[ ${PR_SCRIPT:-keys} == lamps ]]; then
        echo "waitview s2.2 key:3 s.8 hold:Mouse1:.21 s.5 hold:Mouse1:.75 s3"
        return
    fi
    if [[ ${PR_SCRIPT:-keys} == wheel ]]; then
        echo "waitview s3 key:1 s1.2 wheel:up s1.2 wheel:up s1.2 wheel:down s1.2 wheel:down s1.2 wheel:down s1.2 wheel:up s1.2"
        return
    fi
    if [[ ${PR_SCRIPT:-keys} == stairs ]]; then
        echo "waitview s2.65 hold:W:3.3 s.35 hold:S:3.3 s1"
        return
    fi
    if [[ ${PR_SCRIPT:-keys} == cobra ]]; then
        # Wait for the automatic switch from the starting weapon to finish.
        echo "waitview s3.5 hold:Mouse1:.22 s1.65 hold:Mouse1:.22 s1.65 hold:Mouse1:.22 s2"
        return
    fi
    if [[ ${PR_SCRIPT:-keys} == furyglass ]]; then
        echo "s5 waitview s2 hold:Mouse1:0.11 s1.1 hold:Mouse1:0.1 s0.5 key:3 s1.3 hold:Mouse1:0.12 s1.3 hold:Mouse1:0.12 s4"
        return
    fi
    if [[ ${PR_SCRIPT:-keys} == furyshots ]]; then
        echo "waitview s45"
        return
    fi
    if [[ ${PR_SCRIPT:-keys} == history ]]; then
        echo "s14 waitview s1 key:T s0.3 type:historyprobe key:Enter s8 key:Grave s2 type:messages key:Enter s2 key:Grave s2"
        return
    fi
    if [[ ${PR_SCRIPT:-keys} == hud ]]; then
        echo "s14 waitview s1 key:H s2 key:J s5"
        return
    fi
    if [[ ${PR_SCRIPT:-keys} == inventory ]]; then
        echo "waitview s1 type:] s.6 type:] s.6 type:[ s.6 type:[ s4"
        return
    fi
    if [[ ${PR_SCRIPT:-keys} == switch ]]; then
        echo "s5 waitview s1 key:1 s1 key:2 s1 key:4 s1 key:1 s1 key:4 s3"
        return
    fi
    if [[ ${PR_SCRIPT:-keys} == chase ]]; then
        echo "s6 waitview down:Right down:W s2 key:F7 s7 key:F7 s2 up:W up:Right s4"
        return
    fi
    if [[ ${PR_SCRIPT:-keys} == pickup ]]; then
        echo "s4 waitview s1 hold:W:1.75 s4"
        return
    fi
    if [[ ${PR_SCRIPT:-keys} == lift ]]; then
        echo "s4 waitview s1 key:E s3 key:E s4"
        return
    fi
    if [[ ${PR_SCRIPT:-keys} == swing ]]; then
        echo "s6 waitview s2 key:E hold:D:0.6 hold:S:0.8 s5"
        return
    fi
    if [[ ${PR_SCRIPT:-keys} == sway ]]; then
        echo "s6 waitview s2 hold:W:1.55 s2.2 hold:S:1.65 s2.2 hold:W:1.6 s2.2 hold:S:1.7 s2.2"
        return
    fi
    if [[ ${PR_SCRIPT:-keys} == marker ]]; then
        # Let late-join catch-up finish before triggering the pickup.
        echo "s4 waitview s2 hold:W:0.22 s0.15 hold:S:0.23 s8"
        return
    fi
    if [[ ${PR_SCRIPT:-keys} == ride || ${PR_SCRIPT:-keys} == subway ]]; then
        echo "s4 waitview s6"
        return
    fi
    if [[ ${PR_SCRIPT:-keys} == throw ]]; then
        # Alternate throw and detonate, varying how long the throw is held.
        if [[ $2 == rr ]]; then
            local dynamite=6
            # Retail and Rides Again reverse the demo's crossbow and dynamite slots.
            if [[ -n ${NNB_RR_DATA:-} ]]; then dynamite=5; fi
            echo "s4 waitview s2 key:$dynamite s1 hold:Mouse1:0.1 s0.75 hold:Mouse1:0.4 s3 hold:Mouse1:0.1 s0.76 hold:Mouse1:0.15 s3 hold:Mouse1:0.2 s0.8 hold:Mouse1:0.35 s3"
        else
            echo "s4 waitview s2 key:6 s1 hold:Mouse1:0.35 s3 hold:Mouse1:0.1 s2 hold:Mouse1:0.1 s3 hold:Mouse1:0.15 s2 hold:Mouse1:0.2 s3"
        fi
        return
    fi
    if [[ ${PR_SCRIPT:-keys} == seek ]]; then
        echo "waitview s1 key:8 s2 hold:Mouse1:0.11 s4"
        return
    fi
    if [[ ${PR_SCRIPT:-keys} == launch ]]; then
        if [[ $2 == sw ]]; then
            # Keep the original open firing lane. Turning into the adjacent
            # wall destroys all three stars during MissileSetPos itself.
            echo "s6 waitview s1 key:2 s1 hold:Mouse1:0.075 s2 hold:Mouse1:0.08 s2 hold:Mouse1:0.075 s2 hold:Mouse1:0.1 s3"
        else
            local slot=5
            if [[ -n ${PR_DUKE64:-} ]]; then slot=8; fi
            out="s6 waitview s1 key:$slot s2"
            for ((i=0;i<5;++i)); do out="$out hold:Mouse1:0.06 s2"; done
            echo "$out s3"
        fi
        return
    fi
    if [ "${PR_SCRIPT:-keys}" = contact ]; then
        if [[ $2 == blood ]]; then
            echo "s5 waitview hold:W:8 s1 hold:S:1 s1 hold:W:5"
        else
            echo "waitview s0.5 hold:W:14"
        fi
        return
    fi
    if [ "${PR_SCRIPT:-keys}" = card ]; then
        echo "$out waitview s1 down:W s0.20 hold:E:0.14 s1 up:W s3"
        return
    fi
    if [ "${PR_SCRIPT:-keys}" = wall ]; then
        out="$out waitview s1"
        local press=0.08
        if [[ ${PR_TAPS:-0} == 1 ]]; then press=0.005; fi
        for ((i=0;i<12;++i)); do out="$out hold:Mouse1:$press s${PR_TAP_GAP:-1}"; done
        echo "$out s3"
        return
    fi
    if [ "${PR_SCRIPT:-keys}" = menu ]; then
        echo "$out waitview s1 key:Pause s2 hold:Left:3 s0.5 key:Escape s6 key:Escape s0.7 hold:Right:4 s0.5 hold:$fw:1.6 s1 hold:$bk:1.6 s8"
        return
    fi
    if [ "${PR_SCRIPT:-keys}" = turn ]; then
        echo "$out waitview hold:Right:14 s2 hold:Left:10 s2 mouse:1200:1 s3"
        return
    fi
    if [[ ${PR_SCRIPT:-keys} =~ ^(circle|strafe)$ ]]; then
        # A slow strafe gives several frames with no new mouse count.
        local rate=28 forward="" release=""
        if [[ $PR_SCRIPT == circle ]]; then
            rate=600; forward="down:$fw"; release="up:$fw"
        fi
        rate=${PR_MOUSE_RATE:-$rate}
        echo "waitview s1.2 $forward down:$sr mouse:-$rate:5.6 up:$sr $release s1.1 $forward down:$sl mouse:$rate:5.6 up:$sl $release s2"
        return
    fi
    if [ "${PR_SCRIPT:-keys}" = arc ]; then
        echo "$out waitview s${PR_ARC_WAIT:-1} down:Right s0.8 down:$fw s6 up:$fw s0.5 up:Right s1 down:Left s0.8 down:$fw s6 up:$fw s0.5 up:Left s1"
        return
    fi
    if [ "${PR_SCRIPT:-keys}" = mouse ]; then
        echo "$out waitview s1 mouse:1500:4 s2 mouse:-1500:4 s3"
        return
    fi
    if [ "${PR_SCRIPT:-keys}" = recovery ]; then
        echo "$out hold:$fw:1.6 s1 hold:$bk:1.6 s1 hold:$sl:2.4 s0.5 mouse:1200:1 hold:$sr:1.6 s0.5 down:$fw hold:Left:1 s2 up:$fw hold:$bk:1.3 s1"
        return
    fi
    if [[ ${PR_SCRIPT:-keys} == roam || ${PR_SCRIPT:-keys} == boarding ]]; then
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
SECONDS_RUN=${PR_SECONDS:-111}
if [[ ${PR_SCRIPT:-keys} =~ ^(toycar|lamps)$ ]]; then
    [[ $which == sw && $ROLE == player ]] || { echo "Use PR_SCRIPT=$PR_SCRIPT with sw"; exit 2; }
    fixture=$(mktemp -d "$WORK/seppuku-XXXXXX") || exit 2
    python3 -I "$HERE/seppuku.py" fixture "$PR_SCRIPT" "${NNB_SW_DATA:?set NNB_SW_DATA}/SW.GRP" "$fixture/SW.GRP" || exit 2
    NNB_SW_DATA=$fixture
    PR_SW_RULES=2,0,0,1,0,0,0,0,0,1
    PR_HOSTOPT=${PR_HOSTOPT:---zeroping=all}
    SECONDS_RUN=${PR_SECONDS:-14}
fi
if [[ ${PR_SCRIPT:-keys} =~ ^(stairs|cobra|wheel)$ ]]; then
    [[ $which == exhumed && $ROLE == player ]] || { echo "Use PR_SCRIPT=$PR_SCRIPT with exhumed"; exit 2; }
    PR_MAP="$WORK/exhumed-$PR_SCRIPT.map"
    python3 -I "$HERE/../lagcomp/room.py" "$PR_MAP" "--exhumed-$PR_SCRIPT" || exit 2
    PR_HOSTOPT=${PR_HOSTOPT:---zeroping=all}
    SECONDS_RUN=${PR_SECONDS:-15}
    # Keep watching the staff after its last impulse leaves the input ring.
    if [[ $PR_SCRIPT == cobra ]]; then SECONDS_RUN=${PR_SECONDS:-20}; fi
fi
if [[ ${PR_SCRIPT:-keys} == inventory ]]; then
    [[ $which == sw && $ROLE == player ]] || { echo "Use PR_SCRIPT=inventory with sw"; exit 2; }
    PR_INV_HUD=${PR_INV_HUD:-0}
    [[ $PR_INV_HUD == [012] ]] || { echo "Use PR_INV_HUD=0, 1 or 2"; exit 2; }
    SECONDS_RUN=${PR_SECONDS:-15}
fi
if [[ ${PR_SCRIPT:-keys} == furyglass ]]; then
    [[ $which == ionfury && $ROLE == player ]] || { echo "Use PR_SCRIPT=furyglass with ionfury"; exit 2; }
    PR_MAP="$WORK/furyglass.map"
    python3 -I "$HERE/../lagcomp/room.py" "$PR_MAP" --fury-glass || exit 2
    SECONDS_RUN=${PR_SECONDS:-24}
    PR_HOSTOPT=${PR_HOSTOPT:---zeroping=all}
fi
if [[ ${PR_SCRIPT:-keys} == furyshots ]]; then
    [[ $which == ionfury && $ROLE == player ]] || { echo "Use PR_SCRIPT=furyshots with ionfury"; exit 2; }
    SECONDS_RUN=${PR_SECONDS:-32}
fi
if [[ ${PR_SCRIPT:-keys} == history ]]; then
    SECONDS_RUN=${PR_SECONDS:-36}
fi
if [[ ${PR_SCRIPT:-keys} == hud ]]; then
    [[ $which == ionfury && $ROLE == player ]] || { echo "Use PR_SCRIPT=hud with ionfury"; exit 2; }
    SECONDS_RUN=${PR_SECONDS:-27}
fi
if [[ ${PR_SCRIPT:-keys} == switch ]]; then
    if [[ $which != sw || $ROLE != player || -n ${PR_MAP:-} || ${PR_BUSY:-0} != 0 ]]; then
        echo "Use PR_SCRIPT=switch with sw and a stationary host" >&2
        exit 2
    fi
    PR_SW_RULES=0,0,0,1,0,0,0,0,0,0
    SECONDS_RUN=${PR_SECONDS:-18}
fi
if [[ ${PR_SCRIPT:-keys} == chase ]]; then
    if [[ $which != exhumed || -n ${PR_MAP:-} || ${PR_BUSY:-0} != 0 ]]; then
        echo "Use PR_SCRIPT=chase with exhumed on the first level" >&2
        exit 2
    fi
    SECONDS_RUN=${PR_SECONDS:-23}
fi
if [[ ${PR_SCRIPT:-keys} == boarding ]]; then
    if [[ $which != sw || $ROLE != player || -n ${PR_MAP:-} || ${PR_BUSY:-0} != 0 ]]; then
        echo "Use PR_SCRIPT=boarding with sw and a stationary host" >&2
        exit 2
    fi
    PR_SW_LEVEL=0
    SECONDS_RUN=${PR_SECONDS:-23}
fi
if [[ ${PR_SCRIPT:-keys} == lift ]]; then
    case $which in
        duke) variant=--lift ;;
        ionfury) variant=--fury-lift ;;
        rr|sw|exhumed) variant=--$which-lift ;;
        blood) variant=--lift ;;
        *) echo "Unsupported PR_SCRIPT=lift game" >&2; exit 2 ;;
    esac
    PR_MAP="$WORK/$which-lift.map"
    generator=room.py
    [[ $which != blood ]] || generator=blood_room.py
    python3 -I "$HERE/../lagcomp/$generator" "$PR_MAP" "$variant" || exit 2
    SECONDS_RUN=${PR_SECONDS:-26}
fi
if [[ ${PR_SCRIPT:-keys} == marker ]]; then
    if [[ $which != duke || $ROLE != player ]]; then
        echo "Use PR_SCRIPT=marker with a Duke client" >&2
        exit 2
    fi
    # A loopback pickup can reach the player before the predicted sprite exists.
    DELAYS=${PR_DELAYS:-55}
    PR_HOSTOPT=${PR_HOSTOPT:---zeroping=all --respawn 2}
fi
if [[ ${PR_SCRIPT:-keys} =~ ^(subway|swing|pickup|marker)$ ]]; then
    if [[ ( $which != duke && $which != rr ) || -n ${PR_MAP:-} || ${PR_BUSY:-0} != 0 ]]; then
        echo "Use PR_SCRIPT=$PR_SCRIPT with duke or rr on the generated map" >&2
        exit 2
    fi
    PR_MAP="$WORK/$which-$PR_SCRIPT.map"
    variant=--$PR_SCRIPT
    [[ $which != rr ]] || variant=--rr-$PR_SCRIPT
    python3 -I "$HERE/../lagcomp/room.py" "$PR_MAP" "$variant" || exit 2
    SECONDS_RUN=${PR_SECONDS:-20}
fi
if [[ ${PR_SCRIPT:-keys} == throw ]]; then
    if [[ ( $which != duke && $which != rr ) || $ROLE != player || -n ${PR_MAP:-} || ${PR_BUSY:-0} != 0 ]]; then
        echo "Use PR_SCRIPT=throw with duke or rr and a stationary host" >&2
        exit 2
    fi
    # In E1L1 a pipe bomb can bounce back and kill its owner before the
    # last throw. The dropped pickup even shares the projectile's tile.
    if [[ ${PR_THROW_LEVEL:-0} == 0 ]]; then
        PR_MAP="$WORK/$which-throw.map"
        variant=--launch
        if [[ $which == rr ]]; then variant=--rr; fi
        python3 -I "$HERE/../lagcomp/room.py" "$PR_MAP" "$variant" || exit 2
    fi
    SECONDS_RUN=${PR_SECONDS:-26}
    PR_HOSTOPT=${PR_HOSTOPT:---zeroping=all}
fi
if [[ ${PR_SCRIPT:-keys} == ride ]]; then
    if [[ $which != ww2gi || $ROLE != player || -n ${PR_MAP:-} ]]; then
        echo "Use PR_SCRIPT=ride with ww2gi on the first level" >&2
        exit 2
    fi
    SECONDS_RUN=${PR_SECONDS:-18}
fi
if [[ ${PR_SCRIPT:-keys} == sway ]]; then
    if [[ $which != ionfury || $ROLE != player || -n ${PR_MAP:-} ]]; then
        echo "Use PR_SCRIPT=sway with ionfury on the first level as a client" >&2
        exit 2
    fi
    SECONDS_RUN=${PR_SECONDS:-32}
fi
if [[ ${PR_VISITOR:-0} == 1 ]]; then
    if [[ ${PR_SCRIPT:-keys} != turn || $ROLE != player ]]; then
        echo "Use PR_VISITOR=1 with PR_SCRIPT=turn and PR_ROLE=player" >&2
        exit 2
    fi
    SECONDS_RUN=${PR_SECONDS:-58}
fi
if [[ ${PR_SCRIPT:-keys} =~ ^(circle|strafe|contact)$ ]]; then
    if [[ ! $which =~ ^(blood|duke|ionfury|rr|exhumed|sw|nam|ww2gi)$ || $ROLE != player || -n ${PR_MAP:-} ]]; then
        echo "Use $PR_SCRIPT with one game, PR_ROLE=player and the generated room" >&2
        exit 2
    fi
    if [[ $which == blood && $PR_SCRIPT != contact ]]; then
        PR_MAP="$WORK/blood-circle.map"
        python3 -I "$HERE/../lagcomp/blood_room.py" "$PR_MAP" || exit 2
    elif [[ $which != blood ]]; then
        PR_MAP="$WORK/$which-$PR_SCRIPT.map"
        variant=--contact
        case "$which" in
            rr|sw|exhumed) variant="--$which-contact";;
        esac
        if [[ $which == sw ]]; then PR_SW_RULES=${PR_SW_RULES:-0,0,0,1,0,0,0,3,0,1}; fi
        room=("$variant")
        if [[ $PR_SCRIPT != contact ]]; then room+=(--circle); else PR_BUSY=1; fi
        python3 -I "$HERE/../lagcomp/room.py" "$PR_MAP" "${room[@]}" || exit 2
    fi
    SECONDS_RUN=${PR_SECONDS:-32}
    if [[ $PR_SCRIPT != contact ]]; then SECONDS_RUN=${PR_SECONDS:-23}; fi
fi
if [[ ${PR_SCRIPT:-keys} == menu ]]; then SECONDS_RUN=${PR_SECONDS:-50}; fi
if [[ ${PR_SCRIPT:-keys} == vase ]]; then
    [[ $which == blood && $ROLE == player ]] || { echo "Use PR_SCRIPT=vase with blood"; exit 2; }
    DELAYS=${PR_DELAYS:-48 80}
    PR_HOSTOPT=${PR_HOSTOPT:---zeroping=all}
    SECONDS_RUN=${PR_SECONDS:-7}
fi
if [[ ${PR_SCRIPT:-keys} == seek ]]; then
    if [[ $which != duke || $ROLE != player || -z ${PR_DUKE64:-} || ${PR_BUSY:-0} != 0 || -n ${PR_MAP:-} ]]; then
        echo "Use PR_SCRIPT=seek with duke, PR_DUKE64 and the generated room" >&2
        exit 2
    fi
    SECONDS_RUN=${PR_SECONDS:-17}
fi
if [[ ${PR_SCRIPT:-keys} == launch ]]; then
    if [[ $which != duke && $which != sw || $ROLE != player || ${PR_BUSY:-0} != 0 || -n ${PR_MAP:-} ]]; then
        echo "Use PR_SCRIPT=launch with duke or sw and a stationary host" >&2
        exit 2
    fi
    SECONDS_RUN=${PR_SECONDS:-29}
    PR_SW_LEVEL=0
fi
if [[ ${PR_SCRIPT:-keys} == wall || ${PR_SCRIPT:-keys} == card ]]; then
    if [[ $which != duke || $ROLE != player || ${PR_BUSY:-0} != 0 || -n ${PR_MAP:-} ]]; then
        echo "Use PR_SCRIPT=$PR_SCRIPT with duke, a stationary host and the generated room" >&2
        exit 2
    fi
    SECONDS_RUN=${PR_SECONDS:-42}
fi

run() { # game delay
    local game="$1" delay="$2" who T="$WORK/$1-$ROLE-${PR_SCRIPT:-keys}-d$2-j$JITTER-l$LOSS-f$FPS${PR_HOSTOPT:+-${PR_HOSTOPT//[^a-z]/}}"
    rm -rf "$T"; mkdir -p "$T/host/home" "$T/player/home"
    local addr="127.0.0.1:$P"
    if [ "$delay" -gt 0 ] || [ "$JITTER" != 0 ] || [ "$LOSS" != 0 ] || [ -n "${UDP_RETURN_STALL:-}${UDP_STALL:-}${UDP_KEY_STALL:-}${UDP_RETURN_HOLD:-}${UDP_BASELINE_HOLD:-}" ]; then
        UDP_KEY_LOG="$T/keys.txt" python3 -I "$HERE/udp_delay.py" $((P + 50)) "$P" "$delay" $((SECONDS_RUN + 30)) "$LOSS" "$JITTER" > "$T/relay.txt" 2>&1 &
        pids+=($!)
        addr="127.0.0.1:$((P + 50))"
    fi
    local common=(-usecwd -nologo -nosetup)
    # The measured side (the player, or with PR_ROLE=host the host) gets the
    # keys, the trace and the frame rate limit, read at start by either game.
    local me=player
    [ "$ROLE" = host ] && me=host
    # Shadow Warrior and PowerSlave read a game-specific startup file.
    # Without it PowerSlave silently caps every PR_FPS run at 60.
    local startup="$T/$me/autoexec.cfg"
    case "$game" in
        sw)      startup="$T/$me/voidsw_autoexec.cfg" ;;
        exhumed) startup="$T/$me/kexhumed_autoexec.cfg" ;;
    esac
    echo "r_maxfps $FPS" > "$startup"
    if [[ -n ${PR_MOUSE_SMOOTH:-} ]]; then echo "cl_mousesmooth $PR_MOUSE_SMOOTH" >> "$startup"; fi
    [[ ${PR_SCRIPT:-keys} != swing && ${PR_SCRIPT:-keys} != lift ]] || echo "bind E gamefunc_Open" >> "$startup"
    local hostenv=() hostkeys=() playerenv=() playerkeys=()
    local -n menv="${me}env" mkeys="${me}keys"
    menv=(NNB_VIEWTRACE="$T/trace.txt" NNB_KEYLOG="$T/keys.txt")
    if [[ ${PR_SCRIPT:-keys} == marker ]]; then playerenv+=(NNB_AHEADLOG=2 NNB_TSWATCH=3190,29); fi
    if [[ ${PR_SCRIPT:-keys} =~ ^(stairs|cobra|wheel)$ ]]; then
        playerenv+=(NNB_STREAMLOG=1 NNB_BOBLOG=1 NNB_VIEWLOG=1 NNB_SOUNDLOG=2)
        if [[ $PR_SCRIPT == wheel ]]; then playerenv+=(NNB_WEAPONLOG=1); fi
    fi
    if [[ ${PR_SCRIPT:-keys} == inventory ]]; then
        printf '[Options]\nBorderNum = %d\n' "$((PR_INV_HUD == 2 ? 0 : 2))" > "$T/host/voidsw.cfg"
        printf '[Options]\nBorderNum = %d\n' "$PR_INV_HUD" > "$T/player/voidsw.cfg"
        playerenv+=(NNB_INVLOG=1)
    fi
    if [[ ${PR_SCRIPT:-keys} == history ]]; then menv+=(NNB_QUOTELOG=1 NNB_STREAMLOG=1); fi
    if [[ ${PR_SCRIPT:-keys} =~ ^(toycar|lamps)$ ]]; then
        echo "bind E gamefunc_Open" >> "$startup"
        playerenv+=(NNB_VIEWLOG=3 NNB_STREAMLOG=1)
        if [[ $PR_SCRIPT == toycar ]]; then playerenv+=(NNB_TSWATCH=3355,1)
        else playerenv+=(NNB_TSWATCH=4816,1); fi
    fi
    if [[ ${PR_SCRIPT:-keys} == furyglass ]]; then
        playerenv+=(NNB_TESTGIVE=2 NNB_FIRELOG=3 NNB_TSWATCH=6711,1)
        hostenv+=(NNB_TESTGIVE=2 NNB_FIRELOG=3)
    fi
    if [[ ${PR_SCRIPT:-keys} == hud ]]; then
        printf '[Screen Setup]\nScreenSize = 8\n' > "$T/player/nnbuild.cfg"
        printf 'bind H gamefunc_Enlarge_Screen\nbind J gamefunc_Shrink_Screen\n' >> "$T/player/autoexec.cfg"
        playerenv+=(NNB_FIRELOG=1 NNB_STREAMLOG=1)
    fi
    if [[ ${PR_SCRIPT:-keys} == mouse ]]; then menv+=(NNB_LOG_MOTION=1); fi
    if [[ $game == sw && ${PR_VISITOR:-0} == 1 ]]; then hostenv+=(NNB_ASYNCLOG=1); fi
    if [[ ${PR_SCRIPT:-keys} == menu ]]; then playerenv+=(NNB_STREAMLOG=1); fi
    if [[ ${PR_SCRIPT:-keys} == throw ]]; then
        playerenv+=(NNB_TESTGIVE=1 NNB_AHEADLOG=1 NNB_VIEWLOG=3 NNB_FIRELOG=3 NNB_TSWATCH=26,1)
        hostenv+=(NNB_TESTGIVE=1)
    elif [[ ${PR_SCRIPT:-keys} == seek ]]; then
        # Pick up the alternate ammo before selecting slot 8.
        printf 'cl_autoaim 0\ncl_weaponswitch 0\n' >> "$startup"
        if [[ ${PR_SEEK_ALLY:-0} != 1 ]]; then
            hostkeys=(LD_PRELOAD="$KEYS_LIB" NNB_TEST_WAITVIEW="$T/trace.txt" NNB_KEYS="waitview s2.56 hold:A:2.1 s3")
        fi
        playerenv+=(NNB_VIEWLOG=3 NNB_AHEADLOG=2 NNB_TSWATCH=1400,2450)
    elif [[ ${PR_SCRIPT:-keys} == launch ]]; then
        playerenv+=(NNB_VIEWLOG=3 NNB_FIRELOG=3)
        if [[ $game == sw ]]; then playerenv+=(NNB_AHEADLOG=1 NNB_TSWATCH=2100,24)
        elif [[ -n ${PR_DUKE64:-} ]]; then playerenv+=(NNB_AHEADLOG=2 NNB_TSWATCH=2605,1241)
        else playerenv+=(NNB_AHEADLOG=2 NNB_TSWATCH=2329,290); fi  # picture time, smoke and directional RPG frames
    fi
    mkeys=(LD_PRELOAD="$KEYS_LIB" NNB_KEYS="$(script 14 "$game")" NNB_TEST_MOUSE_HZ="${PR_MOUSE_HZ:-250}")
    if [[ ${PR_LOAD_MS:-0} != 0 ]]; then mkeys+=(NNB_TEST_LOAD_MS="$PR_LOAD_MS"); fi
    if [[ ${PR_FRAME_MS:-0} != 0 ]]; then mkeys+=(NNB_TEST_FRAME_MS="$PR_FRAME_MS"); fi
    if [[ ${PR_HITCH_MS:-0} != 0 ]]; then
        mkeys+=(NNB_TEST_HITCH_MS="$PR_HITCH_MS" NNB_TEST_HITCH_KEYS="$T/keys.txt"
                NNB_TEST_HITCH_AT_MS="${PR_HITCH_AT_MS:-2700}")
    fi
    # PR_BUSY=1: the host plays too and walks about (PR_SCRIPT=roam), so that
    # the measured player meets a player that moves
    if [ "${PR_BUSY:-0}" = 1 ] && [ "$ROLE" != host ]; then
        if [[ ${PR_SCRIPT:-keys} == contact ]]; then
            # Start the approach after the client spawns. Otherwise the
            # host can run through the second start during a slow join.
            hostkeys=(LD_PRELOAD="$KEYS_LIB" NNB_TEST_WAITVIEW="$T/trace.txt" NNB_KEYS="waitview s1.2 hold:W:14")
            hostenv+=(NNB_STREAMLOG=1)
            playerenv+=(NNB_STREAMLOG=1)
        else
            hostkeys=(LD_PRELOAD="$KEYS_LIB" NNB_KEYS="$(PR_SCRIPT=roam script 10 "$game")")
        fi
    fi
    local host=() client=() files=() data f who
    local master=(-masteraddr 127.0.0.1:9) headless=(--headless) startDelay=4
    case "$game" in
        sw)
            files=("${NNB_SW_DATA:?set NNB_SW_DATA}/SW.GRP")
            local rules="${PR_SW_RULES:-2,${PR_SW_LEVEL:-3},0,1,0,0,0,0,0,1}"
            host=(-gamegrp SW.GRP -name HOST --startnow -autonet "$rules" -net "/p$P" /n0:4)
            client=(-gamegrp SW.GRP -name PLAYER -autonet "$rules" -net "/p$((P+1))" /n0 "$addr")
            if [[ ${PR_SCRIPT:-keys} == switch ]]; then
                python3 -I "$HERE/../lagcomp/swroom.py" "$T/host/test.map" || return 1
                cp "$T/host/test.map" "$T/player/"
                host=(-map test.map "${host[@]}")
                client=(-map test.map "${client[@]}")
                playerenv+=(NNB_PANELLOG=1 NNB_QUOTELOG=1)
            fi
            ;;
        duke|ionfury|nam|ww2gi)
            local grpName=DUKE3D.GRP level=(-v1 -l1)
            if [[ $game == ionfury ]]; then
                grpName=fury.grp
                data=${NNB_FURY:?set NNB_FURY}
                files=("$data/fury.grp" "$data/fury.grpinfo")
                startDelay=6
            elif [[ $game == nam ]]; then
                grpName=NAM.GRP
                data=${NNB_NAM:?set NNB_NAM}
                files=("$data/$grpName" "$data/GAME.CON")
            elif [[ $game == ww2gi ]]; then
                grpName=WW2GI.GRP
                files=("${NNB_WW2GI:?set NNB_WW2GI}/$grpName")
            else
                files=("${NNB_GRP:?set NNB_GRP}")
            fi
            if [[ ${PR_SCRIPT:-keys} == furyshots ]]; then
                python3 -I "$HERE/../lagcomp/room.py" "$T/host/test.map" --fury-shots || return 1
                cp "$T/host/test.map" "$T/player/test.map" || return 1
                level=(-map test.map)
                hostenv+=(NNB_TESTRESPAWN=1 NNB_STREAMLOG=1 NNB_REWINDLOG=1)
                playerenv+=(NNB_TSWATCH=6715,6 NNB_FIRELOG=3 NNB_TESTFACE=2 NNB_TESTFIRE=1)
                echo "cl_autoaim 0" >> "$T/player/autoexec.cfg"
            elif [[ ${PR_SCRIPT:-keys} =~ ^(wall|card|launch|seek)$ ]]; then
                local variant="--$PR_SCRIPT"
                if [[ $PR_SCRIPT =~ ^(launch|seek)$ && -n ${PR_DUKE64:-} ]]; then
                    variant=--duke64-$PR_SCRIPT
                    if [[ $PR_SCRIPT == seek && ${PR_SEEK_ALLY:-0} == 1 ]]; then variant=--duke64-ally; fi
                    [[ -f $PR_DUKE64 ]] || { echo "Missing mod: $PR_DUKE64" >&2; return 1; }
                    for who in host player; do
                        ln -s "$(realpath "$PR_DUKE64")" "$T/$who/duke64.pk3" || return 1
                    done
                    common+=(-gduke64.pk3)
                fi
                python3 -I "$HERE/../lagcomp/room.py" "$T/host/test.map" "$variant" || return 1
                cp "$T/host/test.map" "$T/player/test.map" || return 1
                level=(-map test.map)
                hostenv+=(NNB_STREAMLOG=1)
                playerenv+=(NNB_STREAMLOG=1 NNB_FIRELOG=1)
                if [[ $PR_SCRIPT == wall ]]; then
                    playerenv+=(NNB_TSWATCH=2329,9)
                elif [[ $PR_SCRIPT == card ]]; then
                    level+=(--coop 1)
                    echo "bind E gamefunc_Open" >> "$T/player/autoexec.cfg"
                elif [[ $variant == --duke64-ally ]]; then
                    level+=(--coop 2)
                fi
            elif [[ -n ${PR_MAP:-} ]]; then
                for who in host player; do cp "$PR_MAP" "$T/$who/test.map" || return 1; done
                level=(-map test.map)
            fi
            headless=(-dedicated)
            common+=(--skip-menu --skip-cinema -gamegrp "$grpName" "${master[@]}")
            host=(-name SERVER -startnow -monsters 0 "${level[@]}" -net "/p$P" /n0:4)
            client=(-name PLAYER -net "/p$((P+1))" /n0 "$addr")
            ;;
        rr)
            if [[ -n ${NNB_RR_DATA:-} ]]; then
                files=("$NNB_RR_DATA/REDNECK.GRP")
            else
                data="${NNB_DATA:?set NNB_DATA}/rr-demo"
                files=("$data"/REDNECK.GRP "$data"/*.CON "$data"/*.DAT)
            fi
            host=(-name HOST -server -port "$P" --startnow --latejoin)
            if [[ -n ${PR_MAP:-} ]]; then
                for who in host player; do cp "$PR_MAP" "$T/$who/test.map" || return 1; done
                host+=(-map test.map)
            else
                host+=(--volume 1 --level 1)
            fi
            client=(-name PLAYER -connect "$addr")
            ;;
        exhumed)
            files=("${NNB_DATA:?set NNB_DATA}/exhumed-demo/STUFF.DAT")
            common+=(--skip-menu "${master[@]}")
            host=(-name HOST --startnow --latejoin -net "/p$P" /n0:4)
            client=(-name PLAYER -net "/p$((P+1))" /n0 "$addr")
            ;;
        blood)
            data="${NNB_DATA:?set NNB_DATA}/blood-shareware"
            files=("$data"/*.RFF "$data"/*.ART "$data"/*.DAT "$data"/BLOOD.INI)
            [[ ! -f $ROOT/eduke32.dat ]] || files+=("$ROOT/eduke32.dat")
            common+=(--skip-menu -quick)
            host=(--startnow -server 8 -port "$P" -pname HOST -mp_mode 1 -mp_dudes 0 -mp_protect 0)
            if [[ ${PR_SCRIPT:-keys} == vase ]]; then
                # The first player fires from the shotgun pickup in the chapel.
                # Only part of the spread hits the left vase. Its survival
                # depends on the individual pellet directions.
                common+=("${master[@]}")
                host+=(--noweb -mp_spectating -mp_spawnweap 13 -mp_level 1 1)
                startDelay=0.5
                local chapel=NNB_TESTAT=1,70,10752,23552,13648,294
                hostenv+=("$chapel")
                playerenv+=("$chapel" NNB_TESTWEAPON=3 NNB_TESTFIRE=1 NNB_AHEADLOG=2
                            NNB_STREAMLOG=1 NNB_VIEWLOG=1 NNB_TSWATCH=537,1)
            fi
            if [[ -n ${PR_MAP:-} ]]; then
                for who in host player; do cp "$PR_MAP" "$T/$who/test.map" || return 1; done
                host+=(-mp_map test.map)
            fi
            if [[ ${PR_SCRIPT:-keys} == contact ]]; then
                python3 -I "$HERE/../lagcomp/blood_room.py" "$T/host/test.map" --contact || return 1
                cp "$T/host/test.map" "$T/player/test.map" || return 1
                host+=(-mp_map test.map -mp_spawnweap 13)
                headless=()
                startDelay=9
                hostkeys=(LD_PRELOAD="$KEYS_LIB" NNB_KEYS="s12 hold:W:8 hold:S:2 hold:W:8")
                hostenv+=(NNB_STREAMLOG=1 NNB_TESTFACE=2)
                playerenv+=(NNB_STREAMLOG=1 NNB_TESTFACE=2)
            fi
            client=(-client 127.0.0.1 -port "${addr##*:}" -pname PLAYER)
            ;;
    esac
    if [[ ( ${PR_SCRIPT:-keys} =~ ^(circle|strafe|contact|lift|stairs|cobra|wheel)$ ) && ( $game == sw || $game == exhumed ) ]]; then
        # The host alone selects the map. A joining client should be
        # playing on that map even before the first state update.
        # A long directory used to truncate the transmitted name before
        # the filename. Only the basename belongs on the joining client.
        local dir=maps/episodes/additional-multiplayer-levels/test-rotation/level-1
        local maparg=test.map
        if [[ $game == sw && $rules == 2,* ]]; then
            # Also exercise a command-line path longer than SW's 80-byte
            # save field, with a dotted directory and an implicit extension.
            dir+=/map-pack.v2/extended-test
            maparg=test
        fi
        mkdir -p "$T/host/$dir"
        cp "$PR_MAP" "$T/host/$dir/test.map" || return 1
        host=(-map "$dir/$maparg" "${host[@]}")
    fi
    for f in "${files[@]}"; do
        [[ -f $f ]] || { echo "Missing game data: $f" >&2; return 1; }
        local name=${f##*/}
        [[ $game != duke ]] || name=DUKE3D.GRP
        for who in host player; do ln -sf "$(realpath "$f")" "$T/$who/$name" || return 1; done
    done
    if [[ $ROLE == host || ${PR_BUSY:-0} == 1 || ${PR_SCRIPT:-keys} =~ ^(furyshots|seek)$ ]]; then headless=(); fi
    local display=(env -u DISPLAY -u WAYLAND_DISPLAY SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy)
    ( cd "$T/host" && HOME="$T/host/home" exec "${display[@]}" "${hostenv[@]}" timeout "$((SECONDS_RUN+20))" \
        env "${hostkeys[@]}" "$HOST_BIN" --game "$game" "${common[@]}" "${headless[@]}" ${PR_HOSTOPT:-} "${host[@]}" < /dev/null > out.txt 2>&1 ) &
    pids+=($!)
    pause "$startDelay"
    local playerStart
    if [[ ${PR_SCRIPT:-keys} == menu ]]; then
        playerStart=$(python3 -I -c 'import time; print(time.monotonic())') || return 1
    fi
    ( cd "$T/player" && HOME="$T/player/home" exec "${display[@]}" "${playerenv[@]}" timeout "$SECONDS_RUN" \
        env "${playerkeys[@]}" "$B" --game "$game" "${common[@]}" "${client[@]}" < /dev/null > out.txt 2>&1 ) &
    pids+=($!)
    local playerStatus=0 playerPid=${pids[-1]}
    if [[ ${PR_VISITOR:-0} == 1 ]]; then
        # A fresh connection must use its own port and bypass the first
        # player's relay. A camera reset here used to undo a round trip
        # of turning on the player who was already in the game.
        local visitor=() arg
        for arg in "${client[@]}"; do
            case "$arg" in
                PLAYER) arg=VISITOR ;;
                "/p$((P+1))") arg="/p$((P+2))" ;;
                "$addr") arg="127.0.0.1:$P" ;;
                "$((P+50))") arg="$P" ;;  # Blood takes the port separately
            esac
            visitor+=("$arg")
        done
        mkdir -p "$T/visitor/home"
        for f in "$T"/player/*; do
            if [[ -L $f || $f == */test.map ]]; then cp -a "$f" "$T/visitor/" || return 1; fi
        done
        while ! grep -aq '^K .* down 79$' "$T/keys.txt" 2>/dev/null; do
            kill -0 "$playerPid" 2>/dev/null || { echo "FAIL $game: no held turn in $T" >&2; return 1; }
            sleep .1
        done
        pause 2
        ( cd "$T/visitor" && HOME="$T/visitor/home" exec "${display[@]}" timeout "$SECONDS_RUN" \
            "$B" --game "$game" "${common[@]}" "${visitor[@]}" < /dev/null > out.txt 2>&1 ) &
        pids+=($!)
        while ! grep -aiEq 'VISITOR.*(joined|is in the match)' "$T/player/out.txt"; do
            if grep -aq '^K .* up 79$' "$T/keys.txt" || ! kill -0 "$playerPid" 2>/dev/null; then
                echo "FAIL $game: visitor did not join during the turn in $T" >&2
                return 1
            fi
            sleep .1
        done
    fi
    wait "$playerPid" || playerStatus=$?
    cleanup
    if [[ $game == sw && ${PR_VISITOR:-0} == 1 && ${PR_HOSTOPT:-} != *--lockstep* ]]; then
        # Spawning a body used to zero its input cursor. The host then
        # built replacement inputs all the way from tick zero.
        if ! awk '
            /Late join: slot [0-9]+ comes in at tick/ {
                sub(/^.*Late join: slot /, ""); joined[$1] = $6
            }
            /async: tick [0-9]+ player [0-9]+ lead/ {
                sub(/^.*async: tick /, "")
                if ($3 in joined) {
                    if ($9 > $1 - joined[$3] + 1) bad = 1
                    checked++
                    delete joined[$3]
                }
            }
            END { exit bad || checked < 2 }
        ' "$T/host/out.txt"; then
            echo "FAIL sw: absent or excessive substitute inputs for a late join, see $T" >&2
            return 1
        fi
    fi
    # The player should run until its timeout. A trace from a client that
    # crashed partway through can otherwise look like a successful run.
    if [ "$playerStatus" -ne 124 ] || grep -aEq 'Caught signal: SIG(SEGV|ABRT|BUS|ILL|FPE)' "$T"/{host,player}/out.txt; then
        echo "FAIL $game: player exit $playerStatus, see $T" >&2
        return 1
    fi
    if ! grep -aiEq 'in the match (as player|at tick)|joined the match on |you joined the game|all players ready|Blood net: level.*started' "$T/player/out.txt"; then
        # Redneck can connect before the first level starts, without a late join.
        if [[ $game != rr ]] || ! awk '/INFO[|] Connected to /{connected=1} connected && /INFO[|] *(E[0-9]+L[0-9]+:|User Map:)/{entered=1} END{exit !entered}' "$T/player/out.txt"; then
            echo "FAIL $game: client never entered the network match, see $T" >&2
            return 1
        fi
    fi
    # Some games return to the menu on a network timeout and keep rendering
    # until SIGTERM. A successful initial join alone cannot validate recovery.
    if awk '/Caught signal: SIGTERM/{exit} {print}' "$T/player/out.txt" | grep -aiE 'lost connection to (the )?(server|host)|disconnected from (the )?host|removed by the host' > /dev/null; then
        echo "FAIL $game: player disconnected during the test, see $T" >&2
        return 1
    fi
    pause 1
    local label
    label=$(printf "%-4s rtt %3d" "$game" $((2 * delay)))
    local options=()
    [[ ${PR_VERBOSE:-0} != 1 ]] || options+=(-v)
    if ! grep -aFq "Executing ${startup##*/}" "$T/$me/out.txt"; then
        echo "FAIL $game: frame limit and bindings in ${startup##*/} were not loaded, see $T" >&2
        return 1
    fi
    if [[ ${PR_LOAD_MS:-0} != 0 ]] && ! grep -aq "SDL test load delay $PR_LOAD_MS ms" "$T/$me/out.txt"; then
        echo "FAIL $game: load delay never started, see $T" >&2
        return 1
    fi
    if [[ ${PR_FRAME_MS:-0} != 0 ]] && ! grep -aq "SDL test frame delay $PR_FRAME_MS ms" "$T/$me/out.txt"; then
        echo "FAIL $game: frame delay never started, see $T" >&2
        return 1
    fi
    if [[ ${PR_HITCH_MS:-0} != 0 ]] && ! grep -aq "SDL test single delay $PR_HITCH_MS ms" "$T/$me/out.txt"; then
        echo "FAIL $game: single delay never started, see $T" >&2
        return 1
    fi
    if [[ -n ${UDP_KEY_STALL:-} ]] && ! grep -q '^held input during scripted key stall' "$T/relay.txt"; then
        echo "FAIL $game: scripted key stall never ran, see $T" >&2
        return 1
    fi
    if [[ ${PR_SCRIPT:-keys} == contact ]]; then
        if [[ $game == blood ]]; then options+=(--check-contact); else options+=(--check-charge); fi
        if [[ $game == sw || $game == exhumed ]]; then
            if ! cmp -s "$PR_MAP" "$T/player/test.map" ||
               ! awk '/^F / { start=(($4 == -7000 || $4 == 7000) && $5 == 0); exit } END { exit !start }' "$T/trace.txt"; then
                echo "FAIL $game: the client's opening frame was not on the host's map, see $T" >&2
                return 1
            fi
        fi
        for who in host player; do
            if ! grep -aEq 'State stream: .*; 0 ticks (of players )?differed' "$T/$who/out.txt" ||
               grep -aEq 'State stream: .*; [1-9][0-9]* ticks (of players )?differed' "$T/$who/out.txt"; then
                echo "FAIL $game: missing or mismatched $who states during contact, see $T" >&2
                return 1
            fi
        done
    fi
    if [[ ${PR_SCRIPT:-keys} =~ ^(toycar|lamps)$ ]]; then
        python3 -I "$HERE/seppuku.py" check "$PR_SCRIPT" "$T/player/out.txt"
        return $?
    fi
    if [[ ${PR_SCRIPT:-keys} == vase ]]; then
        python3 -I "$HERE/../blood/vase.py" "$T/player/out.txt"
        return $?
    fi
    [[ ${PR_SCRIPT:-keys} != turn ]] || options+=(--check-turn --check-rest)
    [[ ${PR_SCRIPT:-keys} != sway ]] || options+=(--check-sway)
    [[ ${PR_SCRIPT:-keys} != boarding ]] || options+=(--check-boarding)
    [[ ${PR_SCRIPT:-keys} != chase ]] || options+=(--check-chase)
    [[ ${PR_SCRIPT:-keys} != pickup ]] || options+=(--check-pickup)
    [[ ${PR_SCRIPT:-keys} != marker ]] || options+=(--check-marker)
    [[ ${PR_SCRIPT:-keys} != lift ]] || options+=(--check-lift)
    [[ ${PR_SCRIPT:-keys} != swing ]] || options+=(--check-swing)
    if [[ ${PR_SCRIPT:-keys} == ride || ${PR_SCRIPT:-keys} == subway ]]; then
        options+=("--check-$PR_SCRIPT")
        [[ $ROLE != host ]] || options+=(--check-riders)
        if [[ ${UDP_BASELINE_HOLD:-0} -gt 0 ]] && ! grep -q '^held baseline datagram' "$T/relay.txt"; then
            echo "FAIL $game: no baseline was delayed, see $T" >&2
            return 1
        fi
    fi
    if [[ ${PR_SCRIPT:-keys} == arc ]]; then
        options+=(--check-arc)
        case "$game" in
            duke|ionfury|rr|nam|ww2gi) options+=(--fixed-turn) ;;
        esac
    fi
    [[ ${PR_SCRIPT:-keys} != circle ]] || options+=(--check-circle)
    [[ ${PR_SCRIPT:-keys} != strafe ]] || options+=(--check-strafe)
    [[ ${PR_SCRIPT:-keys} != mouse ]] || options+=(--check-mouse)
    if [[ ${PR_SCRIPT:-keys} == menu ]]; then
        options+=(--check-turn --check-menu)
        # A local camera can still turn while a paused match is stuck. Require
        # steady live states throughout Pause, the menu and the subsequent turn.
        # Starting a late join and waiting for the first picture can take
        # longer than the initial delay. Anchor the log window to real input.
        if ! awk -v started="$playerStart" '
        NR == FNR { if ($1 == "K" && $3 == "down" && $4 == 72) pressed=$2/1000-started; next }
        /State stream: [1-9][0-9]* states came and [1-9]/ {
            t=$1-pressed
            if (t >= 0 && t <= 20) {
                if (t - last > 3 && last > 0) stalled=1
                if (!seen++) first=t
                last=t
            }
        } END { exit !(pressed >= 0 && seen && first < 3 && last > 17 && !stalled) }' "$T/keys.txt" "$T/player/out.txt"; then
            echo "FAIL $game: state stream stopped during pause/menu test, see $T" >&2
            return 1
        fi
    fi
    python3 -I "$HERE/viewtrace.py" "${options[@]}" "$T/trace.txt" "$label" "$T/keys.txt" || return 1
    if [[ ${PR_SCRIPT:-keys} == wall ]]; then
        local -a checks=()
        if [[ ${PR_TAPS:-0} == 1 ]]; then checks+=(--taps); fi
        if [[ ${PR_VOICES:-0} == 1 ]]; then checks+=(--voices); fi
        python3 -I "$HERE/../lagcomp/impacts.py" "$T" "${checks[@]}" || return 1
    elif [[ ${PR_SCRIPT:-keys} == card ]]; then
        python3 -I "$HERE/../lagcomp/impacts.py" "$T" --card || return 1
    elif [[ ${PR_SCRIPT:-keys} =~ ^(stairs|cobra|wheel)$ ]]; then
        python3 -I "$HERE/../exhumed/weapons.py" "$PR_SCRIPT" "$T/player/out.txt" || return 1
    elif [[ ${PR_SCRIPT:-keys} == inventory ]]; then
        if ! awk -v hud="$PR_INV_HUD" '
        BEGIN { x = hud == 2 ? 80 : 110; y = hud == 2 ? 130 : 172 }
        /^inventory: tick / {
            if ($5 != hud || $9 != x "," y || $11 != (x - 5 + 28 * $7) "," (y - 5)) bad++
            if (!rows++ || $7 != prev) path = path $7
            prev = $7
            matchItem = $13
        } END { print rows, "inventory rows, selection:", path, "confirmed:", matchItem, "bad positions:", bad+0
                exit !(rows > 4 && path == "1210" && matchItem == "0" && !bad) }' "$T/player/out.txt"; then
            echo "FAIL Shadow Warrior inventory row or selection, see $T" >&2
            return 1
        fi
    elif [[ ${PR_SCRIPT:-keys} == switch ]]; then
        python3 -I "$HERE/switch.py" "$T" || return 1
    elif [[ ${PR_SCRIPT:-keys} == furyglass ]]; then
        python3 -I "$HERE/../lagcomp/fury.py" "$T" || return 1
    elif [[ ${PR_SCRIPT:-keys} == furyshots ]]; then
        local misses
        misses=$(awk '/Lag compensation: tick .* in sight, .*: miss$/ {++n} END{print n+0}' "$T/host/out.txt")
        if (( misses < 10 )) || grep -aEq '^tswatch: .* preview [0-9]+' "$T/player/out.txt"; then
            echo "FAIL Fury speculative player blood or insufficient missed shots ($misses), see $T" >&2
            return 1
        fi
        echo "PASS Fury no speculative blood, $misses confirmed misses"
    elif [[ ${PR_SCRIPT:-keys} == history ]]; then
        if ! grep -aiq '^osd: row .*historyprobe' "$T/$me/out.txt"; then
            echo "FAIL $game: no chat history when opening console, see $T" >&2
            return 1
        fi
        echo "PASS $game chat in console after HUD expiry"
    elif [[ ${PR_SCRIPT:-keys} == hud ]]; then
        # A late join can announce the initial HUD. Changing it twice
        # should add exactly two messages, even after many host updates.
        local hud
        hud=$(awk '/^match message 21[012] / {print $3}' "$T/player/out.txt" | xargs)
        if [[ $hud != '211 212' && $hud != '212 211 212' ]]; then
            echo "FAIL Fury HUD notifications: $hud, see $T" >&2
            return 1
        fi
        echo "PASS Fury local HUD changes: $hud"
    elif [[ ${PR_SCRIPT:-keys} == seek ]]; then
        PR_SEEK_ALLY=${PR_SEEK_ALLY:-0} python3 -I "$HERE/../lagcomp/seek.py" "$T/player/out.txt" || return 1
    elif [[ ${PR_SCRIPT:-keys} == launch || ${PR_SCRIPT:-keys} == throw ]]; then
        python3 -I "$HERE/../lagcomp/launch.py" "$game" "$T/player/out.txt" "$PR_SCRIPT" || return 1
    fi
    local ds
    ds=$(cat "$T"/*/out.txt | sed 's/\x1b\[[0-9;]*m//g' | grep -a -c -i -E 'out of sync|desync')
    if [ "$ds" != 0 ]; then
        echo "FAIL $game: $ds lines about lost sync in the logs, see $T" >&2
        return 1
    fi
}

case "$which" in
    both) games=(sw duke);;
    sw|duke|ionfury|blood|rr|exhumed|nam|ww2gi) games=("$which");;
    *) echo "Unknown game: $which" >&2; exit 2;;
esac
status=0
for d in $DELAYS; do
    for game in "${games[@]}"; do
        run "$game" "$d" || status=1
        cleanup
    done
done
exit "$status"
