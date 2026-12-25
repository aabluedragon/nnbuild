"""Private, offline dedicated-server update test. Invoked by run.sh update."""
import hashlib
import http.server
import io
import json
import os
from pathlib import Path
import platform
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import threading
import time
from contextlib import contextmanager


def wait_for(check, reason, timeout=30):
    end = time.monotonic() + timeout
    while not check():
        if time.monotonic() >= end:
            raise TimeoutError(reason)
        time.sleep(0.1)


@contextmanager
def run(args, folder, log, **settings):
    env = dict(os.environ, HOME=str(folder / 'home'), SDL_VIDEODRIVER='dummy',
               SDL_AUDIODRIVER='dummy', NNB_STREAMLOG='1', NO_PROXY='127.0.0.1', **settings)
    with log.open('wb') as out:
        proc = subprocess.Popen(args, cwd=folder, env=env, stdin=subprocess.DEVNULL,
                                stdout=out, stderr=subprocess.STDOUT)
        try:
            yield proc
        finally:
            if proc.poll() is None:
                proc.kill()
            proc.wait()


def main():
    root = Path(sys.argv[1]).resolve()
    binary = Path(sys.argv[2]).resolve()
    split = sys.argv.index('--client-args')
    client = [binary, '-usecwd', *sys.argv[split + 1:]]
    arch = {'x86_64': 'x64', 'aarch64': 'arm64', 'armv7l': 'armv7l'}[platform.machine()]
    name = f'nnbuild-linux-{arch}'
    data = io.BytesIO()
    with tarfile.open(fileobj=data, mode='w:gz', compresslevel=1, format=tarfile.USTAR_FORMAT) as release:
        release.add(binary, arcname=name + '/nnbuild')
    payload = data.getvalue()
    digest = hashlib.sha256(payload).hexdigest()
    started = threading.Event()
    release_first = threading.Event()
    log = root / 'host/out.txt'
    downloads = []

    class Feed(http.server.BaseHTTPRequestHandler):
        def log_message(self, *_):
            pass

        def do_GET(self):
            if self.path == '/package':
                downloads.append(time.monotonic())
                body = payload
            else:
                version = 'n9.0.0' if program.stat().st_ino == original else 'n1.0.0'
                body = json.dumps(dict(tag_name=version, assets=[dict(
                    name=name + '.tar.gz', digest='sha256:' + digest, size=len(payload),
                    browser_download_url=address + '/package')])).encode()
            self.send_response(200)
            self.send_header('Content-Length', str(len(body)))
            self.end_headers()
            try:
                if body is payload and len(downloads) == 1:
                    self.wfile.write(body[:262144])
                    started.set()
                    release_first.wait(25)
                    body = body[262144:]
                for offset in range(0, len(body), 262144):
                    self.wfile.write(body[offset:offset + 262144])
                    time.sleep(.005)
            except (BrokenPipeError, ConnectionResetError):
                pass  # The joining player cancelled the first download.

    # Never point the updater at the supplied build or any installed file.
    with tempfile.TemporaryDirectory(dir=root) as work, http.server.ThreadingHTTPServer(('127.0.0.1', 0), Feed) as feed:
        program = Path(work) / 'dedicated server'
        shutil.copy2(binary, program)
        original = program.stat().st_ino
        address = f'http://127.0.0.1:{feed.server_port}'
        threading.Thread(target=feed.serve_forever, daemon=True).start()
        host = [program, '-usecwd', '--server-auto-update', *sys.argv[3:split]]
        with run(host, root / 'host', log, NNB_UPDATE_URL=address + '/latest') as server:
            cmd = Path(f'/proc/{server.pid}/cmdline')
            wait_for(started.is_set, 'empty host did not start a download')
            args = cmd.read_bytes()
            writer = subprocess.run([program, '--update'], cwd=work, stdout=subprocess.PIPE,
                                    stderr=subprocess.STDOUT, timeout=5,
                                    env=dict(os.environ, NNB_UPDATE_URL=address + '/latest', NO_PROXY='127.0.0.1'))
            assert writer.returncode != 0 and b'cannot be locked' in writer.stdout, 'concurrent update'
            for phase in ('during', 'after'):
                player_log = root / 'player' / (phase + '.txt')
                with run(client, root / 'player', player_log):
                    def playing():
                        return re.search(rb'[1-9][0-9]* states came and [1-9][0-9]* were taken', player_log.read_bytes())
                    wait_for(playing, f'no gameplay {phase} update', 20)
                    if phase == 'after':
                        break
                    release_first.set()
                    time.sleep(2)
                    assert len(downloads) == 1 and program.stat().st_ino == original, 'updated while occupied'
                    assert b'Deferring the update' in log.read_bytes()
                    # A second instance sharing this installation can have
                    # replaced the file in the meantime. /proc/self/exe will
                    # now name the deleted inode, not the original path.
                    sibling = Path(work) / 'sibling'
                    shutil.copy2(binary, sibling)
                    sibling.replace(program)
                    original = program.stat().st_ino
                wait_for(lambda: b'restarting with the updated executable' in log.read_bytes(), 'no restart')
                wait_for(lambda: log.read_bytes().count(b'checking for NNBuild updates') >= 3, 'no second launch')
                assert len(downloads) == 2 and program.stat().st_ino != original
                assert cmd.read_bytes() == args, 'server arguments changed'
                assert re.search(rb'\[#{20}\]\s+100%.*MB/s ETA', log.read_bytes()), 'missing progress'
        feed.shutdown()


if __name__ == '__main__':
    main()
