#!/usr/bin/env bash
# Blood's, Redneck Rampage's or PowerSlave's web build played alone in a headless browser,
# from the page loading to a saved game that is still there on the next visit.
#
#   WEB_GAME=blood NNB_GRP=/path/to/BLOOD.RFF web_solo.sh [tag]
#   WEB_GAME=rr NNB_GRP=/path/to/REDNECK.GRP web_solo.sh [tag]
#   WEB_GAME=exhumed NNB_GRP=/path/to/STUFF.DAT web_solo.sh [tag]
#
# What the browser does (the steps are ../cdp.mjs's):
#   1. loads the page (Blood: its files are served beside BLOOD.RFF) and is at
#      the game's menu;
#   2. starts a new game on the first episode;
#   3. saves the game (Blood: F6, the quick save; Redneck Rampage: F6, a new
#      slot named "web"; PowerSlave has saved it under the name typed for the new
#      game, and goes to the volume screen, which writes the settings), before
#      anything can kill the player;
#   4. walks and fires, while the page's sound output is measured, and opens
#      and closes the menu, which writes the settings;
#   5. loads the page again: the settings file and the saved game must be
#      there;
#   6. clicks the page's Full screen button.
#
# Environment: web_run.sh's (WEB_DIR, WEB_PORT, WORK, ...) and cdp.mjs's.
# The summary is printed and kept as result.txt in the folder of the run, with
# the screenshots beside it. Every check must say "ok".
HERE=$(cd "$(dirname "$0")" && pwd)
export WORK="${WORK:-${TMPDIR:-/tmp}/nnb-webnet-game}"
game="${WEB_GAME:?set WEB_GAME to blood, rr or exhumed}"
tag="${1:-$game}"

case "$game" in
blood)
    home=/nnbuild-blood; cfg=notblood.cfg; save=game0010.sav
    up="wait:started&&logLines.some(l=>l.includes('Initializing sound'))"
    # First visit: the "first time" question (Enter takes the first answer),
    # then the menu. A later visit is at the menu at once.
    menu="hold:Enter:0.3 s2"
    newgame="hold:Enter:0.3 s1.5 hold:Enter:0.3 s1.5 hold:Enter:0.3 s6"
    saving="hold:F6:0.3 s2"
    again="s1"
    ;;
rr)
    home=/nnbuild-rr; cfg=rednukem.cfg; save=save0000.esv
    up="wait:started&&logLines.some(l=>l.includes('Initialized'))"
    menu="hold:Escape:0.3 s2"         # leaves the logos
    newgame="hold:Enter:0.3 s1.5 hold:Enter:0.3 s1.5 hold:Enter:0.3 s6"
    saving="hold:F6:0.3 s1.5 hold:Enter:0.3 s1 type:web s0.5 hold:Enter:0.3 s2"
    again="hold:Escape:0.3 s2"
    ;;
exhumed)
    home=/nnbuild-powerslave; cfg=kexhumed_cvars.cfg; save=savgamea.sav
    up="wait:started&&logLines.some(l=>l.includes('Initialized'))"
    menu="s8 hold:Space:0.3 s2"       # the logos, the title, the menu
    newgame="hold:Space:0.3 s1 type:WEB s0.5 hold:Enter:0.3 s4 hold:Space:0.3 s6"    # a name, the map screen
    saving="hold:Escape:0.3 s1 hold:v:0.2 s0.3 hold:Space:0.3 s1 hold:ArrowLeft:0.5 s0.5 hold:Escape:0.3 s1 hold:Escape:0.3 s1"
    again="s8 hold:Space:0.3 s2"
    ;;
*)  echo "WEB_GAME: blood, rr or exhumed"; exit 1 ;;
esac
export WEB_GAME="$game"

