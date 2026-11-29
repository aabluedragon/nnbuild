#!/usr/bin/env bash
# A Shadow Warrior match with a native host and the web build as a player.
#
#   NNB_GRP=/path/to/SW.GRP web_mp_sw.sh <tag> <kind> [host options...] -- <steps...>
#
#   kind: wt       the page joins over WebTransport
#         rtc      over WebRTC
#         auto     whichever the page picks
#         bridge   through ws_udp_bridge.mjs (no browser transport at all)
#   steps: what the browser does, see ../cdp.mjs
#
# A Shadow Warrior match starts when all its players are there. The host
# therefore waits for them (/n0:<players>) and the page is the last to come.
# Every player is given the match's settings (-autonet), as a launcher does.
#
# Example: join, walk, fire.
#   web_mp_sw.sh try wt -- "wait:logLines.some(l=>l.includes('Loading level'))" s5 \
#       hold:w:2 hold:ControlRight:2 s20 shot:end
#
# Environment (besides web_run.sh's):
#   NNB_HOST      the native program (default: nnbuild in this source tree)
#   MP_AUTONET    the match's settings (default 0,0,0,1,0,0,2,3,0,1: a WangBang
#                 match on the first level without monsters; the third number
#                 is the monsters' skill, 0 for none)
#   MP_WEB_AUTONET  other settings for the page alone. The players then play
#                 different matches, which the game must report as out of sync.
#                 "none" gives the page none: it joins as a plain ?join= link does
#   MP_NATIVE     how many native players join as well (default 0)
#   MP_HOST_KEYS  keys for the host's own player, in the steps of
#                 tests/menus/sdlkeys.c; MP_SDLKEYS names the built sdlkeys.so
#   MP_ADDR       the host's address as the page is given it (default 127.0.0.1)
#   MP_PORT       the host's UDP port (default: a random one; the bridge and the
#                 native players use the ones after it)
#   MP_QUERY      more query for the page, for example bits=32
#   MP_HOST_SECS  how long the host and the native players run (default 150)
# The folder of the run is written to $WORK/mp-last.txt; its result.txt is the
# summary: the lines that matter from the host, the native players and the
# page, with a count of "out of sync" lines for each. That count must be 0.
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../../.." && pwd)
export WORK="${WORK:-${TMPDIR:-/tmp}/nnb-webnet-game}"
HOSTBIN="${NNB_HOST:-$ROOT/nnbuild}"
GRP="${NNB_GRP:?set NNB_GRP to a SW.GRP}"
tag="$1"; kind="$2"; shift 2
hostopts=()
while [ $# -gt 0 ] && [ "$1" != "--" ]; do hostopts+=("$1"); shift; done
shift
T="$WORK/mp-$tag-$(date +%H%M%S)"
mkdir -p "$T/host" "$T/home"
ln -sf "$GRP" "$T/host/SW.GRP"
HP=${MP_PORT:-$((25000 + RANDOM % 2000))}; WP=$((HP + 1))
AUTONET="${MP_AUTONET:-0,0,0,1,0,0,2,3,0,1}"
natives=${MP_NATIVE:-0}
pids=()
cleanup() { for p in "${pids[@]}"; do kill "$p" 2>/dev/null; done; }
trap cleanup EXIT
headless=(env -u DISPLAY -u WAYLAND_DISPLAY SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy)

# The host: a player like the others, with no window and no sound. Scripted
# keys, if any, go to the game only (not to "timeout").
keys=()
[ -n "$MP_HOST_KEYS" ] && keys=(env "LD_PRELOAD=${MP_SDLKEYS:?MP_HOST_KEYS needs MP_SDLKEYS, the built tests/menus/sdlkeys.c}" "NNB_KEYS=$MP_HOST_KEYS")
( cd "$T/host" && HOME="$T/home" exec "${headless[@]}" timeout "${MP_HOST_SECS:-150}" "${keys[@]}" "$HOSTBIN" --game sw -usecwd -nosetup -nologo -gamegrp "$T/host/SW.GRP" -name HOST -autonet "$AUTONET" "${hostopts[@]}" -net "/p$HP" "/n0:$((2 + natives))" < /dev/null > "$T/host/out.txt" 2>&1 ) &
pids+=($!)
for i in $(seq 1 40); do ss -uln 2>/dev/null | grep -q ":$HP " && break; sleep 0.5; done

# Native players in the same match, with no display of their own.
for n in $(seq 1 "$natives"); do
    d="$T/native$n"; mkdir -p "$d"; ln -sf "$GRP" "$d/SW.GRP"
    ( cd "$d" && HOME="$T/home" exec "${headless[@]}" timeout "${MP_HOST_SECS:-150}" "$HOSTBIN" --game sw -usecwd -nosetup -nologo -gamegrp "$d/SW.GRP" -name "NATIVE$n" -autonet "$AUTONET" -net "/p$((HP + 10 + n))" /n0 "127.0.0.1:$HP" < /dev/null > "$d/out.txt" 2>&1 ) &
    pids+=($!)
done

# The page joins as a link would send it: ?join=<address>, with ?net= naming
# the kind of connection, and the match's settings among its launch options.
ADDR="${MP_ADDR:-127.0.0.1}"
case "$kind" in
    bridge) node "$HERE/ws_udp_bridge.mjs" "$WP" 127.0.0.1 "$HP" > "$T/bridge.txt" 2>&1 & pids+=($!); sleep 0.7
            query="net=bridge&join=127.0.0.1:$WP" ;;
    rtc)    query="net=rtc&join=$ADDR:$HP" ;;
    wt)     query="net=wt&join=$ADDR:$HP" ;;
    *)      query="join=$ADDR:$HP" ;;
