// Exercise the web shell with a delayed IndexedDB transaction. Use its own
// functions, with a stub for Emscripten instead of a whole running game.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import test from 'node:test';
import vm from 'node:vm';

const html = readFileSync(new URL('../../platform/web/index.html', import.meta.url), 'utf8');
function section(from, to) {
    const start = html.indexOf(from), end = html.indexOf(to, start);
    assert.ok(start >= 0 && end > start, from);
    return html.slice(start, end);
}
const lifecycle = [
    section('let stopped =', "$('showlog').onclick"),
    section('let saving =', "$('file').onchange"),
    section('function messageBox(', '// While the game holds the mouse'),
    section('function restart(what, value)', "// The browser's animation frames"),
].join('\n');

function page() {
    const elements = {}, navigations = [], transactions = [], timers = [], log = [];
    const $ = id => (elements[id] ??= { hidden: true, focus() {} });
    const ctx = vm.createContext({
        $, URLSearchParams, log, navigations, transactions, timers,
        setStatus: text => { $('status').textContent = text; },
        addLog: line => log.push(line), progress() {}, started: true, persistent: true,
        demoUrl: '', joinAddress: 'example.test:23513', choices: $('choices'), overlay: $('overlay'),
        document: {}, performance: { now: () => 10 }, setTimeout: fn => timers.push(fn),
        location: {
            get search() { return '?join=example.test%3A23513&bits=64'; },
            set search(query) { navigations.push(new URLSearchParams(query)); },
        },
        Module: { FS: { syncfs: (load, cb) => { assert.equal(load, false); transactions.push(cb); } } },
    });
    vm.runInContext(lifecycle, ctx);
    return ctx;
}

test('paced play uses one timestamp for every poll of a visible animation frame', () => {
    let next;
    const document = { hidden: false, visibilityState: 'visible' };
    const page = vm.runInNewContext([
        section('let animationFrames =', '// ---- Touch controls'),
        '({', section('nnbAnimationFrames: ()', 'nnbRestart: restart'), '})',
    ].join('\n'), { document, requestAnimationFrame: fn => { next = fn; } });
    assert.equal(page.nnbFrameTime(), 0);
    for (let i = 1; i <= 60; ++i) {
        const ms = 10 + i * 1000 / 144;
        next(ms);
        assert.equal(page.nnbAnimationFrames(), i);
        assert.equal(page.nnbFrameTime(), ms);
        assert.equal(page.nnbFrameTime(), ms);
    }
    assert.equal(page.nnbRefreshRate(), 144);
    document.hidden = true;
    assert.equal(page.nnbFrameTime(), 0);
    document.hidden = false;
    next(1250);
    assert.equal(page.nnbFrameTime(), 1250);
});

test('clipboard gestures belong only to the active chat or console line', () => {
    const listeners = {};
    const actions = [];
    let active = false;
    const Module = {
        _nnb_web_editing: () => active,
        _nnb_web_clipboard(code) {
            const key = String.fromCharCode(code);
            if (key === 'v') actions.push(Module.nnbPaste);
            else Module.nnbClipboard.setData('text/plain', key);
        },
    };
    vm.runInNewContext(section('function editingGameLine(', '// The game sets the canvas'), {
        window: { addEventListener(type, cb) { listeners[type] = cb; } },
        started: true, stopped: false, restarting: false, Module,
    });
    const clipboardData = {getData: () => 'pasted', setData: (_, text) => actions.push(text)};
    const event = {
        isTrusted: true, clipboardData, ctrlKey: true, code: 'KeyV',
        stopImmediatePropagation() { actions.push('stop'); },
        preventDefault() { actions.push('prevent'); },
    };
    listeners.paste(event);
    active = true;
    listeners.copy({...event, isTrusted: false});
    listeners.cut({...event, target: {closest: () => true}});
    listeners.keydown({...event, altKey: true});
    assert.deepEqual(actions, []);
    // Let Chrome produce the real paste event before cancelling its default.
    listeners.keydown(event);
    assert.deepEqual(actions, ['stop']);
    for (const type of ['paste', 'copy', 'cut']) {
        actions.length = 0;
        listeners[type](event);
        assert.deepEqual(actions, ['prevent', 'stop', {paste:'pasted', copy:'c', cut:'x'}[type]]);
        assert.ok(!('nnbPaste' in Module) && !('nnbClipboard' in Module));
    }
});

