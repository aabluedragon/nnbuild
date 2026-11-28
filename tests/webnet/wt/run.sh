#!/bin/bash
# Tests the WebTransport transport (source/build/src/webnet_wt.cpp) against a
# real browser, without the game.
#
#     tests/webnet/wt/run.sh [group ...]
#
# It builds the transport with a small test host (echo_host.cpp), serves the
# test page (page/index.html) over http on 127.0.0.1, and drives headless
# Chrome through it. The groups, all run when none is named:
#
#     self   the byte-level self-test (selftest.cpp), plain and with sanitizers
#     ab     A: connect, then 1000 datagrams of 1 to 1100 bytes at 200 a second
#            B: a burst of 400 datagrams of 1000 bytes from the host
#            and the largest datagram that fits, in each direction
#     cd     C: a connection kept open for 90 s on one datagram every 5 s
#            D: two more pages at once; one closes, one is killed
#     e      E: a page that reloads and connects again
#     f      F: malformed traffic (fuzz.py) at a host built with sanitizers,
#            then a browser against that same host
#
# What it needs: g++, make, python3 with "cryptography", node, Chrome, and the
# driver that runs a page in headless Chrome (DRIVER below).
#
# Results go to $OUT/results; summary.py prints the verdict and is the exit status.
#
# The host normally shows the game's built-in certificates. Chrome only takes
# a certificate that has an extensions block; if today's built-in one has
# none, the browser tests use a throwaway certificate instead and say so.
# WT_TEST_CERTS=1 forces that, WT_TEST_CERTS=0 forbids it.

set -u

HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../../.." && pwd)
OUT=${OUT:-${TMPDIR:-/tmp}/nnb-webnet-wt}
RESULTS=$OUT/results
DRIVER=${DRIVER:-$HERE/../cdp.mjs}
export TMPDIR=${TMPDIR:-$OUT/tmp}
export OUT
mkdir -p "$TMPDIR" "$RESULTS"

GROUPS_WANTED=${*:-self ab cd e f}
wanted() { [[ " $GROUPS_WANTED " == *" $1 "* ]]; }

# Sleeps without the sleep command, which some sandboxes forbid.
pause() { timeout "$1" tail -f /dev/null; }

# High ports that nothing else is likely to hold, different on every run.
BASE_PORT=$((40000 + RANDOM % 20000))
HTTP_PORT=$BASE_PORT
PIDS=()
cleanup() { for pid in "${PIDS[@]}"; do kill "$pid" 2>/dev/null; done; }
trap cleanup EXIT

# ---- Build ----------------------------------------------------------------------

echo "== build"
if [ -z "${WT_TEST_CERTS:-}" ]; then
    # Does today's built-in certificate have what Chrome wants? (See above.)
    if python3 -I "$HERE/check_cert.py" "$ROOT/source/build/src"; then WT_TEST_CERTS=0; else WT_TEST_CERTS=1; fi
fi
if [ "$WT_TEST_CERTS" = 1 ]; then
    echo "   using a throwaway certificate for the browser tests"
    CERTS=TEST_CERTS=1
    SUFFIX=-testcerts
else
    CERTS=
    SUFFIX=
fi
echo "$WT_TEST_CERTS" > "$RESULTS/test-certs.txt"

make -C "$HERE" $CERTS > "$RESULTS/build.txt" 2>&1 && make -C "$HERE" asan $CERTS >> "$RESULTS/build.txt" 2>&1
if [ $? != 0 ]; then
    tail -30 "$RESULTS/build.txt"
    echo "build failed"
    exit 1
fi
grep -i "warning" "$RESULTS/build.txt" | head -20
HOST=$OUT/native$SUFFIX/echo_host
HOST_ASAN=$OUT/asan$SUFFIX/echo_host

# ---- The page -------------------------------------------------------------------

WWW=$OUT/www
mkdir -p "$WWW"
cp "$HERE/page/index.html" "$ROOT/platform/web/webnet-wt.js" "$WWW/"
if ! "$HOST" --hashes > "$RESULTS/hashes.json" 2> "$RESULTS/hashes-check.txt"; then
    cat "$RESULTS/hashes-check.txt"
    echo "the certificates and webnet_certs_hashes.inc disagree"
    exit 1
fi
echo "window.NNB_WT_HASHES = $(cat "$RESULTS/hashes.json");" > "$WWW/hashes.js"

python3 -I -m http.server "$HTTP_PORT" --bind 127.0.0.1 --directory "$WWW" > "$RESULTS/http.txt" 2>&1 &
PIDS+=($!)

# start_host <name> <port> [program]: a test host that logs to <name>-host.txt
# and keeps what it receives in <name>-capture.bin.
start_host() {
    "${3:-$HOST}" "$2" --capture "$RESULTS/$1-capture.bin" > "$RESULTS/$1-host.txt" 2>&1 &
    HOST_PID=$!
    PIDS+=($HOST_PID)
    pause 0.5
}

# stop_host: asks it to finish, so that it writes its counters (and, with the
# sanitizers, its leak report).
stop_host() {
    kill -TERM "$HOST_PID" 2>/dev/null
    wait "$HOST_PID" 2>/dev/null
    HOST_STATUS=$?
}

