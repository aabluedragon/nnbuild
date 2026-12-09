NNBuild is one program for playing, hosting and building for Duke Nukem 3D and
other Build-engine games.

**Documentation:** https://nnb.nukemnet.com

NNBuild's releases are numbered from 1.0.0. The earlier 1.3.1 and 1.3.2 came
before 1.0.0, and every later release contains everything they had.

## New in this release

**Fixed**

- **The Ion Fury server no longer removes players every few minutes.** A
  server with nobody of its own playing counted a stall of the match against
  the players it waited for, and removed them after 30 seconds ("you were
  removed"), even when the match had only slowed down and nobody else was held
  up, and while someone was joining. Now the server waits only when somebody
  else is really held up, closes the countdown as soon as the match runs again
  at a third of its speed or more, and a player who is removed is told why
  (the match waited 30 seconds for their game, nothing was heard from it for
  5 seconds, or the operator removed them). Duke Nukem 3D servers get the same.
- **A new name in Blood counts at once.** A player who changed their name in
  Player Setup during a match kept the old one for everyone else until their
  next spawn. Blood also has the console command `name <new name>` now.

**New**

- **Ion Fury without Aftershock.** Ion Fury comes as two different `fury.grp`
  files: the game alone, and the game with its expansion Aftershock. NNBuild
  played only Aftershock's; the other stopped with script errors. Now both
  play, each with its own definitions, and they are kept apart online: the
  server list shows each player only the matches of their own edition, and
  joining a server of the other edition says which edition it plays. In the
  browser the two have a page each, and a page given the other edition's
  `fury.grp` says where it plays.
- **No game uses Ctrl by default any more**, in every game: **C** crouches and
  the left mouse button fires. In a browser, crouching with Ctrl while walking
  with W closed the tab (Ctrl+W). Where C did something else, that moved to Z
  (Shadow Warrior's caltrops, Blood's crystal ball, Redneck Rampage's cow
  pie, Exhumed's map zoom; Duke Nukem 3D and Ion Fury drop the crouch
  toggle on C). The touch controls' Fire and Crouch buttons follow. Keys a
  browser kept from an earlier visit move the same way, once, unless the
  player had changed them; the classic key layouts stay as they were.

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
