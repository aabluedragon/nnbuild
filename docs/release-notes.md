NNBuild is one program for playing, hosting and building for Duke Nukem 3D and
other Build-engine games.

**Documentation:** https://nnb.nukemnet.com

NNBuild's releases are numbered from 1.0.0. The earlier 1.3.1 and 1.3.2 came
before 1.0.0, and every later release contains everything they had.

## New in this release

Multiplayer fixes and performance work across the supported Build games.
The network protocol is now 22; online matches require 1.0.62 on both the
server and clients.

- **Movement and aiming:** make prediction follow the actual input clock,
  smooth late state corrections, and avoid returning the view to an earlier
  angle after menus, stalls, or delayed packets. Ion Fury and Aftershock use
  the same shared prediction fixes as the other games.
- **Weapons and projectiles:** smooth Blood rockets and napalm, make Shadow
  Warrior weapon animations finish once, keep hitscan marks and wall effects
  from duplicating, and restore the correct damage tint to the player who was
  hit.
- **Menus and messages:** block pausing online, clear Shadow Warrior message
  history, keep pickup notifications and tints visible, and align map-change
  status and message layout across the games.
- **Items and maps:** show respawn markers while pickups are unavailable, add
  Danzig, IOD2 and DWANGO 5 rotations for Redneck Rampage and PowerSlave, and
  show the destination map and transfer progress while a map is changing.
- **Browser and server compatibility:** PowerSlave WASM32 clients can join
  64-bit hosts without restarting as WASM64. Existing WebAssembly clients
  retain their game-specific video mode controls.
- **Blood, Duke and Redneck fixes:** correct host damage feedback, avoid
  duplicate Duke wall effects, make user-map joins work in Redneck, and fix
  its typing caret and death message.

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
