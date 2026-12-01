#!/usr/bin/env bash
# A host offers a file with --netfile; a player who does not have it joins the
# running match and must end up with an identical copy, in the match. For the
# games that send files with the shared transfer (glue/netshared.h): Shadow
# Warrior, Blood, Redneck Rampage and Exhumed. Everything runs on this computer, with no
# window and no sound.
#
#   NNB_DATA=$HOME/dev/build247/data tests/netfile/run.sh [sw] [blood] [rr] [exhumed]
#
# Environment:
#   NNB_DATA  a folder with sw-shareware/SW.GRP, blood-shareware/ (BLOOD.RFF ...)
#             rr-demo/ (REDNECK.GRP ...) and exhumed-demo/ (STUFF.DAT): the free
#             versions will do
#   NNB_BIN   the program (default: nnbuild in this source tree)
#   NF_SIZE   size of the offered file in bytes (default 300000: many pieces)
#   WORK      where runs go (default $TMPDIR/nnb-netfile)
# Prints one line a game, PASS or FAIL with the reason, and exits 1 on a FAIL.
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
B="${NNB_BIN:-$ROOT/nnbuild}"
D="${NNB_DATA:?set NNB_DATA}"
WORK="${WORK:-${TMPDIR:-/tmp}/nnb-netfile}"
SIZE="${NF_SIZE:-300000}"
games="${*:-sw blood rr exhumed}"
fail=0
port=$((24000 + RANDOM % 2000))

link_data() {   # <game> <dir>
    case $1 in
        sw) ln -sf "$D/sw-shareware/SW.GRP" "$2/";;
        blood) for f in "$D"/blood-shareware/*; do ln -sf "$f" "$2/"; done
               [ -f "$ROOT/eduke32.dat" ] && ln -sf "$ROOT/eduke32.dat" "$2/";;
        rr) for f in "$D"/rr-demo/*; do ln -sf "$f" "$2/"; done;;
        exhumed) for f in "$D"/exhumed-demo/*; do ln -sf "$f" "$2/"; done;;
    esac
}

for g in $games; do
    T="$WORK/$g-$(date +%H%M%S)"; rm -rf "$T"; mkdir -p "$T/host/home" "$T/player/home"
    link_data $g "$T/host"; link_data $g "$T/player"
    head -c "$SIZE" /dev/urandom > "$T/host/nftest.dat"
    port=$((port + 3))
    # --netfile before the game's own options: what follows -net is the transport's.
    # No lobby for any of them (Blood has no -masteraddr; it advertises only when told).
    ma="-masteraddr 127.0.0.1:9"; [ $g = blood ] && ma=""
    case $g in
        sw)    host=(--game sw --gamegrp SW.GRP -nosetup -nologo --headless --startnow -name HOST
                     -autonet 0,0,0,1,0,0,0,3,0,1 -net /p$port /n0:4)
               join=(--game sw --gamegrp SW.GRP -nosetup -nologo -name PLAYER -net /p$((port+1)) /n0 127.0.0.1:$port);;
        blood) host=(--game blood --skip-menu -quick --headless --startnow -server 8 -port $port -pname host
                     -mp_mode 1 -mp_level 1 1 -mp_dudes 0)
               join=(--game blood --skip-menu -quick -client 127.0.0.1 -port $port -pname PLAYER);;
        rr)    host=(--game rr -nosetup --headless -name HOST -server -port $port --startnow --latejoin --volume 1 --level 1)
               join=(--game rr -nosetup -name PLAYER -connect 127.0.0.1:$port);;
        exhumed) host=(--game exhumed --skip-menu --headless -name HOST --startnow --latejoin -net /p$port /n0:4)
               join=(--game exhumed --skip-menu -name PLAYER -net /p$((port+1)) /n0 127.0.0.1:$port);;
    esac
    ( cd "$T/host" && HOME="$T/host/home" SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout 75 \
        "$B" -usecwd $ma --netfile nftest.dat "${host[@]}" < /dev/null > out.txt 2>&1 ) &
    sleep 12
    ( cd "$T/player" && HOME="$T/player/home" SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout 55 \
        "$B" -usecwd $ma "${join[@]}" < /dev/null > out.txt 2>&1 ) &
    wait
    want=$(md5sum < "$T/host/nftest.dat")
    got=$( [ -f "$T/player/nftest.dat" ] && md5sum < "$T/player/nftest.dat")
    joined=$(grep -aciE "joined the match|joined the game|You joined the game|Late join: in the match|is in the match after|multiplayer up|late-join client staged" "$T/player/out.txt" "$T/host/out.txt" | awk -F: '{s+=$NF} END {print s+0}')
    sync=$(grep -aciE "out of sync|desynchron" "$T/player/out.txt" "$T/host/out.txt" | awk -F: '{s+=$NF} END {print s+0}')
    if [ "$want" != "$got" ]; then echo "FAIL $g: the player has no identical copy ($T)"; fail=1
    elif [ "$joined" -eq 0 ]; then echo "FAIL $g: the player did not get into the match ($T)"; fail=1
    elif [ "$sync" -ne 0 ]; then echo "FAIL $g: $sync out-of-sync lines ($T)"; fail=1
    else echo "PASS $g: $SIZE bytes arrived intact, player in the match ($T)"; fi
done
exit $fail
