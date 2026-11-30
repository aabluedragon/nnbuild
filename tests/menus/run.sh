#!/usr/bin/env bash
# Runs the native game with no display, feeds it scripted keys (sdlkeys.c) and
# collects its output and the screenshots taken with F12. For testing menus.
#
#   NNB_GRP=/path/to/DUKE3D.GRP tests/menus/run.sh <tag> <seconds> "<keys>" [more launch options...]
#
# Keys: s<seconds>, key:<Name> (Enter Escape Up Down Left Right Backspace Space F12),
# type:<text>. From the main menu, "key:Down key:Enter" opens MULTIPLAYER.
#
# Example: set the host port to 1337 in HOST GAME and host a LAN game.
#   BS="key:Backspace key:Backspace key:Backspace key:Backspace key:Backspace"
#   tests/menus/run.sh host 40 "s8 key:Down s0.3 key:Enter s0.8 key:Down s0.3 key:Down s0.3 key:Enter s0.8 \
#       key:Down s0.3 key:Down s0.3 key:Enter s0.8 $BS s0.3 type:1337 s0.3 key:Enter s0.8 key:F12 key:Up s0.3 key:Enter s20"
#
# Environment:
#   NNB_GRP  the game data file (the shareware one will do); Ion Fury's fury.grp
#            with MENU_GAME=ionfury (its fury.grpinfo next to it is used too)
#   MENU_GAME  duke (default) or ionfury. Ion Fury's main menu has MULTIPLAYER
#            third: "key:Down key:Down key:Enter" opens it
#   NNB_BIN  the program (default: nnbuild in this source tree)
#   WORK     where runs go (default: a folder under $TMPDIR or /tmp)
# Prints the folder of the run: out.txt is the game's output, screenshots/ holds the pictures.
# The lobby is set to an address nothing answers on, so no test talks to a real one.
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
B="${NNB_BIN:-$ROOT/nnbuild}"
GRP="${NNB_GRP:?set NNB_GRP to a DUKE3D.GRP}"
WORK="${WORK:-${TMPDIR:-/tmp}/nnb-menus}"
tag="$1"; secs="$2"; keys="$3"; shift 3
mkdir -p "$WORK"
[ "$WORK/sdlkeys.so" -nt "$HERE/sdlkeys.c" ] || gcc -shared -fPIC -O1 -o "$WORK/sdlkeys.so" "$HERE/sdlkeys.c" \
    $(sdl2-config --cflags 2>/dev/null || echo -I/usr/include/SDL2) -lSDL2 -lpthread || exit 1
T="$WORK/$tag-$(date +%H%M%S)"
mkdir -p "$T/home"
GAME="${MENU_GAME:-duke}"
case "$GAME" in duke) GRPNAME=DUKE3D.GRP;; ionfury) GRPNAME=fury.grp;; *) echo "MENU_GAME: duke or ionfury"; exit 2;; esac
ln -sf "$GRP" "$T/$GRPNAME"
[ -f "${GRP%.*}.grpinfo" ] && ln -sf "${GRP%.*}.grpinfo" "$T/"
# The helper is loaded into the game only (not into "timeout"), by the inner env.
( cd "$T" && HOME="$T/home" exec env -u DISPLAY -u WAYLAND_DISPLAY SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy \
    timeout "$secs" env LD_PRELOAD="$WORK/sdlkeys.so" NNB_KEYS="$keys" \
    "$B" --game "$GAME" -usecwd --skip-menu --skip-cinema --gamegrp "$T/$GRPNAME" -name TESTER \
    -masteraddr 127.0.0.1:9 "$@" < /dev/null > "$T/out.txt" 2>&1 )
echo "$T"
