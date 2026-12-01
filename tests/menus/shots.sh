#!/usr/bin/env bash
# Photographs menu screens as players see them: the native game with OpenGL in
# a window on a private X server (Xvfb with openbox), one screen per run.
#
#   NNB_GRP=/path/to/DUKE3D.GRP tests/menus/shots.sh <outdir> <menu number>...
#   MENU_GAME=ionfury NNB_GRP=".../Ion Fury/fury.grp" tests/menus/shots.sh out 202 205 701
#
# NNB_MENU=<number> (menus.cpp, M_DisplayMenus) opens that screen the first
# time the menu is shown, so no keys are needed to reach it. The numbers are
# the "case" labels of menus.cpp (MENU_* at its top): 0 main, 202 options,
# 205 mouse, 230 renderer, 600 new network game, 604 game flags, 700 sound,
# 20001 network game, 20003 player setup, 20010 host game, 20020 join game ...
# Writes <outdir>/<number>.png.
#
# Environment:
#   NNB_GRP    the game data (the shareware DUKE3D.GRP will do); for Ion Fury
#              its fury.grp, with fury.grpinfo next to it
#   MENU_GAME  duke (default) or ionfury
#   NNB_BIN    the program (default: nnbuild in this source tree)
#   SHOT_SIZE  window size, default 1024x768
#   SHOT_WAIT  seconds before the picture (default 40: the software OpenGL of
#              Xvfb takes a while over its first frames)
#   SHOT_PAR   runs at once (default 3)
#   SHOT_ARGS  more options for the game
#   SHOT_CFG   console settings to start with, written to nnbuild_settings.cfg
#              (e.g. 'skin "1"': the game reads its settings after its options)
#   WORK       where runs go (default $TMPDIR/nnb-shots)
# Needs Xvfb, openbox and ImageMagick's import.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
out="${1:?usage: shots.sh <outdir> <menu number>...}"; shift
export B="${NNB_BIN:-$ROOT/nnbuild}" GRP="${NNB_GRP:?set NNB_GRP}" GAME="${MENU_GAME:-duke}"
export SIZE="${SHOT_SIZE:-1024x768}" WAIT="${SHOT_WAIT:-40}" WORK="${WORK:-${TMPDIR:-/tmp}/nnb-shots}"
export SHOT_ARGS="${SHOT_ARGS:-}" SHOT_CFG="${SHOT_CFG:-}"
case "$GAME" in duke) export GRPNAME=DUKE3D.GRP;; ionfury) export GRPNAME=fury.grp;; *) echo "MENU_GAME: duke or ionfury"; exit 2;; esac
mkdir -p "$out" "$WORK"; export out=$(cd "$out" && pwd)

one() {
    id=$1; T="$WORK/$GAME-$id"; rm -rf "$T"; mkdir -p "$T/home"; cd "$T" || return
    ln -sf "$GRP" "$GRPNAME"; [ -f "${GRP%.*}.grpinfo" ] && ln -sf "${GRP%.*}.grpinfo" .
    printf '[Screen Setup]\nScreenBPP = 32\nScreenWidth = %s\nScreenHeight = %s\nScreenMode = 0\n' "${SIZE%x*}" "${SIZE#*x}" > nnbuild.cfg
    [ -n "$SHOT_CFG" ] && printf '%s\n' "$SHOT_CFG" > nnbuild_settings.cfg
    # a display number of its own for each run
    D=:$((100 + id % 50 + RANDOM % 50))
    Xvfb $D -screen 0 "${SIZE}x24" >/dev/null 2>&1 & XP=$!
    sleep 1; DISPLAY=$D openbox >/dev/null 2>&1 & OP=$!; sleep 1
    NNB_MENU=$id HOME="$T/home" DISPLAY=$D SDL_AUDIODRIVER=dummy timeout $((WAIT + 30)) "$B" --game "$GAME" -usecwd \
        -nosetup --skip-cinema -gamegrp "$GRPNAME" -name TESTER -masteraddr 127.0.0.1:9 $SHOT_ARGS < /dev/null > out.txt 2>&1 & GP=$!
    sleep "$WAIT"
    DISPLAY=$D import -window root "$out/$id.png" || echo "no picture of $id"
    kill $GP 2>/dev/null; wait $GP 2>/dev/null; kill $OP $XP 2>/dev/null
}
export -f one
printf '%s\n' "$@" | xargs -P "${SHOT_PAR:-3}" -I{} bash -c 'one {}'
ls "$out"
