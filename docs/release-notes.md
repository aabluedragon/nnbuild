NNBuild is one program for playing, hosting and building for Duke Nukem 3D and
other Build-engine games.

**Documentation:** https://nnb.nukemnet.com

NNBuild's releases are numbered from 1.0.0. The earlier 1.3.1 and 1.3.2 came
before 1.0.0, and every later release contains everything they had.

## New in this release

32-bit and 64-bit builds play together, Shadow Warrior in Duke Nukem 3D's
levels online and in the browser, and fixes.

**New**

- **32-bit and 64-bit builds play together in every game**, also when a
  player joins a match that is already running. Before, a player could join a
  running match only with a build of the same kind as the host's. In a web
  browser, this means Safari (which runs only the 32-bit build) can join
  running matches too. See
  [32-bit and 64-bit builds](https://nnb.nukemnet.com/multiplayer/playing-online.html#32-bit-and-64-bit-builds).
- **Shadow Warrior in Duke Nukem 3D's levels, online.** Lo Wang in Duke's
  levels (`--game sw --game.levels duke --grp DUKE3D.GRP`): players can join
  such a match while it runs, from a desktop build or a web browser, with the
  shareware data of both games too. See
  [Shadow Warrior](https://nnb.nukemnet.com/games/shadow-warrior.html#playing-duke-nukem-3d-levels).

**Fixed**

- **Score screens listed the server** (and spectators) as a player in Shadow
  Warrior, Blood and Redneck Rampage. Now only players are listed, from the
  first row.
- **Shadow Warrior in Duke's levels:** the host could crash when a player
  joined, shareware Shadow Warrior loaded Duke's levels empty and froze, and a
  joiner could be dropped while the host read Duke's art from a slow disk.

**Changed**

- **1.0.16 does not play with 1.0.15 or earlier.** A player of another version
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
