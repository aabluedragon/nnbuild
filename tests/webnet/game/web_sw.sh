#!/usr/bin/env bash
# Shadow Warrior's web build played alone in a headless browser, from the page
# loading to a saved game that is still there on the next visit.
#
#   NNB_GRP=/path/to/SW.GRP web_sw.sh [tag]
#
# What the browser does (the steps are ../cdp.mjs's):
#   1. loads the page, leaves the logo and the intro with Esc, and is at the menu;
#   2. starts a new game on the easiest skill and types the cheat "swchan"
#      (cannot be hurt), because the first level's enemies kill a player who
#      stands still;
#   3. walks, picks the second weapon and fires, while the page's sound output
#      is measured;
#   4. makes the view smaller (a setting) and saves the game;
#   5. loads the page again: the settings file and the saved game must be
#      there, and the saved game must load;
#   6. clicks the page's Full screen button;
#   7. quits from the game's menu (the shareware version then shows a last
#      screen until a key is pressed), which ends the program.
#
# Environment: web_run.sh's (WEB_DIR, WEB_PORT, WORK, ...) and cdp.mjs's.
# The summary is printed and kept as result.txt in the folder of the run, with
# the screenshots beside it. Every check must say "ok".
HERE=$(cd "$(dirname "$0")" && pwd)
export WORK="${WORK:-${TMPDIR:-/tmp}/nnb-webnet-game}"
export WEB_GAME=sw
tag="${1:-sw}"

home=/nnbuild-sw      # where the page has the game keep its files (platform/web/index.html)
up="wait:started&&logLines.some(l=>l.includes('Initialized'))"
# Esc leaves the logo, then the intro; at the menu it changes nothing.
menu="hold:Escape:0.3 s2 hold:Escape:0.3 s2 hold:Escape:0.3 s2"
files="eval:'files: '+Module.FS.readdir('$home').sort().join(' ')"
setting="eval:'setting: '+((new TextDecoder().decode(Module.FS.readFile('$home/voidsw.cfg')).match(/BorderNum = \\d+/)||['none'])[0])"
# The loudest sample the game's sound output has produced so far.
listen="eval:(()=>{const c=Module.SDL2.audioContext,a=c.createAnalyser();a.fftSize=2048;Module.SDL2.audio.scriptProcessorNode.connect(a);window.nnbPeak=0;setInterval(()=>{const d=new Float32Array(a.fftSize);a.getFloatTimeDomainData(d);for(const v of d)window.nnbPeak=Math.max(window.nnbPeak,Math.abs(v));},50);return 'sound: '+c.state+' '+c.sampleRate+' Hz'})()"

# shellcheck disable=SC2086
WEB_SECS="${WEB_SECS:-240}" bash "$HERE/web_run.sh" "$tag" \
    "$up" s3 $menu shot:1-menu \
    hold:Enter:0.3 s1.5 hold:Enter:0.3 s1.5 hold:ArrowUp:0.3 s1 hold:ArrowUp:0.3 s1 shot:2-skill hold:Enter:0.3 \
    "wait:logLines.some(l=>l.includes('Loading level'))" s3 \
    hold:t:0.3 s0.5 type:swchan s0.3 hold:Enter:0.3 s1 shot:3-level \
    "$listen" hold:w:1.2 s0.3 shot:4-walked \
    hold:2:0.3 s1 hold:ControlRight:1.5 s0.5 shot:5-fired "eval:'sound peak: '+window.nnbPeak.toFixed(3)" \
    hold:Minus:0.3 s0.5 hold:Minus:0.3 s0.5 \
    hold:Escape:0.3 s1 hold:ArrowDown:0.3 s0.7 hold:ArrowDown:0.3 s0.7 hold:Enter:0.3 s1.5 hold:Enter:0.3 s1.5 \
    type:web s0.5 hold:Enter:0.3 s2 shot:6-saved "$files" "$setting" \
    s6 reload \
    "$up" s3 $menu shot:7-again "$files" "$setting" \
    hold:ArrowDown:0.3 s0.7 hold:Enter:0.3 s1.5 shot:8-load hold:Enter:0.3 s1.5 hold:y:0.3 s6 shot:9-loaded \
    click:#fullscreen s1.5 "eval:'full screen: '+(document.fullscreenElement||{}).id+', picture '+document.getElementById('canvas').clientWidth+'x'+document.getElementById('canvas').clientHeight" \
    shot:10-fullscreen "eval:document.exitFullscreen().then(()=>'left full screen')" s1 \
    hold:Escape:0.3 s1 hold:ArrowDown:0.3 s0.5 hold:ArrowDown:0.3 s0.5 hold:ArrowDown:0.3 s0.5 hold:ArrowDown:0.3 s0.5 hold:ArrowDown:0.3 s0.5 \
    hold:Enter:0.3 s1 shot:11-quit hold:y:0.3 s3 shot:12-order hold:Enter:0.3 s3 \
    "eval:'page says: '+document.getElementById('status').textContent" shot:13-ended > /dev/null 2>&1

R=$(cat "$WORK/run-last.txt")
log="$R/out/console.txt"
value() { grep -a "^\[eval\]" "$log" | sed 's/.*=> "\(.*\)"$/\1/' | grep -a "^$1" | sed -n "${2:-1}p"; }
check() { if [ "$2" = yes ]; then echo "ok    $1"; else echo "FAIL  $1"; fi; }
passed() { if "$@" > /dev/null 2>&1; then echo yes; else echo no; fi; }
{
    echo "== what the page answered:"
    grep -a "^\[eval\]" "$log" | sed 's/.*=> /   /' | cut -c1-200
    echo "== checks:"
    check "the game started and loaded a level"   "$(passed grep -a -q 'Loading level' "$log")"
    check "no step timed out"                     "$(passed test "$(grep -a -c 'TIMED OUT' "$log")" = 0)"
    check "sound came out"                        "$(passed awk -v p="$(value 'sound peak: ' | sed 's/.*: //')" 'BEGIN { exit !(p > 0.01) }')"
    check "the game was saved"                    "$(passed sh -c "echo '$(value 'files: ' 1)' | grep -q 'game0.sav'")"
    check "the settings were written"             "$(passed sh -c "echo '$(value 'setting: ' 1)' | grep -q 'BorderNum = [0-9]'")"
    check "the saved game is there after a reload" "$(passed sh -c "echo '$(value 'files: ' 2)' | grep -q 'game0.sav'")"
    check "the settings are the same after a reload" "$(passed test -n "$(value 'setting: ' 1)" -a "$(value 'setting: ' 1)" = "$(value 'setting: ' 2)")"
    check "the page went full screen"             "$(passed sh -c "echo '$(value 'full screen: ')' | grep -q 'full screen: stage'")"
    check "quitting from the menu ended the game" "$(passed sh -c "echo '$(value 'page says: ')' | grep -q 'The game has ended'")"
    check "no error in the page"                  "$(passed test "$(grep -a -E 'RuntimeError|Aborted|\[exception\]|\[driver\]' "$log" | grep -a -c -v WrongDocumentError)" = 0)"
    echo "== screenshots:"
    ls "$R/out"/*.png 2>/dev/null
} >> "$R/result.txt" 2>&1
sed -n '1p;/^== what the page answered/,$p' "$R/result.txt"
