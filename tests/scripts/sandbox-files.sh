#!/usr/bin/env bash
# No game data required. SANITIZE=1 enables address and undefined behavior checks.
set -euo pipefail
cd "$(dirname "$0")/../.."
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir "$work/home"
flags=(-std=c++14 -Wall -Wextra -Werror -g -O1 -Isource/nnbuild/src)
if [[ ${SANITIZE:-0} == 1 ]]; then
    flags+=(-fsanitize=address,undefined -fno-omit-frame-pointer)
fi
"${CXX:-c++}" "${flags[@]}" tests/scripts/sandbox_files.cpp source/nnbuild/src/nnbjs_sandbox.cpp -o "$work/check"
"$work/check" "$work/home"
