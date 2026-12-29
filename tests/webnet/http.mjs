// Test the Emscripten fetch bridge with controlled response chunks.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import test from 'node:test';
import { setImmediate } from 'node:timers/promises';
import vm from 'node:vm';

const source = readFileSync(new URL('../../platform/web/nnbhttp-lib.js', import.meta.url), 'utf8');
const url = 'https://storage.nukemnet.com/game-res/addons/test.zip';

function browser() {
    let lib, stream, request;
    const ctx = {
        Module: { nnbHttpEarly: { [url]: { done: 1, have: 9 } } },
        Headers, AbortController, HEAPU8: new Uint8Array(16),
        UTF8ToString: value => value,
        addToLibrary(value) { lib = value; ctx.NNBHttp = value.$NNBHttp; },
        async fetch(target, options) {
            assert.equal(target, url);
            request = options;
            return new Response(new ReadableStream({ start(controller) { stream = controller; } }));
        },
    };
    vm.runInNewContext(source, ctx);
    const start = (limit, follow) => lib.nnb_http_start(url, 'GET', '', 0, 0, -1, -1, limit, follow);
    const id = start(4, 0);
    assert.equal(request.redirect, 'error');
    return { lib, id, stream, request, heap: ctx.HEAPU8, start };
}

test('a join counts the entire response even after the game consumed a chunk', async () => {
    const { lib, id, stream, request, heap } = browser();
    stream.enqueue(Uint8Array.of(1, 2));
    await setImmediate();
    assert.equal(lib.nnb_http_have(id), 2);
    lib.nnb_http_take(id, 0);
    assert.deepEqual([...heap.slice(0, 2)], [1, 2]);
    stream.enqueue(Uint8Array.of(3, 4, 5));
    await setImmediate();
    assert.equal(lib.nnb_http_done(id), -1);
    assert.equal(lib.nnb_http_have(id), 0);
    assert.ok(request.signal.aborted);
});

test('an exact response fits and an unrelated prefetched request stays available', async () => {
    const { lib, id, stream, request, start } = browser();
    stream.enqueue(Uint8Array.of(1, 2, 3, 4));
    stream.close();
    await setImmediate();
    assert.equal(lib.nnb_http_done(id), 1);
    assert.equal(lib.nnb_http_have(id), 4);
    lib.nnb_http_free(id);
    assert.equal(request.signal.aborted, false);
    assert.equal(lib.nnb_http_have(start(0, 1)), 9);
});

test('cancelling an active lookup aborts the browser fetch', () => {
    const { lib, id, request } = browser();
    lib.nnb_http_free(id);
    assert.ok(request.signal.aborted);
});
