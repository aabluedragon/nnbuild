NNBuild is one program for playing, hosting and building for Duke Nukem 3D and
other Build-engine games.

**Documentation:** https://nnb.nukemnet.com

NNBuild's releases are numbered from 1.0.0. The earlier 1.3.1 and 1.3.2 came
before 1.0.0, and every later release contains everything they had.

## New in this release

**Update to play online.** 1.0.55 has a new network version: it plays with
1.0.55 only, in every game. Hosts and players have to update together.

- **Alt+Enter fills the screen, in every game.** It switches between a window
  and the full screen at the screen's own resolution, and goes back to the size
  the window had. Before, the game could end up as a small picture in the bottom
  left corner of a black screen. A resolution chosen by hand is scaled to the
  screen and keeps its shape. Shadow Warrior, Blood and PowerSlave now have this
  key too.
- **No more looking through walls.** In the browser, a player who stood against
  a wall and looked around could see through its edge, in every game.
- **Ion Fury's Player Setup shows Shelly at one size.** One picture of her
  walk was far too small.
- **PowerSlave starts with a video mode set on the command line** or in its
  startup file. It froze before.
- **Exhumed / PowerSlave runs in the browser.** The web page asks for your own
  `STUFF.DAT`, and can join matches that a desktop program hosts.
- **Dedicated servers have no player of their own in the level.** No idle body
  stands at a starting place any more, in any game.
- **`--headless` opens no window on a Linux desktop.** A Blood, Shadow Warrior,
  Redneck Rampage or PowerSlave server started there still had a window, and
  took the keys pressed in it.
- **Online play stands up better to lost data.** The host adds spare pieces to
  the larger updates it sends, from which a player rebuilds a lost piece.
- **User maps bring their companion files.** A host also sends the music, the
  map hack and the loose art files that lie beside its map.
- **OpenGL menus stay visible in the browser.** The renderer presents the scene
  and menu together when a frame is complete, including during online play.
  The fix applies to all supported games in both browser builds.
- **Ion Fury and Aftershock render correctly with GPU on the web.** Voxel models
  draw with the correct geometry, and menu text stays visible while the game
  is paused. The fix is included in both browser builds.
- **GPU rendering on the web.** NNBuild uses WebGL 2 for Polymost by default
  across the 32-bit and 64-bit browser builds, including Ion Fury and Aftershock.
  Choose **GPU (Polymost)** or **Software** under **Renderer**. Software rendering
  takes over if WebGL 2 is unavailable.
  Blood’s full set of shade palettes fits the GPU texture.
- **Blood has an in-game server browser.** Choose **Multiplayer → Browse
  Servers** to see a match's map, player count, and ping, then join directly
  from the list. This works on desktop and in the web build.
- **Shadow Warrior has a Multiplayer menu.** Browse servers, join by address,
  or host a match on desktop. **Player Setup** has an aligned Skin slider
  and an editable name. Name changes are saved and shared during matches.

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
