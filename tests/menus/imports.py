#!/usr/bin/env python3
"""Round-trip a skin and settings through the native game window. Linux SDL2."""
from pathlib import Path
import os
import shlex
import struct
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
    # Same pixels, new voice and then a change to the one-liner policy only.
    pcm = bytes(range(256)) * 4
    sample = struct.pack('<4sI8sIHHIIHH4sI', b'RIFF', 36 + len(pcm), b'WAVEfmt ', 16,
                         1, 1, 16000, 16000, 1, 8, b'data', len(pcm)) + pcm
    for name in ('Spoken', 'Quiet', 'Copy', 'Broken', 'Silent'):
        with zipfile.ZipFile(work / (name + '.zip'), 'w', compression=zipfile.ZIP_DEFLATED) as z:
            z.writestr('folder/Sprites.bmp', sheet)
            z.writestr('folder/README.txt', 'ignored')
            if name != 'Silent':
                z.writestr('folder/sounds/Pain.WAV', sample if name != 'Broken' else b'not PCM')
            if name != 'Spoken':
                z.writestr('folder/VOICE.INI', '# do not play quips\nOneLiners=off\n')
    (work / 'Edited.bmp').write_bytes(sheet)
    (work / 'OnlyCommands.cfg').write_text('quit\nbind "L" "gamefunc_Jump; quit"\n')
    (work / 'Profile.cfg').write_text(
        '[Comm Setup]\nPlayerName = "Test82"\n[KeyDefinitions]\nJump = "J" "Space"\n'
        '[Controls]\nControllerButton0 = "Jump"\nControllerAnalogDead0 = 2400\n'
        'bind "K" "gamefunc_Fire"\nbind "L" "gamefunc_Jump; quit"\nquit\n')
    script = 's2 drop:Bad.zip s.1 drop:OnlyCommands.cfg s.1 drop:Profile.cfg s.2 drop:Edited.zip s.2 drop:Edited.bmp'
    script += ' s.1 drop:Broken.zip s.1 drop:Spoken.zip s.1 drop:Quiet.zip s.1 drop:Copy.zip s.1 drop:Silent.zip'
    result = subprocess.run([game, '-usecwd', '--game', 'exhumed', '--skip-menu', '-nologo',
                             '-masteraddr', '127.0.0.1:9'], cwd=work,
                            env=dict(env, LD_PRELOAD=str(work / 'keys.so'), NNB_KEYS=script,
                                     NNB_TESTOSD='4.4:listskins;4.8:quit'), timeout=12, check=True,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    log = result.stdout.decode(errors='replace')
    assert 'No supported player settings' in log and 'Invalid or oversized skin ZIP' in log, log[-1200:]
    assert log.count('File import: Selected Edited') == 2, log[-1200:]
    assert not (work / 'outside.cfg').exists()
    assert 'Use PCM WAV' in log and 'custom voice, one-liners off' in log, log[-1200:]
    assert log.count('File import: Selected Quiet') == 2, log[-1200:]
    assert sorted(p.name for p in (work / 'skins').glob('*.zip')) == [
        'Edited.zip', 'Quiet.zip', 'Silent.zip', 'Spoken.zip']
    with zipfile.ZipFile(work / 'skins/Quiet.zip') as z:
        assert len(z.namelist()) == 4 and z.read('sounds/pain.wav') == sample
        assert z.read('voice.ini').strip() == b'OneLiners=off'
    with zipfile.ZipFile(work / 'skins/Silent.zip') as z:
        assert len(z.namelist()) == 3 and z.read('voice.ini').strip() == b'OneLiners=off'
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
    print('PASS file drops, skin voice and quip settings, deduplication, bindings and rejected commands')
