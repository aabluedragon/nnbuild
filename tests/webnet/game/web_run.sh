#!/usr/bin/env bash
# Serves the web build with a game data file next to it, opens it in a headless
# browser, runs the given steps (see ../cdp.mjs) and collects the results.
#
#   NNB_GRP=/path/to/DUKE3D.GRP web_run.sh <tag> <steps...>
#
# Environment:
#   NNB_GRP    the data file to serve as DUKE3D.GRP (the shareware one will do); "none" serves none
#   WEB_DIR    the folder holding the web build (default: dist/web of this source tree)
#   WEB_QUERY  query string for the page, for example "args=-nosound"
#   WEB_HOST   the address the page is served on (default 127.0.0.1). A page from
#              another address over http is not a "secure context" and gets no WebTransport.
#   WEB_SECS   give up after this many seconds (default 240)
#   WORK       where results go (default: a folder under $TMPDIR or /tmp)
# The folder of the run is written to $WORK/run-last.txt; its result.txt is the summary.
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../../.." && pwd)
WORK="${WORK:-${TMPDIR:-/tmp}/nnb-webnet-game}"
WEB_DIR="${WEB_DIR:-$ROOT/dist/web}"
GRP="${NNB_GRP:?set NNB_GRP to a DUKE3D.GRP (or to none)}"
tag="$1"; shift
T="$WORK/run-$tag-$(date +%H%M%S)"
mkdir -p "$T/site" "$T/out"
cp "$WEB_DIR"/index.html "$WEB_DIR"/nnbuild.js "$WEB_DIR"/nnbuild.wasm "$T/site/" || { echo "web build not found in $WEB_DIR"; exit 1; }
cp "$WEB_DIR"/nnbuild64.js "$WEB_DIR"/nnbuild64.wasm "$T/site/" 2>/dev/null
[ "$GRP" != none ] && ln -sf "$GRP" "$T/site/DUKE3D.GRP"
PORT=$((8400 + RANDOM % 400))
WEB_HOST="${WEB_HOST:-127.0.0.1}"
( cd "$T/site" && exec python3 -I -m http.server "$PORT" --bind "$WEB_HOST" > "$T/server.txt" 2>&1 ) &
SERVER=$!
trap 'kill $SERVER 2>/dev/null' EXIT
for i in $(seq 1 40); do curl -s --noproxy '*' -o /dev/null "http://$WEB_HOST:$PORT/index.html" && break; sleep 0.25; done
url="http://$WEB_HOST:$PORT/index.html"
[ -n "$WEB_QUERY" ] && url="$url?$WEB_QUERY"
timeout "${WEB_SECS:-240}" node "$HERE/../cdp.mjs" "$url" "$T/out" "$@"
{
    echo "dir: $T"
    echo "== page console (last ${WEB_TAIL:-40} lines of $(wc -l < "$T/out/console.txt")):"
    tail -n "${WEB_TAIL:-40}" "$T/out/console.txt" | cut -c1-220
    echo "== requests the server saw:"
    grep -o '"GET [^"]*" [0-9]*' "$T/server.txt" | sort | uniq -c | head -12
    ls "$T/out"/*.png 2>/dev/null
} > "$T/result.txt" 2>&1
echo "$T" > "$WORK/run-last.txt"
