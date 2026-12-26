#!/usr/bin/env python3
"""Round-trip a skin and settings through the native game window. Linux SDL2."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import zipfile

from exhumed import data, game, root


def test(work):
    home = work / 'home'
    home.mkdir()
    (work / 'STUFF.DAT').symlink_to(data / 'STUFF.DAT')
    flags = shlex.split(subprocess.check_output(['sdl2-config', '--cflags'], text=True))
    subprocess.run(['cc', '-shared', '-fPIC', '-O1', '-o', work / 'keys.so',
                    root / 'tests/menus/sdlkeys.c', *flags, '-lSDL2', '-lpthread'], check=True)
    env = dict(os.environ, HOME=str(home), SDL_AUDIODRIVER='dummy', SDL_VIDEODRIVER='dummy')
    subprocess.run([game, '-usecwd', '--game', 'exhumed', '--skin-template', 'Source'],
                   env=env, cwd=work, timeout=15, check=True)
    sheet = bytearray((work / 'skins/Source/Sprites.bmp').read_bytes())
    # Edit the RGB sheet and deliberately leave the stale ART behind.
    sheet[54:57] = b'\x34\x56\x78'
    with zipfile.ZipFile(work / 'Edited.zip', 'w', compression=zipfile.ZIP_DEFLATED) as z:
        z.writestr('folder/Sprites.bmp', sheet)
        z.writestr('folder/old.art', b'stale')
        z.writestr('folder/autoexec.cfg', 'quit')
    with zipfile.ZipFile(work / 'Bad.zip', 'w') as z:
        z.writestr('../outside.cfg', 'quit')
        z.writestr('Sprites.bmp', sheet)
    (work / 'Edited.bmp').write_bytes(sheet)
    (work / 'OnlyCommands.cfg').write_text('quit\nbind "L" "gamefunc_Jump; quit"\n')
    (work / 'Profile.cfg').write_text(
        '[Comm Setup]\nPlayerName = "Test82"\n[KeyDefinitions]\nJump = "J" "Space"\n'
        '[Controls]\nControllerButton0 = "Jump"\nControllerAnalogDead0 = 2400\n'
        'bind "K" "gamefunc_Fire"\nbind "L" "gamefunc_Jump; quit"\nquit\n')
    script = 's2 drop:Bad.zip s.1 drop:OnlyCommands.cfg s.1 drop:Profile.cfg s.2 drop:Edited.zip s.2 drop:Edited.bmp'
    result = subprocess.run([game, '-usecwd', '--game', 'exhumed', '--skip-menu', '-nologo',
                             '-masteraddr', '127.0.0.1:9'], cwd=work,
                            env=dict(env, LD_PRELOAD=str(work / 'keys.so'), NNB_KEYS=script,
                                     NNB_TESTOSD='3.7:listskins;4:quit'), timeout=12, check=True,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    log = result.stdout.decode(errors='replace')
    assert 'No supported player settings' in log and 'Invalid or oversized skin ZIP' in log, log[-1200:]
    assert log.count('File import: Selected Edited') == 2, log[-1200:]
    assert not (work / 'outside.cfg').exists()
    assert [p.name for p in (work / 'skins').glob('*.zip')] == ['Edited.zip']
    with zipfile.ZipFile(work / 'skins/Edited.zip') as z:
        assert len(z.namelist()) == 2 and 'PALETTE.DAT' in z.namelist()
        assert len(z.read(next(n for n in z.namelist() if n.endswith('.ART')))) > 300000
    config = (work / 'kexhumed.cfg').read_text()
    inputs = (work / 'kexhumed_cvars.cfg').read_text()
    for setting in ('PlayerName = "Test82"', 'ControllerButton0 = "Jump"', 'ControllerAnalogDead0 = 2400'):
        assert setting in config, setting
    assert 'bind "K" "gamefunc_Fire"' in inputs and 'bind "J" "gamefunc_Jump"' in inputs
    assert 'gamefunc_Jump; quit' not in inputs


if __name__ == '__main__':
    with tempfile.TemporaryDirectory(prefix='nn-import-') as directory:
        test(Path(directory))
    print('PASS file drops, skin round trip, deduplication, bindings and rejected commands')
