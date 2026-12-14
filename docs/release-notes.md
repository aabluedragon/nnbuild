NNBuild is one program for playing, hosting and building for Duke Nukem 3D and
other Build-engine games.

**Documentation:** https://nnb.nukemnet.com

NNBuild's releases are numbered from 1.0.0. The earlier 1.3.1 and 1.3.2 came
before 1.0.0, and every later release contains everything they had.

## New in this release

**Changed**

- **The host's match, ten times a second.** In 1.0.39 the host sent a player
  the match as it really is after that player's game was found to differ.
  Now nobody waits for a difference: about ten times a second the host
  writes the match down and sends every player what changed in it, and each
  player's game takes that over while it plays. A game that has come out
  differently is the host's again a tenth of a second later, with no message,
  and a computer too slow for the match jumps to the present instead of
  falling behind. Every computer still runs the game itself between two of
  these, so nothing is shown late and your own moves still show the moment
  you press. This holds for Duke Nukem 3D, Ion Fury, NAM, World War II GI,
  Shadow Warrior, Blood, Redneck Rampage and Powerslave, on a server and in a
  match hosted from the menu. See
  [How multiplayer works](https://nnb.nukemnet.com/multiplayer/how-it-works.html#the-hosts-game-is-the-truth).
- **What it costs a host.** 5 to 25 KB a second of upload for each player in
  most games, 48 in Ion Fury. `--statekb <n>` sets the most the host sends to
  one player (default 48); a match larger than that is sent less often, not
  later. `--staterate <n>` sets how often (default 10 times a second), and
  `--staterate 0` turns it off: a player is then sent the match only when its
  game differs, as in 1.0.39. See
  [The state stream](https://nnb.nukemnet.com/multiplayer/hosting.html#the-state-stream).
- **What you aim at is what you hit.** Your screen shows the other players
  where they were a moment ago, and what you press takes as long again to
  reach the host: on an ordinary connection a fifth of a second, in which a
  running player covers more than a body's width. A shot aimed exactly at a
  running player used to miss every time. Now a shot that hits at once is
  tried against where the others were when **you** saw them. In a test with a
  delay of 60 ms each way, 79 to 86 of 100 such shots hit, where none did
  before. It works in every game, for bullets and for blows from close by
  (Duke's pistol, shotgun, chaingun and kick; Shadow Warrior's Uzi, riot gun,
  sword and fists; Blood's pitchfork, shotgun, tommy gun and voodoo doll; and
  so on). Rockets and other things that fly are as before: they are in the
  match when the host plays your shot. The price is the one every game with
  lag compensation pays: you can be hit a moment after you got behind a
  corner, by someone who still saw you in the open.
  A host can turn it off with `--nolagcomp`. See
  [What you aim at is what you hit](https://nnb.nukemnet.com/multiplayer/how-it-works.html#what-you-aim-at-is-what-you-hit).
- **A lost packet costs a moment, not a freeze.** On a connection that loses
  packets, each loss used to hold that player's game still for a quarter of a
  second and more, until the packet was sent again. Small packets that must
  arrive (what the players press) are now sent again at once, before anybody
  can know whether they were lost. In a test with a delay of 60 ms each way
  and 8 of 100 packets lost, a player's view of the others was 0.4 seconds
  old before and 0.29 now, against 0.2 on a clean line.
- **Ion Fury: a quarter of the size.** What the host sends of an Ion Fury
  match shrank from 83 MB to 20 MB in memory (its scripts and the names of
  its script variables are the same on every computer and are no longer
  written each time), so taking the host's match costs a player a hundredth
  of a second, where it was a fifth.

**Fixed**

- **Joining over a slow connection took up to a minute.** In Duke Nukem 3D
  and Ion Fury a player 100 ms or more away from the host could wait 6 to 56
  seconds at "Receiving game state", or never get in: the host waited for
  the newcomer to be closer to the match than its connection allowed. It now
  takes half a second.
- **Powerslave: "Unable to open sound 'RASPRIT2..."** The full game could end
  at start with this message, the sound's name followed by odd characters.
  Sounds whose names are a full eight letters were looked for under a name
  with whatever followed it in memory. In the demo, which plays on without a
  sound it cannot find, the same fault left some animations without their
  sound (explosions among them). All of them are found now.
- **Redneck Rampage: the body of a dead player left the place it died.** On
  every computer that drew it, the body was moved to a corner of the map, and
  a server without a window, which draws nothing, kept it where it fell: after
  any death the server's match and the players' were no longer the same.
- **Blood: lights and models jumped when a player was sent the match.** Room
  lights are made on each computer while it draws, and a model's animation
  runs on each computer's own clock; taking the host's match replaced both
  with the host's. They are kept now.

**Equal delay for everyone** is still there as the host's choice, and off
unless asked for: `--lockstep` (short `-lck`) makes every moment wait for
every player, so all players feel the slowest connection's delay. Without it
each player feels only their own.
See [Async and lockstep](https://nnb.nukemnet.com/multiplayer/hosting.html#async-and-lockstep).

1.0.40 does not play with earlier versions: an older program is refused when
it connects.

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
