// Exercise the actual page selector without loading game files or joining a server.
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {Script} from 'node:vm';

const page = readFileSync(new URL('../../platform/web/index.html', import.meta.url), 'utf8');
const start = page.indexOf('const has64 =');
const end = page.indexOf('let no64 =', start);
assert(start >= 0 && end > start, 'cannot find the page architecture selector');
const selector = new Script(page.slice(start, end) + '\n({has64, program})');

function check(api, available) {
    for (const [join, bits, use64] of [
        [false, '', false], [true, '', available], [true, '32', false],
        [true, '64', available], [false, '64', available],
    ]) {
        const {has64, program} = selector.runInNewContext({
            WebAssembly: api, params: new URLSearchParams({bits}),
            game: {program: 'nnbuild'}, joinAddress: join ? '127.0.0.1' : '',
        });
        assert.equal(has64, available);
        assert.equal(program, use64 ? 'nnbuild64' : 'nnbuild');
    }
}

// Some older engines recognize the module but accept only Number arguments
// for Memory.grow. Emscripten needs BigInt arguments and a BigInt result.
check(undefined, false);
for (const behavior of ['compile error', 'number only', 'number result', 'memory64']) {
    const calls = [];
    check({
        Module: class {
            constructor() {
                if (behavior === 'compile error') throw new Error('unsupported memory64');
            }
        },
        Instance: class {
            constructor() {
                this.exports = {m: {grow(pages) {
                    calls.push(pages);
                    if (behavior === 'number only') throw new TypeError('expected Number');
                    return behavior === 'memory64' ? 1n : 1;
                }}};
            }
        },
    }, behavior === 'memory64');
    assert.deepEqual(calls, behavior === 'compile error' ? [] : Array(5).fill(1n));
}

// Check the probe bytes on the real runtime too. For a known engine pass
// the expected architecture as the sole argument to catch a silent fallback.
const actual = selector.runInNewContext({
    WebAssembly, params: new URLSearchParams(), game: {program: 'nnbuild'}, joinAddress: '127.0.0.1',
});
check(WebAssembly, actual.has64);
const bits = actual.has64 ? '64' : '32';
if (process.argv[2]) assert.equal(bits, process.argv[2]);
console.log('PASS page memory selection, runtime defaults to WASM' + bits + ' for joins');
