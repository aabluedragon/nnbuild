// Run with node --test tests/webnet/transport.mjs. Use the actual Emscripten
// library with a controlled clock and browser transports, no outside servers.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import test from 'node:test';
import vm from 'node:vm';

const source = readFileSync(new URL('../../platform/web/webnet-lib.js', import.meta.url), 'utf8');

function browser() {
    let now = 0;
    const timers = new Set(), calls = [];
    function schedule(fn, ms, repeat) {
        const timer = { fn, ms, repeat, at: now + ms };
        timers.add(timer);
        return timer;
    }
    // Let promise handlers run between timer callbacks as in a browser.
    const flush = () => new Promise(resolve => setImmediate(resolve));
    async function advance(ms) {
        const end = now + ms;
        await flush();
        for (;;) {
            const [t] = [...timers].sort((a, b) => a.at - b.at);
            if (!t || t.at > end) break;
            now = t.at;
            if (t.repeat) t.at += t.ms;
            else timers.delete(t);
            t.fn();
            await flush();
        }
        now = end;
    }
    function connect(name) {
        return new Promise((resolve, reject) => {
            const link = {
                name, sent: [], closed: false,
                send(bytes) { this.sent.push([...bytes]); },
                close() { this.closed = true; },
                reply() { this.onmessage(new Uint8Array([2, 8, 1])); },
                open() { resolve(this); },
                fail() { reject(new Error('unreachable')); },
            };
            calls.push(link);
        });
    }
    const page = {
        Module: {}, WebTransport() {}, RTCPeerConnection() {},
        nnbWebTransportConnect: () => connect('wt'),
        nnbWebRtcConnect: () => connect('rtc'),
        HEAPU8: new Uint8Array(64), UTF8ToString: () => '127.0.0.1:23515',
        addEventListener() {}, addToLibrary(lib) {
            page.NNBNet = lib.$NNBNet;
            page.NNBPing = lib.$NNBPing;
            page.ping = () => lib.nnb_lobby_ping_begin(0, 0, 32, 1, 1);
        },
        out() {}, err() {}, performance: { now: () => now },
        setTimeout: (fn, ms) => schedule(fn, ms, false),
        setInterval: (fn, ms) => schedule(fn, ms, true),
        clearTimeout: t => timers.delete(t), clearInterval: t => timers.delete(t),
    };
    vm.runInNewContext(source, page);
    const net = page.NNBNet;
    const join = (kind = 0) => net.open('127.0.0.1', 23515, kind, {}, [{}]);
    return { net, join, calls, timers, advance, page };
}

test('a prompt host uses one connection and keeps its snapshot greeting', async () => {
    const { net, join, calls, timers, advance } = browser();
    join();
    calls[0].open();
    await advance(320);
    assert.deepEqual(calls[0].sent, [[2], [2], [2]]);
    calls[0].onmessage(new Uint8Array([2]));
    assert.equal(net.state, 1);
    calls[0].reply();
    await advance(9000);
    assert.equal(net.state, 2);
    assert.equal(calls.length, 1);
    assert.deepEqual([...net.inbox[0]], [2, 8, 1]);
    assert.equal(timers.size, 0);
});

test('a hidden match services incoming packets even if the frame timer stops', async () => {
    const { net, join, calls, advance, page } = browser();
    join();
    calls[0].open();
    await advance(0);
    calls[0].reply();
    await advance(0);
    const receive = calls[0].onmessage;
    let polls = 0;
    page.document = {hidden: false};
    page.Module.nnbBrowserWait = {pollNetwork() {
        assert.ok(net.inbox.length > 1);
        ++polls;
    }};
    receive(new Uint8Array([10]));
    assert.equal(polls, 0);
    page.document.hidden = true;
    for (let i = 0; i < 80; ++i) receive(new Uint8Array([11]));
    await advance(249);
    receive(new Uint8Array([12]));
    assert.equal(polls, 1);
    await advance(1);
    receive(new Uint8Array([13]));
    assert.equal(polls, 2);
    net.close();
    await advance(250);
    receive(new Uint8Array([14]));
    assert.equal(polls, 2);
});

test('a blocked WebTransport cannot postpone WebRTC or take over later', async () => {
    const { net, join, calls, advance } = browser();
    join();
    await advance(1500);
    assert.equal(calls[1].name, 'rtc');
    calls[1].open();
    await advance(0);
    calls[1].reply();
    await advance(0);
    calls[0].open();
    await advance(0);
    assert.equal(net.link, calls[1]);
    assert.ok(calls[0].closed);
    assert.equal(net.inbox.length, 1);
});