files="eval:'files: '+Module.FS.readdir('$home').sort().join(' ')"
# The loudest sample the game's sound output has produced so far.
listen="eval:(()=>{const c=Module.SDL2.audioContext,a=c.createAnalyser();a.fftSize=2048;Module.SDL2.audio.scriptProcessorNode.connect(a);window.nnbPeak=0;setInterval(()=>{const d=new Float32Array(a.fftSize);a.getFloatTimeDomainData(d);for(const v of d)window.nnbPeak=Math.max(window.nnbPeak,Math.abs(v));},50);return 'sound: '+c.state+' '+c.sampleRate+' Hz'})()"

# shellcheck disable=SC2086
WEB_SECS="${WEB_SECS:-240}" bash "$HERE/web_run.sh" "$tag" \
    "$up" s3 $menu shot:1-menu \
    $newgame shot:2-level "$listen" \
    $saving shot:3-saved \
    hold:w:1.5 s0.3 shot:4-walked hold:ArrowLeft:0.6 hold:w:1 s0.3 shot:5-walked-more \
    hold:Mouse0:1.5 s0.5 shot:6-fired "eval:'sound peak: '+window.nnbPeak.toFixed(3)" \
    hold:Escape:0.3 s1 shot:7-menu hold:Escape:0.3 s1.5 "$files" \
    s5 reload \
    "$up" s3 $again shot:8-again "$files" \
    click:#fullscreen s1.5 "eval:'full screen: '+(document.fullscreenElement||{}).id+', picture '+document.getElementById('canvas').clientWidth+'x'+document.getElementById('canvas').clientHeight" \
    shot:9-fullscreen "eval:document.exitFullscreen().then(()=>'left full screen')" s1 > /dev/null 2>&1

R=$(cat "$WORK/run-last.txt")
log="$R/out/console.txt"
value() { grep -a "^\[eval\]" "$log" | sed 's/.*=> "\(.*\)"$/\1/' | grep -a "^$1" | sed -n "${2:-1}p"; }
check() { if [ "$2" = yes ]; then echo "ok    $1"; else echo "FAIL  $1"; fi; }
passed() { if "$@" > /dev/null 2>&1; then echo yes; else echo no; fi; }
differ() { [ -f "$R/out/$1.png" ] && [ -f "$R/out/$2.png" ] && ! cmp -s "$R/out/$1.png" "$R/out/$2.png"; }
{
    echo "== what the page answered:"
    grep -a "^\[eval\]" "$log" | sed 's/.*=> /   /' | cut -c1-200
    echo "== checks:"
    check "the level changed the picture (menu and level differ)" "$(passed differ 1-menu 2-level)"
    check "walking changed the picture"            "$(passed differ 3-saved 4-walked)"
    check "no step timed out"                      "$(passed test "$(grep -a -c 'TIMED OUT' "$log")" = 0)"
    check "sound came out"                         "$(passed awk -v p="$(value 'sound peak: ' | sed 's/.*: //')" 'BEGIN { exit !(p > 0.01) }')"
    check "the game was saved"                     "$(passed sh -c "echo '$(value 'files: ' 1)' | grep -q '$save'")"
    check "the settings were written"              "$(passed sh -c "echo '$(value 'files: ' 1)' | grep -q '$cfg'")"
    check "the saved game is there after a reload" "$(passed sh -c "echo '$(value 'files: ' 2)' | grep -q '$save'")"
    check "the settings are there after a reload"  "$(passed sh -c "echo '$(value 'files: ' 2)' | grep -q '$cfg'")"
    check "the page went full screen"              "$(passed sh -c "echo '$(value 'full screen: ')' | grep -q 'full screen: stage'")"
    check "no error in the page"                   "$(passed test "$(grep -a -E 'RuntimeError|Aborted|\[exception\]|\[driver\]' "$log" | grep -a -c -v WrongDocumentError)" = 0)"
    echo "== screenshots:"
    ls "$R/out"/*.png 2>/dev/null
} >> "$R/result.txt" 2>&1
sed -n '1p;/^== what the page answered/,$p' "$R/result.txt"
