# Blood

Blood has its own runtime inside NNBuild. It plays the game and has
multiplayer with lobby options on the command line. A host can let players
join a match that is already running. The map editor and the host console
commands belong to the Duke Nukem 3D runtime and are not available here. Script mods run with the part of the script interface that
does not depend on Duke Nukem 3D, including
[server scripts](../modding/server-scripts.md#in-the-other-games).

| | |
| --- | --- |
| `--game` name | `blood` |
| Main data file | `BLOOD.RFF` |
| Folder NNBuild looks in first | `blood` |
| Settings and log | `notblood.cfg`, `notblood.log` |

## Data files

Blood does not keep its data in a single file. Use the whole folder of your
own copy of the game. The runtime opens these files from it:

- `BLOOD.RFF`, `SOUNDS.RFF` and `GUI.RFF`
- `BLOOD.INI`
- the art files, starting with `TILES000.ART`. The shareware game has one art
  file, `SHARE000.ART`; it is used when there is no `TILES000.ART`.
- `SURFACE.DAT`, `VOXEL.DAT` and `SHADE.DAT`

If a file named `notblood.pk3` is in a search folder, it is loaded as well.

NNBuild also recognizes the early registered `BLOOD.RFF` with 118 weapon
animations. It can host and join multiplayer matches on shared levels.
With that data, Guns Akimbo shows the single Tesla Cannon artwork because
the early game has no dual Tesla poses. Both guns still fire and consume
ammo on the same ticks as in later releases. Use matching data for add-ons
that require actors or resources introduced in later editions.

Episode sets are described by `.ini` files. These three are known by name:

| File | Episode set |
| --- | --- |
| `BLOOD.INI` | Blood: One Unit Whole Blood |
| `CRYPTIC.INI` | Cryptic Passage. Also needs the art files `CPART07.AR_` and `CPART15.AR_`. |
| `DW.INI` | Death Wish |

How the data is found:

1. At start, NNBuild looks for `BLOOD.RFF` (or `blood.rff`) in the folder you
   started it from and in its `blood` subfolder.
2. A file that you pass on the command line selects Blood when it is a Blood
   `.rff` archive, a Blood episode `.ini` file, or is named `BLOOD.RFF` or
   `BLOOD.INI`.
3. A folder given with `--game-dir` or `-j` selects Blood when it holds
   `BLOOD.RFF` and no other game's main data file.

## Starting the game

Start Blood with `--skip-menu`. It then goes straight to its own title screen.

```sh
# Data in the blood subfolder
nnbuild --game blood --skip-menu

# Data somewhere else
nnbuild --game blood --game-dir ~/games/blood --skip-menu

# Episode 1, level 3
nnbuild --game blood --skip-menu -level 1 3

# A map file of your own
nnbuild --game blood --skip-menu -map ~/maps/crypt.map

# Cryptic Passage
nnbuild --game blood --skip-menu --ini ~/games/blood/CRYPTIC.INI
```

Useful options of this runtime:

| Option | Meaning |
| --- | --- |
| `-level <episode> <level>` | Start at that level. Write it with one dash. |
| `-map <file>` | Load a map file. |
| `--ini <file>` | Use another episode `.ini` file. The default is `BLOOD.INI`. |
| `--rff <file>` | Use another main `.rff` archive. |
| `-snd <file>` | Use another sound `.rff` archive. |
| `-art <file>` | Use another base art file name. |
| `--monsters <n>` | `0` turns monsters off. `1` or more turns them on and sets the skill to `n` minus one. |
| `-nodudes` | No monsters. |
| `-s <n>` | Difficulty, 0 to 4. |
| `-name <name>` or `-pname <name>` | Your player name. |
| `-nodemo` | Do not play the old demos (`.DEM`) at the title screen. |
| `-quick` | Skip the intro screens. `--skip-cinema` does the same. |
| `-cfg <file>` | Use another settings file. |
| `-g <file>`, `-j <folder>` | Load an extra data file, or search an extra folder. |

**Blood is strict about options.** If it is given an option it does not know,
it stops with an "Invalid argument" error. Options that belong to other games,
for example `-nosound`, `--level`, `--volume` or `--con`, cannot be used with
Blood.

Set the video mode in the game's own options menu.

## Multiplayer

Choose **Multiplayer**, then **Browse Servers** to see advertised Blood
matches. The list shows the map, player count and ping. Select a server
to join, press R to refresh, or use Page Up and Page Down to move through
a longer list. The browser uses `nnb.ms.nukemnet.com` by default. Use
`--masteraddr <address>` to browse a different lobby.

Blood uses its own network system. One player starts a server for a number of
players, and the others connect to it.

```sh
# Server for 2 players
nnbuild --game blood --skip-menu -server 2

# Client
nnbuild --game blood --skip-menu -client 192.0.2.10
```

| Option | Meaning |
| --- | --- |
| `-server <slots>` | Set the slot count, including the host. Use up to 8 on a playing host or 9 on a dedicated host. |
| `--startnow` | Server: start the match at once, alone, without waiting in the menu. Players join while it runs. |
| `--latejoin` | Server: wait for one other player only. More players join while the match runs. |
| `--headless` | Server: open no window, draw nothing and play no sound. |
| `-client <host>` | Connect to a server. |
| `-port <n>` | The server's port. The default is 23513. |
| `-clientport <n>` | The local port a client uses. |
| `-netretry` | Client: keep trying to connect. Hold Escape to stop. |
| `--noweb` | Server: take no players from web browsers. |
| `-auto` | Start the network game without waiting in the menu. Also skips the intro. |
| `-mp_mode <0-2>` | Game mode: 0 co-op, 1 Bloodbath, 2 teams. |
| `-mp_level <episode> <level>` | Level for the match. |
| `-mp_map <file>` | Map file for the match. |
| `-mp_diff <0-4>` | Difficulty. |
| `-mp_dudes <0-2>` | Monsters: 0 none, 1 spawn, 2 respawn. |
| `-mp_weaps <0-3>` | Weapons: 0 do not respawn, 1 permanent, 2 respawn, 3 respawn with markers. |
| `-mp_items <0-2>` | Items: 0 do not respawn, 1 respawn, 2 respawn with markers. |
| `-mp_score <1-255>` | Score or lives limit. |
| `-mp_time <1-60>` | Time limit. |

Further `-mp_` options are listed in
[Launch options](../reference/command-line.md#blood).

### Joining a running match

A server normally waits until all its players are connected, and nobody can
come in after that. With `--startnow` or `--latejoin` players can connect while
the match runs if a player slot is free. The first slot belongs to the host.
A headless host uses it to run the match. With `-server 9` this leaves room
for eight players plus eight [spectators](../multiplayer/playing-online.md#watch-a-live-match).

```sh
# A server for up to 8 players that starts alone and has no window.
# A dedicated host reserves one slot and has no player body.
nnbuild --game blood --skip-menu --headless -server 9 --startnow

# A player, at any time
nnbuild --game blood --skip-menu -client 192.0.2.10
```

What happens when a player joins:

- The match stops for everybody while the host sends the newcomer the state of
  the game, about 420 KB on the first shareware level. On a local network that
  takes well under a second; with 100 ms of delay each way it took about one
  and a half seconds.
- Every computer in the match loads that state, as if a saved game had been
  loaded. Monsters start thinking afresh and may lose their target, thrown
  objects lose their speed, and messages on the screen are cleared.
- The newcomer starts at a start position with the starting equipment and no
  frags. A player who comes back is a new player and does not get the old
  score back.

What happens when a player leaves:

- A player who quits from the menu leaves at once.
- When a player's program or connection dies, the match stands still until
  the host gives the connection up, which takes 5 seconds. Then the player is
  removed and the match goes on. The host keeps running when the last player
  has left.

Rules and limits:

- The host and the player must run the same version of NNBuild (64-bit and
  32-bit builds mix, since 1.0.16) and use an episode file with the same name. The host turns away a player that differs, and one for
  whom no slot is free; the reason is in the player's log.
- The default packet mode and `-masterslave` both support joining a running
  game. A `-broadcast` host waits for all players before starting and
  ignores `--startnow` and `--latejoin`. Players automatically follow the
  host's choice when connecting to a server running 1.0.70 or later.
- A player who connects while the host shows the level statistics, or is
  between two levels, waits until the next level runs.
- On the statistics screen at the end of a level every player presses a key.
  A host started with `--startnow` goes on by itself after 10 seconds, and it
  starts a new match by itself when an episode has ended.
- The host sends every player its match about ten times a second, and each
  player's game takes it over while it plays, so a game that has come out
  differently from the host's is the host's again a moment later
  ([How multiplayer works](../multiplayer/how-it-works.md#the-hosts-game-is-the-truth)).
  Only where a host has turned that off and the host's match cannot be used
  does the game show `OUT OF SYNC` and write `Game out of sync` to its log.

Lobby options:

| Option | Meaning |
| --- | --- |
| `--advertise <address>` | Server: list this game on the lobby server at `address`. |
| `--servername <name>` | Server: the name the lobby shows, instead of the host's player name (useful for a `--headless` host named `spectator`). |
| `--lobbylist <address>` | Write the games listed on that lobby server to the log. |
| `--masteraddr <address>` | Use this lobby server in **Browse Servers**. |
| `--joinlobby <address>` | Connect to the first game listed on that lobby server. `-client` is not needed. |
| `--netfile <file>` | Offer a file to joining players. Repeat for up to eight files. |

```sh
# Server listed on a lobby server, sharing a mod file
nnbuild --game blood --skip-menu -server 4 \
    --advertise lobby.example.org --netfile mymod.pk3

# Join whatever that lobby server lists first
nnbuild --game blood --skip-menu --joinlobby lobby.example.org
```

Write the lobby options in full. Blood does not know their short forms, such
as `-ad` or `-jl`, and stops when it is given one.

Joining players check their own files, then NukemNet, then the game server.
NNBuild keeps downloads in `netcache` and leaves same-name local maps in
place. It loads verified `.grp`, `.zip`, `.pk3`, `.pk4` and `.rff` files
automatically. See [Automatic downloads](../multiplayer/playing-online.md#automatic-downloads).

### The player list

Hold **Backslash** during a network game to see the players: name, frags,
deaths and nemesis in Bloodbath and teams, with the two teams' scores under
the list in teams; health and armor (body, fire and spirit) in co-op, with
the kills and secrets under the list; and each player's ping. Deaths count
the kills by players, as the game does. A `--headless` host is left out, and
a player who only watches (`-mp_spectating`) is shown as `SPECTATOR`.
**Show Scoreboard** in the controls menu sets another key. See [Playing online](../multiplayer/playing-online.md#the-player-list).

## In a web browser

Blood also runs in a web browser, with the shareware version (1.11) or your own
`BLOOD.RFF` and the files beside it, as a program of its own (`nblood`). A player in the browser can join a
match that a desktop build hosts, also one that is already running, over
WebTransport or WebRTC on the host's usual port; the host needs nothing
extra. See [Web build](../building/web.md) and
[Players in a web browser](../multiplayer/web-players.md).

## Known limits

- Unknown options stop the game, as described above.
- The cutscene movies of the game are not played.
- Maps that depend on the "modern map" extensions of other Blood ports are not
  supported.
- The video mode is not set from the command line.
- No dedicated server console and no host commands such as kick or map
  rotation. A server without a window can be run with `--headless` and
  `--startnow`, see [Joining a running match](#joining-a-running-match).
- When the score or time limit of a Bloodbath round is reached, the game
  names the winner and stays on the level. Somebody has to start a new game
  from the host's menu, which a server without a window cannot do. Run such
  a server without limits.
- Blood does not take part in
  [playing one game's levels in another](overview.md#playing-one-games-levels-in-another).
