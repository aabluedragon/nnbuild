NNBuild is one program for playing, hosting and building for Duke Nukem 3D and
other Build-engine games.

**Documentation:** https://nnb.nukemnet.com

NNBuild's releases are numbered from 1.0.0. The earlier 1.3.1 and 1.3.2 came
before 1.0.0, and every later release contains everything they had.

## New in this release

**Fixed**

- **No more loud stutter when shooting near doors in Ion Fury.** Duke
  Nukem 3D's levels mark rooms that echo with a sound sprite numbered from
  1000 up, and Ion Fury's own sounds are numbered past 1000. So near a door
  whose sound sprite carries one of those sounds, NNBuild turned on the
  strongest echo, one that never fades: every shot came back again and
  again, louder, until it clipped. This happened on the Ion Fury server's
  levels and could in Ion Fury's own levels too. A sound sprite that names
  one of the game's sounds no longer makes an echo.
- **Echoes fade and stop cleanly in every game.** This applies everywhere
  the echo is used (Duke Nukem 3D's echoing rooms in Duke, NAM, WWII GI,
  Ion Fury and Redneck Rampage; Blood under water):
  - an echo is never stronger than the strongest in Duke Nukem 3D's own
    levels, so it always fades;
  - leaving an echoing room just after a sound no longer leaves a piece of
    the echo repeating about six times a second until the next sound;
  - every echoing room sounds like the first one, not with a higher, buzzing
    echo.
- **Ion Fury online no longer loses sync after revolver shots.** Ion Fury
  takes the random part of the revolver's damage away while its recoil lasts.
  NNBuild runs your own player a little ahead of the server, and a shot made
  in that look-ahead could leave the damage changed on your computer only.
  This was seen most in the browser.
- **Ion Fury: Aftershock: key 0 chooses the Home Wrecker.** It used to hide
  your weapon, which still fired. Aftershock replaces 28 parts of Ion Fury's
  own scripts, but the game went on running the old parts wherever Ion Fury
  itself called them. Now Aftershock's versions run everywhere.
- **Ion Fury: the Loverboy's hold-and-release burst works against players.**
  In Ion Fury without Aftershock, the burst passed every locked player by:
  its scripts fire only at monsters, or at the target they fired at last.
  Players you have locked onto now get Ion Fury's skull marker over their
  heads, on your screen only, as monsters do (in both editions).
- **Ion Fury: smaller player names.** The name of the player under your
  crosshair, the lines under it, and the kill and win messages were drawn in
  Ion Fury's large letters at Duke Nukem 3D's sizes, so they were huge and ran
  into each other. They now use Ion Fury's small letters at Duke's heights.
- **Fixed memory damage from four settings.** Changing mouse smoothing,
  controller look smoothing, swapped controller sticks, or Blood's NukemNet
  chat pipe wrote past the setting in memory. In the browser this could crash
  the game.

**New**

- **Chat in the map editor's live sessions.** Click **Chat** in the toolbar
  to talk to everyone editing the map with you. AI participants can read and
  write the chat too, through the new `editor_chat` tool.
- **Alternate fire on the touch controls** of Ion Fury, Ion Fury: Aftershock
  and Shadow Warrior: the **Alt** button where Kick is in Duke Nukem 3D. Ion
  Fury's quick swap is on its own button (**Fryer**; in Aftershock **Baton**).
  Shadow Warrior's alternate weapon mode now has a key by default, X, and an
  existing setup gets X if no other function uses it.
- **Typing symbols on a touch screen.** Text typed after the **Chat** or ⌨
  touch button now keeps `! ? @ # : " ( )` and the other symbols of a US
  keyboard, in every game. A phone's curly quotes and dashes become plain ones.

Everyone in a match needs 1.0.35: a 1.0.34 player cannot join a 1.0.35 server,
or the other way round.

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
