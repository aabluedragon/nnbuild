#!/usr/bin/env bash
# A Blood or Redneck Rampage match on a native host, joined from the web build
# while it runs (both games play over enet; NETCODE.md §7d and §11).
#
#   WEB_GAME=blood NNB_GRP=/path/to/BLOOD.RFF web_mp_enet.sh <tag> <kind> -- <steps...>
#   WEB_GAME=rr NNB_GRP=/path/to/REDNECK.GRP web_mp_enet.sh <tag> <kind> -- <steps...>
#
#   kind: wt       the page joins over WebTransport
#         rtc      over WebRTC (needs a browser that is allowed it: see README.md)
#         auto     whichever the page picks
#         bridge   through ws_udp_bridge.mjs (no browser transport at all)
#   steps: what the browser does, see ../cdp.mjs. For Blood, the step
#          "syncdump" takes the page's checksums of the whole state so far
#          (BLOOD_SYNCDUMP, see tests/blood); give it before each reload and
#          at the end. They are compared with the host's (tests/blood/syncdiff.py).
#
# The host is the desktop program without a window (--headless) that starts
# the match alone and lets players join while it runs (--startnow). There are
# enemies on the level, so that the game moves from the first second. The page
# joins after MP_JOIN_AFTER seconds; the steps can reload it, which leaves the
# match and joins it again.
#
# Example: join, walk and fire, play 30 seconds, reload, join again, play.
#   web_mp_enet.sh try wt -- "wait:logLines.some(l=>/joined the match|is in the match/i.test(l)):90" \
#       hold:w:2 hold:Mouse0:1 s30 reload "wait:...:90" hold:w:2 s20
#
# Environment (besides web_run.sh's):
#   WEB_GAME      blood or rr
#   NNB_HOST      the native program (default: nnbuild in this source tree)
#   MP_HOST_OPTS  the host's game options (Blood: -mp_dudes 1, enemies;
#                 Redneck Rampage: --coop 1 --skill 2)
#   MP_NATIVE     1: a native player joins too, before the page (default 0)
#   MP_ABORT_JOIN 1: close a Blood tab on admission and check the slot is released.
#                 With MP_NATIVE=1 also check a slower peer can finish the disconnect.
#   MP_CHANGE_JOIN 1: request E1M2 as soon as the host schedules the spawn.
#                 Combine with MP_ABORT_JOIN to close the tab at the same time.
#   MP_ADDR       the host's address as the page is given it (default 127.0.0.1;
#                 WebRTC needs the computer's network address)
#   MP_PORT       the host's UDP port (default: a random one; the bridge and the
#                 native player use the ones after it)
#   MP_JOIN_AFTER seconds the match runs before the page joins (default 12)
#   MP_QUERY      more query for the page, for example bits=32
#   MP_HOST_SECS  how long the host and the native player run (default 200)
# The folder of the run is written to $WORK/mp-last.txt; its result.txt is the
# summary: the lines that matter from the host, the native player and the
# page, with a count of "out of sync" lines for each. Every count must be 0.
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../../.." && pwd)
export WORK="${WORK:-${TMPDIR:-/tmp}/nnb-webnet-game}"
HOSTBIN="${NNB_HOST:-$ROOT/nnbuild}"
GRP="${NNB_GRP:?set NNB_GRP to BLOOD.RFF or REDNECK.GRP}"
game="${WEB_GAME:?set WEB_GAME to blood or rr}"
tag="$1"; kind="$2"; shift 2
while [ $# -gt 0 ] && [ "$1" != "--" ]; do shift; done
shift
steps=()
syncdump="eval:'SYNCDUMP '+(()=>{try{return Module.FS.readFile('/nnbuild-blood/syncdump.txt',{encoding:'utf8'})}catch(e){return ''}})()"
for s in "$@"; do
    if [ "$s" = syncdump ]; then
        steps+=("$syncdump")
    else
        steps+=("$s")
    fi
done
T="$WORK/mp-$game-$tag-$(date +%H%M%S)"
mkdir -p "$T/host" "$T/home"
HP=${MP_PORT:-$((25000 + RANDOM % 2000))}; WP=$((HP + 1))
natives=${MP_NATIVE:-0}
pids=()
cleanup() { for p in "${pids[@]}"; do pkill -KILL -P "$p" 2>/dev/null; kill "$p" 2>/dev/null; done; }
trap cleanup EXIT
headless=(env -u DISPLAY -u WAYLAND_DISPLAY SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy)

# data <folder>: the game's files in a folder of a player
data() {
    if [ "$game" = blood ]; then
        for f in "$(dirname "$GRP")"/*.[Rr][Ff][Ff] "$(dirname "$GRP")"/*.[Aa][Rr][Tt] "$(dirname "$GRP")"/*.[Dd][Aa][Tt] "$(dirname "$GRP")"/*.[Ii][Nn][Ii]; do
            [ -f "$f" ] && ln -sf "$f" "$1/"
        done
    else
        ln -sf "$GRP" "$1/REDNECK.GRP"
    fi
}

case "$game" in
    blood)
        hostopts=(--game blood -usecwd -nosetup -quick --headless -server 8 --startnow -port "$HP" -pname HOST ${MP_HOST_OPTS:--mp_dudes 1})
        nativeopts=(--game blood -usecwd -nosetup -quick -client 127.0.0.1 -port "$HP" -pname NATIVE1)
        started='level .* started'; joined='is in the match' ;;
    rr)
        hostopts=(--game rr -usecwd -nosetup --headless -port "$HP" --latejoin --volume 1 --level 1 ${MP_HOST_OPTS:---coop 1 --skill 2} -name HOST)
        nativeopts=(--game rr -usecwd -nosetup -connect "127.0.0.1:$HP" -name NATIVE1)
        started='E1L1:'; joined='joined the match' ;;
    *)  echo "WEB_GAME: blood or rr"; exit 1 ;;
esac

data "$T/host"
hostin=/dev/null
if [[ ${MP_CHANGE_JOIN:-0} == 1 ]]; then
    [[ $game == blood ]] || exit 1
    hostin="$T/control"
    mkfifo "$hostin" || exit 1
    export CDP_LEVEL_FIFO="$hostin"
fi
( cd "$T/host" && HOME="$T/home" exec "${headless[@]}" timeout -s KILL "${MP_HOST_SECS:-200}" env BLOOD_SYNCDUMP=1 "$HOSTBIN" "${hostopts[@]}" <> "$hostin" > "$T/host/out.txt" 2>&1 ) &
pids+=($!)
for i in $(seq 1 120); do grep -a -q -e "$started" "$T/host/out.txt" 2>/dev/null && break; sleep 0.25; done
sleep "${MP_JOIN_AFTER:-12}"            # the match runs alone, with things moving

# A native player in the same match, with no display of its own.
if [ "$natives" -ge 1 ]; then
    d="$T/native1"; mkdir -p "$d"; data "$d"
    nativeenv=()
    # Delay the native player's simulation so the disconnect notice can
    # arrive before this machine has played the newcomer's first tick.
    if [[ ${MP_ABORT_JOIN:-0} == 1 || ${MP_CHANGE_JOIN:-0} == 1 ]]; then nativeenv+=(NNB_SLOW_TICK=41); fi
    ( cd "$d" && HOME="$T/home" exec "${headless[@]}" timeout -s KILL "${MP_HOST_SECS:-200}" env BLOOD_SYNCDUMP=1 "${nativeenv[@]}" "$HOSTBIN" "${nativeopts[@]}" < /dev/null > "$d/out.txt" 2>&1 ) &
    pids+=($!)
    for i in $(seq 1 120); do grep -a -q -e "$joined" "$T/host/out.txt" 2>/dev/null && break; sleep 0.25; done
    sleep 3
fi

# The page joins as a link would send it: ?join=<address>, with ?net= naming
# the kind of connection.
ADDR="${MP_ADDR:-127.0.0.1}"
case "$kind" in
    bridge) node "$HERE/ws_udp_bridge.mjs" "$WP" 127.0.0.1 "$HP" > "$T/bridge.txt" 2>&1 & pids+=($!); sleep 0.7
            query="net=bridge&join=127.0.0.1:$WP" ;;
    rtc)    query="net=rtc&join=$ADDR:$HP" ;;
    wt)     query="net=wt&join=$ADDR:$HP" ;;
    *)      query="join=$ADDR:$HP" ;;
esac
name=-pname; [ "$game" = rr ] && name=-name
[ "$game" = blood ] && query="$query&env=BLOOD_SYNCDUMP=1"
if [[ ${MP_ABORT_JOIN:-0} == 1 || ${MP_CHANGE_JOIN:-0} == 1 ]]; then
    [[ $game == blood && ( $natives == 0 || $natives == 1 ) ]] || exit 1
    slot=$((natives + 1))
    export CDP_HOST_LOG="$T/host/out.txt"
    when="player $slot (WEBPLAYER) is in the match from tick"
    steps=()
    if [[ ${MP_CHANGE_JOIN:-0} == 1 ]]; then
        when="player $slot (WEBPLAYER) comes in at tick"
        steps+=("level-at:$when")
    fi
    if [[ ${MP_ABORT_JOIN:-0} == 1 ]]; then
        steps+=("leave-at:$when" s1)
    else
        steps+=(s4 "$syncdump")
    fi
fi
WEB_QUERY="${MP_QUERY:+$MP_QUERY&}$query&args=$name%20WEBPLAYER" WEB_SECS="${WEB_SECS:-200}" WEB_TAIL=3 bash "$HERE/web_run.sh" "mp-$game-$tag" "${steps[@]}" > /dev/null 2>&1
R=$(cat "$WORK/run-last.txt")
# The page's checksums, one file for each "syncdump" step (Blood).
python3 - "$R/out/console.txt" "$T" <<'PY'
import json, sys
n = 0
for line in open(sys.argv[1], errors="replace"):
    if line.startswith("[eval] ") and " => " in line and "SYNCDUMP" in line:
        text = json.loads(line.split(" => ", 1)[1])
        if text.startswith("SYNCDUMP "):
            n += 1
            open(f"{sys.argv[2]}/web-syncdump{n}.txt", "w").write(text[9:])
PY
sleep "${MP_AFTER:-3}"
plain() { sed 's/\x1b\[[0-9;]*m//g' "$1"; }
count() { grep -a -c -i -e "$2" "$1" 2>/dev/null; }
{
    echo "dir: $T   page run: $R   host port $HP   game $game"
    echo "== host:"
    plain "$T/host/out.txt" | grep -a -i -E 'web browser|level .* started|E1L1:|wants to join|is in the match|joined the match|left the|lost the connection|Pausing at tick|out of sync|Cannot join|SIGSEGV' | cut -c1-170 | awk '!seen[$0]++' | head -30
    echo "   out of sync lines: $(count "$T/host/out.txt" 'out of sync')   joins: $(count "$T/host/out.txt" "$joined")   crash lines: $(count "$T/host/out.txt" 'SIGSEGV\|SIGABRT\|SIGFPE')"
    for d in "$T"/native*; do
        [ -d "$d" ] || continue
        echo "== $(basename "$d"): out of sync lines $(count "$d/out.txt" 'out of sync'), crash lines $(count "$d/out.txt" 'SIGSEGV\|SIGABRT\|SIGFPE')"
        plain "$d/out.txt" | grep -a -i -E 'joined the match|is in the match|out of sync|left the' | cut -c1-150 | awk '!seen[$0]++' | head -8
    done
    echo "== web player:"
    echo "   out of sync lines: $(count "$R/out/console.txt" 'out of sync')   page loads that joined: $(grep -a -v '^\[wait\]' "$R/out/console.txt" | grep -a -c -E 'loaded the state of the match|Joined the match on')"
    grep -a -i -E 'Connected to|Could not connect|Connecting to|joined the match|is in the match|loading the .*-bit|out of sync|RuntimeError|Aborted|Returning to the menu|TIMED OUT|Lost connection|Disconnected' "$R/out/console.txt" | grep -v "^\[eval\]" | cut -c1-190 | awk '!seen[$0]++' | head -24
    for f in "$T"/web-syncdump*.txt; do
        [ -f "$f" ] || continue
        echo "== whole-state checksums, page ($(basename "$f"), $(grep -c '^L=' "$f") ticks) against the host: $(python3 "$ROOT/tests/blood/syncdiff.py" "$T/host/syncdump.txt" "$f"; echo " (status $?)")"
        [ -f "$T/native1/syncdump.txt" ] && echo "   and against the native player: $(python3 "$ROOT/tests/blood/syncdiff.py" "$T/native1/syncdump.txt" "$f"; echo " (status $?)")"
    done
    [ -f "$T/native1/syncdump.txt" ] && echo "== whole-state checksums, native player against the host: $(python3 "$ROOT/tests/blood/syncdiff.py" "$T/host/syncdump.txt" "$T/native1/syncdump.txt"; echo " (status $?)")"
    echo "== evals:"
    grep -a "^\[eval\]" "$R/out/console.txt" | grep -av SYNCDUMP | sed 's/.*=> /=> /' | cut -c1-300
    ls "$R/out"/*.png 2>/dev/null
} > "$T/result.txt" 2>&1
echo "$T" > "$WORK/mp-last.txt"
cat "$T/result.txt"
if [[ ${MP_ABORT_JOIN:-0} == 1 ]]; then
    left="player $slot (WEBPLAYER) left the game. Players now: $natives"
    grep -Fq "[leave-at] player $slot (WEBPLAYER)" "$R/out/console.txt" &&
    grep -aFq "lost the connection to player $slot (WEBPLAYER)" "$CDP_HOST_LOG" &&
    grep -aFq "$left" "$CDP_HOST_LOG" || exit 1
    if (( natives )); then
        grep -aFq "$left" "$T/native1/out.txt" || exit 1
    fi
fi
if [[ ${MP_CHANGE_JOIN:-0} == 1 ]]; then
    # A stale spawn can eventually run at its old tick on the new
    # map. Require the admission to precede the new map even then.
    grep -Fq "[level-at] $when" "$R/out/console.txt" || exit 1
    awk '/WEBPLAYER.*is in the match from tick/ { joined=1 }
         /level e1m2 started/ { level=1; exit }
         END { exit !(joined && level) }' "$CDP_HOST_LOG" || exit 1
    check_peer() {
        # The comparison must include actual gameplay on E1M2.
        grep -q '^L=.* level=1\.2#' "$1" &&
        python3 "$ROOT/tests/blood/syncdiff.py" "$T/host/syncdump.txt" "$1"
    }
    if (( natives )); then check_peer "$T/native1/syncdump.txt" || exit 1; fi
    if [[ ${MP_ABORT_JOIN:-0} != 1 ]]; then check_peer "$T/web-syncdump1.txt" || exit 1; fi
fi
