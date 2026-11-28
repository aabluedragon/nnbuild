#!/bin/sh
# Build the web version of NNBuild: WebAssembly, made with the Emscripten SDK.
#
#   sh platform/build-web.sh [make options]
#
# Needs emcc on PATH, or EMSDK set to the folder of an installed Emscripten SDK
# (https://emscripten.org/docs/getting_started/downloads.html).
#
# The result is in dist/web/: index.html and the program twice, as a 32-bit
# build (nnbuild.js, nnbuild.wasm) and a 64-bit one (nnbuild64.js,
# nnbuild64.wasm). Put the five files on any web server. The page asks the player for their DUKE3D.GRP,
# or uses a DUKE3D.GRP that lies next to it on the server.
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

jobs=$(nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 2)

mkdir -p dist/web
cp platform/web/index.html dist/web/

# The 32-bit build: for playing alone, in every browser.
make -j"$jobs" nnbuild PLATFORM=EMSCRIPTEN PRETTY_OUTPUT=0 obj=obj-web "$@"
cp nnbuild.js nnbuild.wasm dist/web/

# The 64-bit build: a player can only join a running match on a host of the
# same kind, and nearly every host is a 64-bit program. Both builds come out
# under the same name, so this one is renamed; the page points its loader at
# the renamed program file.
make -j"$jobs" nnbuild PLATFORM=EMSCRIPTEN WEB64=1 PRETTY_OUTPUT=0 obj=obj-web64 "$@"
cp nnbuild.js dist/web/nnbuild64.js
cp nnbuild.wasm dist/web/nnbuild64.wasm

# Leave the 32-bit build as "nnbuild.js" in the source folder, as before.
cp dist/web/nnbuild.js dist/web/nnbuild.wasm .

ls -l dist/web
