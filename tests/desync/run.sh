#!/usr/bin/env bash
# The desync check every game shares (source/glue/nnbsynccheck.h) must notice a
# loss of sync, and must not see one where there is none. For each game a host
# runs a match and a player joins it; the player spoils its own random numbers
# on purpose (NNB_DESYNC_AT) a few seconds after it joined. The test passes when
# both the host and the player report the loss of sync, and a second run of
# the same match without the switch reports none. Everything runs on this
# computer, with no window and no sound.
#
# This is the test of the check alone. What happens next (the player is given
# the host's state and plays on) is tests/statesync/run.sh.
# The host is told not to send its state all the time (--staterate=0): with
# that state stream, the default since 1.0.40, the check reports nothing,
# because a difference is gone with the next state (tests/statestream).
#
#   NNB_DATA=$HOME/dev/build247/data tests/desync/run.sh [duke] [sw] [blood] [rr] [exhumed]
#
# Environment:
#   NNB_DATA  a folder with the free versions: duke3d-shareware/DUKE3D.GRP,
#             sw-shareware/SW.GRP, blood-shareware/, rr-demo/, exhumed-demo/
#   NNB_BIN   the program (default: nnbuild in this source tree)
#   AT        the player's tick at which it spoils its game (default 300)
#   WORK      where runs go (default $TMPDIR/nnb-desync)
# Prints two lines a game (spoiled, clean), PASS or FAIL, and exits 1 on a FAIL.
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
B="${NNB_BIN:-$ROOT/nnbuild}"
D="${NNB_DATA:?set NNB_DATA}"
WORK="${WORK:-${TMPDIR:-/tmp}/nnb-desync}"
AT="${AT:-300}"
games="${*:-duke sw blood rr exhumed}"
fail=0
port=$((26000 + RANDOM % 2000))
SYNCRE='out of sync|desynchron'

link_data() {   # <game> <dir>
    case $1 in
        duke) ln -sf "$D/duke3d-shareware/DUKE3D.GRP" "$2/";;
        sw) ln -sf "$D/sw-shareware/SW.GRP" "$2/";;
        blood) for f in "$D"/blood-shareware/*; do ln -sf "$f" "$2/"; done
               [ -f "$ROOT/eduke32.dat" ] && ln -sf "$ROOT/eduke32.dat" "$2/";;
        rr) for f in "$D"/rr-demo/*; do ln -sf "$f" "$2/"; done;;
        exhumed) for f in "$D"/exhumed-demo/*; do ln -sf "$f" "$2/"; done;;
    esac
}

run() {   # <game> <spoil: 0|1>
    local g=$1 spoil=$2 T host join env=""
    T="$WORK/$g-$spoil-$(date +%H%M%S)"; rm -rf "$T"; mkdir -p "$T/host/home" "$T/player/home"
    link_data $g "$T/host"; link_data $g "$T/player"
    port=$((port + 3))
    local ma="-masteraddr 127.0.0.1:9"; [ $g = blood ] && ma=""
    case $g in
        duke)  host=(--game duke --skip-menu --skip-cinema -gamegrp DUKE3D.GRP -name SERVER -dedicated -startnow -v1 -l1 -net /p$port /n0:4)
               join=(--game duke --skip-menu --skip-cinema -gamegrp DUKE3D.GRP -name PLAYER -net /p$((port+1)) /n0 127.0.0.1:$port);;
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
    [ "$spoil" = 1 ] && env="NNB_DESYNC_AT=$AT"
    ( cd "$T/host" && HOME="$T/host/home" SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout 60 \
        "$B" -usecwd $ma "${host[@]:0:2}" --staterate=0 "${host[@]:2}" < /dev/null > out.txt 2>&1 ) &
    sleep 8
    ( cd "$T/player" && HOME="$T/player/home" SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout 45 \
        env $env "$B" -usecwd $ma "${join[@]}" < /dev/null > out.txt 2>&1 ) &
    wait
    local h p spoiled
    h=$(grep -aciE "$SYNCRE" "$T/host/out.txt"); p=$(grep -aciE "$SYNCRE" "$T/player/out.txt")
    spoiled=$(grep -ac "NNB_DESYNC_AT\|DESYNC_AT" "$T/player/out.txt")
    if [ "$spoil" = 1 ]; then
        if [ "$spoiled" -eq 0 ]; then echo "FAIL $g spoiled: the player never spoiled its game ($T)"; fail=1
        elif [ "$h" -eq 0 ] || [ "$p" -eq 0 ]; then echo "FAIL $g spoiled: not reported (host $h lines, player $p) ($T)"; fail=1
        else echo "PASS $g spoiled: reported by the host ($h lines) and the player ($p) ($T)"; fi
    else
        if [ $((h + p)) -ne 0 ]; then echo "FAIL $g clean: $h + $p out-of-sync lines ($T)"; fail=1
        else echo "PASS $g clean: no out-of-sync line ($T)"; fi
    fi
}

for g in $games; do
    run $g 1
    run $g 0
done
exit $fail
