NNBuild is one program for playing, hosting and building for Duke Nukem 3D and
other Build-engine games.

**Documentation:** https://nnb.nukemnet.com

NNBuild's releases are numbered from 1.0.0. The earlier 1.3.1 and 1.3.2 came
before 1.0.0, and every later release contains everything they had.

## New in this release

Shadow Warrior's levels in Duke Nukem 3D online, and fixes.

**New**

- **Shadow Warrior's levels in Duke Nukem 3D, online and with shareware
  data.** A server started with `--game.levels sw --grp SW.GRP` plays Shadow
  Warrior's levels with Duke's player and weapons, players can join it while
  it runs, and it can rotate through the levels or change to one. Shareware
  Duke plays the shareware episode of Shadow Warrior this way. Such matches
  are listed in the lobby apart from plain Duke Nukem 3D matches. See
  [Duke Nukem 3D](https://nnb.nukemnet.com/games/duke-nukem-3d.html#playing-other-games-levels).
- **Shadow Warrior: going under water and coming up are predicted**, so they
  happen at once on the player's screen instead of after the ping.

**Fixed**

- **Ion Fury in a network game:** the Loverboy's burst (hold and release the
  right mouse button) did not fire, and the baton's strikes were drawn wrongly
  and shook while the right button was held.
- **A match without `--latejoin` left a player who connected after it started
  waiting for good** (a player who timed out and started the game again).
  The player is now told the match takes no one in while it runs.
- **After a long wait for a player who timed out, Ion Fury kept the match
  waiting several seconds more.** A player's input now runs at most one second
  ahead of the game.
- **The web build crashed when the level began with `-nosound`.**
- **F12 crashed the program when there was no screen yet** (the message shown
  when the game stops during start-up).
- **The web build drew a wrong column of pixels at the right edge.**
- **A script whose interface had a comment with an apostrophe in it failed to
  load.**

**Changed**

- **1.0.15 does not play with 1.0.14 or earlier.** A player of another version
  is told so when joining.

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
- Joining a match that is already running needs the same kind of build as the
  host: a 64-bit player cannot join a 32-bit host mid-game, or the other way
  round. Use the 64-bit build unless your computer cannot run it.
- The builds are not code-signed. Windows and macOS will ask for confirmation
  the first time you run them; the [Downloads](https://nnb.nukemnet.com/downloads.html)
  page explains how to proceed.
- The games other than Duke Nukem 3D are newer additions and have had less
  testing. Each game's page lists what works.
