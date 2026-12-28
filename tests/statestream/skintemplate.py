#!/usr/bin/env python3
"""Round trip the starter sheet with no installed game or display."""
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import zipfile


def main():
    binary = Path(sys.argv[1]).resolve(strict=True)
    with tempfile.TemporaryDirectory() as tmp:
        cwd = Path(tmp)
        env = dict(os.environ, HOME=tmp)
        env.pop("DISPLAY", None)
        env.pop("WAYLAND_DISPLAY", None)

        def run(*args, ok=True):
            proc = subprocess.run([binary, *args], cwd=cwd, env=env, timeout=15,
                                  stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            assert proc.returncode == (0 if ok else 1), (args, proc.stdout[-2000:])

        def check(folder, name):
            art = (folder / (name + ".ART")).read_bytes()
            palette = (folder / "PALETTE.DAT").read_bytes()
            assert len(palette) == 768 and max(palette) <= 63
            assert struct.unpack_from("<4I", art) == (1, 117, 1044, 1160)
            assert set(struct.unpack_from("<117H", art, 16)) == {48}
            assert set(struct.unpack_from("<117H", art, 16 + 117 * 2)) == {64}
            assert len(art) == 16 + 117 * (8 + 48 * 64)
            for i in range(117):
                start = 16 + 117 * 8 + i * 48 * 64
                data = art[start:start + 48 * 64]
                assert 255 in data and len(set(data)) >= 4
            assert "OneLiners=off" in (folder / "README.txt").read_text()
            assert "OneLiners=on" in (folder / "voice.ini").read_text()
            assert (folder / "sounds/README.txt").is_file()
            return art, palette

        for game in ("duke", "sw", "rr", "blood", "exhumed", "nam", "ww2gi", "ionfury"):
            name = game + " Test"
            run("--game", game, "--skin-template", name)
            folder = cwd / "skins" / name
            art, palette = check(folder, name)
            run("--skin-pack=" + name)
            path = folder.with_suffix(".zip")
            with zipfile.ZipFile(path) as archive:
                assert archive.testzip() is None
                assert archive.read(name + ".ART") == art
                assert archive.read("PALETTE.DAT") == palette
                assert archive.read("voice.ini").strip() == b"OneLiners=on"

        # Voice files are optional and kept verbatim. Ignore unrelated files,
        # reject ambiguous, oversized or non-PCM inputs before writing the ZIP.
        run("--skin-template", "Voice")
        voice = cwd / "skins/Voice"
        config = voice / "voice.ini"
        wav = voice / "sounds/PAIN2.WAV"
        body = struct.pack("<hh", 12000, -7000) * 512
        header = struct.pack("<4sI8sIHHIIHH4sI", b"RIFF", 36 + len(body), b"WAVEfmt ", 16,
                             1, 2, 22050, 88200, 4, 16, b"data", len(body))
        voc = (b"Creative Voice File\x1a" + struct.pack("<HHHI", 26, 0x114, 0x111f, (130 << 8) | 1)
               + b"\xa6\0" + bytes(range(128)) + b"\0")
        for text in ("OneLiners=maybe", "OneLiners=off\nOneLiners=on", "other=off"):
            config.write_text(text)
            run("--skin-pack", "Voice", ok=False)
        config.write_bytes(b"\xef\xbb\xbf# quiet\r\n One_Liners = no ; optional\r\n")
        for bad in (b"RIFF", header + body[:-1], header[:20] + b"\x03\0" + header[22:] + body,
                    header[:24] + struct.pack("<I", 42) + header[28:] + body, bytes(2097153)):
            wav.write_bytes(bad)
            run("--skin-pack", "Voice", ok=False)
        wav.write_bytes(header + body)
        dup = voice / "pain2.wav"
        dup.write_bytes(header + body)
        run("--skin-pack", "Voice", ok=False)
        dup.unlink()
        (voice / "sounds/other.wav").write_bytes(b"ignored")
        old = voice / "SWPAIN03.VOC"
        old.write_bytes(voc[:-1] + b"\x06\0\0\0\0")
        run("--skin-pack", "Voice", ok=False)
        old.write_bytes(voc)
        run("--skin-pack", "Voice")
        with zipfile.ZipFile(voice.with_suffix(".zip")) as archive:
            assert archive.testzip() is None
            assert archive.read("voice.ini").strip() == b"OneLiners=off"
            assert archive.read("sounds/pain2.wav") == header + body
            assert archive.read("sounds/swpain03.voc") == voc
            assert "sounds/other.wav" not in archive.namelist()

        run("--skin-template")
        run("--skin-template")
        folder = cwd / "skins/MySkin"
        assert (cwd / "skins/MySkin2/MySkin2.ART").is_file()
        bmp = folder / "Sprites.bmp"
        original = bmp.read_bytes()
        for bad in ("", "default", "../escaped", "ab/c", "abc\\def", "x" * 40, "a;quit"):
            run("--skin-template=" + bad, ok=False)
        assert not (cwd / "escaped").exists()
        for blob in (original[:50], original[:100], original[:18] + b"\xff" * 8 + original[26:]):
            bmp.write_bytes(blob)
            run("--skin-pack", "MySkin", ok=False)
            assert not folder.with_suffix(".zip").exists()
        # First pixel of the last sheet row is transparent until painted.
        edited = bytearray(original)
        edited[54:57] = b"\x00\xcc\xff"
        bmp.write_bytes(edited)
        run("--skin-template", "MySkin", ok=False)
        assert bmp.read_bytes() == edited
        run("--skin-pack", "MySkin")
        with zipfile.ZipFile(folder.with_suffix(".zip")) as archive:
            i = 16 + 117 * 8 + (8 * 13) * 48 * 64 + 63
            new = archive.read("MySkin.ART")
            pal = archive.read("PALETTE.DAT")
            assert (folder / "MySkin.ART").read_bytes()[i] == 255 and new[i] != 255
            assert pal[new[i]*3:new[i]*3+3] == bytes((63, 51, 0))
        bmp.write_bytes(original)
        run("--skin-pack", "MySkin", ok=False)
        with zipfile.ZipFile(folder.with_suffix(".zip")) as archive:
            assert new == archive.read("MySkin.ART")
        print("PASS skin template creation, voice validation, editing, ZIP integrity and overwrite protection")


if __name__ == "__main__":
    main()