test('Watch connects as a viewer without waiting for the intro in every game', () => {
    const games = vm.runInNewContext(section('const touchControls =', '// Which game this page serves') + '\ngames');
    const launch = [
        section("const spectator = params.get(", 'if (watching) {'),
        section('const args = game.start(grp)', 'if (demoUrl) {'),
        'args',
    ].join('\n');
    const address = 'example.test:23513';
    for (const [id, game] of Object.entries(games)) {
        function start(query) {
            return Array.from(vm.runInNewContext(launch, {
                game, gameId: id, grp: '/test/' + game.data, demoUrl: '',
                params: new URLSearchParams(query), Module: {}, URL,
                takePlayerFiles() {}, joinTransport() {},
                location: { href: 'https://example.test/' }, history: { replaceState() {} },
            }));
        }
        for (const link of [{ join: address, spectator: '1' }, { spectator: address }]) {
            const args = start(link);
            assert.deepEqual(args.slice(-2), ['--spectator', address], id);
            assert.ok(args.includes('-nologo'), id);
            assert.ok(!args.some(a => ['-net', '-connect', '-client'].includes(a)), id);
        }
        const play = start({ join: address, spectator: '0' });
        assert.ok(play.includes('-nologo') && !play.includes('--spectator'), id);
        assert.ok(play.some(a => ['-net', '-connect', '-client'].includes(a)), id);
        assert.ok(start({ settings: '1' }).includes('-nologo'), id);
        assert.ok(start({ joinerror: 'Disconnected' }).includes('-nologo'), id);
        assert.ok(!start({}).includes('-nologo'), id);
    }
});

test('waiting for the host to start can be cancelled even after a slot opens', () => {
    const p = page();
    p.joinQueue(1);
    p.joinQueue(0, true);
    assert.equal(p.$('overlay').hidden, false);
    assert.equal(p.$('leaveQueue').hidden, false);
    assert.equal(p.$('leaveQueue').textContent, 'Leave match');
    assert.match(p.$('status').textContent, /Waiting for the host/);
    p.$('leaveQueue').onclick();
    assert.equal(p.Module.nnbCancelJoin, true);
    p.joinQueue(0);
    assert.equal(p.$('status').textContent, 'Returning to the menu…');
});

test('returning to the menu waits for the save made during an earlier write', () => {
    const p = page();
    p.keep();
    p.restart('menu', 'Server closed');
    p.programEnded({ name: 'ExitStatus', status: 0 });
    p.joinQueue(3);
    assert.equal(p.$('status').textContent, 'Returning to the menu…');
    assert.equal(p.navigations.length, 0);
    p.transactions.shift()(null);
    assert.equal(p.navigations.length, 0);
    assert.equal(p.transactions.length, 1);
    p.transactions.shift()(null);
    p.timers.shift()();
    assert.equal(p.navigations.length, 1);
    const [url] = p.navigations;
    assert.equal(url.has('join'), false);
    assert.equal(url.get('joinerror'), 'Server closed');
    assert.equal(url.get('bits'), '64');
});

test('retry does not navigate twice if storage completes after the timeout', () => {
    const p = page();
    p.restart('again', '');
    p.timers.shift()();
    p.transactions.shift()(null);
    assert.equal(p.navigations.length, 1);
    assert.equal(p.navigations[0].get('join'), p.joinAddress);
});

test('only transport loss on resuming a frozen match triggers one fresh join', () => {
    const p = page();
    p.joinTransport(null);
    p.freezeMatch();
    p.resumeMatch();
    p.linkClosed();
    p.linkClosed();
    assert.match(p.$('status').textContent, /Rejoining/);
    p.transactions.shift()(null);
    p.timers.shift()();
    assert.equal(p.navigations.length, 1);
    assert.equal(p.navigations[0].get('join'), p.joinAddress);
    assert.equal(p.navigations[0].get('bits'), '64');
    for (const reason of ['ordinary', 'cancel', 'queue', 'loading', 'later']) {
        const q = page();
        q.joinTransport(null);
        if (reason === 'queue') q.joinQueue(1);
        if (reason === 'loading') q.joinSync(52);
        if (reason !== 'ordinary') q.freezeMatch();
        q.resumeMatch();
        if (reason === 'cancel') q.Module.nnbCancelJoin = true;
        if (reason === 'later') q.performance.now = () => 5000;
        q.linkClosed();
        assert.equal(q.transactions.length, 0, reason);
        assert.equal(q.navigations.length, 0, reason);
    }
});

