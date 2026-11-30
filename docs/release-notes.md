NNBuild is one program for playing, hosting and building for Duke Nukem 3D and
other Build-engine games.

**Documentation:** https://nnb.nukemnet.com

NNBuild's releases are numbered from 1.0.0. The earlier 1.3.1 and 1.3.2 came
before 1.0.0, and every later release contains everything they had.

## New in this release

Ion Fury in multiplayer, a fix for Windows players who could not join a
game, and cleaner sound in the browser.

**New**

- **Ion Fury: multiplayer.** Ion Fury now has a MULTIPLAYER entry in its
  main menu, like Duke Nukem 3D, and plays network games with the same
  network code: the server list, joining and rejoining running matches,
  players in a web browser, server scripts and chat. Its scripts were
  written for one player; NNBuild keeps every machine in step with them.
  See [Ion Fury](https://nnb.nukemnet.com/games/ion-fury.html#multiplayer).

**Fixed**

- **Windows: joining a game by its address did not work** in 1.0.7 (for
  example `-net /n0 <address>`): the player waited as if it were the host.
- **Web: crackling or warped sound,** worst in browsers that slow the page
  down, such as Opera GX with its CPU limiter. The browser version now mixes
  sound in larger blocks, at the browser's own sample rate.
- **Web: Shadow Warrior, Blood and Redneck Rampage** send `!commands` to the
  server, as Duke Nukem 3D does.
- **Player skins:** the Trooper and Pig Cop skins no longer vanish during a
  quick kick, and the Pig Cop lies flat when crouching.
- **Late joiners after a level change** got projectiles with wrong settings
  (all games on the Duke Nukem 3D code).
- **Software renderer:** a crash when a menu drew pictures partly off the
  screen (seen in Ion Fury).

**Changed**

- **1.0.8 cannot play with 1.0.7.** Every player and the host need 1.0.8.
  A player of another version is told that the host runs another version.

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
