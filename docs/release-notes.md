NNBuild is one program for playing, hosting and building for Duke Nukem 3D and
other Build-engine games.

**Documentation:** https://nnb.nukemnet.com

NNBuild's releases are numbered from 1.0.0. The earlier 1.3.1 and 1.3.2 came
before 1.0.0, and every later release contains everything they had.

## New in this release

Ion Fury in a web browser joins online matches again, its title menu is
smooth, and the touch stick moves you as far as you push it.

**Fixed**

- **The touch stick:**
  - It sat close to the left edge, so a thumb ran out of room before
    pushing it all the way left. It now comes to where the thumb lands, a
    little away from the edges of the screen.
  - Pushing it all the way did not always give full speed, and a small push
    could be a jump: the page bent the push into a curve, and the game added
    a second dead zone and its own uneven scaling. Now speed grows in step
    with the push, is full at nine tenths of the way to the rim, and a push
    towards one side is full on that side, also a little off the line.
  - Sometimes the stick missed the thumb's moves or its release and stayed
    pushed while the game was busy.
- **Game controllers (Duke Nukem 3D, Ion Fury, NAM and WWII GI):**
  sidestepping with a stick was all or nothing, and moving reached
  full speed a third of the way. Both now follow the stick, from slow to the
  speed of the keys. For every game, a stick is now straight from its dead
  zone to full instead of jumping to full near the edge; turning and looking
  keep their finer middle for aiming.

- **Ion Fury in a browser left a match right after joining (1.0.20):** the
  faster online play of 1.0.20 noted every change the game's own moves made,
  one by one, and in a browser that list could grow until the page ran out of
  memory. It now keeps a copy only of what those moves change, and a joined
  match runs at the screen's full rate.
- **Ion Fury's title menu was slow in a browser:** the fog drifting over the
  Aftershock title picture is dozens of large see-through layers each frame,
  and the browser draws them without a graphics card; the pointer barely
  moved. The fog now gets a share of each frame: a fast computer draws all of
  it, a slower one a little less.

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
