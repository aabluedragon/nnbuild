#!/usr/bin/env python3
"""Exercise the actual script bindings on a local NNBuild host. No public servers."""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import threading
import time

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "bots"))
import run as match


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        self.server.requests.append(self.path)
        if self.path == "/pending":
            # Keep a fetch outstanding until after the QuickJS runtime is destroyed.
            self.server.release.wait(timeout=12)
            return
        self.send_response(200)
        self.end_headers()
        self.wfile.write(b"loopback")

    def log_message(self, *_):
        pass


def prepare_scripts(folder, port):
    fixture = HERE / "sandbox"
    (folder / "host.txt").write_text("private")
    (folder / "outside.js").write_text("console.log('WRONG')")
    (folder / "netcache").mkdir()
    (folder / "netcache/downloaded.js").write_text("console.log('WRONG')")
    (folder / "from-cache.js").symlink_to(folder / "netcache/downloaded.js")
    for mod, tag in [("explicit", "EXPLICIT"), ("autojs/automatic", "AUTOMATIC")]:
        root = folder / mod
        (root / "sub").mkdir(parents=True)
        (root / "netcache").mkdir()
        (root / "netcache/downloaded.js").write_text("console.log('WRONG')")
        (root / "ordinary.txt").write_text("console.log('WRONG')")
        (root.parent / "outside.js").write_text("console.log('WRONG')")
        (root / "foreign.js").symlink_to(folder / "outside.js")
        (root / "sub/identity.ts").write_text(f"export const id: string = '{tag}';")
        (root / "sub/nested.cjs").write_text("module.exports = require('../id.js');")
        (root / "id.js").write_text(f"module.exports = '{tag}';")
        shutil.copyfile(fixture / "mod.js", root / "index.js")
    (folder / "autojs/linked").symlink_to(folder / "netcache", target_is_directory=True)
    (folder / "netcache/index.ts").write_text("console.log('WRONG')")
    # Even with an overlapping tree, gameplay cannot import the operator's
    # helpers. Confirm a local import from the same directory still works.
    admin = folder / "explicit/admin"
    admin.mkdir()
    (admin / "private.cjs").write_text("module.exports = 'operator';")
    (admin / "server.ts").write_text((fixture / "admin.ts").read_text() + """
        if (require('./private.cjs') !== 'operator') throw Error('private helper');
    """)
    (admin / "greeting.ts").write_text("""
        import { registerCommand, log, requestPermission } from 'nnb';
        if (!requestPermission('chat')) throw Error('missing server chat');
        for (const name of ['fs-read', 'fs', 'network', 'console']) {
            if (requestPermission(name)) throw Error('unexpected operator grant');
        }
        if (require('fs').existsSync('host.txt')) throw Error('operator host access');
        registerCommand('hello', () => 'hello');
        log('limited operator OK');
    """)
    with (folder / "explicit/index.js").open("a") as mod:
        mod.write("\nblocked(() => require('./admin/private.cjs'), 'private helper');\n")
    (folder / "autojs/inactive").mkdir()
    (folder / "autojs/inactive/helper.js").write_text("console.log('WRONG');")
    (folder / "network.js").write_text(r"""
        import { requestPermission, log } from 'nnb';
        if (requestPermission('fs-read') || !requestPermission('network')) throw Error('network grant');
        let refused = false;
        try { require('./autojs/inactive/helper.js'); } catch (_) { refused = true; }
        if (!refused) throw Error('privileged import of an autojs mod');
        refused = false;
        try { fetch('file:///host.txt'); } catch (_) { refused = true; }
        if (!refused) throw Error('non-HTTP fetch');
        const udp = require('node:dgram');
        const socket = udp.createSocket('udp4', (bytes) => {
            if (bytes.length !== 2 || bytes[0] !== 79) throw Error('UDP delivery');
            socket.close();
            udp.createSocket('udp4').close();
            log('UDP OK');
        });
        socket.bind(0, '127.0.0.1');
        socket.send('OK', socket.address().port, '127.0.0.1');
        const tcp = require('node:net').connect(PORT, '127.0.0.1', () =>
            tcp.write('GET /tcp HTTP/1.0\r\nHost: localhost\r\n\r\n'));
        let received = false;
        tcp.on('data', bytes => { received = bytes.length > 0; });
        tcp.on('end', () => {
            if (!received) throw Error('TCP delivery');
            tcp.destroy();
            log('TCP OK');
        });
        fetch('http://127.0.0.1:PORT/test').then(response => response.text()).then(text => {
            if (text !== 'loopback') throw Error('HTTP response');
            log('network OK');
        });
        fetch('http://127.0.0.1:PORT/pending').then(() => log('WRONG'));
        setTimeout(() => log('WRONG'), 60000);
        nnb.on('shutdown', () => log('shutdown OK'));
    """.replace("PORT", str(port)))
    # An unhandled denial in one entry must not stop other mods or the host.
    (folder / "broken.js").write_text("nnb.on('start', () => nnb.log('WRONG')); require('cvar').run('echo WRONG');")
    (folder / "rejected.js").write_text("require('fs/promises').readFile('../host.txt');")
    return ["--server-js", "explicit/admin/server.ts", "--js-allow", "fs-read,console",
            "--server-js", "explicit/admin/greeting.ts",
            "--js", str(fixture / "granted.js"), "--js-allow=fs",
            "--js=network.js", "--js-allow", "network",
            "--js", "broken.js", "--js", "rejected.js", "--js", "explicit/index.js"]


