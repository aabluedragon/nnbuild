NNBuild is one program for playing, hosting and building for Duke Nukem 3D and
other Build-engine games.

**Documentation:** https://nnb.nukemnet.com

NNBuild's releases are numbered from 1.0.0. The earlier 1.3.1 and 1.3.2 came
before 1.0.0, and every later release contains everything they had.

## New in this release

**Fixed**

- **Ion Fury: with no monsters, every hit on a player counted for half.**
  NNBuild turned monsters off the way Duke Nukem 3D does, by setting the skill
  to 0, and Ion Fury's scripts treat any skill up to their easiest as "halve
  the damage a player takes". With armour taking its share as well, a
  Loverboy round took only 1-2 health in deathmatch. Turning monsters off no
  longer changes how much damage players take: without monsters Ion Fury
  plays at its normal skill (Wanton Carnage), where hits count in full.
- **Ion Fury deathmatch: the Loverboy's hold-and-release burst never locked
  onto players.** Ion Fury's scripts lock only onto enemies, so holding the
  right button over another player did nothing. Players are now locked onto
  like enemies (up to three, near the crosshair, in sight and in range;
  released when they die or leave the aim), and letting go fires at each.
- **A player joining stopped the match for everyone for several seconds**
  (about 6.6 s on the Vienna Ion Fury server). The match now goes on while
  the newcomer downloads and loads the game: the newcomer gets the state of a
  recent tick and then plays forward through the ticks since, on its own,
  until it has caught up. Everyone else stops only at the very end, for about
  one round trip (about 0.1 s). Players need this release to join servers
  running it.

**Ion Fury maps**

- The four Ion Fury deathmatch maps on the build247 server (Hollywood
  Holocaust, Seppuku Station, IOD2 and Dwango 5) now look like Ion Fury:
  Ion Fury textures, lamps, signs, posters, plants and barrels; Ion Fury
  switches, doors and lifts that work, with Ion Fury sounds.

## Downloads

| System | File | Needs |
| --- | --- | --- |
| Windows, 64-bit | `nnbuild-windows-x64.zip` | Windows 10 or later |
| Windows, 32-bit | `nnbuild-windows-x86.zip` | Windows XP or later |
| Linux, x64 | `nnbuild-linux-x64.tar.gz` | glibc 2.35 or later, SDL2 |
| Linux, ARM64 | `nnbuild-linux-arm64.tar.gz` | glibc 2.35 or later, SDL2 |
| Linux, ARMv7 (32-bit ARM) | `nnbuild-linux-armv7l.tar.gz` | glibc 2.35 or later, SDL2 |
| macOS, Apple silicon | `nnbuild-macos-arm64.zip` | macOS 15 or later |
| macOS, Intel | `nnbuild-macos-x64.zip` | macOS 14 or later |

The downloads contain the program only. You also need the data files of each
game you want to play, from your own copy of that game. See
[Installing](https://nnb.nukemnet.com/getting-started/installing.html).

## What is in it

- **Online play:** join a match in progress, rejoin with your score, a server
  list, automatic map and mod downloads, lag voting and automatic recovery.
- **Server hosting:** dedicated server, kick and ban, map rotation, scripts.
- **Several games in one program:** Duke Nukem 3D, Ion Fury, NAM, WWII GI,
  Shadow Warrior, Blood, Redneck Rampage and Exhumed/PowerSlave.
- **Built-in map editor** with live shared editing and AI assistant support.
- **JavaScript and TypeScript mods** with a project generator and VS Code
  debugging.

The full list is on the [Features](https://nnb.nukemnet.com/features.html) page.

## Good to know

- **Disclaimer:** NNBuild is entirely vibe-coded: everything it adds on top of NetDuke32 was
  written by AI coding assistants. It is provided as is, with no warranty and no
  liability of any kind. You use it at your own risk, and you are responsible
  for how you use it.
- The program file is named `nnbuild` (`nnbuild.exe` on Windows).
- The 64-bit and 32-bit builds play together in every game, also when a
  player joins a match that is already running (since 1.0.16). Use the 64-bit
  build unless your computer cannot run it.
- The builds are not code-signed. Windows and macOS will ask for confirmation
  the first time you run them; the [Downloads](https://nnb.nukemnet.com/downloads.html)
  page explains how to proceed.
- The games other than Duke Nukem 3D are newer additions and have had less
  testing. Each game's page lists what works.