esac

webauto="%20-autonet%20${MP_WEB_AUTONET:-$AUTONET}"
[ "$MP_WEB_AUTONET" = none ] && webauto=
WEB_GAME=sw WEB_QUERY="${MP_QUERY:+$MP_QUERY&}$query&args=-name%20WEBPLAYER$webauto" WEB_SECS="${WEB_SECS:-140}" WEB_TAIL=3 bash "$HERE/web_run.sh" "mp-$tag" "$@" > /dev/null 2>&1
R=$(cat "$WORK/run-last.txt")
sleep "${MP_AFTER:-0}"
plain() { sed 's/\x1b\[[0-9;]*m//g' "$1"; }
{
    echo "dir: $T   page run: $R   host port $HP"
    echo "== host:"
    plain "$T/host/out.txt" | grep -a -n -i -E 'web browser|WebRTC|WebTransport|connected!|Loading level|out of sync|timed out|dropp|closed the connection|has quit|left the game' | cut -c1-170 | awk '!seen[$0]++' | head -30
    echo "   out of sync lines: $(grep -a -c -i 'out of sync' "$T/host/out.txt")   ready barriers passed: $(grep -a -c 'waitforeverybody' "$T/host/out.txt")   crash lines: $(grep -a -c -i -E 'SIGSEGV|segfault|fatal|AddressSanitizer' "$T/host/out.txt")"
    echo "   last: $(plain "$T/host/out.txt" | grep -a -v '^$' | tail -1 | cut -c1-150)"
    [ -f "$T/bridge.txt" ] && { echo "== bridge:"; head -6 "$T/bridge.txt"; }
    for d in "$T"/native*; do
        [ -d "$d" ] || continue
        echo "== $(basename "$d"): out of sync lines $(grep -a -c -i 'out of sync' "$d/out.txt"), crash lines $(grep -a -c -i -E 'SIGSEGV|segfault|fatal' "$d/out.txt")"
        plain "$d/out.txt" | grep -a -i -E 'Loading level|out of sync|timed out|has quit' | cut -c1-150 | awk '!seen[$0]++' | head -8
    done
    echo "== web player:"
    echo "   out of sync lines: $(grep -a -c -i 'out of sync' "$R/out/console.txt")   ready barriers passed: $(grep -a -c 'waitforeverybody' "$R/out/console.txt")"
    grep -a -i -E 'Connected to|No connection|Could not connect|Loading level|out of sync|RuntimeError|Returning to the menu|timed out|has quit|TIMED OUT' "$R/out/console.txt" | grep -v "^\[eval\]" | grep -v "WrongDocumentError" | cut -c1-190 | awk '!seen[$0]++' | head -24
    echo "== evals:"
    grep -a "^\[eval\]" "$R/out/console.txt" | sed 's/.*=> /=> /' | cut -c1-300
    ls "$R/out"/*.png 2>/dev/null
} > "$T/result.txt" 2>&1
echo "$T" > "$WORK/mp-last.txt"
cat "$T/result.txt"