def check_args(folder):
    env = dict(os.environ, HOME=str(folder / "home"), NNBUILD_SELECTOR_DRY_RUN="1",
               SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
    for args in [
        ["--js-allow", "fs"],
        ["--js", "network.js", "--js-allow", "network,unknown"],
        ["--js", "network.js", "--js-allow", "server"],
        ["--js", "network.js", "--js", "network.js", "--js-allow", "fs"],
        ["--js", "netcache/downloaded.js", "--js-allow", "fs"],
        ["--js", "from-cache.js", "--js-allow", "network"],
        ["--js", "network.js", "--js-allow="],
        ["--js", "network.js", "--js-allow", "network", "--js-allow", "fs"],
        ["--dedicated", "--server-js", "netcache/downloaded.js"],
        ["--dedicated", "--server-js", "autojs/automatic/index.js"],
        ["--server-js", "network.js"],
    ]:
        proc = subprocess.run([match.BIN, "--game", "duke", *args], env=env, cwd=folder, timeout=6,
                              capture_output=True)
        assert proc.returncode == 1, (args, proc.returncode, proc.stderr[-250:])
    header = folder / "autojs/debug/index.js"
    header.parent.mkdir()
    for directive, rejected in [("-gm duke -v 1 -l 1 -sc", False),
                                ("--cmd quit", True),
                                ("--js network.js --js-allow fs", True),
                                ("--server-js network.js", True)]:
        header.write_text(f'/// nnbd.params="{directive}"\n')
        proc = subprocess.run([match.BIN, "--game", "duke", "--debug"], env=env, cwd=folder, timeout=6,
                              capture_output=True)
        assert proc.returncode == 0, (directive, proc.returncode, proc.stderr[-250:])
        assert (b"Ignoring unsupported nnbd.params" in proc.stdout + proc.stderr) == rejected, directive
    header.unlink()


def run(game, folder, port):
    host = match.prepare(game, folder) + ["--dedicated"]
    http = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    http.requests = []
    http.release = threading.Event()
    worker = threading.Thread(target=http.serve_forever, daemon=True)
    worker.start()
    processes = []
    try:
        host.extend(prepare_scripts(folder, http.server_port))
        check_args(folder)
        bots = int(game == "exhumed")
        if bots:
            host += ["--bots", str(bots)]
        if game == "duke":
            (folder / "limit.js").write_text("for (;;) {}")
            (folder / "memory.js").write_text("new ArrayBuffer(70 * 1024 * 1024); nnb.log('WRONG');")
            host += ["--js", "limit.js", "--js", "memory.js"]
        match.connect(match.GAMES[game][0], host, [], bots, port)
        match.launch(folder, host, processes)
        expected = ["server permission OK", "limited operator OK", "network OK", "UDP OK", "TCP OK", "host write OK",
                    "broken.js disabled:", "rejected.js disabled: unhandled promise rejection"]
        if game == "duke":
            expected += ["limit.js disabled:", "memory.js disabled:"]
        expected += [f"{tag} {event} OK" for tag in ("EXPLICIT", "AUTOMATIC")
                     for event in ("frame", "callbacks", "timer", "permissions")]
        end = time.monotonic() + 15
        while True:
            out = (folder / "out.txt").read_text(errors="replace")
            missing = [line for line in expected if line not in out]
            if "WRONG" in out or processes[0].poll() is not None or time.monotonic() > end:
                raise AssertionError(f"{game}: missing {missing}\n{out[-3500:]}")
            if not missing and "/pending" in http.requests:
                break
            time.sleep(.05)
        assert sorted(http.requests) == ["/pending", "/tcp", "/test"], http.requests
        assert (folder / "host.txt").read_text() == "private"
        assert (folder / "approved.txt").read_text() == "firstsecond"
        assert not (folder / "bad").exists()
        data = folder / "home/.nnbuild-mod-data"
        assert sorted(f.read_text() for f in data.glob("*/prefs")) == ["AUTOMATIC", "EXPLICIT", "operator"]
        assert sorted(f.read_text() for f in data.glob("*/result")) == ["AUTOMATIC", "EXPLICIT"]
        if game == "duke":
            processes[0].stdin.write(b"quit\n")
            processes[0].stdin.flush()
            status = processes[0].wait(timeout=6)
            out = (folder / "out.txt").read_text(errors="replace")
            assert status == 0 and "shutdown OK" in out and "WRONG" not in out, (status, out[-1500:])
        print(f"PASS {game} JS/TS sandbox, permissions, callbacks, imports and host isolation", flush=True)
    finally:
        match.stop(processes)
        http.release.set()
        http.shutdown()
        http.server_close()
        worker.join(timeout=3)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game", nargs="+", choices=match.GAMES)
    parser.add_argument("--port", type=int, default=37880)
    args = parser.parse_args()
    for i, game in enumerate(args.game):
        with tempfile.TemporaryDirectory(prefix="script-sandbox-") as work:
            run(game, Path(work), args.port + i * 2)
