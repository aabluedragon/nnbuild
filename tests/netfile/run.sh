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
#   NF_CATALOGUE_FILE   optional public map in NukemNet, to check both sources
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
if [[ -n ${NF_CATALOGUE_FILE:-} && ! -f $NF_CATALOGUE_FILE ]]; then
    echo "Missing NF_CATALOGUE_FILE" >&2
    exit 2
fi

link_data() {   # <game> <dir>
    case $1 in
        sw) ln -sf "$D/sw-shareware/SW.GRP" "$2/";;
        blood) for f in "$D"/blood-shareware/*.{RFF,ART,DAT,INI}; do [ -f "$f" ] && ln -sf "$f" "$2/"; done
               [ -f "$ROOT/eduke32.dat" ] && ln -sf "$ROOT/eduke32.dat" "$2/";;
        rr) for f in "$D"/rr-demo/*.{GRP,DAT,CON}; do [ -f "$f" ] && ln -sf "$f" "$2/"; done;;
        exhumed) ln -sf "$D/exhumed-demo/STUFF.DAT" "$2/";;
    esac
}

for g in $games; do
    T="$WORK/$g-$(date +%H%M%S)"; rm -rf "$T"; mkdir -p "$T/host/home" "$T/player/home"
    link_data $g "$T/host"; link_data $g "$T/player"
    head -c "$SIZE" /dev/urandom > "$T/host/nftest.dat"
    # A same-name, same-size local file must survive even a successful transfer.
    head -c "$SIZE" /dev/urandom > "$T/original"
    cp "$T/original" "$T/player/nftest.dat" || exit 2
    # A mistaken offer of a private entry must leave the other files intact.
    echo "console.log('PRIVATE_SCRIPT_EXECUTED')" > "$T/host/operator.Ts"
    # A pack may carry scripts as data. A virtual autojs directory in a
    # downloaded pack must not be discovered by the game or run on a client.
    python3 -I - "$T/host/nfpack.zip" <<'PY' || exit 2
import sys, zipfile
with zipfile.ZipFile(sys.argv[1], 'w') as archive:
    archive.writestr('autojs/download/index.ts', "console.log('PRIVATE_SCRIPT_EXECUTED')")
    archive.writestr('operator.ts', "console.log('PRIVATE_SCRIPT_EXECUTED')")
    archive.writestr('pack.txt', 'test data')
PY
    files=(--netfile operator.Ts --netfile nftest.dat --netfile nfpack.zip)
    if [[ -n ${NF_CATALOGUE_FILE:-} ]]; then
        name=${NF_CATALOGUE_FILE##*/}
        cp -- "$NF_CATALOGUE_FILE" "$T/host/$name" || exit 2
        files+=(--netfile "$name")
    fi
    port=$((port + 3))
    # --netfile before the game's own options: what follows -net is the transport's.
    # No lobby for any of them (Blood has no -masteraddr; it advertises only when told).
    ma="-masteraddr 127.0.0.1:9"; [ $g = blood ] && ma=""
    if [[ $g == blood || $g == rr ]]; then
        # Valid, same-name and same-size player and server revisions. In Blood
        # even the CRC of the whole file (including its footer) is identical.
        map=nfroom.map
        if [[ $g == rr ]]; then
            map="nnlinks/nfroom.map"
            mkdir -p "$T/host/nnlinks"
            python3 -I "$ROOT/tests/lagcomp/room.py" "$T/host/$map" --rr || exit 2
        else
            python3 -I "$ROOT/tests/lagcomp/blood_room.py" "$T/host/$map" || exit 2
        fi
        python3 -I - "$T" "$map" "$g" <<'PY' || exit 2
import struct, sys, zlib
from pathlib import Path
base = Path(sys.argv[1])
data = bytearray((base/'host'/sys.argv[2]).read_bytes())
blood = sys.argv[3] == 'blood'
data[18 if blood else 16] ^= 1  # starting angle
if blood:
    data[-4:] = struct.pack('<I', zlib.crc32(data[:-4]))
