#!/usr/bin/env bash
# Tests the WebRTC transport: with scripts, and against a real browser.
#
#   run.sh [S A B C D E F ...]      (no arguments: all of them)
#
# Builds the echo host (see Makefile), starts it and a web server for the test
# page on random ports of 127.0.0.1, and runs each test. Prints one line per
# check: "ok", "FAIL" or "SKIP", with the measured numbers. Exit status: 0 when
# everything passed, 1 when a check failed, 2 when nothing failed but something
# could not be run.
#
# No browser needed:
#   S  sctp_check.py: the SCTP and STUN code driven directly (no DTLS), its
#      time-outs, sixteen peers at once, and 20000 garbage SCTP packets;
#      dtls_check.py: the whole stack with the OpenSSL client as the DTLS end,
#      and forged datagrams sent into an open connection.
#      Both run against the build with address and undefined-behaviour checks.
#
# In headless Chrome:
#   A  connect; 1000 datagrams of 1-1100 random bytes at 200 a second come back intact
#   B  the host sends 400 datagrams of 1000 bytes in one go; the connection works afterwards
#   C  the connection stays open for 90 s with one small datagram every 5 s
#   D  two pages at once get only their own echoes; one is killed, the host
#      notices within its time-out and the other carries on
#   E  reloading the page reconnects
#
# Both:
#   F  fuzz.py: garbage, and cut-up and replayed copies of real packets, against
#      the checked build; it must keep running, report nothing, and still serve
#      afterwards. The real packets are the ones Chrome sent in the tests before
#      it, or, if there are none, the OpenSSL client's.
#
# The browser tests need a Chrome that may use WebRTC over UDP. A policy can
# forbid that (WebRtcIPHandling = disable_non_proxied_udp); Chrome then sends
# nothing at all to the host. This script looks for such a policy, and if it
# finds one it reports A-E as skipped instead of letting them time out. It does
# nothing to get around the policy. BROWSER=force runs them regardless.
#
# Environment:
#   WORK      where objects, programs, the served copy of the page and the
#             results go (default: a folder under $TMPDIR or /tmp)
#   CDP       the headless Chrome driver (cdp.mjs)
#   BROWSER   "force": run the browser tests even where a policy forbids
#             WebRTC over UDP; "no": skip them

set -u
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../../.." && pwd)
WORK=${WORK:-${TMPDIR:-/tmp}/nnb-webnet-rtc}
CDP=${CDP:-$HERE/../cdp.mjs}
BROWSER=${BROWSER:-auto}
BUILD=$WORK/build
OUT=$WORK/results
mkdir -p "$WORK/tmp" "$WORK/site" "$OUT"
export TMPDIR=$WORK/tmp

tests=${*:-S A B C D E F}
failed=0
skipped=0
pids=()

say() { echo "$*" | tee -a "$OUT/summary.txt"; }
check() {   # check <ok: 0 or 1> <text>
    if [ "$1" = 1 ]; then say "ok    $2"; else say "FAIL  $2"; failed=1; fi
}
skip() { say "SKIP  $1"; skipped=1; }
cleanup() { for p in "${pids[@]}"; do kill "$p" 2>/dev/null; done; }
trap cleanup EXIT
pause() { timeout "$1" tail -f /dev/null; }   # sleep, where sleep is not allowed

# A port nothing listens on, away from the ones this machine keeps for other things.
free_port() {
    while :; do
        p=$((20000 + (RANDOM * 32768 + RANDOM) % 40000))
        [ "$p" = 8765 ] || [ "$p" = 23513 ] && continue
        (exec 3<>/dev/tcp/127.0.0.1/"$p") 2>/dev/null && continue
        echo "$p"; return
    done
}

# The value of a field in the page's answer to an eval step: field <console.txt> <expression prefix> <name>
field() {
    grep -F "[eval] $2" "$1" 2>/dev/null | tail -n 1 | sed 's/^.*=> //' | python3 -I -c '
import json, sys
try: print(json.load(sys.stdin).get(sys.argv[1], ""))
except Exception: print("")' "$3"
}
at_least() { python3 -I -c 'import sys; print(1 if sys.argv[1] != "" and float(sys.argv[1]) >= float(sys.argv[2]) else 0)' "$1" "$2"; }
at_most() { python3 -I -c 'import sys; print(1 if sys.argv[1] != "" and float(sys.argv[1]) <= float(sys.argv[2]) else 0)' "$1" "$2"; }
is() { [ "$1" = "$2" ] && echo 1 || echo 0; }
none_in() { grep -c "$1" "$2" 2>/dev/null | grep -qx 0 && echo 1 || echo 0; }   # none_in <pattern> <file>
alive() { kill -0 "$1" 2>/dev/null && echo 1 || echo 0; }

