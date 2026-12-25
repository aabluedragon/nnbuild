// Exercise the actual page selector without loading game files or joining a server.
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {Script} from 'node:vm';

const page = readFileSync(new URL('../../platform/web/index.html', import.meta.url), 'utf8');
const start = page.indexOf('const has64 =');
const end = page.indexOf('let no64 =', start);
assert(start >= 0 && end > start, 'cannot find the page architecture selector');
const selector = new Script(page.slice(start, end) + '\n({has64, program})');

function select(api, join, options = {}, installed = false) {
    return selector.runInNewContext({
        WebAssembly: api, params: new URLSearchParams(options),
        document: {documentElement: {hasAttribute: attr => installed && attr === 'data-jspi'}},
        game: {program: 'nnbuild'}, joinAddress: join ? '127.0.0.1' : '',
    });
}

function check(api, available) {
    for (const join of [false, true]) {
        for (const bits of ['', '32', '64']) {
            const {has64, program} = select(api, join, {bits});
            assert.equal(has64, available);
            assert.equal(program, available && bits === '64' ? 'nnbuild64' : 'nnbuild');
        }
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
    assert.deepEqual(calls, behavior === 'compile error' ? [] : Array(6).fill(1n));
}

// JSPI needs both browser functions and a matching build on the server.
// A capable browser can still request the portable version explicitly.
const jspi = {Suspending() {}, promising() {}};
for (const join of [false, true]) {
    assert.equal(select(jspi, join).program, 'nnbuild');
    assert.equal(select(jspi, join, {}, true).program, 'nnbuild-jspi');
    assert.equal(select(jspi, join, {jspi: '0'}, true).program, 'nnbuild');
    assert.equal(select({promising() {}}, join, {}, true).program, 'nnbuild');
    assert.equal(select({Suspending() {}}, join, {}, true).program, 'nnbuild');
}

const actual = select(WebAssembly, true, {}, true);
check(WebAssembly, actual.has64);
const both = {Module: WebAssembly.Module, Instance: WebAssembly.Instance, ...jspi};
assert.equal(select(both, true, {bits: '64'}, true).program, actual.has64 ? 'nnbuild64' : 'nnbuild-jspi');
const bits = actual.program === 'nnbuild64' ? '64' : '32';
if (process.argv[2]) assert.equal(bits, process.argv[2]);
console.log('PASS page memory and JSPI selection, default join uses ' + actual.program + ' (WASM' + bits + ')');
