#!/usr/bin/env bash
# Writes source/blood/src/aistates.h: every AI state of the game (the AISTATE
# objects defined in src/ai*.cpp), one line each, in a fixed order.
#
# A dude's XSPRITE points at its AI state. The state of a match that a player
# takes in place (state sync, LoadSave::SaveNetRepair) can not hold that
# address, which is another one in every program; it holds the state's number
# in this list instead (aiStateNumber, ai.cpp). Host and player must have the
# same list, so the file is kept in the source tree and its line count is part
# of the state's format.
#
# Run this again after adding, removing or renaming an AISTATE:
#
#   source/blood/aistates.sh           writes the file
#   source/blood/aistates.sh --check   only says whether the file is up to date
#                                      (exit status 1 if not; tests/blood/statesync.sh asks)
#
# A state that is missing from the file is noticed when the game runs: the
# host can not write its state down for a player then, and says so in its log.
#
# The custom dudes of modern maps (aicdud.cpp, nnexts.cpp: NOONE_EXTENSIONS)
# make their states at run time and are not built into this program; they are
# left out.
HERE=$(cd "$(dirname "$0")" && pwd)
OUT="$HERE/src/aistates.h"
list() {
    echo "// Every AI state, in a fixed order: the number a state has in the state of a"
    echo "// match that a player takes in place (aiStateNumber, ai.cpp). Written by"
    echo "// source/blood/aistates.sh from the AISTATE definitions in ai*.cpp; do not"
    echo "// edit it, run the script again."
    for f in $(cd "$HERE/src" && ls ai.cpp ai[a-z]*.cpp | LC_ALL=C sort); do
        case $f in aicdud.cpp) continue;; esac
        sed -n 's/^AISTATE \([A-Za-z_][A-Za-z0-9_]*\) *=.*/AISTATE_ENTRY(\1)/p' "$HERE/src/$f"
    done
}
if [ "$1" = --check ]; then
    if list | cmp -s - "$OUT"; then echo "$OUT is up to date"; exit 0; fi
    echo "$OUT is not up to date: run $0"; exit 1
fi
list > "$OUT"
echo "$(grep -c '^AISTATE_ENTRY' "$OUT") AI states in $OUT"
