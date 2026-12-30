# NNBuild JavaScript and TypeScript mods

NNBuild embeds QuickJS and loads mods as ES modules. Mods can use either
TypeScript or JavaScript; TypeScript is transpiled by the game, so Node.js is
not needed when the game runs.

For restart-level engineering context, see `../../NNBUILD_HANDOFF.md`.

## Script isolation

Each entry gets a separate QuickJS runtime. `fs` paths are private by default.
Use `data:` for private paths that must work with explicit host grants as well.
`nnb.requestPermission(name)` checks the launch grants. Native launches can
grant `fs-read`, `fs`, `network`, `chat` or `console` using `--js-allow`
immediately after the trusted local entry. For administration use
`--server-js admin/server.ts` on the host, outside `autojs` and shared packs.
See [Script permissions](../../docs/src/modding/permissions.md).

## Create and run a project

Use `--long-name` for a long option and `-short-name` for its short option.
The following forms create an editor-ready mod and exit without opening a game:

```sh
./nnbuild --gen-ts my-mod    # or: -gts my-mod
./nnbuild --gen-js my-mod    # or: -gjs my-mod
```

When no name is supplied, NNBuild selects the next unused `mod-N` name.
The generated project contains exactly one auto-loaded entry point:

| mode | entry point | editor config |
|---|---|---|
| TypeScript | `autojs/<name>/index.ts` | `tsconfig.json` |
| JavaScript | `autojs/<name>/index.js` | `jsconfig.json` |

Each project also receives `nnb.d.ts`, `package.json`, and `.vscode/` files for
launching and debugging. Open **the generated project folder** in VS Code.
`npm install` is optional; it is only needed for `npm run check`.

At launch, NNBuild scans `autojs/<project>/` and loads only `index.ts` or
`index.js`; if both exist, `index.ts` wins. Loose files under `autojs/` are not
auto-loaded. Relative `import` and `require()` paths resolve from the importing
script.

```sh
./nnbuild --game duke --grp ~/games/duke3d/duke3d.grp
./nnbuild --game sw --grp '/Users/me/games/Shadow Warrior Complete/Sw.grp'
```

`--game`/`-gm` and `--grp`/`-g` accept their value immediately or after one or
more spaces (for example `-g/path/file.grp`, `-g /path/file.grp`, and
`--game duke`).

## API imports

Prefer imports; `on`, `off`, and `log` are not implicit globals.

```ts
import { on, log, drawText, define } from 'nnb';
import fs from 'fs';
import cvar from 'cvar';

on('start', () => log('mod loaded'));
on('frame', () => drawText(1, 8, 8, 'Hello from TypeScript'));

// CommonJS remains supported.
const nnb = require('nnb');
```

`console.log()` uses the same logger as `log()`. Duke logs appear in the game
console/log; the debugger also shows them. In games using the shared generic
runtime, logs are written to the process log and debugger.

The generated `nnb.d.ts` is the authoritative editor contract. It declares all
exported `nnb` functions, component types, CON names/events, `fs`, `fs/promises`,
`dgram`, `net`, `cvar`, and `fetch` support. Do not add globals to work around a
missing import—add or correct the typed module export instead.

## Events and Duke bindings

```ts
import { on, getActor, setGamevar } from 'nnb';

on('actorSpawned', event => {
  // event is { sprite, owner, tile }
});

on('EVENT_SPAWN', event => {
  // Every CON EVENT_* name is supported; EVENT_ is optional.
  setGamevar('RETURN', 0, event.sprite, event.player);
});
```

Lifecycle events include `start`, `shutdown`, `frame`, `gameStarted`,
`levelChanged`, `levelFinished`, `leftGame`, and `beforeQuit`. Menu events are
`menuOpened`, `menuClosed`, `menuChanged`, and `escapeMenuOpened`.
`playerJoined` and `playerLeft` (`{ player, name }`) fire in every game when
the player list changes.

The Duke runtime exports `drawText`, actor/player/sector/wall accessors,
`define`, `spawn`/`A_Spawn`/`A_InsertSprite`, gamevars, menu controls, sound,
weapon helpers, components/prefabs, and session information. The generated
declarations list their exact names and parameters.

Shadow Warrior, Blood, Redneck Rampage and Exhumed host the cross-game
subset: module imports, `on`, `off`, `log`, `breakpoint`, standard modules,
`fetch`, VS Code debugging, and the server-script API that each game backs
with its own services: `session()`, `sendMessage`, `run`/`cvar.run`,
`registerCommand` with its `reply`, `chatMessage`, `playerJoined` and
`playerLeft`. Duke-only game-state APIs deliberately throw a JavaScript
exception there. An uncaught error is logged and disables only that entry.

## Components and nodes

The Duke API supports Unity-style components. Components must subclass
`NNBComponent`; instances can be attached to sprites or empty `NNBNode`s.

```ts
import { NNBComponent, createNode, createPrefab, spawnPrefab } from 'nnb';

class Spin extends NNBComponent {
  update(dt: number) { /* use this.node?.transform */ }
  onSpawn() {}
  onDestroy() {}
}

const node = createNode(Spin);
node.transform.position = { x: 0, y: 0, z: 0 };
node.transform.rotation = { x: 0, y: 0, z: 0 };
node.transform.scale = { x: 1, y: 1, z: 1 };

const prefab = createPrefab(1680, Spin);
const sprite = spawnPrefab(prefab);
```