# Starts the checked build of the echo host: checked_host <log> <port> [options]. Sets $checked.
checked_host() {
    local log=$1; shift
    ASAN_OPTIONS=detect_leaks=1:abort_on_error=0 "$BUILD/asan/echo_host" "$@" > "$log" 2>&1 &
    checked=$!
    pids+=($checked)
    pause 0.5
}
# Stops it and checks how it went: stop_checked <log> <what to call it>
stop_checked() {
    check "$(alive $checked)" "$2 was still running at the end"
    kill -TERM $checked 2>/dev/null; wait $checked; local code=$?
    check "$(is $code 0)" "$2 stopped cleanly, with no memory leaked: exit code $code"
    check "$(none_in 'Sanitizer\|runtime error' "$1")" "$2 reported no memory or undefined-behaviour error"
}

: > "$OUT/summary.txt"
say "== build"
if ! make -C "$HERE" -j"$(nproc)" OUT="$BUILD" all asan > "$OUT/build.txt" 2>&1; then
    say "FAIL  build (see $OUT/build.txt)"; exit 1
fi
check "$(none_in 'warning:' "$OUT/build.txt")" "builds without warnings"

cp "$HERE/test.html" "$ROOT/platform/web/webnet-rtc.js" "$WORK/site/"
FP=$(sed -n '/webnet_rtc_cert_sha256/,/};/p' "$ROOT/source/build/src/webnet_certs_hashes.inc" | grep -o '0x[0-9a-f][0-9a-f]' | sed 's/0x//' | tr -d '\n')

# The page keeps its own copy of the fixed names; they must be the header's.
same=1
for name in ICE_UFRAG ICE_PWD SCTP_PORT CHANNEL_ID; do
    c=$(sed -n "s/^#define WEBNET_RTC_$name *//p" "$ROOT/source/build/include/webnet_rtc_ids.h" | tr -d '"')
    j=$(sed -n "s/^var NNB_RTC_$name *= *//p" "$ROOT/platform/web/webnet-rtc.js" | tr -d "';")
    [ -n "$c" ] && [ "$c" = "$j" ] || same=0
done
check $same "webnet-rtc.js and webnet_rtc_ids.h hold the same fixed names"

# Can this Chrome use WebRTC over UDP at all?
browser=yes
why=
if [ "$BROWSER" = no ]; then
    browser=no; why="BROWSER=no"
elif [ "$BROWSER" != force ] && [ "${CDP_BROWSER:-}" != electron ]; then
    # (The policy is Chrome's: another browser, such as the Electron window
    # that cdp.mjs can drive with CDP_BROWSER=electron, is not under it.)
    policy=$(grep -ls 'disable_non_proxied_udp' /etc/opt/chrome/policies/managed/*.json /etc/chromium/policies/managed/*.json 2>/dev/null | head -n 1)
    if [ -n "$policy" ]; then
        browser=no; why="a Chrome policy forbids WebRTC over UDP on this machine ($policy)"
    elif [ ! -f "$CDP" ] || ! command -v node > /dev/null; then
        browser=no; why="the Chrome driver ($CDP) or node is missing"
    fi
fi
[ $browser = yes ] || say "== the browser tests will be skipped: $why"

HTTP=$(free_port)
python3 -I -m http.server "$HTTP" --bind 127.0.0.1 --directory "$WORK/site" > "$OUT/http.txt" 2>&1 &
pids+=($!)

UDP=$(free_port)
rm -f "$OUT/recorded.hex"
"$BUILD/native/echo_host" "$UDP" --record "$OUT/recorded.hex" > "$OUT/host.txt" 2>&1 &
HOST=$!
pids+=($HOST)
for i in $(seq 1 50); do curl -s -o /dev/null "http://127.0.0.1:$HTTP/test.html" && break; pause 0.2; done
say "== echo host on UDP $UDP, page on http://127.0.0.1:$HTTP"

# The address the page connects to. WebRTC does not connect to a loopback
# address: the browser's packets leave from its network address, and answers
# from 127.0.0.1 do not match. So the page is given this computer's own
# network address (RTC_HOST overrides it).
RTC_HOST=${RTC_HOST:-$(ip -4 route get 1.1.1.1 2>/dev/null | sed -n 's/.* src \([0-9.]*\).*/\1/p')}
RTC_HOST=${RTC_HOST:-127.0.0.1}
page="http://127.0.0.1:$HTTP/test.html?port=$UDP&fp=$FP&host=$RTC_HOST"
ready="wait:typeof nnbTest==='object':20"
chrome() { node "$CDP" "$@"; }   # chrome <url> <outdir> <steps...>

for t in $tests; do
case $t in
[A-E])
    if [ $browser = no ]; then skip "$t not run: $why"; continue; fi
    ;;