(base/'original.map').write_bytes(data)
(base/'player/nfroom.map').write_bytes(data)
PY
    fi
    case $g in
        sw)    host=(--game sw --gamegrp SW.GRP -nosetup -nologo --headless --startnow -name HOST
                     -autonet 0,0,0,1,0,0,0,3,0,1 -net /p$port /n0:4)
               join=(--game sw --gamegrp SW.GRP -nosetup -nologo -name PLAYER -net /p$((port+1)) /n0 127.0.0.1:$port);;
        blood) host=(--game blood --skip-menu -quick --headless --startnow -server 8 -port $port -pname host
                     -mp_mode 1 -mp_map "$map" -mp_dudes 0)
               join=(--game blood --skip-menu -quick -client 127.0.0.1 -port $port -pname PLAYER);;
        rr)    host=(--game rr -nosetup --headless -name HOST -server -port $port --startnow --latejoin -map "$map")
               join=(--game rr -nosetup -name PLAYER -connect 127.0.0.1:$port);;
        exhumed) host=(--game exhumed --skip-menu --headless -name HOST --startnow --latejoin -net /p$port /n0:4)
               join=(--game exhumed --skip-menu -name PLAYER -net /p$((port+1)) /n0 127.0.0.1:$port);;
    esac
    ( cd "$T/host" && HOME="$T/host/home" SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout 75 \
        "$B" -usecwd $ma "${files[@]}" "${host[@]}" < /dev/null > out.txt 2>&1 ) &
    sleep 12
    ( cd "$T/player" && HOME="$T/player/home" SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout 55 \
        "$B" -usecwd $ma "${join[@]}" < /dev/null > out.txt 2>&1 ) &
    wait
    joined=$(grep -aciE "joined the match|joined the game|You joined the game|Late join: in the match|is in the match after|multiplayer up|late-join client staged" "$T/player/out.txt" "$T/host/out.txt" | awk -F: '{s+=$NF} END {print s+0}')
    sync=$(grep -aciE "out of sync|desynchron" "$T/player/out.txt" "$T/host/out.txt" | awk -F: '{s+=$NF} END {print s+0}')
    if ! cmp -s "$T/player/nftest.dat" "$T/original"; then echo "FAIL $g: player's file was changed ($T)"; fail=1
    elif ! grep -aqF 'Ignoring --netfile for a private script' "$T/host/out.txt" ||
         find "$T/player" \( -iname operator.ts -o -iname index.ts \) -print -quit | grep -q . ||
         grep -aqF 'PRIVATE_SCRIPT_EXECUTED' "$T/player/out.txt"; then echo "FAIL $g: private script handling ($T)"; fail=1
    elif ! cmp -s "$T/host/nfpack.zip" "$T/player/netcache"/*/nfpack.zip; then echo "FAIL $g: missing data pack ($T)"; fail=1
    elif ! cmp -s "$T/host/nftest.dat" "$T/player/netcache"/*/nftest.dat; then echo "FAIL $g: the player has no identical copy ($T)"; fail=1
    elif ! grep -aqF 'Downloading nftest.dat from game server' "$T/player/out.txt"; then echo "FAIL $g: no game server fallback ($T)"; fail=1
    elif [[ $g == blood || $g == rr ]] && {
        ! cmp -s "$T/original.map" "$T/player/nfroom.map" ||
        ! cmp -s "$T/host/$map" "$T/player/netcache"/*/nfroom.map
    }; then echo "FAIL $g: wrong map revision or original changed ($T)"; fail=1
    elif [[ -n ${NF_CATALOGUE_FILE:-} ]] && {
        ! cmp -s "$NF_CATALOGUE_FILE" "$T/player/netcache"/*/"$name" ||
        ! grep -aqF "Received $name from NukemNet" "$T/player/out.txt" ||
        grep -aqF "sending $name (" "$T/host/out.txt"
    }; then echo "FAIL $g: expected $name from NukemNet only ($T)"; fail=1
    elif [ "$joined" -eq 0 ]; then echo "FAIL $g: the player did not get into the match ($T)"; fail=1
    elif [ "$sync" -ne 0 ]; then echo "FAIL $g: $sync out-of-sync lines ($T)"; fail=1
    else echo "PASS $g: $SIZE bytes arrived intact, player in the match ($T)"; fi
done
exit $fail
