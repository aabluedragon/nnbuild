#!/usr/bin/env bash
# NNB_GRP=/path/to/DUKE3D.GRP bash tests/duke/skin-shadows.sh
set -eu
tests=$(cd "$(dirname "$0")/.." && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

# Face the bookstore switches in E1L2, with no monsters or other players.
# Watch the final render list, after scripts, skin selection and projection.
run=$(NNB_GRP="$(realpath "${NNB_GRP:?set NNB_GRP}")" MENU_GAME=duke WORK="$work" \
    NNB_TESTAT=0,18,-3040,9430,-1536,0 NNB_TESTF7=1 NNB_SKINLOG=frames NNB_TSWATCH=1400,1200 \
    NNB_TESTOSD='4:skin+"Pig+Cop";6:skin+default;7:r_shadows+0;8:skin+Octabrain' \
    bash "$tests/menus/run.sh" skin-shadows 10 "s2.7 hold:Mouse1:0.25 s1.4 hold:W:0.15" \
    --monsters 0 -v1 -l2 --skin "Assault Trooper" -nosound -nomusic)

awk '
    /Enemy skin: slot 0, Assault Trooper, stand,/ { idle = 1 }
    /Enemy skin: slot 0, Assault Trooper, fire,/  { fire = 1 }
    /Enemy skin: slot 0, Pig Cop, run,/           { walk = 1 }
    />skin default/  { stock = 1 }
    />r_shadows 0/   { disabled = 1 }
    /Enemy skin: slot 0, Octabrain,/ { switchedOff = disabled }
    # STAT_PLAYER and TSPR_TEMP. In this view the only temporary sprite
    # belonging to the player is its shadow, appended after the body.
    $1 == "tswatch:" && $15 == 10 {
        if (pending) {
            print "Missing shadow for player tile", tile, "at", time
            failed = 1
            exit 1
        }
        time = $3; owner = $6; tile = $12
        pending = !disabled
    }
    $1 == "tswatch:" && $15 == 99 && $6 == owner {
        if (!pending || $3 != time || $12 != tile) {
            print "Unexpected shadow for player tile", tile, $0
            failed = 1
            exit 1
        }
        pending = 0
        if (stock) restored++
        else frames[tile]++
    }
    END {
        if (failed) exit 1
        for (frame in frames) distinct++
        if (pending || !idle || !fire || !walk || distinct < 3 || !restored || !switchedOff) {
            print "Incomplete test", idle, fire, walk, distinct, restored, switchedOff
            exit 1
        }
        print "Player shadows matched", distinct, "skin frames and the default player"
    }
' "$run/out.txt"
