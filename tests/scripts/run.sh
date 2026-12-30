#!/usr/bin/env bash
# The build247 server script (tests/scripts/build247, a copy of build247's
# vienna/scripts) on a headless host of any game, with scripted players who
# type its chat commands. No display; Linux only.
#
#   NNB_DATA=/folder/with/the/game/data tests/scripts/run.sh <game>
#
#   game: duke | ionfury | sw | blood | rr | exhumed
#
# What happens (as build247's vienna/scripts/test/run-local.sh for Duke):
#   1. A host starts like the Vienna server: --headless --startnow --server-js server.ts --js-allow fs-read,console.
#   2. ALICE joins alone and types !help, !about, !levels and !map 3: the
#      level changes at once.
#   3. BOB joins (ALICE is greeted first, then BOB), asks for !map 2: a vote,
#      which passes with ALICE's !yes.
# It prints the host's and the players' lines and the number of desync lines.
#
# Environment: NNB_BIN (default: nnbuild of this tree), SDLKEYS (sdlkeys.so,
# built from tests/menus/sdlkeys.c when missing), PORT (default 28700), WORK
# (where runs go), SCRIPT (the server.ts to run).
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
game="${1:?usage: run.sh duke|sw|blood|rr|exhumed}"
B="${NNB_BIN:-$ROOT/nnbuild}"
D="${NNB_DATA:?set NNB_DATA to the folder with the game data}"
P="${PORT:-28700}"
S="${SCRIPT:-$HERE/build247/server.ts}"
W="${WORK:-${TMPDIR:-/tmp}/nnb-script-test}/$game-$(date +%H%M%S)"
K="${SDLKEYS:-$W/../sdlkeys.so}"
mkdir -p "$W/host/home" "$W/a/home" "$W/b/home"
[ -f "$K" ] || gcc -shared -fPIC -O1 -o "$K" "$ROOT/tests/menus/sdlkeys.c" $(sdl2-config --cflags) -lSDL2 -lpthread || exit 2

# Per game: its data files, the options of host and players, the levels the
# script offers (maplist.txt, read by levels.ts), the key that opens the chat,
# and the patterns of the log lines that show the level being loaded.
chat=t
slots=8
mapa=3 mapb=2   # the levels (numbers of !levels) A changes to alone and B asks a vote for
bwait=50 bkeys=16   # B joins this many seconds after A, and types after this many more
withb=1
# How host and players name the match's network (most games take --net; Blood
# and Redneck Rampage have options of their own). $1: the player's name,
# $2: its folder.
hostnet() { echo --name "SCRIPT TEST" --net "/p$P" "/n0:${SLOTS:-$slots}"; }
joinnet() { local port=$((P + 11)); [ "$2" = b ] && port=$((P + 12)); echo -name "$1" -net "/p$port" /n0 "127.0.0.1:$P"; }
case "$game" in
duke)
    files="DUKE3D.GRP"; gameopt="--game duke --gamegrp DUKE3D.GRP"
    hostopt="--coop 1 --volume 1 --level 1"; playeropt="--skip-cinema"
    levels="E1L1 E1L2 E1L3 E1L4 E1L5 E1L6"; levelpat='E1L[0-9]:|Entering'
    ;;
ionfury)   # on the Duke runtime: as duke, with Ion Fury's data (fury.grp and its fury.grpinfo)
    files="fury.grp fury.grpinfo"; gameopt="--game ionfury --gamegrp fury.grp"
    hostopt="--coop 1 --volume 1 --level 1"; playeropt="--skip-cinema"
    levels="E1L1 E1L2 E1L3 E1L4 E1L5 E1L6"; levelpat='E1L[0-9]:|Entering'
    ;;
sw)
    files="SW.GRP"; gameopt="--game sw -nologo -gamegrp SW.GRP"
    hostopt="-autonet 2,0,2,1,0,0,0,0,0,1"; playeropt="-autonet 2,0,2,1,0,0,0,0,0,1"
    levels="E1L1 E1L2 E1L3 E1L4"; levelpat='Loading level|changelevel'
    slots=4   # the shareware episode allows 4 players at most
    ;;
blood)
    files="BLOOD.INI BLOOD.RFF GUI.RFF SOUNDS.RFF SURFACE.DAT TABLES.DAT VOXEL.DAT SHARE000.ART"
    gameopt="--game blood -quick"
    hostopt="-mp_spectating"; playeropt=""
    hostnet() { echo -server "${SLOTS:-$slots}" -port "$P" -pname spectator; }
    joinnet() { echo -client 127.0.0.1 -port "$P" -pname "$1"; }
    levels="E1L1 E1L2 E1L3 E1L4"; levelpat='level e[0-9]m[0-9]* started|out of sync'
    ;;
rr)
    files="REDNECK.GRP"; gameopt="--game rr -nologo --gamegrp REDNECK.GRP"
    hostopt="--latejoin --volume 1 --level 1 --coop 1 --skill 2"; playeropt=""
    hostnet() { echo -name "SCRIPT TEST" -port "$P"; }
    joinnet() { echo -name "$1" -connect "127.0.0.1:$P"; }
    # With three or more in the match the game asks "send message to..." after
    # Enter, unless cl_automsg is on.
    for d in a b; do echo "cl_automsg 1" > "$W/$d/autoexec.cfg"; done
    # (The demo of 1997 has one map, E1L1: run it with LEVELS=E1L1. Then !map
    # can only answer that the level is being played; a level change needs
    # the full game.)
    levels="E1L1 E1L2 E1L3"; levelpat='changelevel|Entering|E[0-9]L[0-9]'
    ;;
