# Redneck Rampage

Redneck Rampage has its own runtime inside NNBuild. It plays Redneck Rampage,
Redneck Rampage: Rides Again and the free demo of 1997, and has multiplayer
with lobby options on the command line. The map editor and the host console commands of
the Duke Nukem 3D runtime are not available here. Script mods run with the part of the script interface that
does not depend on Duke Nukem 3D, including
[server scripts](../modding/server-scripts.md#in-the-other-games).

| | |
| --- | --- |
| `--game` name | `rr` (also `redneck`, `redneckrampage`, `redneck-rampage`) |
| Main data file | `REDNECK.GRP` |
| Folder NNBuild looks in first | `rr` |
| Settings and log | `rednukem.cfg`, `rednukem.log` |

## Data files

You need `REDNECK.GRP` from your own copy of the game, or from the free demo.
NNBuild recognises these releases by size and checksum:

| Release | Kind |
| --- | --- |
| Redneck Rampage | Full game |
| Redneck Rampage: Rides Again | Full game |
| Redneck Rampage demo of 1997 (version 0.7) | Demo |

All of them name their data file `REDNECK.GRP`. Keep them in separate folders
and point NNBuild at the one you want.

A `REDNECK.GRP` that is none of these is used as the complete Redneck Rampage,
and the log says so.

### The demo

The demo has one level, Taylor Town (episode 1, level 1), with the crowbar,
the pistol, the shotgun and dynamite. Its scripts are older than the released
game's, and NNBuild reads them as the demo wrote them.

- When the level ends, a single player sees one closing screen and returns to
  the title. A match starts the level again.
- User maps play with the demo's data too (`-map`, a server's map rotation;
  since 1.0.63), but only with the demo's pictures, weapons and items, so a map
  has to be made for them. The Vienna demo server plays three maps adjusted to
  the demo.
- The demo has no music, and many sounds of the complete game are not in it.
  The log lists them as not found at start; that is expected.
- A player with the demo and a player with the complete game cannot be in the
  same match.

How the data is found:

1. At start, NNBuild looks for `REDNECK.GRP` (or `redneck.grp`) in the folder
   you started it from and in its `rr` subfolder.
2. A data file that you pass on the command line selects Redneck Rampage, by
   its checksum or by one of these names: `REDNECK.GRP`, `RR.GRP`, `RRRA.GRP`,
   `RIDES.GRP`.

## Starting the game

Start Redneck Rampage with `--skip-menu`. It then goes straight to its own
title screen.

```sh
# Data in the rr subfolder
nnbuild --game rr --skip-menu

# Data somewhere else
nnbuild --game rr --grp ~/games/redneck/REDNECK.GRP --skip-menu

# Rides Again
nnbuild --game rr --grp ~/games/rides/REDNECK.GRP --skip-menu

# Episode 1, level 2, skill 3
nnbuild --game rr --skip-menu --volume 1 --level 2 --skill 3

# A map file of your own
nnbuild --game rr --skip-menu -map ~/maps/barn.map
```

Useful options of this runtime:

| Option | Meaning |
| --- | --- |
| `--volume <n>`, `--level <n>` | Start at that episode and level. |
| `--skill <n>` | Skill level. |
| `-map <file>` | Load a map file. |
| `--monsters 0` | No enemies. |
| `-name <name>` | Your player name. |
| `-cfg <file>` | Use another settings file. |
| `--con <file>` | Load another main script. |
| `--def <file>` | Load another definitions file. |
| `-ns`, `-nm` | No sound, no music. |

Set the video mode in the game's own options menu.

## Multiplayer

Redneck Rampage uses its own network system. One player starts a server and
the others connect to it.

```sh
# Server
nnbuild --game rr -server

# Client
nnbuild --game rr -connect 192.0.2.10
```

| Option | Meaning |
| --- | --- |
| `-server` | Start a server. |
| `-connect <host>` or `-connect <host>:<port>` | Connect to a server. |
| `-port <n>` | The port to host on or connect to. The default is 23513. |
| `-password <text>` | The password of the server. |

`-server` and `-connect` skip the startup window and the intro by themselves.

Lobby and server options:

