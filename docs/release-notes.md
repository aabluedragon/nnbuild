NNBuild is one program for playing, hosting and building for Duke Nukem 3D and
other Build-engine games.

**Documentation:** https://nnb.nukemnet.com

NNBuild's releases are numbered from 1.0.0. The earlier 1.3.1 and 1.3.2 came
before 1.0.0, and every later release contains everything they had.

## New in this release

It does not play online with 1.0.56: the network version is new. Update every
computer of a match, the server too.

- **Zero ping for rockets, grenades and the world.** `--zeroping` names what is
  shown the moment you do it: `hitscan` (your gun, its sound and where a bullet
  lands; the default, as before), `projectiles` and `environment`, joined with
  a comma, or `all`.
  - With **projectiles**, a rocket, a grenade, a fireball or a thrown bomb
    leaves your gun at once. The host moves it forward by your lag (at most 120
    milliseconds), with the others where you saw them, the way UT99's NewNet
    does it: it flies from where you saw it leave, and hits what you aimed at.
    The other players see it start a little ahead and catch up smoothly. The
    host decides this for its whole match.
  - With **environment**, what you do to the world shows at once: a door or a
    lift you open, a switch, an item, ammo or a weapon you pick up, a turret you
    turn (Shadow Warrior's first level has one), an enemy you hit or kill. Your
    computer runs the match a little ahead to see it, and the host still
    decides. The host turns it on for everybody, or you for yourself.
  - It works in every game: Duke Nukem 3D and its mods, Ion Fury, Shadow
    Warrior, Blood, Redneck Rampage and PowerSlave, also in the browser.
    Running ahead takes up to 15% of your computer's time.
  - build247's servers now play with `--zeroping=all`.
- **Ion Fury's bullet trail** shows at once with your shot.
- **Fixed online:** in Shadow Warrior, Redneck Rampage and PowerSlave, something
  new in the level (a projectile, an item, an effect) could stay invisible for
  up to four seconds after one of your shots hit.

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
