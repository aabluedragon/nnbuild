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
    const $ = id => (elements[id] ??= { hidden: true });
    const ctx = vm.createContext({
        $, URLSearchParams, log, navigations, transactions, timers,
        setStatus: text => { $('status').textContent = text; },
        addLog: line => log.push(line), progress() {}, started: true, persistent: true,
        demoUrl: '', joinAddress: 'example.test:23513', choices: $('choices'), overlay: $('overlay'),
        document: {}, setTimeout: fn => timers.push(fn),
        location: {
            get search() { return '?join=example.test%3A23513&bits=64'; },
            set search(query) { navigations.push(new URLSearchParams(query)); },
        },
        Module: { FS: { syncfs: (load, cb) => { assert.equal(load, false); transactions.push(cb); } } },
    });
    vm.runInContext(lifecycle, ctx);
    return ctx;
}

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
    p.showJoinProgress('Multiplayer initialized.');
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