exhumed)
    files="STUFF.DAT"; gameopt="--game exhumed"
    # The host starts once the first player is there (--nplayers 2, the
    # fewest it takes), so the script starts with ALICE already present.
    hostopt="--latejoin --nplayers 2"; playeropt=""
    # A player who joins the running match stalls it (the lockstep stops
    # right after the join; the host drops everybody after 12 s), with or
    # without a script. So B never joins late here: by default A plays alone
    # (the level changes at once); with TOGETHER=1, A and B are both there
    # from the start (--nplayers 3), B types later, and every !map is a vote.
    # The script starts once the match does, so it greets nobody.
    if [ -n "${TOGETHER:-}" ]; then hostopt="--nplayers 3"; bwait=1 bkeys=65; else withb=; fi
    levels="E1L1 E1L2 E1L3 E1L4"; levelpat='changelevel|level [0-9]+|Out Of Sync|desync'
    ;;
*) echo "unknown game $game"; exit 2 ;;
esac
[ -n "${LEVELS:-}" ] && levels="$LEVELS"
mapa="${MAPA:-$mapa}" mapb="${MAPB:-$mapb}"
for d in host a b; do
    for f in $files; do
        src=$(ls "$D"/* 2>/dev/null | grep -i "/$f\$" | head -1)
        [ -n "$src" ] && ln -sf "$src" "$W/$d/$f"
    done
done
printf '%s\n' $levels > "$W/host/maplist.txt"
headless="env -u DISPLAY -u WAYLAND_DISPLAY SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy NNB_SW_NETTRACE=120 BLOOD_SYNCDUMP=1"

# The host: as on the Vienna server.
mkfifo "$W/host/in"; ( timeout 120 tail -f /dev/null > "$W/host/in" & )
( cd "$W/host" && HOME="$W/host/home" $headless timeout 115 "$B" -usecwd $gameopt \
    --headless --startnow $hostopt ${HOSTOPT:-} --server-js "$S" --js-allow fs-read,console $(hostnet) < "$W/host/in" > out.txt 2>&1 & )
sleep 4

player() {   # folder, name, keys, seconds
    ( cd "$W/$1" && HOME="$W/$1/home" $headless timeout "$4" env LD_PRELOAD="$K" NNB_KEYS="$3" \
        "$B" -usecwd $gameopt -nosetup $playeropt ${PLAYEROPT:-} $(joinnet "$2" "$1") > out.txt 2>&1 & )
}
say() { printf 's1.5 key:%s s0.5 type:%s key:Enter ' "$chat" "$1" | sed 's/ARG/ key:Space type:/'; }

# A plays alone first: !help, !about, !levels, then !map 3 (changes at once).
# (A says !yes several times: whenever B's vote is open, one of them counts.)
player a ALICE "s14 $(say '!help') s2 $(say '!about') s2 $(say '!levels') s2 $(say "!mapARG$mapa") s30 $(say '!yes') s6 $(say '!yes') s6 $(say '!yes') s6 $(say '!yes') s6 $(say '!yes') s30" 115
sleep "$bwait"
# B joins: the greeting; then B asks for level 2, which needs a vote; A says !yes.
[ -n "$withb" ] && player b BOB "s$bkeys $(say '!vote') $(say "!mapARG$mapb") s4 $(say '!vote') s20" $((bkeys + 39))
sleep $((110 - bwait))

plain() { sed 's/\x1b\[[0-9;]*m//g' "$1"; }
echo "== host ($W/host)"
plain "$W/host/out.txt" | grep -a -i -E "build247|welcome|levels:|changelevel|Server|joined|left the|error|exception|$levelpat" | cut -c1-160
for d in a b; do
    echo "== $d"
    plain "$W/$d/out.txt" | grep -a -i -E "Server:|vote|$levelpat" | cut -c1-160
done
echo "desync lines: $(cat "$W"/*/out.txt | grep -a -c -i -E 'desynchron|out of sync')"
if [ "$game" = sw ]; then
    # Shadow Warrior prints sums over the game's state ("net trace", every
    # 120 moves): two copies must print the same sums for the same move.
    for d in host a b; do
        plain "$W/$d/out.txt" | grep -a 'net trace: level' | sed 's/.*net trace: level \([0-9]*\) move /\1./; s/ checks .*//' | awk -v who=$d '{ m = $1; $1 = ""; print m, who, $0 }'
    done > "$W/traces.txt"
    echo "net trace: moves compared: $(awk '{ c[$1]++ } END { k = 0; for (m in c) if (c[m] > 1) k++; print k }' "$W/traces.txt"),\
 moves whose sums differ: $(awk '{ m = $1; $1 = $2 = ""; if (m in line && line[m] != $0) bad[m] = 1; line[m] = $0 } END { k = 0; for (m in bad) k++; print k }' "$W/traces.txt")"
fi
if [ "$game" = blood ]; then
    # Blood writes sums over its whole state for every tick (BLOOD_SYNCDUMP).
    for d in a b; do
        echo "state of host and $d: $(python3 -I "$ROOT/tests/blood/syncdiff.py" "$W/host/syncdump.txt" "$W/$d/syncdump.txt")"
    done
fi
