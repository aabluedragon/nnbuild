import fs from 'fs';
import { requestPermission, on, log } from 'nnb';
if (!requestPermission('fs') || requestPermission('console') || requestPermission('network'))
  throw Error('unexpected filesystem grant');
Object.prototype.trustedOnly = true;
globalThis.otherMod = 'privileged';
fs.writeFileSync('approved.txt', 'first');
on('start', () => {
  setTimeout(() => {
    fs.appendFileSync('approved.txt', 'second');
    log('host write OK');
  }, 25);
});
