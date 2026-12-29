#!/usr/bin/env bash
# Real RR host and browser client. Only the two public HTTP responses are
# fixtures. The game must get the mod from the ZIP and the map over ENet.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
bin=$(realpath "${NNB_BIN:-$root/nnbuild}")
data=$(realpath "${NNB_DATA:?set NNB_DATA}/rr-demo")
tmp=$(mktemp -d)
mkdir -p "$tmp/host/home"
port=$((31000 + RANDOM % 8000))
ln -s "$data/REDNECK.GRP" "$tmp/host/"
python3 -I "$root/tests/lagcomp/room.py" "$tmp/host/room.map" --rr
python3 -I - "$tmp/host" >"$tmp/init" <<'PY'
import base64, io, json, struct, sys, zipfile
from pathlib import Path
directory = Path(sys.argv[1])
mod = struct.pack("<12si12si", b'KenSilverman', 1, b'readme.txt', 5) + b'hello'
(directory / 'extra.grp').write_bytes(mod)
room = (directory / 'room.map').read_bytes()
other = bytearray(room)
other[16] ^= 1  # valid map with a different starting angle, same name and size
def encode(b):
    return base64.b64encode(b).decode()
def pack(name, content):
    out = io.BytesIO()
    with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED) as z:
        z.writestr('folder/' + name, content)
    return encode(out.getvalue())
print('const files =', json.dumps({'extra.grp': pack('extra.grp', mod), 'room.map': pack('room.map', other)}), ';')
print('const hostMap =', json.dumps(encode(room)), ';')
other[16] ^= 2
print('const localMap =', json.dumps(encode(other)), ';')
print('const hostMod =', json.dumps(encode(mod)), ';')
PY
cat >>"$tmp/init" <<'JS'
const originalFetch = window.fetch.bind(window);
const catalogue = 'https://irc.nukemnet.com:9999/addons?';
const storage = 'https://storage.nukemnet.com/game-res/addons/';
const labels = [];
new MutationObserver(events => {
  for (const e of events) if (e.target.id === 'status')
    for (const n of e.addedNodes) labels.push(n.textContent);
}).observe(document, {subtree: true, childList: true});
window.fetch = async (input, options) => {
  const url = typeof input === 'string' ? input : input.url;
  if (url.startsWith(catalogue)) {
    const name = new URL(url).searchParams.get('q');
    if (name === 'extra.grp') Module.FS.writeFile('room.map', Uint8Array.from(atob(localMap), c => c.charCodeAt(0)));
    return Response.json({total:1,items:[{files:['folder/'+name],url:storage+name,size:atob(files[name]).length}]});
  }
  if (url.startsWith(storage))
    return new Response(Uint8Array.from(atob(files[url.slice(storage.length)]), c => c.charCodeAt(0)));
  return originalFetch(input, options);
};
window.joinFilesOK = () => {
  const fs = Module.FS;
  const bytes = p => btoa(String.fromCharCode(...fs.readFile(p)));
  const cached = name => fs.readdir('netcache').filter(d => d[0] !== '.')
    .map(d => 'netcache/'+d+'/'+name).filter(p => fs.analyzePath(p).exists).map(bytes);
  return bytes('room.map') === localMap && cached('room.map').join() === hostMap &&
    cached('extra.grp').join() === hostMod &&
    ['Checking NukemNet - extra.grp','Downloading from NukemNet - extra.grp',
     'Downloading from NukemNet - room.map','Downloading from Game server - room.map']
    .every(label => labels.some(line => line.startsWith(label)));
};
JS
(
    cd "$tmp/host"
    unset DISPLAY WAYLAND_DISPLAY
    export HOME="$PWD/home" SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy
    exec "$bin" -usecwd -masteraddr 127.0.0.1:9 --netfile extra.grp --game rr -nosetup --headless \
        --startnow -server -port "$port" --latejoin -map room.map </dev/null >out 2>&1
) &
host=$!
cleanup() {
    kill "$host" 2>/dev/null || true
    wait "$host" 2>/dev/null || true
    rm -rf "$tmp"
}
trap cleanup EXIT
for _ in {1..120}; do
    grep -aq 'User Map:' "$tmp/host/out" 2>/dev/null && break
    kill -0 "$host" 2>/dev/null || { tail "$tmp/host/out"; exit 1; }
    sleep .1
done
export WEB_GAME=rr WEB_QUERY="net=wt&join=127.0.0.1%3A$port${WEB_QUERY:+&$WEB_QUERY}" NNB_GRP="$data/REDNECK.GRP"
export WORK="${WORK:-${TMPDIR:-/tmp}/nnb-netfile-web}"
bash "$root/tests/webnet/game/web_run.sh" rr-files "init:(()=>{$(cat "$tmp/init")})()" \
    wait:match 'wait:window.joinFilesOK():4' shot:joined
log=$(cat "$WORK/run-last.txt")/out/console.txt
grep -aqF 'window.joinFilesOK() => true' "$log"
grep -aqF 'RR: mounted extra.grp' "$log"
grep -aqF 'sending room.map (' "$tmp/host/out"
! grep -aqF 'sending extra.grp (' "$tmp/host/out" || exit 1
echo 'PASS browser join, both sources, correct cache bytes and original local map'
