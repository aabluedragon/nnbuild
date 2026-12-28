# Ion Fury

Ion Fury runs on the same runtime as Duke Nukem 3D. NNBuild switches that
runtime into Ion Fury mode when you choose this game.

| | |
| --- | --- |
| `--game` name | `ionfury` (also `ion-fury`, `fury`, `aftershock`) |
| Main data file | `fury.grp` |
| Folder NNBuild looks in first | `ionfury` |
| Settings and log | `nnbuild.cfg`, `nnbuild.log` (shared with Duke Nukem 3D) |

## Data files

You need `fury.grp` from your own copy of Ion Fury. Leave it in the game's own
folder, next to the files it was installed with.

Ion Fury comes as two different `fury.grp` files, and NNBuild plays both
(1.0.33 and later; 1.0.32 and earlier did not start the first):

| Edition | `fury.grp` | Definitions file |
| --- | --- | --- |
| **Ion Fury** (the game without its expansion) | 92,644,105 bytes, checksum `F3A52423` | `fury.def` |
| **Ion Fury: Aftershock** (the game with its expansion; Steam and GOG put this file in the game's folder for those who have the expansion) | 160,826,590 bytes, checksum `E175FB41` | `ashock.def` |

Both are recognised by the size and checksum of their `fury.grp`. Other
releases are recognised when a `.grpinfo` file that describes them is in a
search folder. Ion Fury installs normally include one, named `fury.grpinfo`.
For that reason, point NNBuild at the game's own folder rather than at a copy
of `fury.grp` alone.

The two editions are different games for playing together: a player can only
join a match of the same edition. The server list keeps them apart
(`ionfury` for Aftershock, `ionfury-base` for Ion Fury alone), and joining a
server of the other edition by its address ends with a message that says
which edition the server plays.

How the data is found:

1. At start, NNBuild looks for `fury.grp` (or `FURY.GRP`) in the folder you
   started it from and in its `ionfury` subfolder.
2. A file named `fury.grp` that you pass on the command line selects Ion Fury.
3. Once Ion Fury is chosen, the game also searches the usual Steam and GOG.com
   install locations of Ion Fury.

## Starting the game

```sh
# Data in the ionfury subfolder
nnbuild --game ionfury

# The game's own folder
nnbuild --game ionfury --game-dir "/home/you/games/Ion Fury"

# Naming the data file selects Ion Fury by itself
nnbuild --grp "/home/you/games/Ion Fury/fury.grp"

# No startup window and no intro
nnbuild --game ionfury --game-dir "/home/you/games/Ion Fury" --skip-menu --skip-cinema
```

Ion Fury uses its own main script (`scripts/main.con`) and definitions file
(`fury.def`, or `ashock.def` for Aftershock). NNBuild selects both for you.

## What you can do in this game

Because Ion Fury uses the Duke Nukem 3D runtime, the launch options of that
runtime apply. See [Launch options](../reference/command-line.md).

- **Multiplayer**, as in Duke Nukem 3D: **MULTIPLAYER** in the title menu
  (player setup, the server list, join by address, host a game), or the launch
  options `-net`, `--latejoin`, `--startnow`, `--dedicated` and `--advertise`,
  with the host console commands. Players can join a match that is already
  running and rejoin with their score. See [Hosting a match](../multiplayer/hosting.md).
- **Mods in JavaScript or TypeScript.** See [Modding](../modding/overview.md).

## Multiplayer

Ion Fury plays online on the same network code as Duke Nukem 3D. Every player
needs the same `fury.grp`: Ion Fury and Ion Fury: Aftershock do not play
together. For example, a dedicated server that players can
join at any time, and a player joining it:

```sh
nnbuild --game ionfury --game-dir "/home/you/games/Ion Fury" \
    -dedicated -startnow -v1 -l1 -net /n0:4
nnbuild --game ionfury --game-dir "/home/you/games/Ion Fury" -net /n0 192.0.2.10
```

Ion Fury's scripts were written for one player. In a network game NNBuild
keeps them the same on every computer: what a script asks about "its" player,
the clock, the screen, the menu or a sound that is playing gets the same answer
on every computer, and the game does not autosave. Chat (**T**) and the player list (hold
**Backslash**) work as in Duke Nukem 3D; Ion Fury's own setup leaves them out.
In the in-game menu,
**QUIT** leaves the match and the program, as Duke Nukem 3D's **QUIT GAME**
does.

In **Player Setup → Skin**, choose Shelly or one of seven
[built-in enemies](../multiplayer/playing-online.md#skins). In the
console, use `listskins` for choices and `skin` to select one.
Both Ion Fury and Aftershock support Cultist (1), Shotgunner (2),
Greater Cultist (3), Deacon (4), Wenteko (5), Mutant (6) and
GDF Mutant (7). Lo Wang (8) needs Shadow Warrior data.

**Starts:** Ion Fury's levels have one start each. In a match that is not
cooperative, the places where the level's enemies stand become starts as
well, so the players start apart, and a player who respawns is not put on
top of another. In a cooperative match everyone starts together.

**Pickups in deathmatch:** Ion Fury's scripts take a pickup away for good once
it is picked up. In a match that is not cooperative, NNBuild puts each pickup
of the level back about 26 seconds after it is taken, when the host turns on
respawning: `--respawn 2` (or **Respawn Items** in the menu) for weapons, ammo,
health and armour, `--respawn 3` (**Respawn Inventory**) for the inventory
items, and `--respawn 23` for both.

## Playing a Duke Nukem 3D level with Ion Fury

You can give a Duke Nukem 3D data file as a second data source. NNBuild sees
that it belongs to another game and uses it only for its levels and art. This
example is the one printed by the program's own help:

```sh
nnbuild --game ionfury --game-dir "/home/you/games/Ion Fury" \
    --grp ~/games/duke3d/DUKE3D.GRP -map E3L6
```

It starts level E3L6 of Duke Nukem 3D with Ion Fury as the game.

## Known limits

- **No Map Editor entry in the title menu.**
- **GPU rendering** is available on desktop and in both WebAssembly builds.
  In the browser, **Options → Video Setup → Renderer** shows **GPU (Polymost)**.
  Ion Fury's menus display best with GPU rendering.
- **The map editor has no Ion Fury target.** It can target Duke Nukem 3D,
  NAM, NAPALM and WWII GI.
- **Two releases are built in:** the `fury.grp` files of Ion Fury and of Ion
  Fury: Aftershock described above. Other releases depend on a `.grpinfo` file.
