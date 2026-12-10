NNBuild is one program for playing, hosting and building for Duke Nukem 3D and
other Build-engine games.

**Documentation:** https://nnb.nukemnet.com

NNBuild's releases are numbered from 1.0.0. The earlier 1.3.1 and 1.3.2 came
before 1.0.0, and every later release contains everything they had.

## New in this release

**New**

- **On a touch screen, your finger is the mouse in the menus**, in every
  game (Duke Nukem 3D, NAM, WWII GI, Ion Fury, Ion Fury: Aftershock, Shadow
  Warrior, Blood and Redneck Rampage), in the browser and in the programs:
  - the game's pointer shows where your finger is and follows it as it
    moves;
  - the item under your finger is chosen, and tapping it picks it, as
    Enter does; a tap on an empty part of the screen does nothing;
  - put your finger on a slider (volume, mouse speed and the others) and
    slide it to change the value.
  - in the browser, while a menu is up, the stick and the buttons you
    fight with step aside, so they cover none of the menu; the rows at the
    top (Esc, ⌨, Enter, the numbers) stay.

  In the game itself the touch controls work as before: a finger turns you
  and a tap fires.

**Fixed**

- **Ion Fury: letters no longer run into each other.** Ion Fury's letters
  are drawn edge to edge with no space between them, and NNBuild's own
  writing lost half a pixel here and there, so letters touched or overlapped.
  NNBuild's text in Ion Fury now has even gaps between letters, in Ion Fury's
  orange and yellow:
  - the screen you see while joining a match in progress (downloading the
    level, the progress bar, waiting for the server);
  - the level's name, the menus and NNBuild's other writing in Ion Fury.
- **Ion Fury: a server's level shows its name**, for example HOLLYWOOD, not
  the folder the level was downloaded to (/NETCACHE/...).

1.0.35 and 1.0.36 can play together: the network protocol is unchanged.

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
