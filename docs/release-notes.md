NNBuild is one program for playing, hosting and building for Duke Nukem 3D and
other Build-engine games.

**Documentation:** https://nnb.nukemnet.com

NNBuild's releases are numbered from 1.0.0. The earlier 1.3.1 and 1.3.2 came
before 1.0.0, and every later release contains everything they had.

## New in this release

**Changed**

- **The host's game is the truth, in every game.** Until now every computer
  worked the match out for itself from what the players pressed, and a
  player's game that came out differently from the host's had "lost sync" for
  good: Duke Nukem 3D and Ion Fury left the match and joined again, the other
  games showed `OUT OF SYNC` and played on wrongly. Now the host sends that
  player the match as it really is, and the player's game takes it over while
  it plays: one long frame, no loading screen, and nobody else notices. This
  holds for Duke Nukem 3D, Ion Fury, NAM, World War II GI, Shadow Warrior,
  Blood, Redneck Rampage and Powerslave, on a server and in a match hosted
  from the menu. See
  [How multiplayer works](https://nnb.nukemnet.com/multiplayer/how-it-works.html#the-hosts-game-is-the-truth).
- **A computer that cannot keep up jumps to the present.** A player whose
  computer fell far behind the match (a slow machine, a browser tab in the
  background, a long hitch) is sent the match as it is now and goes on from
  there, where it used to play every missed moment first.
- **The first repair is the big one.** The second time a player needs the
  match from the host it is sent only what changed since the first: a few
  kilobytes, where a whole match is 100 to 250 KB (an Ion Fury one 2.4 MB).

**Fixed**

- **Browser players: lists that grew lost their contents.** In the browser
  builds a list of the program's own that had to grow could come out empty
  and damage memory next to it: the page crashed a moment later, or went on
  with wrong data. Found with a browser player taking the host's state; a
  browser crash at joining in 1.0.35 was the same fault.
- **Powerslave: four ways two computers came apart.** A bubble took the
  angle of each computer's own player. A player who joined a running match
  was given a save point at each computer's own player's place. With
  `--lockstep`, every player used a heart it did not have in the first three
  moments of a level; and when a silent player was dropped, the others were
  dropped right after, because the match had stood still for them too.
- **Powerslave: a player more than eight seconds behind stood still for
  good.** It now goes on from the match as it is.
- **Redneck Rampage: a player who left could make the others lose sync** with
  `--lockstep`: the game logic read a flag that each computer cleared when
  the news reached it, not at the same moment of the match. And whether the
  chicken plant of a level runs was not in what a joining player is sent.
- **Shadow Warrior: a slow computer was dropped instead of helped.** A game
  too slow for the match stopped sending and reading until the host took it
  out after five seconds. It now keeps talking and is brought to the present.

**Equal delay for everyone** is still there as the host's choice, and off
unless asked for: `--lockstep` (short `-lck`) makes every moment wait for
every player, so all players feel the slowest connection's delay. Without it
each player feels only their own.
See [Async and lockstep](https://nnb.nukemnet.com/multiplayer/hosting.html#async-and-lockstep).

1.0.39 does not play with earlier versions: an older program is refused when
it connects.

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