# browse <name> <port> <steps...>: one Chrome on the test page; what the page
# logs and what the steps evaluate to ends up in <name>/console.txt.
browse() {
    local name=$1 port=$2
    shift 2
    node "$DRIVER" "http://127.0.0.1:$HTTP_PORT/index.html?port=$port" "$RESULTS/$name" "$@" > "$RESULTS/$name-driver.txt" 2>&1
}

# ---- self -----------------------------------------------------------------------

if wanted self; then
    echo "== self-test"
    "$OUT/native$SUFFIX/selftest" > "$RESULTS/selftest.txt" 2>&1
    echo "status $?" >> "$RESULTS/selftest.txt"
    "$OUT/asan$SUFFIX/selftest" > "$RESULTS/selftest-asan.txt" 2>&1
    echo "status $?" >> "$RESULTS/selftest-asan.txt"
fi

# ---- A and B --------------------------------------------------------------------

if wanted ab; then
    echo "== A, B: echo, burst and sizes (one browser)"
    start_host ab $((BASE_PORT + 1))
    browse ab $((BASE_PORT + 1)) s1 'eval:connect()' 'eval:echoTest(1000, 200, 1, 1100)' 'eval:burstTest(400, 1000)' \
        'eval:sizeTest()' 'eval:echoTest(1000, 200, 1, 1100)'
    stop_host
fi

# ---- C and D --------------------------------------------------------------------

if wanted cd; then
    echo "== C, D: four browsers at once: idle for 90 s; a pair; one that closes; one that is killed"
    start_host cd $((BASE_PORT + 2))
    PORT=$((BASE_PORT + 2))

    # C: stays for 90 s on almost no traffic.
    browse c $PORT s1 'eval:connect()' 'eval:idleTest(90, 5)' &
    BROWSERS=($!)
    # D: this one keeps exchanging tagged datagrams while the others come and go.
    browse d-stays $PORT s1 'eval:connect()' 'eval:taggedTest(70, 50)' &
    BROWSERS+=($!)
    # D: this one closes its session properly.
    browse d-closes $PORT s1 'eval:connect()' 'eval:taggedTest(8, 50)' 'eval:closeNow()' s2 &
    BROWSERS+=($!)
    # D: this one is still connected when the driver kills its Chrome, so the host hears nothing more.
    browse d-killed $PORT s1 'eval:connect()' 'eval:taggedTest(4, 50)' 'eval:"killed at " + Date.now()' &
    BROWSERS+=($!)

    wait "${BROWSERS[@]}"
    stop_host
fi

# ---- E --------------------------------------------------------------------------

if wanted e; then
    echo "== E: reload"
    start_host e $((BASE_PORT + 3))
    node "$DRIVER" "http://127.0.0.1:$HTTP_PORT/index.html?port=$((BASE_PORT + 3))&auto=1" "$RESULTS/e" \
        "wait:window.state==='open':30" 'eval:echoTest(200, 200, 1, 1100)' reload s1 \
        "wait:window.state==='open':30" 'eval:echoTest(200, 200, 1, 1100)' > "$RESULTS/e-driver.txt" 2>&1
    stop_host
fi

# ---- F --------------------------------------------------------------------------

if wanted f; then
    echo "== F: malformed traffic"
    # Real traffic to replay comes from the earlier groups, when they ran.
    CAPTURE=$RESULTS/ab-capture.bin
    [ -s "$CAPTURE" ] || CAPTURE=$RESULTS/e-capture.bin

    # First at the ordinary build, as shipped: here the limit on new connections is in force.
    start_host f-plain $((BASE_PORT + 4))
    python3 -I "$HERE/fuzz.py" $((BASE_PORT + 4)) "$CAPTURE" > "$RESULTS/f-plain-fuzz.txt" 2>&1
    echo "status $?" >> "$RESULTS/f-plain-fuzz.txt"
    grep VmRSS "/proc/$HOST_PID/status" >> "$RESULTS/f-plain-fuzz.txt" 2>/dev/null
    stop_host
    echo "host status $HOST_STATUS" >> "$RESULTS/f-plain-fuzz.txt"

    # Then at the build with sanitizers, which also lets every connection attempt in.
    start_host f $((BASE_PORT + 5)) "$HOST_ASAN"
    for seed in 1 2 3; do
        python3 -I "$HERE/fuzz.py" $((BASE_PORT + 5)) "$CAPTURE" --seed $seed >> "$RESULTS/f-fuzz.txt" 2>&1
        echo "status $?" >> "$RESULTS/f-fuzz.txt"
    done
    grep VmRSS "/proc/$HOST_PID/status" >> "$RESULTS/f-fuzz.txt" 2>/dev/null

    # The same host must still serve a browser, and do so without tripping the sanitizers.
    browse f $((BASE_PORT + 5)) s1 'eval:connect()' 'eval:echoTest(1000, 200, 1, 1100)' 'eval:burstTest(400, 1000)'
    stop_host
    echo "host status $HOST_STATUS" >> "$RESULTS/f-fuzz.txt"
fi

echo
python3 -I "$HERE/summary.py" "$RESULTS" $GROUPS_WANTED
