# Script permissions

JS and TS mods start in a sandbox. They can use the game's scripting API,
log messages, and save data in their own folder. By default, scripts cannot
read or change external files, open sockets, make HTTP requests, send chat,
or run console commands.

Each entry runs in its own QuickJS runtime. Its imported modules use the same
permissions, storage, and globals. Other entries have separate module caches,
event handlers, timers, promises, sockets, and HUD text slots. Map components
in one project share a runtime for the level and can share module state.
The next level or playtest starts with a fresh component runtime.

## Save a preference

Use `data:` for a path that always refers to your mod's private storage,
including when a user has granted host file access.

```ts
import fs from 'node:fs';
import { log } from 'nnb';

const path = 'data:visits.txt';
try {
  const count = fs.existsSync(path) ? Number(fs.readFileSync(path, 'utf8')) : 0;
  fs.writeFileSync(path, String(count + 1));
  log('Visits', count + 1);
} catch (error) {
  log('Could not save visits', String(error));
}
```

By default, `visits.txt` and `data:visits.txt` refer to the same file.
This applies to sync, callback, and promise APIs. Use `mkdirSync` to create
one subfolder at a time. Absolute paths, drive names, parent components,
linked files and folders, and special files are rejected in private storage.
There is no fallback to game data or mounted archives.

NNBuild keeps private data in `.nnbuild-mod-data/<id>` under the user's
home or application data folder. Web builds use the game's persisted browser
filesystem. The ID derives from the canonical entry path and role. Moving a
mod changes its ID. A project ZIP uses the original archive path so a fresh
extraction still finds its saved data. The same file used for administration
has separate data from its use as a gameplay mod.

Each storage folder holds up to **32 MiB** and **1,024 entries** including
subfolders. The maximum private file size is **16 MiB**, with at most 32 path
components. Reads of script source and host files are also limited to 16 MiB.
Avoid writing on every frame.

## Request an optional feature

`nnb.requestPermission(name)` returns a boolean. It checks the permissions
the user selected for this launch. It cannot change them, trigger a prompt,
or save a decision.

```ts
import { log, requestPermission } from 'nnb';

if (requestPermission('network')) {
  log('Online scores enabled');
} else {
  log('Using local scores');
}
```

A native user can grant permissions to a **specific local entry**. Put
`--js-allow` immediately after its `--js <file>` or `--server-js <file>`.
Separate permissions with commas and no spaces. In this example only the
scores mod can make requests.

```sh
./nnbuild --js mods/scores/index.ts --js-allow network --js mods/hud/index.js
```

| Name | What the user authorizes |
| --- | --- |
| `fs-read` | Read and list host files. Ordinary paths now use the game's working directory or an absolute host path. Continue writing private files with `data:`. |
| `fs` | Read, write, rename, and delete host files with the permissions of the account running NNBuild. Includes `fs-read`. |
| `network` | Use HTTP(S) `fetch`, UDP `dgram` sockets, and TCP `net` connections. Script fetches do not follow redirects or accept local file URLs. |
| `chat` | Send game chat with `nnb.sendMessage`. |
| `console` | Run engine commands through `nnb.run`, `cvar.run` and `cvar.set`. Console commands can also affect files, settings, connections, and the match. |

Only grant permissions to code you trust, including **every dependency** it
loads. Use a separate source folder per entry. Keep untrusted data out of
code evaluation and console commands. Review changes to the script before
reusing a launch command. Grants are per launch and do not authenticate the
contents of a file. Unknown permissions, a detached grant, and conflicting
permissions for the same entry stop startup with an error. Bare filenames and
debug headers cannot grant permissions. Web builds accept no privilege grants.

## Hosting a server

Keep operator scripts in a private folder outside `autojs` and any project
or mod pack you share. Use `--server-js` on a dedicated or listen host.

```sh
./nnbuild --game duke --dedicated --server-js admin/rules.ts
```

That entry can register `!commands`, reply privately, and send chat. It
still uses private storage. A trusted map-voting script that needs to read a
host map list and run level changes can use the following command.

```sh
./nnbuild --game duke --dedicated --server-js admin/server.ts --js-allow fs-read,console
```

Replace the old `--js server.ts` or bare `server.ts` in operator launch
commands. A gameplay entry cannot register player commands or send private
replies, even on a server. The local player or spectator launched from the
server console does not inherit the administration entry. See
[Server scripts](server-scripts.md) for examples.

## Multiplayer downloads and projects

The JS loader uses local files only. It never searches mounted game packages,
`netcache`, or mod storage for executable modules. Imports and `require` must
stay within the entry's source folder, or the project root for map components.
The loader also excludes other active entries with different permissions,
including their helper modules when they have separate nested folders.
Privileged entries cannot import an `autojs` tree under their source folder.

Multiplayer transfers reject loose JS and TS files. A downloaded archive can
supply game data without automatically running its embedded JS or TS.

A local editor project ZIP requires `--allow-project-scripts` to run sandboxed
scripts. This grants no extra permissions and cannot enable a ZIP in the
download cache. Keep operator code and secrets out of shared archives.
NNBuild does not remove files you put inside a package.

## Scope and errors

A denied call throws, reports a callback error, or rejects its promise.
`existsSync` returns `false` for inaccessible paths. Handle failures in the
mod. An uncaught exception or unhandled rejection disables that entry and
logs the error. Other entries and the match continue. Each runtime has a
64 MiB QuickJS memory budget and a 250 ms JS execution budget per outer call
outside the debugger.

The sandbox controls JS/TS bindings inside the game process. Scripts can
still affect gameplay and consume resources. It does not isolate native code
or change the rules for classic CON, DEF, or game asset formats. Use a
dedicated, low-privilege OS account to host public games.
