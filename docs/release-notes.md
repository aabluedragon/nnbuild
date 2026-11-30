NNBuild is one program for playing, hosting and building for Duke Nukem 3D and
other Build-engine games.

**Documentation:** https://nnb.nukemnet.com

NNBuild's releases are numbered from 1.0.0. The earlier 1.3.1 and 1.3.2 came
before 1.0.0, and every later release contains everything they had.

## New in this release

A new network layer for every game, and smoother movement in network games
of Shadow Warrior.

**Changed**

- **A new network layer.** Every game now sends its network traffic over
  ENet, a widely used library for games, in place of NNBuild's own
  reliable-UDP code. The port, the server list, hole punching, players in a
  web browser, joining and rejoining running matches all work as before.
  Each player now has a connection of its own, which recovers better from
  lost and reordered packets. The game listens on IPv4 and IPv6 together
  where the system allows it, and on IPv4 only where it does not. See
  [Hosting](https://nnb.nukemnet.com/multiplayer/hosting.html#ipv4-and-ipv6).
- **1.0.7 cannot play with older releases.** Every player and the host need
  1.0.7. A player of 1.0.6 or earlier who tries to join a 1.0.7 host is told
  that the host runs another version (in Exhumed it gives up after 15
  seconds), and a 1.0.7 player who tries to join an older host is told that
  the host runs an older version.

**Better**

- **Shadow Warrior: smoother movement in a network game,** now as smooth as
  in Duke Nukem 3D:
  - Other players, monsters, doors and lifts no longer jitter back and forth
    at some network delays, and on any uneven connection.
  - Your view no longer moves in steps when you are dead, on a ladder, or in
    a boat, a tank or a turret.
  - When the prediction of your own movement turns out wrong, the view slides
    to the right place instead of jumping.
  - Your weapon sways with your movement at once, instead of a round trip
    late. Raising, lowering and swinging it is drawn smoothly.

  See [Your own movement in a network game](https://nnb.nukemnet.com/games/shadow-warrior.html#your-own-movement-in-a-network-game).
- **Shadow Warrior:** `r_maxfps` limits the frame rate when it is set to a
  number.
- Changes from EDuke32, which NNBuild is based on, up to November 2026.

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
