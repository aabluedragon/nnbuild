#!/usr/bin/env bash
# Give a temporary copy of a Duke web build a local mod at startup.
# NNB_GRP must point to an absolute path for the test server.
set -euo pipefail
cd "$(dirname "$0")/../.."
dist=${WEB_DIR:-$PWD/dist/web}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cp "$dist"/index.html "$dist"/*.js "$dist"/*.wasm "$work/"
python3 - "$work/index.html" <<'PY'
from pathlib import Path
import sys,json
page = Path(sys.argv[1])
code = """
import fs from 'node:fs';
import { log, requestPermission } from 'nnb';
if (requestPermission('network') || requestPermission('fs') || requestPermission('console'))
   throw Error('grants');
let blocked = 0;
try { fs.writeFileSync('../invalid', 'bad'); } catch (_) { blocked++; }
try { fetch('http://127.0.0.1:9'); } catch (_) { blocked++; }
if (blocked !== 2) throw Error('missing denial');
const visits = fs.existsSync('visits') ? Number(fs.readFileSync('visits','utf8'))+1 : 1;
fs.writeFileSync('visits', String(visits));
log('Browser sandbox OK', fs.readFileSync('visits','utf8'));
"""
needle = '  FS.chdir(HOME);'
injection = '\n  FS.mkdirTree(HOME+"/autojs/browser");\n  FS.writeFile(HOME+"/autojs/browser/index.js", '+json.dumps(code)+');\n'
assert needle in page.read_text()
page.write_text(page.read_text().replace(needle, needle+injection))
PY
export WEB_DIR="$work" WEB_GAME=duke WORK="${WORK:-$work/runs}" WEB_SECS="${WEB_SECS:-90}"
export WEB_QUERY="args=-nosound%20-nomusic%20-nologo%20-v1%20-l1"
bash tests/webnet/game/web_run.sh sandbox \
  'wait:logLines.some(l => l.includes("Browser sandbox OK 1")):30' s4 reload \
  'wait:logLines.some(l => l.includes("Browser sandbox OK 2")):30' s1
log="$(cat "$WORK/run-last.txt")/out/console.txt"
grep -qF '[js] Browser sandbox OK 1' "$log"
grep -qF '[js] Browser sandbox OK 2' "$log"
export WEB_QUERY="args=--js%20autojs/browser/index.js%20--js-allow%20network"
# A rejected argument stops the launcher before it prints the architecture
# banner checked on the successful run above.
WEB_EXPECT_BITS="" bash tests/webnet/game/web_run.sh no-grants \
  'wait:logLines.some(l => l.includes("does not accept privileged scripts")):20'
log="$(cat "$WORK/run-last.txt")/out/console.txt"
grep -qF 'ERROR| The web build does not accept privileged scripts' "$log"
if grep -qF '[js] Browser sandbox' "$log"; then exit 1; fi
echo 'PASS web storage across reloads, file and network restrictions, launch grant rejected'
