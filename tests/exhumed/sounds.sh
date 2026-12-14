#!/usr/bin/env bash
# Powerslave / Exhumed: every sound an animation file (.seq) names, and the
# game's own list, must be found when it is in the game's data.
#
#   NNB_DATA=$HOME/dev/build247/data tests/exhumed/sounds.sh
#
# The names in a .seq file are eight characters with nothing to end them. A
# name of all eight ran on into the bytes after it: what was left of the
# file's own name ("GRN_BOOM.seq") or of the stack ("RASPRIT2" and some odd
# characters). The full game then ended at start with "Unable to open sound";
# the demo, which is allowed to miss sounds, played on without them.
#
# The game is started alone with sound on (SDL's "dummy" audio driver: no
# device is needed) and NNB_SOUNDLOG=1, which names every sound that was not
# found. The test passes when sounds were asked for at all, and none of the
# names not found is a file in the data.
#
# Environment:
#   NNB_EX_DATA  the folder that holds STUFF.DAT (default $NNB_DATA/exhumed-demo)
#   NNB_BIN      the program (default: nnbuild in this source tree)
#   WORK         where the run goes (default: a folder under $TMPDIR or /tmp)
#   SECS         how long the game runs (default 12)
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
B="${NNB_BIN:-$ROOT/nnbuild}"
DATA="${NNB_EX_DATA:-${NNB_DATA:-$HOME/dev/build247/data}/exhumed-demo}"
WORK="${WORK:-${TMPDIR:-/tmp}/nnb-exhumed-sounds}"
SECS="${SECS:-12}"
[ -f "$DATA/STUFF.DAT" ] || { echo "no STUFF.DAT in $DATA (set NNB_EX_DATA)"; exit 2; }
T="$WORK/sounds-$(date +%H%M%S)"
mkdir -p "$T/home"
for f in "$DATA"/*; do ln -sf "$f" "$T/"; done
( cd "$T" && HOME="$T/home" SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy NNB_SOUNDLOG=1 \
    timeout "$SECS" "$B" -usecwd --game exhumed --skip-menu < /dev/null > out.txt 2>&1 )
python3 - "$T/out.txt" "$DATA/STUFF.DAT" <<'PY'
import re, struct, sys
log = open(sys.argv[1], 'rb').read().decode('latin1')
data = open(sys.argv[2], 'rb').read()
count = struct.unpack('<I', data[12:16])[0]
have = {data[16 + 16 * i:28 + 16 * i].split(b'\0')[0].decode('latin1').upper() for i in range(count)}
missed = sorted(set(re.findall(r"Sound: '(.*)' was not found", log)))
wrong = [m for m in missed if any(m.upper() + ext in have for ext in ('.VOC', '.WAV', '.OGG')) or not re.fullmatch(r'[\x21-\x7e]{1,8}', m)]
print(f"{len(missed)} names not found: {' '.join(missed)[:300]}")
if 'Unable to open sound' in log:
    print("FAIL exhumed sounds: the game ended with 'Unable to open sound'"); sys.exit(1)
if "Sound: the game's own" not in log:
    print("FAIL exhumed sounds: the game did not load its sounds (is sound on?)"); sys.exit(1)
if wrong:
    print("FAIL exhumed sounds: not found though the data has them, or not a sound's name: " + ', '.join(repr(w) for w in wrong)[:400]); sys.exit(1)
print("PASS exhumed sounds: every name not found is a sound the data does not have")
PY
status=$?
echo "($T)"
exit $status
