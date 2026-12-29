# Shadow Warrior

Shadow Warrior has its own runtime inside NNBuild. It plays the game, has
multiplayer with lobby support, and runs a limited set of script features. The
map editor, the dedicated server and the host console commands belong to the
Duke Nukem 3D runtime and are not available here.

| | |
| --- | --- |
| `--game` name | `sw` (also `shadowwarrior`, `shadow-warrior`) |
| Main data file | `SW.GRP` |
| Folder NNBuild looks in first | `sw` |
| Settings and log | `voidsw.cfg`, `voidsw.log` |

## Data files

You need `SW.GRP` from your own copy of the game. NNBuild recognises these
releases by size and checksum:

| Release | Kind |
| --- | --- |
| Shadow Warrior (registered) | Full game |
| Shadow Warrior, European, UK and censored releases | Full game |
| Shadow Warrior Shareware 1.0, 1.1 and 1.2 | Shareware |
| Shadow Warrior Mac Demo | Shareware |
| Wanton Destruction | Add-on, needs the registered game |
| Twin Dragon (three known releases) | Add-on, needs the registered game |

How the data is found:

1. At start, NNBuild looks for `SW.GRP` (also `Sw.grp` or `sw.grp`) in the
   folder you started it from and in its `sw` subfolder.
2. A data file that you pass on the command line selects Shadow Warrior, by
   its checksum or by one of these names: `SW.GRP`, `WANTON.GRP`, `TD.GRP`,
   `TWIN DRAGON.GRP`, `TWIN_DRAGON.GRP`.
3. Once Shadow Warrior is chosen, the game scans its search folders, which
   include the Steam and GOG.com install locations of the Classic releases.

To start an add-on whose data file was found, add one of these switches:

| Switch | Starts |
| --- | --- |
| `-addon0` | Shadow Warrior itself |
| `-addon1` | Wanton Destruction |
| `-addon2` | Twin Dragon |

## Starting the game

Start Shadow Warrior with `--skip-menu`. It then goes straight to its own
title screen.

```sh
# Data in the sw subfolder
nnbuild --game sw --skip-menu

# Data somewhere else
nnbuild --game sw --grp ~/games/sw/SW.GRP --skip-menu --skip-cinema

# Start at level 4 on skill 3
nnbuild --game sw --skip-menu --level 4 -s3

# A map file of your own (not with shareware data)
nnbuild --game sw --skip-menu -map ~/maps/dojo.map

# Wanton Destruction
nnbuild --game sw --skip-menu -addon1
```

Useful options of this runtime:

| Option | Meaning |
| --- | --- |
| `--level <n>` | Start at level `n`. Level 1 is the first level. |
| `-s<n>` | Skill, 1 to 4. |
| `-map <file>` | Load a map file. |
| `-monst` | No monsters. |
| `-name <name>` | Your player name. |
| `-nodemo` | Do not play demos at the title screen. |
| `-nometers` | Hide the air and boss meter bars. |

Set the video mode in the game's own options menu.

## Multiplayer

