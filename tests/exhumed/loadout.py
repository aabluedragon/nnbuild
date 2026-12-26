#!/usr/bin/env python3
"""Exercise a multiplayer level change, fresh inventory and item respawn."""
import os
from pathlib import Path
import re
import struct
import subprocess as sp
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[2]
BIN = Path(os.environ.get('NNB_BIN', ROOT / 'nnbuild')).resolve()
DATA = Path(os.environ.get('NNB_EX_DATA', Path.home() / 'dev/build247/data/exhumed-demo')).resolve()
PORT = int(os.environ.get('PORT_BASE', 38228))
CLEAN = 'weapons 1 ammo 0 items 0 selected -1 magic 0 keys 0 clips 6,0'
COMMON = [BIN, '-usecwd', '-masteraddr', '127.0.0.1:9', '--game', 'exhumed', '--skip-menu']


def make_levels(host):
    levels = []
    for name in ('fire', 'berries'):
        path = host / (name + '.map')
        sp.run([sys.executable, ROOT / 'tests/lagcomp/room.py', path, '--exhumed-' + name], check=True)
        levels.append(path.read_bytes())
    # Only the host has the group. LEV2 has no equipment, just health pickups.
    with (host / 'levels.grp').open('wb') as group:
        group.write(b'KenSilverman' + struct.pack('<I', len(levels)))
        for i, data in enumerate(levels, 1):
            group.write(struct.pack('<12sI', f'LEV{i}.MAP'.encode(), len(data)))
        for data in levels:
            group.write(data)


def test(root, respawn):
    processes = []
    host, client = root / 'host', root / 'client'

    def log(path):
        return (path / 'out.txt').read_text(errors='replace')

    def start(path, *args):
        env = dict(os.environ, HOME=str(path / 'home'), SDL_VIDEODRIVER='dummy',
                   SDL_AUDIODRIVER='dummy', NNB_STREAMLOG='1', NNB_TESTRESPAWN='85', NNB_EXNET_DEBUG='1')
        with (path / 'out.txt').open('wb') as out:
            proc = sp.Popen(COMMON + list(args), cwd=path, env=env, stdin=sp.PIPE, stdout=out, stderr=sp.STDOUT)
        processes.append(proc)
        return proc

    def wait(path, pattern):
        deadline = time.monotonic() + 20
        while time.monotonic() < deadline and all(p.poll() is None for p in processes):
            if re.search(pattern, log(path)):
                return
            time.sleep(.1)
        raise AssertionError(f'No {pattern} in {path.name}\n{log(path)[-1600:]}')

    try:
        for folder in (host, client):
            (folder / 'home').mkdir(parents=True)
            (folder / 'STUFF.DAT').symlink_to(DATA / 'STUFF.DAT')
        make_levels(host)
        rules = ['--respawn', '23'] if respawn else []
        server = start(host, '--headless', '--startnow', '--latejoin', '--nplayers', '2', *rules,
                       '-g', 'levels.grp', '--netfile', 'levels.grp', '-net', f'/p{PORT}', '/n0:4')
        wait(host, 'waiting for players')
        start(client, '-name', 'Loadout', '-net', f'/p{PORT+1}', '/n0', f'127.0.0.1:{PORT}')
        wait(client, 'life: spawn map 1 ' + CLEAN)
        wait(client, r'State stream: [1-9]\d* states came')
        server.stdin.write(b'changelevel 2\n')
        server.stdin.flush()
        wait(client, 'life: spawn map 2 ')
        wait(client, r'life: spawn map 2 [\s\S]*State stream: [1-9]\d* states came')
        # A player standing still must be able to pick the berries again
        # when the 270-tick timer expires. The two bowls respawn too.
        wait(client, r'life: spawn map 2 [\s\S]*EXNET tick [3-9]\d\d ')
        report = log(client)
        assert 'life: before map 2 weapons 3 ammo 66 items 1 selected 0 magic 100 keys 4096 clips 6,60' in report
        assert 'life: spawn map 2 ' + CLEAN in report
        assert not re.search(r'[1-9]\d* ticks differed', report)
        level = report.rsplit('life: spawn map 2 ', 1)[-1]
        health = [int(h) for h in re.findall(r'EXNET tick \d+ .* hp (\d+)', level)]
        changes = [v for i, v in enumerate(health) if i == 0 or health[i - 1] != v]
        # Each bowl costs 200 HP and a berry restores 40. Without respawn,
        # health must stay at 640 on the used twig for the whole interval.
        expected = [640, 440, 240, 280] if respawn else [640]
        assert 640 in changes and changes[changes.index(640):] == expected, changes
        print(f'PASS PowerSlave deathmatch inventory reset and health pickups (respawn={respawn})')
    except Exception:
        for path in (host, client):
            if (path / 'out.txt').exists():
                print('\n'.join(row for row in log(path).splitlines() if row.startswith('life:')), file=sys.stderr)
        raise
    finally:
        for p in reversed(processes):
            if p.poll() is None:
                p.terminate()
            try:
                p.wait(timeout=4)
            except sp.TimeoutExpired:
                p.kill()
                p.wait()


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as work:
        for enabled in (False, True):
            test(Path(work) / str(enabled), enabled)
