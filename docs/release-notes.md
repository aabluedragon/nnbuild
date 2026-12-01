NNBuild is one program for playing, hosting and building for Duke Nukem 3D and
other Build-engine games.

**Documentation:** https://nnb.nukemnet.com

NNBuild's releases are numbered from 1.0.0. The earlier 1.3.1 and 1.3.2 came
before 1.0.0, and every later release contains everything they had.

## New in this release

Fixes for Duke Nukem 3D, Shadow Warrior and Blood network games, and one
format for the state of a match and its messages in every game. (1.0.11 was
never published as a release; everything in it is here.)

**Fixed**

- **Duke Nukem 3D: no music on E1L1** for a player who joined a running match
  straight from the start (from a server list or the web page's Multiplayer
  button). The level's music now plays.
- **Duke Nukem 3D: the troopers' jetpack sound stuttered** in network games.
  It was started again before it had finished, because the length of the
  game's sounds was misread.
- **Shadow Warrior: a dedicated server showed a player of its own** in the
  match (in the frag bar, standing in the level). A server with no window now
  only watches: it is not listed, can not be seen, hit or hurt, and is not
  aimed at.
- **Shadow Warrior and Blood: the leftmost name at the top was empty, or said
  "spectator",** in a match on a dedicated server. The first player is now the
  leftmost; a server that only watches (Blood's spectator, a server with no
  window) takes no place in that bar.

**Changed**

- **One format for the state of a match and its messages in every game.** The
  state a player gets when it joins a running match is one container in all
  five games (checked, packed, with a clear message when it can not be used),
  and every network message is written and read the same way. The state that
  goes to a joining player is smaller than before (often under half).
- **1.0.12 cannot play with 1.0.10 or earlier.** Every player and the host
  need 1.0.12.
  Shadow Warrior saved games from older versions do not load.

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