Shadow Warrior uses the same `-net` syntax as Duke Nukem 3D. The host names
the number of players and everyone else names the host. The game starts when
all players are connected, unless the host asks for a match that can be joined
later (see [Joining a running match](#joining-a-running-match)). A match holds
up to 8 players, or 4 with shareware data.

```sh
# Host a 2-player game on UDP port 23513
nnbuild --game sw --skip-menu -name Host -net /p23513 /n0:2

# Join it
nnbuild --game sw --skip-menu -name Guest -net /n0 192.0.2.10:23513
```

`-net` and everything after it must come last on the command line. The parts
of the `-net` block are explained in
[Launch options](../reference/command-line.md#the--net-block).

Lobby options, written before `-net`:

| Option | Meaning |
| --- | --- |
| `--advertise <address>` | Host: list this game on the lobby server at `address`. |
| `--lobbylist <address>` | Write the games listed on that lobby server to the log, then continue starting. |
| `--joinlobby <address>` | Join the first game listed on that lobby server. No `-net` block is needed. |

```sh
# Host and list the game on a lobby server
nnbuild --game sw --skip-menu --advertise lobby.example.org -net /p23513 /n0:2

# Join whatever that lobby server lists first
nnbuild --game sw --skip-menu --joinlobby lobby.example.org
```

The short forms `-ad` (for `--advertise`) and `-ll` (for `--lobbylist`) work
too. Write `--joinlobby` in full: Shadow Warrior ignores its short form `-jl`.

When the host selects a map with `-map`, joining players automatically get
that version before the level starts. Players can leave out `-map`. Their
own copy stays in place if it differs from the host's.
See [Automatic downloads](../multiplayer/playing-online.md#automatic-downloads).

### Joining a running match

A host can start a match that players enter while it runs. This works in
master/slave mode, the `/n0` form of `-net` shown above.

| Option | Short | When the match starts | Joining later |
| --- | --- | --- | --- |
| none | | When every place is taken | Not possible |
| `--latejoin` | `-lj` | When one other player has connected | Possible while places are free |
| `--startnow` | `-sn` | At once, with the host alone | Possible while places are free |

`--startnow` includes `--latejoin`. Write both before `-net`.

`--startnow` starts the match without the Network Game menu, so give the rules
with `-autonet`. Without `-autonet` the match uses the rules that were last set
in that menu.

```sh
# A match that starts by itself and takes players as they come:
# WangBang on the first level, no monsters, a 10 minute time limit, 4 places
nnbuild --game sw --skip-menu -name Server --startnow \
    -autonet 0,0,0,1,0,0,0,3,0,1 -net /p23513 /n0:4

# Join it at any time. A player needs no option for this.
nnbuild --game sw --skip-menu -name Guest -net /n0 192.0.2.10:23513
```

Add `--headless` (short `-hl`) to run the host without a window, graphics or
sound, for example on a server that runs all day. A dedicated host reserves
one slot and stays out of combat. Use `/n0:5` for four shareware players
or `/n0:9` for eight players in the full game. The server accepts commands
from the terminal.

```sh
nnbuild --game sw --headless --startnow -name Server \
    -autonet 0,0,0,1,0,0,0,3,0,1 -net /p23513 /n0:5
```

The ten numbers of `-autonet` are, in order:

| Number | Meaning |
| --- | --- |
| Rules | 0 WangBang (deathmatch), 1 WangBang without respawn, 2 co-operative |
| Level | 0 is the first level |
| Enemies | 0 none, 1 to 4 the skill |
| Markers | 1 shows the spawn markers |
| Team play | 0 or 1 |
| Hurt teammate | 0 or 1 |
| Kill limit | 0 none, otherwise ten times the number |
| Time limit | 0 none, 1 to 7 for 3, 5, 10, 20, 30, 45 or 60 minutes |
| Colour | 0 to 7, your own colour |
| Nuke | 0 or 1 |

What happens when a player joins:

1. The player's game loads the level while the match runs on.
2. The match stops for everyone at the same moment. The host sends the
   newcomer the state of the game, about 200 KB. Between computers on one
   network this takes well under a second.
3. The newcomer appears at a start position, and the match goes on.

Leaving and coming back:

- A player who quits leaves the match at once. The place is free again.
- A player whose game stops without a word (a crash, a lost connection) holds
  the match up until the host gives up on it. That takes 5 seconds, and less
  when the same computer connects again meanwhile.
- A player who comes back starts as a new player, with the starting weapons
  and no score.
- When the host leaves, the match ends for everyone.

Between two levels the score screen goes on by itself after 10 seconds in such
a match, so that nobody has to be at the host's keyboard. After the last level
the first starts again.

A newcomer needs the same game data as the host. 64-bit and 32-bit builds
can join each other's matches (since 1.0.16), see
[32-bit and 64-bit builds](../multiplayer/playing-online.md#32-bit-and-64-bit-builds).

Open **Multiplayer** from the main menu. Choose **Browse Servers** to see
advertised Shadow Warrior matches, or **Join by Address** to enter a host
name or IP address and an optional port. It uses port 23513 by default.
The server list uses `--masteraddr <address>` when supplied and
`nnb.ms.nukemnet.com` by default.

The list shows each server's name, map, player count and ping. Press Enter
for match details and Enter again to join. Press R to refresh. On desktop
NNBuild checks the listed IPv4 and IPv6 addresses before connecting.

Choose **Host Game** on desktop to set the match rules and the port, then
choose **Start Game**. Players can join while the match is running. The
shareware edition hosts up to four players.

Open **Player Setup** from **Multiplayer** or **Options** to change your
skin or player name. Press Enter on the name to edit it. A name change takes
effect for everyone during a match and is saved for future sessions.

Press Right on **Skin** to switch from Lo Wang to Ninja. **Color**
changes your palette separately. Use `listskins` in the console to
see which [characters](../multiplayer/playing-online.md#skins) your
edition supports. Try `skin Babe` in shareware or `skin "Girl Ninja"`
in the full game. Kid Mode hides the civilian characters.

### The player list

Hold **Backslash** during a network game to see the players: name, frags,
deaths and nemesis in WangBang; health, armor and secrets found in co-op,
with the team's kills under the list; and each player's ping. A
`--headless` host is left out. **Show Scoreboard** in the controls menu sets
another key. See [Playing online](../multiplayer/playing-online.md#the-player-list).

### Your own movement in a network game

In a network game every computer runs each tick of the match only when it
has every player's keys for it, so the game itself always shows your player
where it was a round trip ago. What you see of yourself is a prediction: your
computer moves a copy of your player with your own keys at once, and draws
the view from that copy, between its last two ticks. Turning and looking up
or down with the mouse or the keys go to the view directly, at every frame.

Measured with `tests/sw/prediction.sh` (a player and a host on one
computer, 0 to 200 ms round trip, at 240 and 60 frames a second), the view
starts to move 9 to 21 ms after a movement key is pressed and 1 to 10 ms
after the mouse moves, whatever the delay (Duke Nukem 3D: 13 to 41 ms and 10
to 28 ms), and moves at least as evenly as Duke Nukem 3D's.

- When the prediction cannot follow what your player does, the view is
  drawn from the game's own player instead, which is smooth but a round trip
  late: dead, on a ladder, and riding or steering a boat, a tank or a turret.
  Before, the view then moved in steps 25 ms apart.
- When a prediction turns out wrong (something pushed you that your computer
  did not know of yet), the view slides over to the right place in about a
  tenth of a second rather than jumping there. A jump larger than a room (a
  teleport, a new life) is shown at once.
- What the game moves (other players, monsters, doors, lifts, and your own
  player in the cases above) is drawn between its last two ticks. How far
  between was counted from your computer's clock, but a tick of the game runs
  when every player's keys for it are there, which is not when your clock
  ticks: at some delays, and at all of them on an uneven network, everything
  the game moves jumped a tick ahead and back 40 times a second. It is now
  counted from when the game's ticks run, on an even clock that follows them.
  When a tick is late, things wait where they are instead of going back.
- Your weapon's sway follows the prediction too: while the game has the
  weapon at rest (not raising, firing or reloading it), it is drawn swaying
  with your predicted movement, so it starts within a frame or two of your
  key (it started a round trip late, 140 ms at 120 ms round trip and 240 ms at
  200 ms). It still comes to rest where its swing crosses the middle, as it
  always has. What the game does with the weapon (a sword swing, raising,
  lowering, reloading) is drawn between the game's ticks, as Duke Nukem 3D
  draws its weapon, instead of in 25 ms steps of up to 30 pixels, and the
  weapon glides between its sway and those moves instead of jumping. Firing
  itself still starts a round trip after the key: the game fires, not the
  prediction.

`r_maxfps` limits the frame rate when it is set to a number of frames a
second. By default the game draws as fast as it can, as it always has.

## Script mods

Shadow Warrior loads JavaScript and TypeScript mods the same way Duke Nukem 3D
does: from `autojs/<name>/index.ts` or `index.js`, or with `--js <file>`.
It offers the part of the script interface that does not depend on Duke Nukem
3D: events with `on` and `off`, `log`, the built-in modules, `fetch`, and
debugging in VS Code, and on a server the chat commands, `sendMessage`,
`session()` and `run` of [server scripts](../modding/server-scripts.md#in-the-other-games).
Functions that read or change Duke Nukem 3D game state stop the script with
an error. See [Modding](../modding/overview.md).

The console command `changelevel <level>` (1 to 28, 1 to 4 in the shareware
episode) goes to that level; in a network game only the host may use it, and
every player goes there with it.

## Playing Duke Nukem 3D levels

The Shadow Warrior runtime can load levels from Duke Nukem 3D, World Tour, NAM,
NAPALM and WWII GI. You play as Lo Wang, with Shadow Warrior's weapons, inside
the other game's level.

```sh
nnbuild --game sw --grp ~/games/sw/SW.GRP \
    --game.levels duke --grp ~/games/duke3d/DUKE3D.GRP \
    -map E1L1.MAP --skip-menu
```

- `--game.levels duke` names the game the levels come from.
- The second `--grp` gives that game's data. NNBuild uses it only as a source
  of levels, art and sounds.
- `-map` names the level to start.

What happens to the level:

- Item, weapon and ammo pickups become their Shadow Warrior counterparts.
- The Duke Nukem 3D enemies stay in the level.

To add a Duke Nukem 3D mod, give its file with another `--grp` after the base
game. A file that NNBuild does not recognise as a known game is taken as add-on
data for the game named by `--game.levels`. Files of type `.grp`, `.zip`,
`.pk3`, `.pk4` and `.ssi` are accepted.

```sh
nnbuild --game sw --grp ~/games/sw/SW.GRP \
    --game.levels duke --grp ~/games/duke3d/DUKE3D.GRP --grp ~/games/duke3d/vacation.grp \
    -map VACA1.MAP --skip-menu
```

A single map file is played with `-map`, plus `-j <folder>` when it is not in
a folder that is already searched:

```sh
nnbuild --game sw --grp ~/games/sw/SW.GRP \
    --game.levels duke --grp ~/games/duke3d/DUKE3D.GRP \
    -j ~/maps -map MYLEVEL.MAP --skip-menu
```

Online, a match in Duke Nukem 3D's levels works like any other Shadow Warrior
match, and players can join it while it runs, from a desktop build or a web
browser. Every player needs the same data files as the host.

`--game.items` and `--game.weapons` are explained in
[Supported games](overview.md#playing-one-games-levels-in-another). Left out,
they mean Shadow Warrior.

## In a web browser

Shadow Warrior also runs in a web browser, with the shareware or your own
`SW.GRP`, and can join a match that a desktop build hosts, also while it runs.
See [Web build](../building/web.md).

## Known limits

- No dedicated server, no server console and no host commands such as kick or
  map rotation. The host of a match is always one of its players, also with
  `--headless`.
- Joining a running match works in master/slave mode (`/n0`) only. In a
  peer-to-peer match (`/n1`) everyone has to be there from the start.
- A player who comes back to a running match does not get their score back.
- Shareware data cannot load map files or extra data files, and allows
  network games of at most 4 players (the places of `/n0:<n>` count,
  including a `--headless` host's own). With more, the game ends at once and
  its log says why.
- The video mode is not set from the command line.
