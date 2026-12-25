#!/usr/bin/env bash
# Listen-server regression: a real muted mixer, an unmute and a second mute.
# Calls only the dummy output driver. Needs locally installed data and tracks.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here"/../.. && pwd)
bin=$(realpath "${NNB_BIN:-$root/nnbuild}")
data=$(realpath -s "${NNB_DATA:?set NNB_DATA to the game data directory}")
maps=$(realpath -ms "${NNB_VIENNA:-$data/../vienna}")
tmp=$(mktemp -d "${TMPDIR:-/tmp}/nnb-music-XXXXXX")
port=${PORT_BASE:-39751}
echo "Results in $tmp"
gcc -shared -fPIC -O1 -o "$tmp/probe.so" "$here"/{mixpeak,sdlkeys}.c $(sdl2-config --cflags --libs) -ldl -lpthread
export SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy
run()
(
    game=$1
    mkdir -p "$tmp/$game/home"
    cd "$tmp/$game"
    export HOME="$PWD/home"
    if [[ -f $(dirname "$bin")/eduke32.dat ]]; then ln -s "$(dirname "$bin")/eduke32.dat" .; fi
    flags=(--game "$game" -usecwd -nologo -nosetup --skip-menu)
    if [[ $game != blood ]]; then flags+=(-masteraddr 127.0.0.1:9); fi
    cmd=-cmd
    mute=(-cmd 'snd_enabled 0')
    case $game in
        duke|ionfury)
            if [[ $game == ionfury ]]; then
                grp=fury.grp
                ln -s "${NNB_FURY:?set NNB_FURY to the Ion Fury directory}/$grp" .
            else
                grp=DUKE3D.GRP
                ln -s "$data/duke3d-shareware/$grp" .
            fi
            cmd=--cmd
            mute=(-nosound)
            host=(--skip-cinema -gamegrp "$grp" -name HOST -startnow -monsters 0 -v1 -l1 -net /p"$port" /n0:4);;
        sw)
            ln -s "$data/sw-shareware/SW.GRP" .
            host=(-gamegrp SW.GRP -name HOST --startnow -autonet 2,3,0,1,0,0,0,0,0,1 -net /p"$port" /n0:4);;
        blood)
            ln -s "$data/blood-shareware"/{*.RFF,*.ART,*.DAT,BLOOD.INI} .
            host=(-quick --startnow -server 8 -port "$port" -pname HOST -mp_mode 1 -mp_dudes 0 -mp_protect 0);;
        rr)
            test -f "$maps/rr/maps/dwango5.mid" && test -f "$maps/rr/maps/dwango5.map" || {
                echo "Missing RR map or track in $maps/rr/maps, set NNB_VIENNA"; exit 2;
            }
            ln -s "$data/rr-demo"/{REDNECK.GRP,*.CON,*.DAT} "$maps/rr"/{maplist.txt,maps} .
            host=(-map maps/dwango5.map -name HOST -server -port "$port" --startnow --latejoin);;
        exhumed)
            test -f "$maps/powerslave/nnbdm.grp" || {
                echo "Missing nnbdm.grp in $maps/powerslave, set NNB_VIENNA"; exit 2;
            }
            ln -s "$data/exhumed-demo/STUFF.DAT" "$maps/powerslave"/{nnbdm.grp,maplist.txt} .
            flags+=(-g nnbdm.grp)
            mute=(-nosound)
            host=(-name HOST --startnow --latejoin -net /p"$port" /n0:4)
            mkdir -p peer/home
            ln -s "$PWD"/{STUFF.DAT,nnbdm.grp,maplist.txt} peer/
            (cd peer; sleep 1; HOME="$PWD/home" timeout -k 2 15 "$bin" "${flags[@]}" -name JOIN \
                -net /p"$((port+1))" /n0 "127.0.0.1:$port" </dev/null >out.txt 2>&1) &
            other=$!;;
        *) echo "Unsupported game $game"; exit 2;;
    esac
    rc=0
    NNB_KEYS="waitview s2 key:J s2 key:K s2 key:J s2 key:H s0.5 key:Enter" \
    NNB_KEYLOG="$PWD/keys.txt" NNB_VIEWTRACE="$PWD/trace.txt" NNB_TEST_WAITVIEW="$PWD/trace.txt" \
    timeout -k 2 19 env LD_PRELOAD="$tmp/probe.so" "$bin" "${flags[@]}" "${mute[@]}" \
        "$cmd" 'r_maxfps 60' "$cmd" 'bind J norepeat mus_enabled 0' "$cmd" 'bind K norepeat mus_enabled 1' \
        "$cmd" 'bind H norepeat quit' "$cmd" 'vidmode 720 480 8 0' "${host[@]}" </dev/null >out.txt 2>&1 || rc=$?
    if [[ $game == exhumed ]]; then wait "$other" || :; fi
    # Some games show an exit screen, which is outside the measured interval.
    if [[ $rc != 0 && $rc != 124 ]]; then echo "$game exited with status $rc"; exit 1; fi
    python3 - "$game" <<'PY'
import statistics
import sys
from pathlib import Path

keys = [float(line.split()[1]) for line in Path('keys.txt').read_text().splitlines() if 'down' in line]
assert len(keys) >= 4 and Path('trace.txt').stat().st_size, "did not reach gameplay"
peaks = [(float(t), int(v)) for t, v in (line.split() for line in Path('peaks.txt').read_text().splitlines())]
levels = []
for start, stop in zip([keys[0]-1700] + keys[:3], keys[:4]):
    samples = [v for t, v in peaks if start + 350 < t < stop - 150]
    assert len(samples) >= 10, "mixer not running"
    levels.append(int(statistics.median(samples)))
# Some drivers retain a quiet noise floor. Check each audible segment
# against the mute that follows it rather than an absolute soundtrack level.
ok = all(levels[i] > 2 * levels[i+1] + 4 for i in (0, 2))
print('PASS' if ok else 'FAIL', sys.argv[1], 'on/off/on/off', levels)
sys.exit(0 if ok else 1)
PY
)
if (($# == 0)); then set -- duke sw blood rr exhumed; fi
for game; do run "$game"; done