esac
case $t in
S)
    say "== S: the SCTP code, driven directly"
    PLAIN=$(free_port)
    checked_host "$OUT/S-plain-host.txt" "$PLAIN" --plain
    python3 -I "$HERE/sctp_check.py" 127.0.0.1 "$PLAIN" > "$OUT/S-sctp.txt" 2>&1
    check "$(grep -q '^sctp_check: all passed' "$OUT/S-sctp.txt" && echo 1 || echo 0)" "S $(grep '^sctp_check:' "$OUT/S-sctp.txt" | tail -n 1)"
    grep '^FAIL' "$OUT/S-sctp.txt" | while read -r line; do say "      $line"; done
    for what in 'a lone packet' 'the second packet' 'given up after' 'sixteen gets' 'says nothing for 30 s' 'STUN checks' 'at most 32' 'burst of 400'; do
        say "      $(grep -F "$what" "$OUT/S-sctp.txt" | head -n 1 | sed 's/^ok *//')"
    done
    stop_checked "$OUT/S-plain-host.txt" "S the host"

    say "== S: the whole stack, with the OpenSSL client"
    DTLS=$(free_port)
    checked_host "$OUT/S-dtls-host.txt" "$DTLS"
    python3 -I "$HERE/dtls_check.py" 127.0.0.1 "$DTLS" "$FP" > "$OUT/S-dtls.txt" 2>&1; code=$?
    if [ $code = 3 ]; then
        skip "S $(grep '^dtls_check:' "$OUT/S-dtls.txt" | tail -n 1)"
    else
        check "$(is $code 0)" "S $(grep '^dtls_check:' "$OUT/S-dtls.txt" | tail -n 1)"
        grep '^FAIL' "$OUT/S-dtls.txt" | while read -r line; do say "      $line"; done
        for what in 'Cipher is' 'several pieces' 'echoed intact' 'survives forged'; do
            say "      $(grep -F "$what" "$OUT/S-dtls.txt" | head -n 1 | sed 's/^ok *//')"
        done
    fi
    check "$(none_in 'warning:' "$OUT/S-dtls-host.txt")" "S the host logged no warning (every datagram fitted in a packet)"
    stop_checked "$OUT/S-dtls-host.txt" "S the host"
    ;;
A)
    say "== A: connect and echo"
    chrome "$page" "$OUT/A" "$ready" "eval:nnbTest.connect()" "eval:nnbTest.echo(1000,200,1,1100)"
    c=$OUT/A/console.txt
    ms=$(field "$c" nnbTest.connect connectMs)
    check "$(at_most "$ms" 3000)" "A connects in under 3 s: $ms ms"
    check "$(at_least "$(field "$c" nnbTest.echo percent)" 99)" "A at least 99% of 1000 datagrams echoed: $(field "$c" nnbTest.echo received) of $(field "$c" nnbTest.echo sent) sent in $(field "$c" nnbTest.echo sendMs) ms, $(field "$c" nnbTest.echo bytes) bytes"
    check "$(is "$(field "$c" nnbTest.echo wrong)" 0)" "A every echo is intact: $(field "$c" nnbTest.echo wrong) wrong"
    if [ ! -s "$OUT/recorded.hex" ]; then
        say "      note: the browser sent nothing at all to the host's UDP port. Chrome behaves so when"
        say "      WebRTC over UDP is turned off (policy WebRtcIPHandling, see chrome://policy)."
    fi
    ;;
B)
    say "== B: burst from the host"
    chrome "$page" "$OUT/B" "$ready" "eval:nnbTest.connect()" "eval:nnbTest.burst(400,1000)" "eval:nnbTest.echo(200,200,1,1100)" "eval:nnbTest.burst(400,1000)"
    c=$OUT/B/console.txt
    first=$(grep -F '[eval] nnbTest.burst' "$c" | head -n 1 | sed 's/^.*=> //')
    check "$(at_least "$(echo "$first" | sed -n 's/^.*"percent":\([0-9.]*\).*$/\1/p')" 90)" "B first burst of 400 x 1000 bytes: $first"
    check "$(at_least "$(field "$c" nnbTest.echo percent)" 99)" "B the connection works after the burst: $(field "$c" nnbTest.echo received) of $(field "$c" nnbTest.echo sent) echoed, $(field "$c" nnbTest.echo wrong) wrong"
    check "$(at_least "$(field "$c" nnbTest.burst percent)" 90)" "B second burst: $(field "$c" nnbTest.burst received) of 400 in $(field "$c" nnbTest.burst ms) ms, $(field "$c" nnbTest.burst wrong) wrong, $(field "$c" nnbTest.burst repeated) repeated"
    ;;
