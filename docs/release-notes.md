NNBuild is one program for playing, hosting and building for Duke Nukem 3D and
other Build-engine games.

**Documentation:** https://nnb.nukemnet.com

NNBuild's releases are numbered from 1.0.0. The earlier 1.3.1 and 1.3.2 came
before 1.0.0, and every later release contains everything they had.

## New in this release

Joining a running Blood match, a fuller list of matches that web pages can
read too, and the browser version drawing up to 240 frames a second.

**New**

- **Blood: join a match that is already running.** A Blood host started with
  `--startnow` (alone, at once) or `--latejoin` takes players while the match
  runs; they can leave and come back. Every machine stays in step. A host
  without a window (`--headless`) uses almost no processor time, moves past
  the end-of-level screen by itself and starts a new match after the last
  level. Blood also finds the art of its shareware version now (`SHARE000.ART`),
  which it could not before. See
  [Blood](https://nnb.nukemnet.com/games/blood.html).
- **The list of matches says more.** Next to its name, map and players, a
  match now says which game data it uses, which program hosts it and its
  version, whether the map is one of the game's levels or a map file and the
  level's title, the mods, the kind of match, the monsters and how hard they
  are, and whether players in a web browser can join. JOIN GAME shows this for
  the match under the cursor, and `serverlist` prints it. Duke Nukem 3D and
  Exhumed report it now; matches hosted by older releases are listed as
  before.
- **Web pages can read the list.** The lobby also answers over the web: the
  public one at `https://nnb.ms.nukemnet.com/list.json`. The browser version
  of NNBuild uses it: its MULTIPLAYER menu has JOIN GAME, with the same list
  as the desktop program. See
  [Lobby server](https://nnb.nukemnet.com/multiplayer/lobby-server.html).
- **The browser version draws up to 240 frames a second,** as many as the
  screen shows, instead of 60. A new FRAME RATE entry in VIDEO SETUP sets
  another limit (SCREEN, 30 to 360, or NONE).

**Fixed**

- **Browser version: changing the resolution or FULLSCREEN in VIDEO SETUP,
  then starting a game, crashed** ("memory access out of bounds"). FULLSCREEN
  now fills the screen through the page, and other resolutions work.
- Console: `r_maxfps -1` (one frame per refresh of the screen) is accepted
  again; Duke's own version of the command refused it.

**Known issue**

- A player who rejoins a running Duke Nukem 3D match into the slot of an
  earlier player can, now and then, fall out of step with the host after
  picking up a weapon. The game reconnects them by itself. Seen once in seven
  runs of the same test; being looked into.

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