test('a transport that opens without passing datagrams cannot win', async () => {
    const { net, join, calls, timers, advance } = browser();
    join();
    calls[0].open();
    await advance(1500);
    calls[1].open();
    await advance(0);
    calls[1].reply();
    await advance(6000);
    assert.equal(net.link, calls[1]);
    assert.ok(calls[0].closed);
    assert.ok(calls[0].sent.every(bytes => bytes.length === 1 && bytes[0] === 2));
    assert.equal(timers.size, 0);
});

test('a failed attempt starts the next immediately, explicit choices stay exclusive', async () => {
    const { net, join, calls, timers, advance } = browser();
    join();
    calls[0].fail();
    await advance(0);
    calls[1].fail();
    await advance(0);
    assert.equal(net.state, 3);
    join(2);
    calls[2].open();
    await advance(10000);
    assert.equal(net.state, 3);
    assert.equal(calls.length, 3);
    assert.ok(calls[2].closed);
    assert.equal(timers.size, 0);
});

test('an old join cannot change a new session or deliver its packets', async () => {
    const { net, join, calls, timers, advance } = browser();
    join();
    calls[0].open();
    await advance(0);
    join(1);
    calls[0].reply();
    calls[1].open();
    await advance(0);
    calls[1].reply();
    await advance(2000);
    assert.equal(net.link, calls[1]);
    assert.ok(calls[0].closed);
    assert.equal(net.inbox.length, 1);
    assert.equal(timers.size, 0);
});

test('a late greeting cannot make a server with 210 ms ping look faster', async () => {
    for (const echo of [false, true]) {
        const { page, calls, timers, advance } = browser();
        page.ping();
        const host = calls[0];
        host.send = query => {
            const reply = [2, 8, 1];
            if (echo && query.length === 2) reply.push(query[1]);
            page.setTimeout(() => host.onmessage?.(new Uint8Array(reply)), 210);
        };
        host.open();
        await advance(2000);
        assert.equal(page.NNBPing.ms[0], 210);
        assert.ok(host.closed);
        assert.equal(timers.size, 0);
    }
});

test('a late reply to an expired ping cannot complete the next ping', async () => {
    const { page, calls, timers, advance } = browser();
    page.ping();
    const host = calls[0];
    host.send = ([kind, id]) => {
        host.sent.push(id);
        const answer = new Uint8Array([kind, 4, 1, id]);
        page.setTimeout(() => host.onmessage?.(answer), id === 1 ? 1560 : 210);
    };
    host.open();
    await advance(3000);
    assert.deepEqual(host.sent, [0, 1, 2, 3, 4]);
    assert.equal(page.NNBPing.ms[0], 210);
    assert.ok(host.closed);
    assert.equal(timers.size, 0);
});

test('a browser error opening the primary transport starts the fallback immediately', async () => {
    const { page, join, calls, advance, net } = browser();
    page.nnbWebTransportConnect = () => { throw new Error('unavailable'); };
    join();
    assert.equal(calls[0].name, 'rtc');
    calls[0].open();
    await advance(0);
    calls[0].reply();
    await advance(0);
    assert.equal(net.link, calls[0]);
});

test('a session without datagram support closes before WebRTC takes over', async () => {
    const { page, join, calls, advance, net, timers } = browser();
    let closed = false;
    page.WebTransport = class {
        ready = Promise.resolve();
        closed = new Promise(() => {});
        datagrams = {};
        close() { closed = true; }
    };
    const wt = new URL('../../platform/web/webnet-wt.js', import.meta.url);
    vm.runInNewContext(readFileSync(wt, 'utf8'), page);
    join();
    await advance(0);
    assert.ok(closed);
    assert.equal(calls[0].name, 'rtc');
    calls[0].open();
    await advance(0);
    calls[0].reply();
    await advance(0);
    assert.equal(net.link, calls[0]);
    assert.equal(timers.size, 0);
});

test('WebTransport can still answer after WebRTC fails', async () => {
    const { net, join, calls, timers, advance } = browser();
    join();
    await advance(1201);
    calls[1].fail();
    await advance(2000);
    calls[0].open();
    await advance(0);
    calls[0].reply();
    await advance(0);
    assert.equal(net.link, calls[0]);
    assert.equal(timers.size, 0);
});

test('a delayed packet from an established connection cannot reach its replacement', async () => {
    const { net, join, calls, advance } = browser();
    join();
    calls[0].open();
    await advance(0);
    calls[0].reply();
    await advance(0);
    const deliver = calls[0].onmessage;
    join();
    calls[1].open();
    await advance(0);
    calls[1].reply();
    await advance(0);
    deliver(new Uint8Array([0, 7]));
    calls[1].onmessage(new Uint8Array([0, 5]));
    assert.deepEqual(Array.from(net.inbox, bytes => [...bytes]), [[2, 8, 1], [0, 5]]);
});
