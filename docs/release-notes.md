NNBuild is one program for playing, hosting and building for Duke Nukem 3D and
other Build-engine games.

**Documentation:** https://nnb.nukemnet.com

NNBuild's releases are numbered from 1.0.0. The earlier 1.3.1 and 1.3.2 came
before 1.0.0, and every later release contains everything they had.

## New in this release

Multiplayer fixes in every game. The network version is now 20: it plays
online with 1.0.60 only (joining a match that runs changed).

- **Joining and leaving no longer stop the match.** When someone joins a
  match that is running, everyone else plays on without a halt: the newcomer
  is taken in between two ticks while the match goes on, in all six games
  (with the default async netplay; `--lockstep` keeps the old pause). A player
  who leaves no longer causes a short stutter either.
- **Your projectiles fly smoothly from the moment you fire,** in every game:
  Ion Fury's grenades, Shadow Warrior's throwing stars, Blood's rockets and
  napalm, PowerSlave's flames, grenades and cobra staff, Redneck Rampage's
  dynamite and crossbow, Duke's rockets. A shot that ended and a new one made
  in its place are no longer blended into each other, and the hand-over from
  your early copy to the match's own no longer jumps.
- **Movement and aim:** Shadow Warrior's turret (E1L2) aims smoothly (the
  view no longer stands still and then leaps every few seconds); Redneck
  Rampage walks the way you look at once (no more cart-like drift); Ion Fury
  runs at the speed the match will, and a late input no longer jerks the view;
  Blood's crouch no longer makes the view jump; PowerSlave crouches at once and
  its weapon sways smoothly online.
- **Water:** going under water and coming up are shown at once (with
  `--zeroping=environment`) in Duke, Ion Fury, Redneck Rampage, Blood,
  Shadow Warrior and PowerSlave.
- **Duke:** security cameras switch at once; the third-person view (F7) stays
  on in every game; the secret door in E1L2's store no longer grinds forever.
- **Shadow Warrior:** inventory left/right shows at once; one kill message per
  kill (grenades flooded the chat); no hang after the next-level switch with a
  late joiner.
- **Blood:** no more crashes after a rocket or shotgun kill; one scream per hit
  (also Lo Wang's hurt sounds); dynamite and spray cans animate in the air, and
  sprites have their sides again (an engine fix that also brings back
  PowerSlave's turning pickups). With OpenGL, weapons, ammo and items show as
  their 3D voxel models again, instead of walls and doors (dynamite showed as
  a door, in single player too). A host's `map <file>` sends the map to
  every player and to later joiners, and loads it even with nobody in.
- **Skins:** a player with a monster skin shows its firing frames and lies
  down as a corpse when dead (Pig Cop, Octabrain and the others).
- **Names, colours and skins** change at once for everyone, in every game.
- **Scoreboards** list players who left under a line, titled DISCONNECTED
  PLAYERS. "You killed X" and "X killed you" show only for real kills.
- **HUD:** no overlapping text (Duke shareware's status bar, Redneck Rampage's
  messages after someone leaves).
- **Ion Fury:** the DWANGO map's skyline looks like Ion Fury's own.
- **Servers:** PowerSlave has `--respawn` (items come back); the shareware
  Duke 3D game plays user maps with their own music.
- Testing aids: `NNB_TESTAT` (Duke, Ion Fury, Redneck Rampage, Blood),
  `NNB_TESTCROUCH` (Redneck Rampage too), `NNB_LINKLOG` (Blood),
  `NNB_TESTFACE=3` (Shadow Warrior), `UDP_STALL` in `tests/sw/udp_delay.py`.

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
