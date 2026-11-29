NNBuild is one program for playing, hosting and building for Duke Nukem 3D and
other Build-engine games.

**Documentation:** https://nnb.nukemnet.com

NNBuild's releases are numbered from 1.0.0. The earlier 1.3.1 and 1.3.2 came
before 1.0.0, and every later release contains everything they had.

## New in this release

Joining running matches of Shadow Warrior and Redneck Rampage, the Redneck
Rampage demo, and Shadow Warrior in the browser.

**New**

- **Shadow Warrior: join a match that is already running.** A host started
  with `--startnow` (alone, at once) or `--latejoin` takes players while the
  match runs; they can leave and come back. `--headless` runs a host without a
  window. Players need this release too; their command line stays as it was.
  See [Shadow Warrior](https://nnb.nukemnet.com/games/shadow-warrior.html).
- **Redneck Rampage: the 1997 demo plays,** and a server started with
  `--latejoin` takes players while the match runs. See
  [Redneck Rampage](https://nnb.nukemnet.com/games/redneck-rampage.html).
- **Shadow Warrior in the browser.** The web build now has a Shadow Warrior
  program next to Duke Nukem 3D's, up to 240 frames a second, joining a desktop
  host's match, also one that is already running.
- Shadow Warrior and Redneck Rampage report their match details to the lobby
  (game data, kind of match, monsters, level), like Duke Nukem 3D.
- A loss of sync in Shadow Warrior and Redneck Rampage is written to the log.

**Fixed**

- **A player connecting again** could hold two places at the host, keeping
  others out for about 20 seconds, or take packets of its earlier connection
  as new and lose sync at once. Affects every game on NNBuild's network layer.
- **Shadow Warrior shareware** ended a network game of more than 4 players
  without a word when it had no window; the log now says why (the shareware
  episode's limit).
- **Redneck Rampage:** `--monsters <n>` gave no enemies at all.

**Known issue** (fixed for the next release)

- A player who joins or rejoins a running Duke Nukem 3D match while other
  players are in it can, now and then, fall out of step with the host when
  another player's weapon runs dry (often just after a pick-up). The game
  reconnects them by itself. The joiner did not know the others' weapon
  order; the host now sends it, with their names, colours, teams and skins.
  A player who takes the slot of an earlier one also no longer inherits that
  player's list of weapons taken (in a match where weapons stay), which could
  keep them from picking weapons up.
- Also fixed for the next release: on a line that loses or reorders packets,
  joining a running match whose state is sent in over 512 pieces (a level
  with many things lying about) could stop dead, and the player gave up with
  "Timed out joining the game in progress (no data from host)". Affects every
  game on NNBuild's network layer. And many `spawn` commands at once could
  put a Duke Nukem 3D match out of step.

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
