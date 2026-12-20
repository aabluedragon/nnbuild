NNBuild is one program for playing, hosting and building for Duke Nukem 3D and
other Build-engine games.

**Documentation:** https://nnb.nukemnet.com

NNBuild's releases are numbered from 1.0.0. The earlier 1.3.1 and 1.3.2 came
before 1.0.0, and every later release contains everything they had.

## New in this release

It plays online with 1.0.55: the network version is the same.

- **Your shots show at once, in every game.** Your weapon fires, sounds and moves
  the moment you press the key, and the sparks or blood of a bullet show right
  away, also with a slow connection and in the browser. This "zero ping" is now
  on by default; `--zeroping=off` turns it off. The host still decides what was
  hit, so damage and kills are as fair as before.
- **New demos, the same in every game.** `--record`, or `record` in the console,
  records matches as small `.dmo` files. The new player has a timeline you can
  drag to any moment, forwards or backwards, speeds from 1/8 to 16 times, every
  player's view, map marks and **SAVE MAP**. A demo plays back exactly as the
  match was.
- **Demos bring their maps and mods.** Each demo names the files it was recorded
  with, with size and MD5. What you do not have is taken from the demo or
  downloaded from NukemNet's database. Every map, and every change of mods, is
  a file of its own.
- **Watch matches live.** `--stream-demo <address>` puts the demo on a web server
  while the match is played. Viewers open the same `.dmo` file in NNBuild, or in
  a web page, see the match a few seconds later and can go back to any moment.
  It takes a small part of what video needs.
- **Demos in web pages.** The web build starts a demo right at its first picture,
  like a video player. See
  [Demos on a web site](https://nnb.nukemnet.com/building/web-demos.html).
- **`--update`** replaces the program with the newest release. `--version` says
  which one you have.
- **Ion Fury needs less data online** in matches where many things are in the
  level.
- **Fixed online:** Shadow Warrior no longer presses a weapon key again and again
  after a pickup. PowerSlave's mouse wheel and weapon menu change the weapon. A
  Blood server takes its map from `-map` too. Watching a dead co-op partner in
  Ion Fury no longer changes your game.
- **Changed:** demos of earlier releases do not play any more, and Shadow
  Warrior's title screen shows no demos. Blood's old `.DEM` files still play.

See [How multiplayer works](https://nnb.nukemnet.com/multiplayer/how-it-works.html).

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
