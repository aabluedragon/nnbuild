#!/usr/bin/env bash
# No network or game data required. Use real stored/deflated archives.
set -euo pipefail
cd "$(dirname "$0")/../.."
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
python3 -I - "$work" <<'PY'
from pathlib import Path
import sys, zipfile
base = Path(sys.argv[1])
for name, data, method in [('good', b'abc', 8), ('stored', b'abc', 0), ('other', b'xyz', 8)]:
    with zipfile.ZipFile(base / name, 'w', compression=method) as f:
        f.writestr('folder/A & B.MAP', data)
        f.writestr('never-install.con', b'ignored')
        f.comment = b'comment'
PY
inc=(-Isource/build/include -Isource/glue)
"${CC:-cc}" -std=c11 -DMINIZ_NO_MALLOC "${inc[@]}" -c source/build/src/miniz_tinfl.c -o "$work/tinfl.o"
"${CXX:-c++}" -std=c++14 -funsigned-char "${inc[@]}" \
    tests/netfile/catalogue.cpp source/build/src/nnbaddons.cpp source/build/src/crc32.cpp "$work/tinfl.o" -o "$work/check"
(cd "$work"; ./check; test ! -e never-install.con)