test('a close reported while frozen waits for the resume event', () => {
    const p = page();
    p.joinTransport(null);
    p.freezeMatch();
    p.linkClosed();
    assert.equal(p.transactions.length, 0);
    p.resumeMatch();
    p.resumeMatch();
    assert.equal(p.transactions.length, 1);
    p.transactions.shift()(null);
    assert.equal(p.navigations.length, 1);
    assert.equal(p.navigations[0].get('join'), p.joinAddress);
});

test('a storage error still lets the next match start', () => {
    const p = page();
    p.Module.FS.syncfs = () => { throw Error('unavailable'); };
    p.restart('join', 'other.test:2222');
    assert.equal(p.navigations[0].get('join'), 'other.test:2222');
    assert.match(p.log[0], /unavailable/);
});

test('one end screen keeps the game message even after a late connection event', () => {
    const p = page();
    p.joinQueue(1);
    p.messageBox('Game', 'The server is no longer available.');
    p.programEnded({ name: 'ExitStatus', status: 1 });
    p.programEnded(Error('duplicate rejection'));
    p.joinTransport(null);
    p.joinSync(25);
    assert.equal(p.$('notice').hidden, false);
    assert.match(p.$('notice').textContent, /no longer available/);
    assert.equal(p.$('leaveQueue').hidden, true);
    assert.equal(p.$('again').textContent, 'Reconnect');
    assert.equal(p.$('again').hidden, false);
    assert.equal(p.overlay.hidden, false);
    assert.match(p.$('status').textContent, /exit code 1/);
    assert.equal(p.transactions.length, 1);
    assert.equal(p.log.length, 2);
});

test('the first game view releases the join screen after an offer, queue and snapshot', () => {
    const p = page();
    let focused = 0, progress;
    p.$('canvas').focus = () => focused++;
    p.progress = amount => { progress = amount; };
    p.joinTransport('WebTransport');
    p.joinSync(-1);
    assert.equal(p.overlay.hidden, false);
    p.joinQueue(3);
    p.joinSync(10);
    assert.match(p.$('status').textContent, /number 3/);
    p.joinQueue(0);
    assert.equal(p.overlay.hidden, false);
    p.joinSync(0, 'Checking NukemNet - game.map');
    assert.equal(p.$('status').textContent, 'Checking NukemNet - game.map');
    p.joinSync(84, 'NukemNet - game.map 84%');
    assert.equal(p.$('status').textContent, 'Downloading from NukemNet - game.map 84%');
    assert.equal(progress, 0.84);
    p.joinSync(0, 'Game server - game.map 0%');
    assert.equal(p.$('status').textContent, 'Downloading from Game server - game.map 0%');
    assert.equal(progress, 0);
    p.joinSync(24, 'game.map 24% 220 KiB/s ETA 2s');
    assert.match(p.$('status').textContent, /Downloading game.map.*ETA 2s/);
    assert.equal(progress, 0.24);
    p.joinSync(68);
    assert.match(p.$('status').textContent, /68%/);
    assert.equal(progress, 0.68);
    p.joinSync(100);
    assert.equal(p.overlay.hidden, false);
    assert.match(p.$('status').textContent, /Loading the level/);
    assert.equal(focused, 0);
    p.joinTransport(null);
    assert.equal(p.overlay.hidden, true);
    assert.equal(p.$('leaveQueue').hidden, true);
    assert.equal(focused, 1);
    assert.equal(progress, null);
});

test('a stalled match can be cancelled even if no more packets arrive', () => {
    const p = page();
    p.joinSync(17);
    p.$('leaveQueue').onclick();
    p.joinSync(100);
    p.joinTransport(null);
    p.timers.shift()();
    assert.equal(p.$('status').textContent, 'Returning to the menu…');
    p.transactions.shift()(null);
    while (p.timers.length) p.timers.shift()();
    assert.equal(p.navigations.length, 1);
    assert.equal(p.navigations[0].has('join'), false);
});
