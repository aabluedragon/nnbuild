NNBuild is one program for playing, hosting and building for Duke Nukem 3D and
other Build-engine games.

**Documentation:** https://nnb.nukemnet.com

NNBuild's releases are numbered from 1.0.0. The earlier 1.3.1 and 1.3.2 came
before 1.0.0, and every later release contains everything they had.

## New in this release

Ion Fury player skins and spawn points, smoother network games in every
game, and one shared network code under all of them.

**New**

- **Ion Fury: player skins.** In multiplayer you can play as a Cultist, a
  Shotgunner, a Greater Cultist or a Deacon (Player Setup, Skin), or as
  Lo Wang if the Shadow Warrior data is installed.
- **Spawn points on single-player levels.** Outside co-op, players no longer
  all start on the same spot on a level made for one player (every Ion Fury
  level, some Duke levels): the places where the level's enemies stand become
  starts too, and a player who respawns is not put on top of another. In
  co-op everyone still starts together.

**Fixed**

- **Fewer stutters in network games** in Shadow Warrior, Blood and Redneck
  Rampage, from the same fixes Duke got: other players no longer jump back a
  step when the connection is uneven.
- **Shadow Warrior: players now check that they are in sync with the host**
  in matches of three or more; before, only the host checked.
- **Your player skin is remembered** between starts (it was reset every time).
- **A server that runs for days** no longer stops at its 128th level start
  (Duke Nukem 3D and Ion Fury).
- **Players who load slowly** (Ion Fury's first start on Windows) get 45
  seconds to load a level instead of 10 before the host drops them, and a
  host that stalls no longer counts that time against its players.
- **A dedicated Duke server** uses far less processor time.
- **Ion Fury:** menu sliders, small text, titles and lists are placed
  correctly, and its scoreboard and frag counter fit its font.

**Changed**

- **One network code for every game.** The desync check, the prediction of
  your own player, the timing of the lockstep loop, taking a player into a
  running match and the waits around it are now one implementation shared by
  Duke Nukem 3D, Ion Fury, Shadow Warrior, Blood, Redneck Rampage and
  Exhumed.
- **1.0.9 cannot play with 1.0.8.** Every player and the host need 1.0.9.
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
