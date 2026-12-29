#!/usr/bin/env bash
# NNB_FURY="/path/to/Ion Fury" bash tests/duke/fury-shadows.sh
# Repeat with Aftershock. Use the real CON scripts and a flat, empty room.
set -eu
tests=$(cd "$(dirname "$0")/.." && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
python3 -I "$tests/lagcomp/room.py" "$work/shadows.map" --contact

# Read the temporary sprite after the game's own EVENT_ANIMATESPRITES.
# Identify it independently of its palette so the wrong palette fails too.
cat > "$work/shadows.con" <<'CON'
definequote 16380 Player shadow has the wrong palette
definequote 16381 Player shadow has the wrong height
definequote 16382 Player shadow OK
appendevent EVENT_ANIMATESPRITES
    ifactor APLAYER
    ife tspr.tsprstatnum STAT_TSPR_TEMP
    ife tspr.tsprshade 127
    {
        ifn tspr.tsprpal userdef[].shadow_pal
            echo 16380
        else ifn tspr.tspryrepeat 2
            echo 16381
        else
            echo 16382
    }
endevent
CON

run=$(NNB_GRP="$(realpath "${NNB_FURY:?set NNB_FURY}/fury.grp")" MENU_GAME=ionfury \
    WORK="$work" NNB_TESTF7=1 bash "$tests/menus/run.sh" shadows 10 "" \
    -j "$work" -map shadows.map -mx shadows.con -nosound -nomusic)
if grep -m1 'VM| Player shadow has' "$run/out.txt"; then
    exit 1
fi
grep -m1 'VM| Player shadow OK' "$run/out.txt" || {
    tail -20 "$run/out.txt"
    echo "No player shadow was drawn in third person" >&2
    exit 1
}
