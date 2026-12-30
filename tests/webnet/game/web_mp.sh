#!/usr/bin/env bash
# A match with a native host and the web build as a player.
#
#   NNB_GRP=/path/to/DUKE3D.GRP web_mp.sh <tag> <kind> <host options...> -- <steps...>
#
#   kind: wt       the page joins over WebTransport
#         rtc      over WebRTC
#         auto     whichever the page picks
#         bridge   through ws_udp_bridge.mjs (no browser transport at all)
#         menu-wt / menu-rtc / menu-auto / menu-bridge
#                  the page starts at the game's menu; the steps type the address
#   steps: what the browser does, see ../cdp.mjs
#
# Example: join a running match, walk, reload the page, rejoin.
#   web_mp.sh try wt -startnow -v1 -l1 -- s30 down:w s3 up:w reload s20 down:w s3 up:w
#
# Environment (besides web_run.sh's):
#   NNB_HOST    the native program (default: nnbuild in this source tree)
#   MP_SLOTS    slots the host opens (default: the host, the page and MP_NATIVE)
#   MP_NATIVE   how many native players join as well (default 0)
#   MP_ADDR     the host's address as the page is given it (default 127.0.0.1)
#   MP_PORT     the host's UDP port (default: a random one; the bridge listens on the next)
#   MP_QUERY    more query for the page, for example bits=32
#   MP_MAP      custom map to play and send to the page
#   MP_AFTER    keep the host running this many seconds after the browser is gone
#   MP_WAIT     start the page only once the host's output has this text (a slow host, such as one under Wine)
# The folder of the run is written to $WORK/mp-last.txt; its result.txt is the
# summary: the lines that matter from the host, the native players and the
# page, with a count of desync lines for each. That count must be 0.
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../../.." && pwd)
export WORK="${WORK:-${TMPDIR:-/tmp}/nnb-webnet-game}"
HOSTBIN="${NNB_HOST:-$ROOT/nnbuild}"
GRP="${NNB_GRP:?set NNB_GRP to a DUKE3D.GRP}"
# WEB_GAME=ionfury: an Ion Fury match (NNB_GRP is Ion Fury: Aftershock's fury.grp);
# WEB_GAME=ionfury-base: one of Ion Fury without Aftershock (NNB_GRP is its
# fury.grp). The page plays it too, from its page for that edition.
HGAME=duke; HDATA=DUKE3D.GRP
case "${WEB_GAME:-duke}" in ionfury|ionfury-base) HGAME=ionfury; HDATA=fury.grp ;; esac
tag="$1"; kind="$2"; shift 2
hostopts=()
while [ $# -gt 0 ] && [ "$1" != "--" ]; do hostopts+=("$1"); shift; done
shift
T="$WORK/mp-$tag-$(date +%H%M%S)"
mkdir -p "$T/host" "$T/home"
ln -sf "$GRP" "$T/host/$HDATA"
if [ -n "$MP_MAP" ]; then
    cp "$MP_MAP" "$T/host/test.map" || exit 1
    hostopts+=(-map test.map)
fi
HP=${MP_PORT:-$((25000 + RANDOM % 2000))}; WP=$((HP + 1))
pids=()
cleanup() { for p in "${pids[@]}"; do kill "$p" 2>/dev/null; done; }
trap cleanup EXIT

# The host: a dedicated server with no window and no sound.
( cd "$T/host" && HOME="$T/home" exec env -u DISPLAY -u WAYLAND_DISPLAY SDL_AUDIODRIVER=dummy timeout "${MP_HOST_SECS:-150}" "$HOSTBIN" --game "$HGAME" -usecwd -gamegrp "$T/host/$HDATA" -name SERVER -dedicated "${hostopts[@]}" -net "/p$HP" "/n0:${MP_SLOTS:-$((2 + ${MP_NATIVE:-0}))}" < /dev/null > "$T/host/out.txt" 2>&1 ) &
pids+=($!)
for i in $(seq 1 40); do ss -uln 2>/dev/null | grep -q ":$HP " && break; sleep 0.5; done
# MP_WAIT: wait (up to two minutes) until the host's output has this text, for a host that starts slowly.
[ -n "$MP_WAIT" ] && for i in $(seq 1 240); do grep -a -q -e "$MP_WAIT" "$T/host/out.txt" && break; sleep 0.5; done

# Native players in the same match, with no display of their own.
for n in $(seq 1 "${MP_NATIVE:-0}"); do
    d="$T/native$n"; mkdir -p "$d"; ln -sf "$GRP" "$d/$HDATA"
    ( sleep "${MP_NATIVE_DELAY:-4}"; cd "$d" && HOME="$T/home" exec env -u DISPLAY -u WAYLAND_DISPLAY SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout "${MP_HOST_SECS:-150}" "$HOSTBIN" --game "$HGAME" -usecwd --skip-menu --skip-cinema --gamegrp "$d/$HDATA" -name "NATIVE$n" -net "/p$((HP + 10 + n))" /n0 "127.0.0.1:$HP" < /dev/null > "$d/out.txt" 2>&1 ) &
    pids+=($!)
done

# The page joins as its own menu would send it: ?join=<address>, with ?net= naming the kind of connection.
ADDR="${MP_ADDR:-127.0.0.1}"
bridge() { node "$HERE/ws_udp_bridge.mjs" "$WP" 127.0.0.1 "$HP" > "$T/bridge.txt" 2>&1 & pids+=($!); sleep 0.7; }
case "$kind" in
    bridge)      bridge; query="net=bridge&join=127.0.0.1:$WP" ;;
    rtc)         query="net=rtc&join=$ADDR:$HP" ;;
    wt)          query="net=wt&join=$ADDR:$HP" ;;
    menu-bridge) bridge; query="net=bridge" ;;
    menu-*)      query="net=${kind#menu-}" ;;
    *)           query="join=$ADDR:$HP" ;;
