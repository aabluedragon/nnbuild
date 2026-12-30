import { registerCommand, log, requestPermission, session, run, on } from 'nnb';
import fs from 'fs';
if (!session().isServer || !requestPermission('console') || !requestPermission('fs-read')
    || requestPermission('fs') || requestPermission('network')) throw Error('wrong server permissions');
if (fs.readFileSync('host.txt', 'utf8') !== 'private') throw Error('missing server configuration');
let denied = false;
try { fs.writeFileSync('host.txt', 'wrong'); } catch (e) { denied = true; }
if (!denied) throw Error('read-only script wrote to host');
fs.writeFileSync('data:prefs', 'operator');
registerCommand('private', () => 'ok');
on('start', () => {
  run('echo OPERATOR_OK');
  log('server permission OK');
});
