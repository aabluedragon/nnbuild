NNBuild is one program for playing, hosting and building for Duke Nukem 3D and
other Build-engine games.

**Documentation:** https://nnb.nukemnet.com

NNBuild's releases are numbered from 1.0.0. The earlier 1.3.1 and 1.3.2 came
before 1.0.0, and every later release contains everything they had.

## New in this release

Players in a web browser, two additions to the multiplayer menus, and three
fixes for bugs that players reported.

**New**

- **A host takes players from a web browser.** NNBuild can be built as a web
  page that runs Duke Nukem 3D in a browser
  ([Web build](https://nnb.nukemnet.com/building/web.html), experimental, not
  among the downloads below). That page can now join a match that a desktop
  build hosts. The host sets nothing up: browser players come in on the game's
  usual UDP port, next to everyone else. Start the host with `--noweb` to
  refuse them. See
  [Players in a web browser](https://nnb.nukemnet.com/multiplayer/web-players.html).
- **JOIN BY ADDRESS takes any kind of address.** An IPv4 address, an IPv6
  address or a host name, each with or without a port:
  `203.0.113.10`, `[2001:db8::10]:1337`, `play.example.org:1337`.
- **HOST GAME lets you choose the port.** The new HOST PORT entry sets it, and
  has a button to go back to the standard port 23513.

**Fixed**

- **Picking up a weapon after joining a running match.** In a Duke Nukem 3D
  match where weapons stay when picked up (`-wstay`), a player who joined
  while the match was running fell out of step with the host on the first
  weapon they picked up, was reconnected, and in the end had to start the game
  again. The fault was on the joining side, so each player needs this release,
  not only the host.
- **`--zeroping` no longer stops with an error.** With that option the first
  shot showed "Critical Error in A_InsertSprite" and nothing was shown early.
  It now does what it says for bullets: the hits of the pistol, the shotgun
  and the chaingun appear the moment you fire. Other weapons are shown as
  before.
- **Shadow Warrior: players load the host's map.** When the host started a
  match on a map file (`-map`), the other players received the file but loaded
  the first level, and the match was out of step from the start. The host now
  says which map the match is on, and the players load it. They need neither
  the file nor `-map`. Host and players both need this release. Shadow
  Warrior's log now also names the level it loads and says when a match is out
  of step.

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
