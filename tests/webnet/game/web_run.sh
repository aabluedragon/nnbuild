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
#              (the fury.grp of Ion Fury without Aftershock), nam, ww2gi, sw, blood, rr or exhumed.
#              This sets the data filename and the default web build directory.
#   NNB_GRP    the data file to serve next to the page (the shareware one will do); "none" serves none.
#              NAM also needs GAME.CON next to NAM.GRP.
#              For Blood, the files of its folder that the game uses are served with it
#   WEB_DIR    the folder holding the web build (default: dist/web of this source tree,
#              dist/web-sw for Shadow Warrior)
#   WEB_PORT   the port the page is served on (default: a random one from 8400 to 8799)
#   WEB_QUERY  query string for the page, for example "args=-nosound"
#   WEB_EXPECT_BITS  require the browser to load and run 32 or 64 bit WebAssembly
#   WEB_HOST   the address the page is served on (default 127.0.0.1). A page from
#              another address over http is not a "secure context" and gets no WebTransport.
#   WEB_SECS   give up after this many seconds (default 240)
#   WORK       where results go (default: a folder under $TMPDIR or /tmp)
# The folder of the run is written to $WORK/run-last.txt; its result.txt is the summary.
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../../.." && pwd)
WORK="${WORK:-${TMPDIR:-/tmp}/nnb-webnet-game}"
case "${WEB_EXPECT_BITS:-}" in
    ""|32|64) ;;
    *) echo "WEB_EXPECT_BITS must be 32 or 64" >&2; exit 1 ;;
esac
case "${WEB_GAME:-duke}" in
    duke) dist=web;    data=DUKE3D.GRP ;;
    sw)   dist=web-sw; data=SW.GRP ;;
    swinduke) dist=web-swinduke; data=SW.GRP ;;      # with DUKE3D.GRP in the same folder
    blood) dist=web-blood; data=BLOOD.RFF ;;
    rr)   dist=web-rr; data=REDNECK.GRP ;;
    exhumed) dist=web-exhumed; data=STUFF.DAT ;;
    ionfury|ionfury-base) dist=web; data=fury.grp; WEB_QUERY="game=$WEB_GAME${WEB_QUERY:+&$WEB_QUERY}" ;;   # Duke's program, Ion Fury's page
    nam|ww2gi)
        dist=web
        if [ "$WEB_GAME" = nam ]; then data=NAM.GRP; else data=WW2GI.GRP; fi
        WEB_QUERY="game=$WEB_GAME${WEB_QUERY:+&$WEB_QUERY}" ;;
    *)    echo "WEB_GAME: duke, ionfury, ionfury-base, nam, ww2gi, sw, swinduke, blood, rr or exhumed"; exit 1 ;;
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
[ "$GRP" != none ] && [ "${WEB_GAME:-duke}" = nam ] && ln -sf "$(dirname "$GRP")/GAME.CON" "$T/site/GAME.CON"
[ "$GRP" != none ] && [ "${WEB_GAME:-duke}" = swinduke ] && ln -sf "$(dirname "$GRP")/DUKE3D.GRP" "$T/site/DUKE3D.GRP"
PORT=${WEB_PORT:-$((8400 + RANDOM % 400))}
WEB_HOST="${WEB_HOST:-127.0.0.1}"
( cd "$T/site" && exec python3 -I -m http.server "$PORT" --bind "$WEB_HOST" > "$T/server.txt" 2>&1 ) &
SERVER=$!
trap 'kill $SERVER 2>/dev/null' EXIT
for i in $(seq 1 40); do curl -s --noproxy '*' -o /dev/null "http://$WEB_HOST:$PORT/index.html" && break; sleep 0.25; done
url="http://$WEB_HOST:$PORT/index.html"
[ -n "$WEB_QUERY" ] && url="$url?$WEB_QUERY"
# wait:match waits for the game's own confirmation that play has started.
steps=()
required_joins=0
match_expr="logLines.some(l=>/in the match (as player|at tick)|joined the match on |Blood net: level.*started|You joined the game|Exhumed: multiplayer up|Exhumed net: all players ready, starting level/i.test(l))"
# Redneck can enter the first level directly with the host. A transport
# connection or the headless host's spectator announcement alone is too early.
if [[ ${WEB_GAME:-duke} == rr ]]; then
    match_expr+=" || logLines.some((l,i)=>/INFO\| Connected to /i.test(l) && logLines.slice(i+1).some(m=>/INFO\| *(E[0-9]+L[0-9]+:|User Map:)/i.test(m)))"
fi
for step in "$@"; do
    if [[ $step == wait:match ]]; then
        ((++required_joins))
        step="wait:$match_expr:150"
    fi
    steps+=("$step")
done
status=0
timeout "${WEB_SECS:-240}" node "$HERE/../cdp.mjs" "$url" "$T/out" "${steps[@]}" || status=$?
{
    echo "dir: $T"
    echo "== page console (last ${WEB_TAIL:-40} lines of $(wc -l < "$T/out/console.txt")):"
    tail -n "${WEB_TAIL:-40}" "$T/out/console.txt" | cut -c1-220
    echo "== requests the server saw:"
    grep -o '"GET [^"]*" [0-9]*' "$T/server.txt" | sort | uniq -c | head -12
    ls "$T/out"/*.png 2>/dev/null
} > "$T/result.txt" 2>&1
echo "$T" > "$WORK/run-last.txt"
if (( required_joins )) && [[ $(grep -Fxc "[wait] $match_expr => true" "$T/out/console.txt") != "$required_joins" ]]; then
    status=1
fi
if [[ -n ${WEB_EXPECT_BITS:-} ]]; then
    # A query string requests a build. The page can fall back or restart
    # with another build, so check the final module and the game's banner.
    module=$(sed -nE 's|.*"GET /([[:alnum:]_-]+\.wasm)(\?[^ ]*)? HTTP/[^"]+" 200 .*|\1|p' "$T/server.txt" | tail -1)
    bits=$(sed -nE 's/.*Built [^,]*, .*, (32|64)-bit.*/\1/p' "$T/out/console.txt" | tail -1)
    case "$module" in
        *64.wasm) served=64 ;;
        *.wasm)   served=32 ;;
        *)        served= ;;
    esac
    if [[ $bits != "$WEB_EXPECT_BITS" || $served != "$bits" ]]; then
        echo "Expected WASM$WEB_EXPECT_BITS, served ${module:-no module}, game reported ${bits:-no architecture}" | tee -a "$T/result.txt" >&2
        status=1
    fi
fi
exit "$status"
