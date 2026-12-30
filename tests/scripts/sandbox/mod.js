// Run twice, once from --js and once from autojs. Each copy must see only
// its own globals, imports, callbacks, listeners, timers and stored value.
import fs from 'node:fs';
import { readFile as readAsync } from 'node:fs/promises';
import { requestPermission, on, log } from 'nnb';
import { createSocket } from 'node:dgram';
import net from 'net';
import { set } from 'cvar';
import { id } from './sub/identity.ts';

const assert = (condition, name) => { if (!condition) throw Error(id + ' failed ' + name); };
function blocked(call, name) {
  try { call(); } catch (_) { return; }
  throw Error(id + ' unexpectedly allowed ' + name);
}
assert(typeof globalThis.otherMod === 'undefined', 'separate globals');
globalThis.otherMod = id;
assert(!Object.prototype.trustedOnly, 'separate prototypes');
for (const name of ['fs', 'fs-read', 'network', 'console', 'chat', 'server', '*']) {
  assert(!requestPermission(name), 'default grants ' + name);
}
assert(require('./sub/nested.cjs') === id, 'nested require');
blocked(() => require('../outside.js'), 'parent require');
blocked(() => require('./netcache/downloaded.js'), 'cached require');
blocked(() => require('./foreign.js'), 'linked require');
blocked(() => require('./ordinary.txt'), 'non-source require');
blocked(() => createSocket('udp4'), 'UDP');
blocked(() => net.connect(9, '127.0.0.1'), 'TCP');
blocked(() => fetch('http://127.0.0.1:9/'), 'HTTP');
blocked(() => require('node:net').createConnection(9), 'node:net');
blocked(() => require('dgram').createSocket('udp6'), 'dgram');
blocked(() => nnb.run('echo WRONG'), 'nnb.run');
blocked(() => cvar.run('echo WRONG'), 'cvar.run');
blocked(() => set('r_maxfps', 1), 'cvar.set');
blocked(() => nnb.registerCommand('private', () => 'wrong'), 'server commands');
blocked(() => nnb.sendMessage('WRONG'), 'server chat');
assert(nnb.session().players.every(player => !player.reply), 'no private replies');
assert(!fs.existsSync('host.txt'), 'no host fallback');
blocked(() => fs.readFileSync('../host.txt'), 'parent read');
blocked(() => fs.statSync('/'), 'absolute stat');
blocked(() => fs.readdirSync('..'), 'parent listing');
blocked(() => fs.writeFileSync('bad\u0000file', 'bad'), 'embedded null');
blocked(() => fs.mkdirSync('..\\outside'), 'mkdir');
blocked(() => fs.unlinkSync('/host.txt'), 'unlink');
fs.mkdirSync('folder');
fs.writeFileSync('test', id);
blocked(() => fs.renameSync('test', '../bad'), 'rename destination');
blocked(() => fs.renameSync('../host.txt', 'test'), 'rename source');
fs.renameSync('test', 'folder/result.txt');
fs.appendFileSync('folder/result.txt', '!');
assert(fs.readFileSync('folder/result.txt', 'utf8') === id + '!', 'own files');
assert(fs.statSync('folder').isDirectory() && fs.statSync('folder/result.txt').isFile(), 'stat');
assert(fs.readdirSync('folder').join() === 'result.txt', 'list');
fs.writeFileSync('prefs', id);
fs.unlinkSync('folder/result.txt');

let fired = false;
on('frame', () => {
  if (!fired) {
    log(id, 'frame OK');
    fired = true;
    nnb.off('frame');
  }
});
on('start', async () => {
  assert((await readAsync('prefs', 'utf8')) === id, 'isolated data');
  let caught = 0;
  try { await import('../outside.js'); } catch (_) { caught++; }
  try { await import('./foreign.js'); } catch (_) { caught++; }
  try { await import('./netcache/downloaded.js'); } catch (_) { caught++; }
  try { await fs.promises.writeFile('../bad', 'bad'); } catch (_) { caught++; }
  try { await require('fs/promises').rename('prefs', '../bad'); } catch (_) { caught++; }
  assert(caught === 5, 'dynamic import and promise rejection');
  fs.readFile('../host.txt', err => {
    assert(err, 'callback read');
    fs.writeFile('result', globalThis.otherMod, writeErr => {
      assert(!writeErr && globalThis.otherMod === id, 'callback owner');
      log(id, 'callbacks OK');
    });
  });
  setTimeout(() => {
    blocked(() => require('node:fs').writeFileSync('../bad', id), 'delayed write');
    assert(fs.readFileSync('prefs', 'utf8') === id, 'timer owner');
    log(id, 'timer OK');
  }, 50);
  log(id, 'permissions OK');
});
