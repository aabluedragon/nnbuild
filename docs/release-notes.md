NNBuild is one program for playing, hosting and building for Duke Nukem 3D and
other Build-engine games.

**Documentation:** https://nnb.nukemnet.com

NNBuild's releases are numbered from 1.0.0. The earlier 1.3.1 and 1.3.2 came
before 1.0.0, and every later release contains everything they had.

## New in this release

**Changed**

- **The host never waits for a slow player, in every game.** Async mode,
  which Duke Nukem 3D had as an option (`--async`), is now the default for
  Duke Nukem 3D, Ion Fury, NAM, World War II GI, Shadow Warrior, Blood,
  Redneck Rampage and Powerslave. A player whose input comes late keeps doing
  what it was doing for that moment, and the late input still counts: its
  turning and key presses happen in the next moment. The others play on at
  full pace. A host who wants the old way, where every moment waits for every
  player, starts with `--lockstep` (short `-lck`). See
  [Async and lockstep](https://nnb.nukemnet.com/multiplayer/hosting.html#async-and-lockstep).
- **Your own moves show at once.** In async mode your game shows your own
  turning, looking and walking the moment you press, and corrects itself if
  the host's step came out differently. Each player's game times its input to
  reach the host just before the host needs it, and no earlier, so nobody
  waits longer than their own connection makes them. Duke Nukem 3D's async
  mode did not do this before: your own moves came back from the host first.
  In Powerslave it is new altogether: its multiplayer had no prediction, and
  every moment waited for everyone's input.
- **Shadow Warrior** sends an input every moment with more than four players
  too (it sent one for every two).

1.0.38 does not play with earlier versions: an older program is refused when
it connects.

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
