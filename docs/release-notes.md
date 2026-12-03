NNBuild is one program for playing, hosting and building for Duke Nukem 3D and
other Build-engine games.

**Documentation:** https://nnb.nukemnet.com

NNBuild's releases are numbered from 1.0.0. The earlier 1.3.1 and 1.3.2 came
before 1.0.0, and every later release contains everything they had.

## New in this release

Every game in a web browser has touch controls, the server lists show each
match's ping and details, and a controller's sticks work in Duke Nukem 3D.

**New**

- **Touch controls for every game in the browser** (Duke Nukem 3D, Shadow
  Warrior, Shadow Warrior in Duke Nukem 3D's levels, Blood, Redneck Rampage),
  laid out for thumbs:
  - The stick is analog, from standing still to full speed. It works through
    the game's own controller support, so the game's Joystick settings apply
    to it.
  - The stick goes wherever the left thumb lands in the lower left of the
    screen. A finger anywhere else turns and aims, the black bands beside the
    picture included.
  - Fire and Use are the biggest buttons, under the right thumb, with Kick,
    Jump and Crouch below them and the previous and next weapon above. Auto run
    sits beside the stick. The top corners hold the menu, the map, the player
    list and scores, the inventory and the weapon numbers.
  - On a phone or a tablet the game fills the screen. Held upright, the
    picture moves up and the buttons grow to fill the space under it; held
    sideways, they fill the bands at its sides. The ⛶ button goes back to the
    page.
- **Ping in the server lists** (JOIN GAME in Duke Nukem 3D and Ion Fury,
  Browse Servers in Shadow Warrior): each match's ping, measured to its host's
  game port, as the match itself will be played. In a browser it goes over the
  connection a browser player uses.
- **Room details:** choosing a match in the list shows everything it says
  about itself: the game and the program, the kind of match and its monsters,
  the map, the players, the ping, the mods, its addresses and whether it takes
  players from a browser. It's joined from there.

**Fixed**

- **Duke Nukem 3D with a controller:** its sticks did nothing. The left one now
  moves and sidesteps and the right one turns and looks up and down, with a
  dead zone; settings saved while the sticks had none get these defaults.
- **Browser:** a short tap of a touch button reaches the game; it could come
  and go before the game looked at its keys.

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