Supported lifecycle methods are `awake`, `start`, `onSpawn`, `fixedUpdate`,
`update`, `lateUpdate`, `onEnable`, `onDisable`, and `onDestroy`.

## Built-in modules

The file example uses private storage. The socket and fetch calls require a
trusted entry with `--js-allow network`.

```ts
import fs from 'fs';
import promises from 'fs/promises';
import dgram from 'dgram';
import net from 'net';

fs.writeFileSync('note.txt', 'hello');
const text = await promises.readFile('note.txt');

const udp = dgram.createSocket('udp4');
udp.send('hello', 1234, '127.0.0.1');

const tcp = net.createConnection(1234, '127.0.0.1');
tcp.write('hello');

const response = await fetch('https://example.invalid/api', { method: 'GET' });
```

Consult `nnb.d.ts` for the implemented overloads. This is an embedded runtime,
not a complete Node distribution: only declared APIs are supported. Current
module support is:

| API | Import names | Current scope |
|---|---|---|
| filesystem | `fs`, `node:fs` | sync, callback-style, and `fs.promises` helpers declared in `nnb.d.ts` |
| filesystem promises | `fs/promises`, `node:fs/promises` | promise wrappers for the implemented file helpers |
| UDP | `dgram`, `node:dgram` | `createSocket`, `bind`, `send`, `close`, events |
| TCP | `net`, `node:net` | outbound `createConnection` / `connect`; no TCP server API yet |
| HTTP(S) | global `fetch` | `fetch(url, options)` using the embedded libcurl bridge |

Node's `http` and `https` module objects are not currently exported.

## Debugging in VS Code

Generated `.vscode/launch.json` provides:

- **Launch NNBuild**: starts `nnbuild -dbg` and attaches automatically.
- **Attach to running NNBuild**: attaches to a game already started with
  `-dbg`/`--debug` or `-dt`/`--devtools`.

The generated pre-launch task starts the project-local DAP adapter on localhost
port **4714**. The game debugger bridge uses port **8501** by default; `-dbg`
with no value selects that port. Do not manually add game arguments in the
VS Code launch config: the adapter passes only `-dbg`.

Use ordinary red-dot source breakpoints in `index.ts` or `index.js`. Breakpoints
are installed before top-level module evaluation and `start` handlers run.
Hover values, Variables, Continue, and Stop are supported. Stop closes the
game and ends the VS Code debug session.

Use the optional debug-only header directive to add launch arguments from a
mod:

```ts
/// nnbd.params="--game sw --grp '/Users/me/games/Shadow Warrior Complete/Sw.grp'"
```

`nnbd.params` applies only to debug/devtools launches. Put it at the top of
`index.ts` or `index.js`. The launcher permits game, group, map, level and display options.
The debug bridge attaches to the first unprivileged entry.

`--devtools`/`-dt` opens the separate DevTools window; `--debug`/`-dbg`,
`--devtools`/`-dt` imply `--skip-menu`/`-sm`. `--skip-menu`/`-sm` skips the
native game-selector GUI, while `--menu`/`-m` forces it.

## Extending the runtime

The lifecycle/API seam is in `source/glue/nnbjs.h` and
`source/nnbuild/src/nnbjs.cpp`. Duke game-state bindings are implemented in
`source/nnbuild/src/nnbjs_duke.cpp`.

### Game services

The multiplayer and console part of the API reaches the game only through a
table of function pointers, `nnbjs_services_t` (`nnbjs.h`): `isServer`,
`sendChat`, `sendPrivate`, optional `playerConnection` and `runCommand`, the
match (`gameStarted`, `skill`, `episode`, `level`, names, map file) and the
players (`localPlayer`, `hostPlayer`, `playerCount`, `playerAt`,
`playerName`, optional `playerSprite`). Duke's table is
`g_nnbjsDukeServices` in `nnbjs_duke.cpp`. Another game fills one and calls,
before `NNBJS_Init`:

```c
NNBJS_SetGenericMode(1);
NNBJS_SetServices(&s_myGameServices);
NNBJS_Init();
```

and from its loop `NNBJS_RunFrame(activeLevel)` and then
`NNBJS_DispatchCommands()` (which runs the console commands scripts asked for
through `OSD_Dispatch`). The runtime does the rest of a server's work:

- `NNBJS_QueueServerCommand(player, text)` takes a player's `!command` that
  reached the host; it runs on the next frame if the player is still on the
  same connection, and an unknown command gets `Unknown server command.`.
  `NNBJS_IsServerCommandText` tells the sending side to route a chat line to
  the host instead of to everybody.
- Without `playerConnection`, the runtime numbers each slot's arrivals itself
  from the player list it reads every frame, and fires `playerJoined` and
  `playerLeft` from the same comparison.

The games' tables: `source/sw/src/scripting.cpp`,
`source/blood/src/scripting.cpp`, `source/rr/src/scripting.cpp`, and the end of
`source/exhumed/src/nnbnet.cpp`. Each sends `!commands` to the host and the
answers back in packets of its own netcode; none of it is simulated. A level
change from a script is the game's console `changelevel`, which every game
carries out on all machines at once (Exhumed at a tick the host names).
`tests/scripts/run.sh <game>` runs build247's server script against a
headless host of each game. When adding an API, implement the real
binding, export it from `nnb`, and update the generated `nnb.d.ts`; do not ship a
stub. Add an explicit safe implementation or a deliberate throwing boundary
for every other supported game.
