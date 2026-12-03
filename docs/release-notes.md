NNBuild is one program for playing, hosting and building for Duke Nukem 3D and
other Build-engine games.

**Documentation:** https://nnb.nukemnet.com

NNBuild's releases are numbered from 1.0.0. The earlier 1.3.1 and 1.3.2 came
before 1.0.0, and every later release contains everything they had.

## New in this release

Shadow Warrior in Duke Nukem 3D's levels plays more like Duke, and Duke Nukem 3D
in a web browser can be played on a phone or a tablet.

**New**

- **Touch controls for Duke Nukem 3D in the browser:** buttons over the
  picture, placed as NukemNet places them: a stick to walk, Fire, Use, Jump,
  Crouch, Kick, the weapons, the inventory, the map and the menu. A finger
  dragged over the picture turns and aims, and a tap is a click. They're on
  by default on phones and tablets and off elsewhere; the button under the
  picture turns them on and off.
- **Shadow Warrior in Duke Nukem 3D's levels:** a player whose connection to
  the host stalls sees "CONNECTION STALLED" and then "RECONNECTING", rather
  than a frozen picture.

**Fixed**

- **Shadow Warrior in Duke Nukem 3D's levels:**
  - The sword is as strong against Duke's enemies as against Shadow Warrior's:
    two cuts for an assault trooper.
  - Lo Wang jumps as high as Duke, however briefly the key is pressed, so
    Duke's jumps (out of the projection room into the cinema) are as easy as
    in Duke.
  - Lo Wang fits through Duke's air ducts when crouching, like the one from
    the toilets in Hollywood Holocaust.
  - Changing the player's skin no longer makes the player invisible, and
    every player sees everyone's skin.
  - A match set to no monsters has none of Duke's enemies.
  - A host could crash during a match when a player had left it.
- 1.0.18 doesn't play online with earlier releases; everyone in a match needs
  1.0.18.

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
