#!/bin/sh
# Build the web version of NNBuild: WebAssembly, made with the Emscripten SDK.
#
#   sh platform/build-web.sh [make options]
#
# Needs emcc on PATH, or EMSDK set to the folder of an installed Emscripten SDK
# (https://emscripten.org/docs/getting_started/downloads.html).
#
# On the web every game is a program of its own, in a folder of its own with a
# copy of the same page (platform/web/index.html):
#
#   dist/web/      Duke Nukem 3D: index.html and the program twice, as a 32-bit
#                  build (nnbuild.js, nnbuild.wasm) and a 64-bit one
#                  (nnbuild64.js, nnbuild64.wasm)
#   dist/web-sw/   Shadow Warrior: index.html, voidsw.js + voidsw.wasm (32-bit)
#                  and voidsw64.js + voidsw64.wasm (64-bit)
#   dist/web-blood/  Blood: index.html, nblood.js + nblood.wasm, nblood64.js + nblood64.wasm
#   dist/web-rr/   Redneck Rampage: index.html, rednukem.js + rednukem.wasm,
#                  rednukem64.js + rednukem64.wasm
#
# Put a folder's files on any web server. The page asks the player for the
# game's data file (DUKE3D.GRP, SW.GRP, REDNECK.GRP; Blood's BLOOD.RFF and the
# files that go with it), or uses what lies next to it on the server.
#
# Environment:
#   WEB_GAMES   the games to build: "duke sw blood rr" (the default), or some of them
#   WEB_64      the games that also get a 64-bit build (default: the same four);
#               "duke" leaves out the others' 64-bit programs
#   WEB_JOBS    how many compilers make runs at once (default: one for each processor)
#   WEB_OBJ     where the object files go (default obj-web; those of the 64-bit
#               builds go to the same name with "64" added)
set -eu

if ! command -v emcc >/dev/null 2>&1; then
    if [ -n "${EMSDK:-}" ] && [ -x "$EMSDK/upstream/emscripten/emcc" ]; then
        PATH="$EMSDK/upstream/emscripten:$PATH"
        [ -f "$EMSDK/.emscripten" ] && EM_CONFIG="$EMSDK/.emscripten" && export EM_CONFIG
        export PATH
    else
        echo "emcc was not found. Put the Emscripten SDK's emcc on PATH, or set EMSDK to its folder." >&2
        exit 1
    fi
fi

jobs=${WEB_JOBS:-$(nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 2)}
games=${WEB_GAMES:-duke sw blood rr}
wide=${WEB_64:-duke sw blood rr}
obj=${WEB_OBJ:-obj-web}

# What each game is called: the page's name for it (the "games" list in
# platform/web/index.html), what make is asked for, the program that comes
# out, and the game's folder under dist/.
describe() {
    case "$1" in
        duke) target=nnbuild;   program=nnbuild; folder=web ;;
        sw)   target=voidsw.js; program=voidsw;  folder=web-sw ;;
        blood) target=nblood.js; program=nblood; folder=web-blood ;;
        rr)   target=rednukem.js; program=rednukem; folder=web-rr ;;
        *)    echo "build-web.sh: no such game: $1 (duke, sw, blood, rr)" >&2; exit 1 ;;
    esac
}

has() { case " $1 " in *" $2 "*) return 0 ;; esac; return 1; }

# The 32-bit builds: for playing alone, in every browser. The games share the
# engine's object files. Each folder gets the page, marked with its game.
for game in $games; do
    describe "$game"
    # The 32-bit and the 64-bit build come out under the same name, and make
    # cannot tell them apart: it is always linked anew.
    rm -f "$program.js" "$program.wasm"
    make -j"$jobs" "$target" PLATFORM=EMSCRIPTEN PRETTY_OUTPUT=0 obj="$obj" "$@"
    mkdir -p "dist/$folder"
    sed "s/<html lang=\"en\" data-game=\"duke\">/<html lang=\"en\" data-game=\"$game\">/" platform/web/index.html > "dist/$folder/index.html"
    cp "$program.js" "$program.wasm" "dist/$folder/"
done

# The 64-bit builds: a player can only join a running match on a host of the
# same kind, and nearly every host is a 64-bit program. Both builds come out
# under the same name, so this one is renamed; the page points its loader at
# the renamed program file.
for game in $games; do
    has "$wide" "$game" || continue
    describe "$game"
    rm -f "$program.js" "$program.wasm"
    make -j"$jobs" "$target" PLATFORM=EMSCRIPTEN WEB64=1 PRETTY_OUTPUT=0 obj="${obj}64" "$@"
    cp "$program.js" "dist/$folder/${program}64.js"
    cp "$program.wasm" "dist/$folder/${program}64.wasm"

    # Leave the 32-bit build under the program's name in the source folder, as before.
    cp "dist/$folder/$program.js" "dist/$folder/$program.wasm" .
done

for game in $games; do
    describe "$game"
    ls -l "dist/$folder"
done
