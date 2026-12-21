NNBuild is one program for playing, hosting and building for Duke Nukem 3D and
other Build-engine games.

**Documentation:** https://nnb.nukemnet.com

NNBuild's releases are numbered from 1.0.0. The earlier 1.3.1 and 1.3.2 came
before 1.0.0, and every later release contains everything they had.

## New in this release

Zero ping (`--zeroping`) fixes, in every game. The network version is now 19:
it plays online with 1.0.59 only (Ion Fury's pickups that come back changed
in the match itself).

- **Ion Fury no longer stutters online.** The match run ahead on this computer
  took several milliseconds right before a picture, and the picture was then
  drawn for a moment already gone: the view moved in fits. The run now comes
  right after a new input, in the time between pictures, and the clock is
  read again after it. On DWANGO over a link like Vienna's, view leaps went
  from 125 in 838 pictures to none.
- **Shadow Warrior's turret aims smoothly.** What the run shows was blended by
  the match's ticks, which come unevenly, instead of by this player's own
  inputs; the turret stood still and jumped. The same for PowerSlave.
- **No second animation of a weapon** (Shadow Warrior's sword): the state the
  host streams no longer resets the weapon drawn ahead of the match.
- **Lifts:** riding a lift you started, your view no longer sinks into the
  floor; the lift is drawn ahead and what stands on it rides it.
- **Doors and lifts move smoothly** instead of dropping back now and then when
  the host's state came in.
- **Rockets no longer leap forward mid-air:** your own projectile slides over
  to where the match has it, eased, and keeps its slide when ticks are run
  again.
- **Sounds:** a shot is heard once (Duke's shotgun was heard twice on a real
  network); a sound the script plays only once is not started again over
  itself (Duke's broken toilets gurgled several times at once); a voice that
  could not be played ahead is left to the match (Duke's dancers).
- **Duke and Redneck Rampage:** the puff of smoke a bullet leaves on a wall
  rises, as in the game.
- **Ion Fury:** one skull spins over a pickup that comes back, not two; a
  pickup the level's scripts remove (an armour vest at a level's start) and
  the bowling bomb pickup no longer get a skull and a new copy every 26
  seconds.
- **Blood:** the shotgun's holes in a wall animate at the game's speed; throwing
  dynamite online no longer crashes the game.
- **Web build:** a zero ping match no longer runs out of memory (Redneck
  Rampage did after half a minute): the web build freed some blocks of memory
  wrongly, and Redneck Rampage and Blood now write the states of the match
  into the same memory each time.
- Testing aids: `NNB_VIEWLOG` (Duke and Shadow Warrior), `NNB_PANELLOG`,
  `NNB_SOUNDLOG`, `NNB_RESPAWNLOG`, `NNB_TSWATCH`.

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