| Option | Meaning |
| --- | --- |
| `--advertise <address>` | Start a server and list it on the lobby server at `address`. |
| `--lobbylist <address>` | Write the games listed on that lobby server to the log. |
| `--joinlobby <address>` | Connect to the first game listed on that lobby server. |
| `--netfile <file>` | Offer a file to joining players. Repeat for up to eight files. |
| `--headless` or `--dedicated` | Start a server without a window. It waits for players and starts the match by itself. |
| `--nplayers <n>` | How many players the server waits for before it starts the match. The default is 2, or 1 with `--latejoin`. |
| `--wait` | Server without a window: do not start the match automatically. |
| `--startnow` | Server with a window: start the match automatically as well. |
| `--latejoin` | Server: let players join the match while it runs. See [Joining a running match](#joining-a-running-match). |
| `--noweb` | Server: take no players from web browsers. |

Each of these options has a short form: `-ad`, `-ll`, `-jl`, `-nf`, `-hl` or
`-dd`, `-np`, `-w`, `-sn` and `-lj`, in the order of the table.

```sh
# A server without a window, listed on a lobby server, starting when 3 players are in
nnbuild --game rr --headless --advertise lobby.example.org --nplayers 3

# Join whatever that lobby server lists first
nnbuild --game rr --joinlobby lobby.example.org
```

Joining players check their local files and NukemNet's database first.
The server supplies anything still missing. NNBuild puts downloads in
`netcache`, so a player's own map with the same name stays intact.
It mounts `.grp`, `.zip`, `.pk3`, `.pk4` and `.rff` files after verification.
See [Automatic downloads](../multiplayer/playing-online.md#automatic-downloads).

The game's console has its own `connect`, `disconnect`, `listplayers`, `kick`,
`kickban` and `password` commands.

### Joining a running match

With `--latejoin`, players can connect to a server whose match has already
started, leave it, and come back. Without it, the server turns them away.

```sh
# A server without a window that starts the level alone and takes players as they come
nnbuild --game rr --headless --latejoin --volume 1 --level 1 --coop 1 --skill 2

# The same with a window
nnbuild --game rr -server --startnow --latejoin --volume 1 --level 1

# A player
nnbuild --game rr -connect 192.0.2.10
```

With `--latejoin`, a server that starts the match by itself (`--headless`, or
`--startnow`) starts it at once, alone, unless `--nplayers` asks it to wait
for more players.

When a player connects to a running match:

1. While the match continues, NNBuild checks the custom map and the files
   listed with `--netfile`. It downloads any missing versions.
2. The match stops for a moment on every machine at the same point. The
   server sends the joining player the state of the match, some 300 KB.
3. Every machine puts the new player into the level at the same start point,
   and the match goes on with one more player.

A player who quits, or whose connection is lost for 6 seconds, leaves the
match at the same point on every machine. The others go on. The player can
connect again and gets a free place.

What a joining player needs:

- The same game data as the server (the demo and the complete game do not mix).
- The same version of NNBuild (64-bit and 32-bit builds mix, since 1.0.16).
  The server refuses a player that differs and the player's log says why.

A loss of sync is written to every machine's log, with the part of the game
that differs, for example
`Out of sync: the enemies differ between player 1 (ALICE) and the host at tick 304`.
`tests/rr/latejoin.sh` in the source tree tests all of this on one computer.

### The player list

Hold **Backslash** during a network game to see the players: name, frags,
deaths and nemesis in a Redneckmatch; health and armor, kills and deaths and
the items carried in co-op; and each player's ping. A `--headless` host is
left out. The key is **Show Scoreboard** in the controls menu; it was called
Show DukeMatch Scores before and had no key, and a key bound under the old
name still works. See [Playing online](../multiplayer/playing-online.md#the-player-list).

## In a web browser

Redneck Rampage also runs in a web browser, with the demo or your own
`REDNECK.GRP`, as a program of its own (`rednukem`). A player in the browser can join a
match that a desktop build hosts, also one that is already running, over
WebTransport or WebRTC on the host's usual port; the host needs nothing
extra. See [Web build](../building/web.md) and
[Players in a web browser](../multiplayer/web-players.md).

## Known limits

- A server turns enemies off unless its command line asks for them with
  `--skill <n>` or `--monsters <n>`. `--monsters 0` turns them off.
- The video mode is not set from the command line.
- `-net` is not used by this game. It stops with a message that points to
  `-server` and `connect`.
- Duke Nukem 64 is not included, although the code this runtime comes from
  supports it.
- Redneck Rampage does not take part in
  [playing one game's levels in another](overview.md#playing-one-games-levels-in-another).
