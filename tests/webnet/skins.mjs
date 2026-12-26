// The browser uses its own filesystem for packs. No network calls are
// provided in the test context, even when the game is connected.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import test from 'node:test';
import vm from 'node:vm';

const page = readFileSync(new URL('../../platform/web/index.html', import.meta.url), 'utf8');
const source = page.slice(page.indexOf('async function skinPalette('), page.indexOf('// What a demo needs'));

function fixture(override = {}) {
    const files = new Map(), elements = new Map();
    const downloads = [];
    let checks = 0, reloads = 0, saves = 0, settings = 0;
    function element() {
        return {
            classList: { toggle() {} }, children: [], hidden: true, textContent: '', setAttribute() {},
            click() { downloads.push({name: this.download, blob: this.href}); },
            append(child) { this.children.push(child); },
            replaceChildren() { this.children = []; },
        };
    }
    const $ = id => {
        if (!elements.has(id)) elements.set(id, element());
        return elements.get(id);
    };
    const context = vm.createContext({
        $, TextDecoder, clearTimeout() {}, window: { addEventListener() {} }, HOME: '/profile', persistent: true, started: true, stopped: false, restarting: false,
        Blob, URL: { createObjectURL(blob) { return blob; }, revokeObjectURL() {} },
        setTimeout(callback) { callback(); },
        demoUrl: '', game: { program: 'nnbuild' }, document: { createElement: element },
        location: { reload() { reloads++; } },
        Module: {
            FS: {
                readdir: dir => [...files.keys()].filter(k => k.startsWith(dir + '/')).map(k => k.slice(dir.length + 1)),
                unlink: path => files.delete(path),
                readFile: path => files.get(path),
                writeFile: (path, data) => files.set(path, data), mkdirTree() {},
            },
            _nnb_web_stage_import() {
                ++checks;
                const name = files.get('/nnb-import-name'), data = files.get('/nnb-import');
                const valid = data[0] === (/\.zip$/i.test(name) ? 80 : 1);
                if (valid) files.set('/profile/skins/' + name.replace(/\.art$/i, '.zip'), data);
                this.nnbImportResult(valid ? 'Selected' : 'Could not read pack', !valid);
            },
            _nnb_web_save_settings() { ++settings; },
        },
        keep(callback) { saves++; callback(); },
        ...override,
    });
    vm.runInContext(source + '\nskinManager()', context);
    function pick(name, bytes) {
        const target = $(/\.grp$/i.test(name) ? 'skinpalette' : 'skinfile');
        target.files = [new File([bytes], name)];
        return target.onchange({target});
    }
    return { $, files, pick, downloads, queue: context.Module.nnbQueueFiles, exportSkin: context.Module.nnbSkinExport,
        counts: () => ({ checks, saves, settings, reloads }) };
}

test('download the saved template in both temporary and persistent storage', async () => {
    for (const persistent of [true, false]) {
        const { $, files, downloads, exportSkin, counts } = fixture({ persistent });
        const data = Uint8Array.of(80, 75, 3, 4, 0, 255);
        files.set('/profile/skins/My Skin.zip', data);
        exportSkin('My Skin');
        assert.equal(downloads.length, 1);
        const { name, blob } = downloads[0];
        assert.equal(name, 'My Skin.zip');
        assert.equal(blob.type, 'application/zip');
        assert.deepEqual(new Uint8Array(await blob.arrayBuffer()), data);
        assert.equal($('skinlist').children.length, Number(persistent));
        assert.deepEqual(counts(), {checks: 0, saves: Number(persistent), settings: 0, reloads: 0});
    }
});

test('install and remove local packs without automatically interrupting a match', async () => {
    const { $, files, pick, counts } = fixture();
    assert.equal($('skinpacks').hidden, false);
    await pick('Test pack.zip', Uint8Array.of(80, 75));
    await pick('Second.ART', Uint8Array.of(1));
    assert.deepEqual([...files.keys()], ['/profile/skins/Test pack.zip', '/profile/skins/Second.zip']);
    assert.deepEqual(counts(), {checks: 2, saves: 2, settings: 0, reloads: 0});
    await $('skinlist').children[0].children[0].onclick();
    assert.deepEqual([...files.keys()], ['/profile/skins/Test pack.zip']);
    $('skinrestart').onclick();
    assert.deepEqual(counts(), {checks: 2, saves: 4, settings: 1, reloads: 1});
});

test('ignore malformed, unsafe and oversized packs, clean up the temporary file', async () => {
    const { $, files, pick, counts } = fixture();
    for (const name of ['../foo.ART', 'a;b.zip', 'no.con', 'a/b.art', 'a\\b.zip'])
        await pick(name, Uint8Array.of(1));
    await pick('huge.art', new Uint8Array(16 * 1024 * 1024 + 1));
    assert.equal(counts().checks, 0);
    await pick('bad.zip', Uint8Array.of(1));
    assert.equal(files.size, 0);
    assert.match($('skinstatus').textContent, /Could not read/);
    await pick('Player.art', Uint8Array.of(1));
    assert.equal(counts().saves, 1);
    assert.deepEqual([...files.keys()], ['/profile/skins/Player.zip']);
});

test('one file in flight at a time even for a dropped batch', async () => {
    const { files, queue, counts } = fixture();
    const results = await queue([new File(['P'], 'One.zip'), new File(['X'], 'Bad.zip'), new File(['P'], 'Two.zip')]);
    assert.deepEqual([...results], [true, false, true]);
    assert.deepEqual([...files.keys()], ['/profile/skins/One.zip', '/profile/skins/Two.zip']);
    assert.equal(counts().saves, 2);
});

test('only the RGB entries of an optional local palette are saved', async () => {
    const { files, pick } = fixture();
    const data = Buffer.alloc(48 + 50 + 800);
    data.write('KenSilverman');
    data.writeUInt32LE(2, 12);
    data.write('TEST', 16);
    data.writeUInt32LE(50, 28);
    data.write('PALETTE.DAT', 32);
    data.writeUInt32LE(800, 44);
    data.fill(22, 98, 866);
    await pick('sw.grp', data.subarray(0, 770));
    assert.equal(files.size, 0);
    await pick('SW.GRP', data);
    assert.deepEqual([...files.keys()], ['/profile/skins/PALETTE.DAT']);
    assert.ok(Buffer.alloc(768, 22).equals(files.get('/profile/skins/PALETTE.DAT')));
});

test('no player skin controls during demo playback or when local storage is unavailable', () => {
    for (const state of [{ persistent: false }, { demoUrl: 'match.dmo' }])
        assert.equal(fixture(state).$('skinpacks').hidden, true);
});
