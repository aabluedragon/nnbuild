// Greets every player who joins.
//
// NNBuild has no "player joined" event for scripts, so the player list is
// looked at once a second. A player counts as new when their slot holds a name
// that it did not hold a second ago; the greeting waits a few seconds, until
// the newcomer's game has loaded and shows chat. A player who leaves and comes
// back is greeted again.
import { sendMessage, log } from 'nnb';
import { players } from './players.ts';

const GREETING_DELAY_MS = 4000;

export function startWelcome(serverName: string): void {
  // The players who are already here when the script starts are not greeted.
  let known = new Map<number, string>();
  for (const p of players()) known.set(p.index, p.name);

  setInterval(function () {
    try {
      const now = new Map<number, string>();
      for (const p of players()) {
        now.set(p.index, p.name);
        if (known.get(p.index) !== p.name) greet(p.index, p.name, serverName);
      }
      known = now;
    } catch (err) {
      log('welcome: ' + err);
    }
  }, 1000);
}

function greet(index: number, name: string, serverName: string): void {
  log('welcome: ' + name + ' joined (slot ' + index + ')');
  setTimeout(function () {
    // Still here? A player can leave again before the greeting.
    let still = false;
    for (const p of players()) {
      if (p.index === index && p.name === name) still = true;
    }
    if (!still) return;
    sendMessage('Welcome to ' + serverName + ', ' + name + '! Type !help for the commands.');
  }, GREETING_DELAY_MS);
}
