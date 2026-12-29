// Wait for chat to be visible, then address only the connection that joined.
import { on, session, log } from 'nnb';
import { isPlaying, playerName } from './players.ts';

const GREETING_DELAY_MS = 4000;

export function startWelcome(serverName: string): void {
  // PowerSlave can already have its first player when scripts start.
  for (const p of session().players) {
    if (!p.isHost && p.reply) greet(p.index, p.reply, serverName);
  }
  on('playerJoined', function (event) {
    // Older hosts only have broadcast chat. Never broadcast a private greeting.
    if (event.reply) greet(event.player, event.reply, serverName);
  });
}

function greet(slot: number, reply: (text: string) => void, serverName: string): void {
  log('welcome: player joined (slot ' + slot + ')');
  setTimeout(function () {
    // Names may arrive after the join. The host drops this reply if the
    // original connection has left, even if someone else took its slot.
    if (isPlaying(slot)) {
      reply('Welcome to ' + serverName + ', ' + playerName(slot) + '! Type !help for the commands.');
    }
  }, GREETING_DELAY_MS);
}
