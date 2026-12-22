NNBuild is one program for playing, hosting and building for Duke Nukem 3D and
other Build-engine games.

**Documentation:** https://nnb.nukemnet.com

NNBuild's releases are numbered from 1.0.0. The earlier 1.3.1 and 1.3.2 came
before 1.0.0, and every later release contains everything they had.

## New in this release

Multiplayer fixes after 1.0.60. The network version is now 21: it plays
online with 1.0.61 only.

- **Projectiles fly smoothly in every game:** a rocket, grenade or star no
  longer leaps from one early picture to the next (Ion Fury's grenades did
  every third tick), Duke's rocket no longer flies into its own smoke, a
  star thrown just after another no longer jumps, and pieces and trails a
  shot sets off (Blood's vase fragments) show at once with zero ping.
- **The view no longer jumps now and then:** corrections are eased in every
  game, the clock glides instead of jumping, and Ion Fury predicts its
  drag and the Electrifryer's swing (running while swinging put the view
  back).
- **4:3 pillarbox** (`r_pillarbox`) in every game's video options.
- **Blood:** weapons, ammo and items show as their 3D models again with
  OpenGL, instead of walls and doors (dynamite showed as a door, also in
  single player); messages go below the players' bar; a host's
  `map <file>` sends the map to every player and to later joiners, and
  works with nobody in.
- **Ion Fury:** pickup and key messages stay on screen in multiplayer and
  show once, under Ion Fury's own list (they covered "X joined"); the
  classic frag bar has a row for every player, late joiners included (Duke
  too).
- **Duke:** the three-switch door in E1L2's store sounds once against a
  server without a screen (Vienna's played its sounds again).
- **PowerSlave:** being hit tints the screen as in single player, not deep
  red.
- **A grinding door or lift** no longer plays for ever, or stays silent,
  after a player's game catches up with a jump: now in Blood, Shadow
  Warrior and PowerSlave too.
- **Servers:** `!map` with a level number works; Redneck Rampage's `map`
  on a server alone no longer ends its match.
- Testing aids: `NNB_FRAMELOG`, `NNB_PREDLOG`, `NNB_TESTQUOTE`,
  `NNB_SKINLOG`, `NNB_LOOPLOG`.

See [Playing online](https://nnb.nukemnet.com/multiplayer/playing-online.html).

## Downloads

| System | File | Needs |
| --- | --- | --- |
| Windows, 64-bit | `nnbuild-windows-x64.zip` | Windows 10 or later |
| Windows, 32-bit | `nnbuild-windows-x86.zip` | Windows XP or later |
| Linux, x64 | `nnbuild-linux-x64.tar.gz` | glibc 2.35 or later, SDL2 |
| Linux, ARM64 | `nnbuild-linux-arm64.tar.gz` | glibc 2.35 or later, SDL2 |
| Linux, ARMv7 (32-bit ARM) | `nnbuild-linux-armv7l.tar.gz` | glibc 2.35 or later, SDL2 |
| macOS, Apple silicon | `nnbuild-macos-arm64.zip` | macOS 15 or later |
| macOS, Intel | `nnbuild-macos-x64.zip` | macOS 15 or later |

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
