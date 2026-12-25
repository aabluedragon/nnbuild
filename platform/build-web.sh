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
#   dist/web-exhumed/  Exhumed / PowerSlave: index.html, kexhumed.js +
#                  kexhumed.wasm, kexhumed64.js + kexhumed64.wasm
#   dist/web-swinduke/  Shadow Warrior in Duke Nukem 3D (Lo Wang in Duke's
#                  levels): index.html, nnbuildsw.js + nnbuildsw.wasm and the
#                  64-bit pair. The one combined program: NNBuild with Shadow
#                  Warrior merged in (WITH_SW=1), since the mode needs Duke's
#                  level code and Shadow Warrior's game together. Not built
#                  unless asked for in WEB_GAMES.
#
#   dist/watch.html  opens a demo or a live stream in the page of its game; it
#                  belongs one folder above the games' (docs/src/building/web-demos.md)
#
# Put a folder's files on any web server. The page asks the player for the
# game's data file (DUKE3D.GRP, SW.GRP, REDNECK.GRP, STUFF.DAT; Blood's
# BLOOD.RFF and the files that go with it), or uses what lies next to it on the
# server.
#
# Environment:
#   WEB_GAMES   the games to build: "duke sw blood rr exhumed" (the default), or
#               some of them, and "swinduke" for the combined program
#   WEB_64      games that also get a 64-bit build (default: all on supported SDKs);
#               "duke" leaves out the others' 64-bit programs
#   WEB_JSPI    games to link with browser stack switching as well (default:
#               all 32-bit clients, "none" for portable builds only)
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
games=${WEB_GAMES:-duke sw blood rr exhumed}
jspi=${WEB_JSPI:-$games}
wide=${WEB_64:-duke sw blood rr exhumed swinduke}
obj=${WEB_OBJ:-obj-web}

# SDL in Emscripten 3.x passes audio device pointers through a 32-bit
# callback even in Memory64. Do not publish a client that traps at startup.
case "$(emcc -dumpversion)" in
    3.*)
        if [ "$wide" != none ]; then
            echo "Skipping experimental Memory64 on Emscripten 3.x (SDL audio callback ABI). Use SDK 7.0.1 for Memory64." >&2
        fi
        wide=none
        ;;
esac

# What each game is called: the page's name for it (the "games" list in
# platform/web/index.html), what make is asked for, the program that comes
# out, and the game's folder under dist/.
describe() {
    extra=""; objsuffix=""
    case "$1" in
        duke) target=nnbuild;   program=nnbuild; folder=web ;;
        swinduke) target=nnbuild; program=nnbuild; folder=web-swinduke
                  extra="WITH_SW=1"; objsuffix="-swinduke" ;;
        sw)   target=voidsw.js; program=voidsw;  folder=web-sw ;;
        blood) target=nblood.js; program=nblood; folder=web-blood ;;
        rr)   target=rednukem.js; program=rednukem; folder=web-rr ;;
        exhumed) target=kexhumed.js; program=kexhumed; folder=web-exhumed ;;
        *)    echo "build-web.sh: no such game: $1 (duke, sw, blood, rr, exhumed, swinduke)" >&2; exit 1 ;;
    esac
    # The name the program has in its folder: the combined program is renamed,
    # and its loader script is pointed at the renamed .wasm.
    out=$program
    [ "$1" = swinduke ] && out=nnbuildsw
    return 0
}

# Copies the program just built as <out><bits>.js/.wasm into dist/<folder>.
install_program() {
    # A standalone link can succeed without the optional masterserver
    # object. Direct joins still work then, but its menu never gets a list.
    if ! grep -Fq '/list.json' "$program.js"; then
        echo "build-web.sh: $program.js is missing the server browser" >&2
        exit 1
    fi
    if [ "$out" = "$program" ]; then
        cp "$program.js" "dist/$folder/$out$1.js"
    else
        sed "s/$program\.wasm/$out.wasm/g" "$program.js" > "dist/$folder/$out$1.js"
    fi
    cp "$program.wasm" "dist/$folder/$out$1.wasm"
}

has() { case " $1 " in *" $2 "*) return 0 ;; esac; return 1; }

# The 32-bit builds are the default for solo games and joins. The games share the
# engine's object files. Each folder gets the page, marked with its game.
for game in $games; do
    describe "$game"
    # The 32-bit and the 64-bit build come out under the same name, and make
    # cannot tell them apart: it is always linked anew.
    rm -f "$program.js" "$program.wasm"
    make -j"$jobs" "$target" PLATFORM=EMSCRIPTEN PRETTY_OUTPUT=0 obj="$obj$objsuffix" $extra "$@"
    mkdir -p "dist/$folder"
    sed "s/<html lang=\"en\" data-game=\"duke\">/<html lang=\"en\" data-game=\"$game\">/" platform/web/index.html > "dist/$folder/index.html"
    install_program ""
    if has "$jspi" "$game"; then
        # Reuse the compiled objects, only the linker needs a different mode.
        rm -f "$program.js" "$program.wasm"
        make -j"$jobs" "$target" PLATFORM=EMSCRIPTEN WEB_JSPI_LINK=1 PRETTY_OUTPUT=0 obj="$obj$objsuffix" $extra "$@"
        install_program "-jspi"
        sed 's/<html lang="en" /<html lang="en" data-jspi /' "dist/$folder/index.html" > "dist/$folder/index.html.tmp"
        mv "dist/$folder/index.html.tmp" "dist/$folder/index.html"
        if [ "$out" = "$program" ]; then
            cp "dist/$folder/$out.js" "dist/$folder/$out.wasm" .
        fi
    else
        rm -f "dist/$folder/$out-jspi.js" "dist/$folder/$out-jspi.wasm"
    fi
done
cp platform/web/watch.html dist/watch.html

# Optional Memory64 builds for browsers that support them. Both builds come out
# under the same name, so this one is renamed; the page points its loader at
# the renamed program file.
for game in $games; do
    describe "$game"
    if ! has "$wide" "$game"; then
        # A previous build in the same folder might still contain both files.
        rm -f "dist/$folder/${out}64.js" "dist/$folder/${out}64.wasm"
        continue
    fi
    rm -f "$program.js" "$program.wasm"
    make -j"$jobs" "$target" PLATFORM=EMSCRIPTEN WEB64=1 PRETTY_OUTPUT=0 obj="${obj}64$objsuffix" $extra "$@"
    install_program 64

    # Leave the 32-bit build under the program's name in the source folder, as
    # before (not the combined program, which shares the name with Duke's).
    [ "$out" = "$program" ] && cp "dist/$folder/$program.js" "dist/$folder/$program.wasm" .
done

for game in $games; do
    describe "$game"
    ls -l "dist/$folder"
done