esac

WEB_QUERY="${MP_QUERY:+$MP_QUERY&}$query&args=-sc%20-name%20WEBPLAYER" WEB_SECS="${WEB_SECS:-140}" WEB_TAIL=3 bash "$HERE/web_run.sh" "mp-$tag" "$@" > /dev/null 2>&1
R=$(cat "$WORK/run-last.txt")
sleep "${MP_AFTER:-0}"
{
    echo "dir: $T   page run: $R   host port $HP"
    echo "== host:"
    grep -a -n -i -E 'web browser|WebRTC|WebTransport|connected!|joined the game|Late joiner|sending .* snapshot|E[0-9]L[0-9]+:|timed out|dropp|closed the connection|never became|Out Of Sync|Desync' "$T/host/out.txt" | cut -c1-170 | awk '!seen[$0]++' | head -30
    echo "   desync lines: $(grep -a -c -i -E 'Desync|Out Of Sync' "$T/host/out.txt")   crash lines: $(grep -a -c -i -E 'SIGSEGV|segfault|fatal|AddressSanitizer' "$T/host/out.txt")"
    echo "   last: $(grep -a -v '^$' "$T/host/out.txt" | tail -1 | cut -c1-150)"
    [ -f "$T/bridge.txt" ] && { echo "== bridge:"; head -6 "$T/bridge.txt"; }
    for d in "$T"/native*; do
        [ -d "$d" ] || continue
        echo "== $(basename "$d"): desync lines $(grep -a -c -i -E 'Desync|Out Of Sync|Lost sync' "$d/out.txt"), crash lines $(grep -a -c -i -E 'SIGSEGV|segfault|fatal' "$d/out.txt")"
        grep -a -i -E 'Joined E|joined the game|Late join: loaded|Desync|Out Of Sync|Lost sync|timed out|left' "$d/out.txt" | cut -c1-150 | awk '!seen[$0]++' | head -8
    done
    echo "== web player:"
    echo "   desync lines: $(grep -a -c -i -E 'Desync|Out Of Sync|Lost sync' "$R/out/console.txt")"
    grep -a -i -E 'Connected to|No connection|Could not connect|retrying|joined the game|Late join: loaded|Joined E|Out Of Sync|Desync|Lost sync|RuntimeError|left|timed out' "$R/out/console.txt" | grep -v "^\[eval\]" | grep -v "WrongDocumentError" | cut -c1-190 | awk '!seen[$0]++' | head -24
    echo "== evals:"
    grep -a "^\[eval\]" "$R/out/console.txt" | sed 's/.*=> /=> /' | cut -c1-300
    ls "$R/out"/*.png 2>/dev/null
} > "$T/result.txt" 2>&1
echo "$T" > "$WORK/mp-last.txt"
cat "$T/result.txt"
