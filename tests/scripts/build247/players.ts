// Who is playing on this server.
//
// The server runs without a screen and takes one of the slots itself, as a
// spectator (--headless). It is listed among the players, so everything here
// leaves the host's own entry out: "players" means the people who joined.
import { session } from 'nnb';

interface Player {
  index: number;
  name: string;
}

export function players(): Player[] {
  const out: Player[] = [];
  const list = session().players;
  for (const p of list) {
    if (p.isHost) continue;
    if (!p.name || p.name.length === 0) continue;
    out.push({ index: p.index, name: p.name });
  }
  return out;
}

export function playerName(index: number): string {
  for (const p of session().players) {
    if (p.index === index && p.name) return p.name;
  }
  return 'player ' + index;
}

export function isPlaying(index: number): boolean {
  for (const p of players()) {
    if (p.index === index) return true;
  }
  return false;
}
