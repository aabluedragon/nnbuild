NNBuild is one program for playing, hosting and building for Duke Nukem 3D and
other Build-engine games.

**Documentation:** https://nnb.nukemnet.com

NNBuild's releases are numbered from 1.0.0. The earlier 1.3.1 and 1.3.2 came
before 1.0.0, and every later release contains everything they had.

## New in this release

Blood and Redneck Rampage in the browser, server scripts and the player list
in every game, and fixes to joining running matches.

**New**

- **Blood and Redneck Rampage in the browser.** The web build now has Blood
  (shareware 1.11 or your own files) and Redneck Rampage programs next to Duke
  Nukem 3D's and Shadow Warrior's. A player in the browser joins a desktop
  host's match, also one that is already running, over WebTransport or WebRTC
  on the host's usual port. See
  [Players in a web browser](https://nnb.nukemnet.com/multiplayer/web-players.html).
- **Server scripts in every game.** `--js server.ts` on a Shadow Warrior,
  Blood, Redneck Rampage or Exhumed host works as on Duke Nukem 3D: chat
  `!commands` with private answers, `sendMessage`, `session()`, `run()`, and
  the new `playerJoined` and `playerLeft` events. `changelevel` now changes
  the level for every player in a network game of Shadow Warrior, Redneck
  Rampage and Exhumed. See
  [Server scripts](https://nnb.nukemnet.com/modding/server-scripts.html).
- **The player list in every game.** Hold **Backslash** in a network game of
  Shadow Warrior, Blood, Redneck Rampage or Exhumed to see the players, their
  score and their ping, as in Duke Nukem 3D. See
  [Playing online](https://nnb.nukemnet.com/multiplayer/playing-online.html#the-player-list).
- **Blood:** `--servername` sets the name the lobby shows, and the lobby now
  shows Blood's match details (game data, kind of match, monsters, level).

**Fixed**

- **Duke Nukem 3D:** a player who joined or rejoined a running match while
  others were in it could, now and then, fall out of step with the host when
  another player's weapon ran dry (often just after a pick-up). The joiner did
  not know the others' weapon order; the host now sends it, with their names,
  colours, teams and skins. A player who takes the slot of an earlier one no
  longer inherits that player's list of weapons taken. Many `spawn` commands
  at once no longer put a match out of step.
- **Joining a running match could stop dead** on a line that loses or
  reorders packets when the match's state was sent in over 512 pieces, and the
  player gave up with "Timed out joining the game in progress". Affects every
  game on NNBuild's network layer.
- **Exhumed:** a second player joining a running match was dropped as timed
  out; a player who quit could stall the match; chat could not be opened.
- **Blood** aimed very slightly differently in the browser than on the
  desktop. Its aim now uses whole numbers, the same everywhere (a desktop
  player of 1.0.5 and one of this release are not in step in Blood).
- **Redneck Rampage:** its sync check read past the end of the map and could
  report a late joiner out of sync at the next level; its match types are
  called RedneckMatch.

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