C)
    say "== C: 90 s nearly idle"
    chrome "$page" "$OUT/C" "$ready" "eval:nnbTest.connect()" "eval:nnbTest.idle(90,5)" "eval:nnbTest.echo(50,100,1,1100)"
    c=$OUT/C/console.txt
    check "$(is "$(field "$c" nnbTest.idle stillOpen)" True)" "C still open after $(field "$c" nnbTest.idle seconds) s: $(field "$c" nnbTest.idle received) of $(field "$c" nnbTest.idle sent) small datagrams echoed"
    check "$(is "$(field "$c" nnbTest.idle received)" "$(field "$c" nnbTest.idle sent)")" "C every idle datagram echoed"
    check "$(at_least "$(field "$c" nnbTest.echo percent)" 99)" "C echo works afterwards: $(field "$c" nnbTest.echo received) of 50"
    ;;
D)
    say "== D: two pages, one killed"
    lines=$(wc -l < "$OUT/host.txt")
    # Page 1 lives about 8 s and is then killed with its browser, so the host
    # hears nothing more from it. Page 2 lives on past the host's 30 s time-out.
    chrome "$page" "$OUT/D1" "$ready" "eval:nnbTest.connect()" "eval:nnbTest.echo(600,100,1,1100)" &
    one=$!
    chrome "$page" "$OUT/D2" "$ready" "eval:nnbTest.connect()" "eval:nnbTest.echo(600,100,1,1100)" "eval:nnbTest.idle(40,1)" "eval:nnbTest.echo(300,100,1,1100)" "eval:nnbTest.stray"
    wait $one
    c1=$OUT/D1/console.txt; c2=$OUT/D2/console.txt
    check "$(at_least "$(field "$c1" nnbTest.echo percent)" 99)" "D page 1: $(field "$c1" nnbTest.echo received) of 600 echoed, $(field "$c1" nnbTest.echo wrong) not its own"
    check "$(is "$(field "$c1" nnbTest.echo wrong)" 0)" "D page 1 got only its own echoes"
    first=$(grep -F '[eval] nnbTest.echo' "$c2" | head -n 1 | sed 's/^.*=> //')
    check "$(echo "$first" | grep -q '"wrong":0,' && echo 1 || echo 0)" "D page 2 got only its own echoes while both were connected: $first"
    tail -n +"$((lines + 1))" "$OUT/host.txt" > "$OUT/D-host.txt"
    # Of the two pages that connected in this test, exactly one must be seen to
    # go silent: page 1. (A browser killed at the end of an earlier test goes
    # silent in this stretch of the log too; it did not connect here.)
    ours=0
    for port in $(grep ' connected' "$OUT/D-host.txt" | sed 's/^.*:\([0-9]*\) connected.*$/\1/'); do
        grep -q ":$port timed out" "$OUT/D-host.txt" && ours=$((ours + 1))
    done
    check "$(is $ours 1)" "D the host logged the killed page's end: $(grep 'timed out' "$OUT/D-host.txt" | tail -n 1)"
    check "$(is "$(field "$c2" nnbTest.idle stillOpen)" True)" "D page 2 stayed open: $(field "$c2" nnbTest.idle received) of $(field "$c2" nnbTest.idle sent) idle datagrams echoed"
    check "$(at_least "$(field "$c2" nnbTest.echo percent)" 99)" "D page 2 works after page 1 is gone: $(field "$c2" nnbTest.echo received) of 300 echoed, $(field "$c2" nnbTest.echo wrong) wrong"
    ;;
