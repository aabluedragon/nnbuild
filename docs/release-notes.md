NNBuild is one program for playing, hosting and building for Duke Nukem 3D and
other Build-engine games.

[NNBuild documentation](https://nnb.nukemnet.com)

NNBuild's releases are numbered from 1.0.0. The earlier 1.3.1 and 1.3.2 came
before 1.0.0, and every later release contains everything they had.

## New in this release

- In all games, clients catch up after a slow frame without replaying
  as much speculative work. Busy matches can reuse a verified snapshot
  to reduce traffic. Older clients keep using their existing format.
- Ion Fury and Aftershock keep players alive when a pit clears debris
  around them. Large levels render faster and spend less time saving
  and restoring multiplayer state.
- Duke pipe bombs and Redneck dynamite now start at the actual release
  point. Projectiles stay paired with the right shot when several
  updates arrive together.
- Blood keeps combat and inputs in step when players join or reconnect.
  Early registered editions also get fixes for weapon timing, missile
  collisions and missing animations.
- PowerSlave has smoother third-person movement and keeps player scores
  clear of chat. The Redneck and PowerSlave web server lists now load.
  Web joins show progress and allow cancellation until the level opens.
- Desktop and web players can select custom ART skins. Other players
  see the skin when they have the same pack installed. Server operators
  can disable custom skins with `sv_allow_custom_skins 0`.

Network protocol 22 stays compatible with 1.0.69.
