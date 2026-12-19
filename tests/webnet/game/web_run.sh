#!/usr/bin/env bash
# Serves the web build with a game data file next to it, opens it in a headless
# browser, runs the given steps (see ../cdp.mjs) and collects the results.
#
#   NNB_GRP=/path/to/DUKE3D.GRP web_run.sh <tag> <steps...>
#   WEB_GAME=sw NNB_GRP=/path/to/SW.GRP web_run.sh <tag> <steps...>
#   WEB_GAME=blood NNB_GRP=/path/to/BLOOD.RFF web_run.sh <tag> <steps...>
#   WEB_GAME=rr NNB_GRP=/path/to/REDNECK.GRP web_run.sh <tag> <steps...>
#   WEB_GAME=exhumed NNB_GRP=/path/to/STUFF.DAT web_run.sh <tag> <steps...>
#
# Environment:
#   WEB_GAME   the game: duke (default), ionfury (NNB_GRP: Ion Fury: Aftershock's fury.grp), ionfury-base
#              (the fury.grp of Ion Fury without Aftershock), sw, blood, rr or exhumed. It decides the name the data file
#              is served under and where the web build is looked for
#   NNB_GRP    the data file to serve next to the page (the shareware one will do); "none" serves none.
#              For Blood, the files of its folder that the game uses are served with it
#   WEB_DIR    the folder holding the web build (default: dist/web of this source tree,
#              dist/web-sw for Shadow Warrior)
#   WEB_PORT   the port the page is served on (default: a random one from 8400 to 8799)
#   WEB_QUERY  query string for the page, for example "args=-nosound"
#   WEB_HOST   the address the page is served on (default 127.0.0.1). A page from
#              another address over http is not a "secure context" and gets no WebTransport.
#   WEB_SECS   give up after this many seconds (default 240)
#   WORK       where results go (default: a folder under $TMPDIR or /tmp)
# The folder of the run is written to $WORK/run-last.txt; its result.txt is the summary.
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../../.." && pwd)
WORK="${WORK:-${TMPDIR:-/tmp}/nnb-webnet-game}"
case "${WEB_GAME:-duke}" in
    duke) dist=web;    data=DUKE3D.GRP ;;
    sw)   dist=web-sw; data=SW.GRP ;;
    swinduke) dist=web-swinduke; data=SW.GRP ;;      # with DUKE3D.GRP in the same folder
    blood) dist=web-blood; data=BLOOD.RFF ;;
    rr)   dist=web-rr; data=REDNECK.GRP ;;
    exhumed) dist=web-exhumed; data=STUFF.DAT ;;
    ionfury|ionfury-base) dist=web; data=fury.grp; WEB_QUERY="game=$WEB_GAME${WEB_QUERY:+&$WEB_QUERY}" ;;   # Duke's program, Ion Fury's page
    *)    echo "WEB_GAME: duke, ionfury, ionfury-base, sw, swinduke, blood, rr or exhumed"; exit 1 ;;
esac
WEB_DIR="${WEB_DIR:-$ROOT/dist/$dist}"
GRP="${NNB_GRP:?set NNB_GRP to the game data file, $data (or to none)}"
tag="$1"; shift
T="$WORK/run-$tag-$(date +%H%M%S)"
mkdir -p "$T/site" "$T/out"
# The page and the program: a 32-bit build, and a 64-bit one where the folder has it.
cp "$WEB_DIR"/index.html "$WEB_DIR"/*.js "$WEB_DIR"/*.wasm "$T/site/" || { echo "web build not found in $WEB_DIR"; exit 1; }
[ "$GRP" != none ] && ln -sf "$GRP" "$T/site/$data"
if [ "$GRP" != none ] && [ "${WEB_GAME:-duke}" = blood ]; then
    for f in "$(dirname "$GRP")"/*; do
        case "$(basename "$f" | tr a-z A-Z)" in
            *.RFF|*.ART|*.DAT|BLOOD.INI|*.AR_) ln -sf "$f" "$T/site/$(basename "$f" | tr a-z A-Z)" ;;
        esac
    done
fi
[ "$GRP" != none ] && [ "${WEB_GAME:-duke}" = swinduke ] && ln -sf "$(dirname "$GRP")/DUKE3D.GRP" "$T/site/DUKE3D.GRP"
PORT=${WEB_PORT:-$((8400 + RANDOM % 400))}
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
