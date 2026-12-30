#!/usr/bin/env python3
"""Check project script isolation on the included standalone example, including ZIP launches."""
import os
from pathlib import Path
import shutil
import sys
import tempfile
import time
from zipfile import ZipFile, ZIP_DEFLATED

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "bots"))
import run as match


def prepare(folder):
    (folder / "home").mkdir()
    project = folder / "example"
    shutil.copytree(match.ROOT / "examples/ashline-relay", project)
    (folder / "operator.js").write_text("""
        if (!nnb.requestPermission('fs-read')) throw Error('missing local grant');
        globalThis.operator = true;
        nnb.on('frame', () => { nnb.log('Operator OK'); nnb.off('frame'); });
    """)
    common = """
        import fs from 'fs';
        for (const permission of ['chat', 'network', 'console', 'fs-read', 'fs'])
            if (nnb.requestPermission(permission)) throw Error('unexpected grant');
        if (fs.existsSync('nnbuild.project.json') || globalThis.otherEntry)
            throw Error('foreign files or globals');
        globalThis.otherEntry = true;
        const visits = fs.existsSync('visits') ? Number(fs.readFileSync('visits','utf8')) + 1 : 1;
        fs.writeFileSync('visits', String(visits));
    """
    auto = project / "autojs/submod"
    auto.mkdir(parents=True)
    (auto / "index.ts").write_text(common + "nnb.log('Auto visits', visits);")
    (project / "Scripts/Station.js").write_text(common + """
        nnb.log('Component visits', visits);
        let count = 0, frame = false, tick = false;
        export function onAttach(c) {
            if (++count === 2) nnb.log('Shared project OK');
            if (count === 1) {
                nnb.drawText(1, 0, 0, 'Component');
                nnb.clearText();
                nnb.setMenuRoute(0, -1, 0);
                nnb.setMenuRoute(0, -1, null);
                nnb.setMenuBackground(null);
                nnb.setMenuText('Example', 'Replacement');
                let limited = false;
                try { nnb.setMenuText('Example', 'X'.repeat(1025)); } catch (_) { limited = true; }
                if (!limited) throw Error('unbounded menu');
            }
            if (c.kind !== 'sector') return;
            if (typeof nnb.getSector(c.index, 'floorz') !== 'number') throw Error('valid sector');
            if (nnb.getSector(-1, 'floorz') !== undefined ||
                nnb.getPlayer(0, 'ammo_amount', -1) !== undefined ||
                nnb.getActor(-1, 'x') !== undefined) throw Error('invalid index');
            if (nnb.spawn(-1) !== -1 || nnb.A_Spawn(-1, -1) !== -1) throw Error('invalid spawn');
        }
        export function onFixedUpdate(c, dt) { if (!tick) { tick = true; nnb.log('Fixed OK'); } }
        export function onUpdate(c, dt) {
            if (globalThis.operator) throw Error('operator state');
            if (!frame) { frame = true; nnb.log('Update OK'); }
        }
    """)
    archive = folder / "example.zip"
    with ZipFile(archive, "w", compression=ZIP_DEFLATED) as z:
        for path in project.rglob("*"):
            if path.is_file():
                z.write(path, path.relative_to(project))
    (folder / "netcache").mkdir()
    shutil.copyfile(archive, folder / "netcache/example.zip")


def check(folder, project, allow, visits):
    cmd = [str(match.BIN), "--game", "duke", "--skip-menu", "--skip-cinema", "-nosound", "-nomusic",
           "--js", "operator.js", "--js-allow", "fs-read,console", "--project", project]
    if allow:
        cmd.append("--allow-project-scripts")
    expected = ["Operator OK"]
    if visits:
        expected += ["Shared project OK", "Fixed OK", "Update OK",
                     f"Auto visits {visits}", f"Component visits {visits}"]
    processes = []
    try:
        match.launch(folder, cmd, processes)
        deadline = time.monotonic() + 10
        while True:
            out = (folder / "out.txt").read_text(errors="replace")
            missing = [line for line in expected if line not in out]
            if " disabled:" in out or processes[0].poll() is not None or time.monotonic() > deadline:
                raise AssertionError(f"{project}: missing {missing}\n{out[-2000:]}")
            if not missing:
                break
            time.sleep(.04)
        if not visits:
            assert "Component visits" not in out and "Auto visits" not in out, out[-2000:]
    finally:
        match.stop(processes)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="script-project-") as work:
        root = Path(work)
        os.environ["TMPDIR"] = work
        prepare(root)
        check(root, "example", False, 1)
        check(root, "example.zip", False, 0)
        check(root, "example.zip", True, 1)
        check(root, "example.zip", True, 2)
        check(root, "netcache/example.zip", True, 0)
        values = sorted(p.read_text() for p in (root / "home/.nnbuild-mod-data").glob("*/visits"))
        assert values == ["1", "1", "2", "2"], values
        print("PASS project attachments, autojs, persistent ZIP identities, opt-in and cache exclusion")