E)
    say "== E: reload"
    lines=$(wc -l < "$OUT/host.txt")
    chrome "$page&auto=1" "$OUT/E" "$ready" "wait:nnbTest.open:10" "eval:nnbTest.connectMs" "eval:nnbTest.echo(200,200,1,1100)" reload s0.5 "$ready" "wait:nnbTest.open:10" "eval:nnbTest.connectMs" "eval:nnbTest.echo(200,200,1,1100)" "eval:nnbTest.close()" s1
    c=$OUT/E/console.txt
    tail -n +"$((lines + 1))" "$OUT/host.txt" > "$OUT/E-host.txt"
    check "$(grep -c 'nnbTest.open => true' "$c" | grep -qx 2 && echo 1 || echo 0)" "E connected before and after the reload: $(grep -F '[eval] nnbTest.connectMs' "$c" | sed 's/^.*=> //' | tr '\n' ' ')ms"
    check "$(grep -F '[eval] nnbTest.echo' "$c" | grep -c '"percent":100' | grep -qx 2 && echo 1 || echo 0)" "E echo works both times: $(grep -F '[eval] nnbTest.echo' "$c" | sed 's/^.*"received":\([0-9]*\).*$/\1/' | tr '\n' ' ')of 200"
    check "$(grep -c ' connected' "$OUT/E-host.txt" | grep -qx 2 && echo 1 || echo 0)" "E the host saw two connections from different ports: $(grep ' connected' "$OUT/E-host.txt" | sed 's/^.*WebRTC: //' | tr '\n' ' ')"
    say "      how the host saw them end: $(grep -E ' left | timed out | lost ' "$OUT/E-host.txt" | sed 's/^.*WebRTC: //' | tr '\n' ';')"
    ;;
F)
    say "== F: garbage against the build with address and undefined-behaviour checks"
    # Real packets to cut up and replay: the browser's, from the tests above, if
    # it sent any DTLS; otherwise the OpenSSL client's, from a session recorded
    # now with nothing forged in it (--inject 0).
    real=$OUT/recorded.hex
    whose="headless Chrome"
    if ! awk '$3 ~ /^1[4-7]/ { found = 1 } END { exit !found }' "$real" 2>/dev/null; then
        real=$OUT/openssl-recorded.hex
        whose="the OpenSSL client"
        rm -f "$real"
        RECORD=$(free_port)
        "$BUILD/native/echo_host" "$RECORD" --record "$real" > "$OUT/F-record-host.txt" 2>&1 &
        recorder=$!
        pids+=($recorder)
        pause 0.3
        python3 -I "$HERE/dtls_check.py" 127.0.0.1 "$RECORD" "$FP" --inject 0 > "$OUT/F-record.txt" 2>&1
        kill -TERM $recorder 2>/dev/null; wait $recorder
    fi
    FUZZ=$(free_port)
    checked_host "$OUT/F-host.txt" "$FUZZ"
    python3 -I "$HERE/fuzz.py" 127.0.0.1 "$FUZZ" "$real" > "$OUT/F-fuzz.txt" 2>&1; code=$?
    check "$(is $code 0)" "F $(grep '^fuzz: done' "$OUT/F-fuzz.txt")"
    say "      real packets from $whose: $(grep -o 'recording: .*' "$OUT/F-fuzz.txt")"
    say "      how far the garbage got: $(grep -c 'DTLS handshake failed' "$OUT/F-host.txt") handshakes were begun and refused by Mbed TLS"
    check "$(alive $checked)" "F the host is still running after the garbage"

    # It must still serve.
    python3 -I "$HERE/dtls_check.py" 127.0.0.1 "$FUZZ" "$FP" > "$OUT/F-dtls.txt" 2>&1; code=$?
    if [ $code = 3 ]; then
        skip "F serving the OpenSSL client afterwards: $(grep '^dtls_check:' "$OUT/F-dtls.txt" | tail -n 1)"
    else
        check "$(is $code 0)" "F it still serves the OpenSSL client: $(grep '^dtls_check:' "$OUT/F-dtls.txt" | tail -n 1)"
    fi
    if [ $browser = yes ]; then
        chrome "http://127.0.0.1:$HTTP/test.html?port=$FUZZ&fp=$FP&host=$RTC_HOST" "$OUT/F" "$ready" "eval:nnbTest.connect()" "eval:nnbTest.echo(200,200,1,1100)"
        check "$(at_least "$(field "$OUT/F/console.txt" nnbTest.echo percent)" 99)" "F it still serves a browser: $(field "$OUT/F/console.txt" nnbTest.echo received) of 200 echoed"
    else
        skip "F serving a browser afterwards not run: $why"
    fi
    check "$(none_in 'DTLS error' "$OUT/F-host.txt")" "F no open connection was ended by an error"
    stop_checked "$OUT/F-host.txt" "F the host"
    ;;
*)
    say "unknown test $t"; failed=1
    ;;
esac
done

check "$(alive $HOST)" "the echo host for the browser tests survived all of it"
kill -TERM $HOST; wait $HOST
say "== that host: $(tail -n 1 "$OUT/host.txt")"
say "== results in $OUT"
[ $failed = 1 ] && exit 1
[ $skipped = 1 ] && { say "== nothing failed, but some tests could not be run (see SKIP above)"; exit 2; }
exit 0
