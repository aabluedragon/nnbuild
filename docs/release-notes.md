NNBuild is one program for playing, hosting and building for Duke Nukem 3D and
other Build-engine games.

[NNBuild documentation](https://nnb.nukemnet.com)

NNBuild's releases are numbered from 1.0.0. The earlier 1.3.1 and 1.3.2 came
before 1.0.0, and every later release contains everything they had.

## New in this release

- Multiplayer projectiles follow their flight from the first local frame
  through server confirmation. This fixes Shadow Warrior's missing shuriken
  launches, Blood rockets crossing stacked rooms, and Duke rockets restarting
  when the server moves a late trigger. Duke also avoids replaying a single
  pistol impact twice.
- Redneck Rampage puts the first real co-op players together on a dedicated
  host. Redneck Rampage and PowerSlave load custom level music from the map
  download. PowerSlave dedicated servers skip rendering and idle between ticks.
- The server browser counts playable slots and excludes dedicated hosts.
  Restarting a match replaces its listing immediately. Both the browser
  and command-line searches identify the demo editions of Shadow Warrior,
  Redneck Rampage and PowerSlave before selecting a server.
  PowerSlave frees a disconnected player's slot when the connection closes.
- Web builds start in Software. The optional GPU renderer has a faster WebGL
  path, and browsers with WebAssembly stack switching use it automatically
  for the game runtime. Ion Fury and Aftershock also get faster script
  execution and multiplayer state processing. Leaving a game frees the
  browser's suspended game stack.
- Switching to GPU builds voxel models as they come into view. This reduces
  freezes and multiplayer timeouts when changing renderers. Key bindings for
  video modes now keep all resolution and color depth arguments.
- Touch menus offer arrows, Enter and Backspace. Direct taps work in Duke's
  menus, and Android keyboard covers have a touchpad rotation setting.

The network protocol remains version 22. Use the updated client and server
for custom map music and the full set of multiplayer fixes.
