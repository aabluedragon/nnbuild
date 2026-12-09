NNBuild is one program for playing, hosting and building for Duke Nukem 3D and
other Build-engine games.

**Documentation:** https://nnb.nukemnet.com

NNBuild's releases are numbered from 1.0.0. The earlier 1.3.1 and 1.3.2 came
before 1.0.0, and every later release contains everything they had.

## New in this release

**Fixed**

- **A public Duke Nukem 3D or Ion Fury server no longer becomes impossible to
  join.** When a player who was being let in went silent or closed the game
  partway, the server kept waiting for it for minutes, and nobody else could
  get in meanwhile. Now it gives up 15 seconds after the player goes silent,
  at once when the connection closes, and after 2 minutes in any case; the
  next player is let in. Exhumed's server also frees the slot of a player who
  left while waiting to be let in.
- **A server that does not play is hidden better.**
  - In Duke Nukem 3D and Ion Fury, aiming at the spot where the server's own
    player waits no longer shows the server's name. Monsters no longer go
    after it, and the map no longer shows it.
  - In Blood, the server's body (a player named `spectator`, dead from the
    start) can no longer be seen, hit or named, and the map no longer shows it.
  - In Shadow Warrior, monsters no longer pick the server as a target, and the
    map no longer shows it.
  - In Redneck Rampage and Exhumed, a `--headless` server's player used to
    stand in the level like any other: it could be seen, shot and killed,
    and it picked things up. Now it is out of the world: it cannot be seen,
    hit or touched, it sets nothing off, monsters never go after it, and the
    frag bar and score bar leave it out (in Redneck Rampage also the map, and
    aiming at it shows no name).

  Players need this release to join servers running it.
- **A controller's stick goes as fast as the keys when pushed all the way**, in
  every game, and in proportion when pushed part of the way. It used to reach
  about half the keys' speed in Shadow Warrior and Redneck Rampage, and in
  Exhumed it moved in coarse steps (nothing at a quarter push). In Blood it
  started moving only at about two thirds of the push and its speed depended
  on the frame rate; turning and looking with the right stick hardly worked.
  Blood settings saved with the old stick defaults are moved to the new ones.
  This also applies to the touch stick in the browser, which is a controller's
  left stick.
- **Touch controls on a phone held sideways no longer overlap.** On smaller
  phones, and on tablets with the address bar showing, the top rows (Esc, Map,
  the weapon numbers) were squeezed into one tall column that ran into the
  stick and Fire. Now the stick and Fire get the room first and grow into the
  whole height beside the picture. The top rows keep their two rows and get
  what is left, and no two groups of buttons ever overlap. The controls are
  sized to the height the window actually shows, with the address bar or
  without it, as in an installed web app.

**New**

- **The map editor cuts openings in walls in 3D.** Draw a rectangle, an
  ellipse, an arch or any polygon on a wall in the 3D view (Build → Wall
  opening..., or "Cut an opening..." in a wall's Inspector). The editor builds
  it: a niche in a solid wall, a passage to the room behind it, or a new
  shape for a doorway or a portal. Round edges get sloped slices. Each cut is
  one undo step and passes the map check. The editor's MCP tools have the
  same as `wall_opening`.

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
