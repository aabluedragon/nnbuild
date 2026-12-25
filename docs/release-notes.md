NNBuild is one program for playing, hosting and building for Duke Nukem 3D and
other Build-engine games.

[NNBuild documentation](https://nnb.nukemnet.com)

NNBuild's releases are numbered from 1.0.0. The earlier 1.3.1 and 1.3.2 came
before 1.0.0, and every later release contains everything they had.

## New in this release

- Multiplayer movement stays responsive while the server sends a large
  state update. A missing piece no longer holds up the next player inputs
  on updated connections. Clients also keep using updates already in
  flight when the server changes the snapshot they refer to.
- Players catch up faster after joining a busy match or returning from a
  long frame. Joining a running game no longer pulls another player's
  aim back during a turn.
- Train rides and landing craft move smoothly in Duke Nukem 3D, Redneck
  Rampage and WWII GI. Redneck now carries unused spawn points along
  with the car, so a player can join after it has left the station.
  Third-person views keep each player's position and heading separate.
- Projectile prediction keeps active shots moving through slow frames
  and checks for obstructions before extending a flight. Ion Fury and
  Aftershock spend less time predicting interactions out of reach.
- Software rendering skips wall spans that cannot cover a sprite.
  Dedicated servers skip unnecessary graphics and audio initialization.
  Ion Fury's join notifications use the game's own sound.

The network protocol remains version 22. Older peers keep using their
existing reliable connection. Update both sides for the separate
channel for large state transfers.
