# Server scripts

A server script is a private administration entry on the computer hosting a multiplayer game. It can run on a player's own machine when that player hosts, or on a dedicated server without a screen.

On a server a script can do things that make no sense elsewhere: answer `!commands` that players type into chat, make announcements, and change maps on a schedule.

Server scripts work in every game: Duke Nukem 3D and the games of its
runtime, Shadow Warrior, Blood, Redneck Rampage and Exhumed (Powerslave).
In the games other than Duke Nukem 3D a script has the parts of the API this
page uses (chat commands, `sendMessage`, `session()`, `run`, timers, the
built-in modules), not Duke's game-state functions. See
[In the other games](#in-the-other-games) for what differs per game.

## Starting a server with a script

Keep your entry and its dependencies in a private folder outside `autojs` and shared packs. Start it with `--server-js`.

```sh
./nnbuild --headless --startnow --server-js ./server.ts -net /p23513 /n0:8
```

- `--headless` starts a dedicated server with no window, graphics or sound.
- `--startnow` begins the match immediately and keeps the other slots open.
- `--server-js ./server.ts` grants server chat, private replies and command registration to that entry. A bare path or `--js` launches a gameplay mod without those privileges.
- `-net /p23513 /n0:8` hosts on port 23513 in master/slave mode with 8 slots.

An `autojs` mod runs separately, with its own sandbox. For a trusted map-voting script that needs to read a map list and issue console commands, use `--server-js admin/server.ts --js-allow fs-read,console`. Store private data with the `data:` prefix. See [Script permissions](permissions.md) and [Dedicated server](../multiplayer/dedicated-server.md).

## What is different on a headless server

- The script runtime runs normally. The `frame` event, timers, private storage and promises work. `dgram`, `net` and `fetch` require the `network` grant.
- Nothing is drawn. `drawText` and the menu functions have no visible effect.
- `sound` plays nothing.
- `log` writes to the server's log.
- The server starts directly in a level, before scripts are loaded. Your script does not get `gameStarted` or `levelChanged` for the first map. See [Events you can miss](events.md#events-you-can-miss).
- A script runs only on the computer that loaded it. It is not sent to the players.

## Chat commands

A player types a line that starts with `!` into the normal chat box, for example `!help`. In a master/slave multiplayer game such a line is not shown as chat. It is sent to the server and handled there.

Register a handler with `registerCommand`:

```ts
import { registerCommand } from 'nnb';

registerCommand('help', ({ reply }) => {
  reply('Commands: !help, !rules');
});

registerCommand('rules', () => 'Play the objective and keep chat friendly.');
```

The handler receives one object. In `nnb.d.ts` its type is named `CommandRequest`:

| Field | Type | Meaning |
| --- | --- | --- |
| `player` | number | Index of the player who typed the command. |
| `command` | string | The command name in lower case, without the `!`. |
| `args` | string | The rest of the line, with leading spaces removed. It is one string. Split it yourself. |
| `reply(text)` | function | Sends `text` to that player only. |

- Returning a string from the handler is the same as calling `reply` with it.
- A reply appears on the player's screen as `Server: <text>`. Other players do not see the command or the reply.
- `reply` can be called later, for example from a timer. It is ignored if the player has left in the meantime.

Rules and limits:

- A command name may contain letters, digits, `_` and `-`, up to 32 characters. Case does not matter: `!Help` runs the `help` handler.
- A command line can be at most 120 characters long.
- If no handler is registered for a command, the player gets `Unknown server command.`
- The host's own `!` lines are handled the same way.
- In a single-player game, and in peer-to-peer mode, a line starting with `!` is ordinary chat.

### `registerCommand` only works on the server

`registerCommand` requires `--server-js` on a multiplayer host. A gameplay entry receives a permission error. Handle expected errors locally.

```ts
import { registerCommand, log } from 'nnb';

try {
  registerCommand('rules', () => 'Play the objective and keep chat friendly.');
} catch (err) {
  log(`chat commands are off: ${err}`);
}
```

If the first `registerCommand` succeeds, the computer is the server. The complete example below uses this to decide whether to start its timers.

## Who joins and leaves

`session().players` lists the players who are in the match now. The
events `playerJoined` and `playerLeft` (`{ player, name }`) fire on the
server when a player comes into the match or leaves it. The players who are
already there when the script starts are not announced.

```ts
import { on } from 'nnb';

on('playerJoined', ({ name, reply }) => {
  if (reply) setTimeout(() => reply(`Welcome, ${name}! Type !help for the commands.`), 4000);
});
```

On the server, `playerJoined` and each entry in `session().players` provide
a private `reply(text)` function.
If the player leaves before the timeout, the reply is discarded even if
someone else has taken their slot.

A dedicated server is one of the players: its entry has `isHost: true`.
Leave it out when you count the people who play.

## Messages to players

`sendMessage(text)` on the host sends `text` to every player. It is shown as `Server: <text>`.

```ts
import { sendMessage } from 'nnb';

sendMessage('Welcome. Type !help for commands.');
```

To talk to one player, use `reply` from `playerJoined` or a command handler.

`sendMessage` does not fire the `chatMessage` event on the server itself. The players' computers receive the message as a `chatMessage` from the host. See [Chat events](events.md#chat-events).

## Timers

`setTimeout` and `setInterval` work on a server as everywhere else. They use real time and keep running across map changes.

```ts
import { sendMessage } from 'nnb';

const minute = 60_000;

setInterval(() => {
  sendMessage('Remember: type !rules for the server rules.');
}, 15 * minute);
```

See [Timers](modules.md#timers).

## Console commands from a script

Give only trusted administration code `--js-allow console`. `run(command)` runs a line as if the server operator had typed it into the console. `cvar.run` is the same function.

```ts
import { run } from 'nnb';

run('nextmap');           // advance to the next map of the rotation
run('monsters off');      // remove all monsters
run('spawn 1680 2');      // spawn tile 1680 next to player 2
```

- The command runs a moment later, after your code has returned.
- The script cannot read the command's output. It goes to the server log.
- See [Server administration](../multiplayer/server-admin.md) and [Console commands](../reference/console-commands.md) for the commands.

## In the other games

The chat commands, their answers, `sendMessage`, `session()`, `run`, the
`playerJoined` and `playerLeft` events and everything that does not depend on
the game (timers, `fs`, `fetch`, `dgram`, `net`) work the same in every game.
A `!command` goes to the host only, and the answer reaches only the player
who asked, shown as `Server: <text>`, also for players in a web browser. The
Duke Nukem 3D functions that read or change the game world (`getPlayer`,
`spawn`, `drawText`, gamevars and so on) stop the script with an error in
the other games.

How each game is hosted and how a script changes the level there:

| Game | A headless server | Change the level with `run(...)` | Notes |
| --- | --- | --- | --- |
| Duke Nukem 3D | `--headless --startnow --server-js server.ts --js-allow console -net /p23513 /n0:8` | `changelevel <episode> <level>`, `changelevel <level>` with shareware data, `map E1L3`, `nextmap` | everything on this page |
| Shadow Warrior | `--game sw --headless --startnow -autonet <rules> --server-js server.ts --js-allow console -net /p23513 /n0:8` | `changelevel <level>`: level 1 to 28, 1 to 4 in the shareware episode, without an episode | the shareware episode allows 4 players: `/n0:4`. `session().episode` is always 1 and `level` is the level number. |
| Blood | `--game blood --headless --startnow -server 8 -port 23513 -pname spectator -mp_spectating --server-js server.ts --js-allow console` | `changelevel <episode> <level>` | at most 8 players |
| Redneck Rampage | `--game rr --headless --latejoin -port 23513 --volume 1 --level 1 --server-js server.ts --js-allow console` | `changelevel <episode> <level>`, `changelevel <level>` with the demo | the demo of 1997 holds only its first map, so it has no level to change to |
| Exhumed (Powerslave) | `--game exhumed --headless --startnow --nplayers 2 --latejoin --server-js server.ts --js-allow console -net /p23513 /n0:8` | `changelevel <level>`, without an episode | the match and the script start once `--nplayers` players are there, so those first players are not greeted |

In every game the level change runs on the host and reaches all players: the
host tells every computer, and all of them start the level at the same moment
(Shadow Warrior and Blood as when the host starts a game from its menu,
Redneck Rampage as when a map vote has passed, Exhumed at a tick the host
names). Only the host may use `changelevel` in a network game.

A script can tell the games apart with `session().game`: `duke`, `ionfury`,
`nam`, `ww2gi`, `sw`, `blood`, `rr` or `exhumed`.

## Keeping the game in sync

Multiplayer in NNBuild is deterministic. Every computer simulates the same game from the same inputs. The game checks constantly that all computers still agree. If one computer changes the game world and the others do not, the game is out of sync.

A server script runs on one computer only. So it must not change the game world directly.

**Safe on a server:**

- Chat: `sendMessage`, `registerCommand`, `reply`.
- Timers, files, network: `setTimeout`, `setInterval`, `fs`, `fetch`, `dgram`, `net`.
- Reading game state: `session()`, `getPlayer`, `getActor`, `getGamevar` and the other getters.
- Host console commands that the server sends to all players and applies on every computer at the same moment. `spawn`, `monsters` and `nextmap` are commands of this kind.

**Not safe on a server:**

- `spawn()`, `A_Spawn()`, `A_InsertSprite()`, `spawnPrefab()`.
- Every setter: `setActor`, `setPlayer`, `setInput`, `setSector`, `setWall`, `setGamevar`, `setUserdef`, `setProjectile`, `setActiveProjectile`, `setTileData`.
- `addAmmo`, `addWeapon`, `shoot`.
- Changing `RETURN` or anything else from a CON event handler.

Replace direct changes with the synchronized console commands:

| Instead of | Use |
| --- | --- |
| `spawn(tile, x, y, z)` | `run('spawn <tile> <x> <y> <z>')` or `run('spawn <tile> <player>')` |
| Removing or restoring monsters with setters | `run('monsters off')`, `run('monsters on')`, `run('monsters <skill>')` |

The `spawn` console command takes a tile number or a tile name from the game's CON files. The second form places the actor in front of a player. The player is given by index or by name.

A script that changes the world is still possible in multiplayer if **every** computer loads the same script and the script makes the same changes at the same moment on all of them, for example from a CON event. That is a mod that all players install, not a server script.

## Handling errors

An uncaught error disables the affected script. The server keeps running. Check the log for the script name and error.

- Use `try`/`catch` for file access, parsing player input and network replies.
- Put a `try`/`catch` inside every `async` function. See [Promises and errors](modules.md#promises-and-errors).
- Treat player names and `args` as untrusted text. Validate commands against a fixed list and never execute arbitrary player input.

## Restarts

When the server changes to a different content pack, the server program restarts itself with the same command line. The script receives `shutdown` and is then loaded again from the beginning. Variables and timers are lost. Store anything that must survive in a file.

## A complete server script

```ts
// server.ts
// ./nnbuild --headless --startnow --server-js ./server.ts --js-allow console -net /p23513 /n0:8
import { log, run, sendMessage, registerCommand, session } from 'nnb';
import fs from 'fs';

const MINUTE = 60_000;
const ATOMIC_HEALTH = 100; // Duke Nukem 3D tile number
const NOTES_FILE = 'data:server-notes.txt';

function playerName(index: number): string {
  const found = session().players.find((p) => p.index === index);
  return found ? found.name : `player ${index}`;
}

let hosting = false;

try {
  // Chat commands. Only the player who typed the command sees the answer.
  registerCommand('help', () => 'Commands: !help, !rules, !players, !gift, !note <text>');
  registerCommand('rules', () => 'Play the objective and keep chat friendly.');

  registerCommand('players', ({ reply }) => {
    const names = session().players.map((p) => p.name).filter((name) => name.length > 0);
    reply(`${names.length} online: ${names.join(', ')}`);
  });

  // World changes go through a synchronized host console command.
  registerCommand('gift', ({ player, reply }) => {
    run(`spawn ${ATOMIC_HEALTH} ${player}`);
    reply('A gift is on its way.');
  });

  // File access works on a headless server too.
  registerCommand('note', ({ player, args }) => {
    if (args.length === 0) return 'Usage: !note <text>';
    try {
      fs.appendFileSync(NOTES_FILE, `${playerName(player)}: ${args}\n`);
      return 'Noted.';
    } catch (err) {
      log(`could not write ${NOTES_FILE}: ${err}`);
      return 'Sorry, the note could not be saved.';
    }
  });

  hosting = true;
} catch (err) {
  // registerCommand throws when this computer is not the server.
  log(`server script is idle: ${err}`);
}

if (hosting) {
  // A repeating announcement, then a map change one minute later.
  setInterval(() => {
    sendMessage('The map changes in one minute.');
    setTimeout(() => run('nextmap'), MINUTE);
  }, 10 * MINUTE);

  log('server script ready');
}
```

What it does:

- The first `registerCommand` throws when this computer is not the server. The `catch` logs that and leaves `hosting` at `false`, so nothing else happens.
- `!help` and `!rules` return a string. The string is sent to the player who asked.
- `!players` answers with the names from `session()`.
- `!gift` spawns an item in front of the player. It uses the `spawn` console command, which is applied on every computer, so the game stays in sync.
- `!note some text` appends a line to a file. A failed write is caught, logged and reported to the player. It does not stop the server.
- Every ten minutes the server announces a map change and runs `nextmap` one minute later. `nextmap` needs a map rotation. See [Server administration](../multiplayer/server-admin.md).
