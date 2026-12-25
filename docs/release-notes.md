NNBuild is one program for playing, hosting and building for Duke Nukem 3D and
other Build-engine games.

[NNBuild documentation](https://nnb.nukemnet.com)

NNBuild's releases are numbered from 1.0.0. The earlier 1.3.1 and 1.3.2 came
before 1.0.0, and every later release contains everything they had.

## New in this release

- A player who catches up after a network stall can still see the same
  hits as the server. Snapshots carry the recent positions used to judge
  shots. A death or teleport ends that history.
- Joining a running game uses the measured round trip time for the first
  inputs. Shadow Warrior keeps the new player's queued controls when
  spawning them.
- Movement through swinging and sliding doors stays in step with the
  walls in Duke Nukem 3D, Ion Fury, Aftershock and Redneck Rampage.
  Shadow Warrior keeps the camera with the player when stepping onto
  and off moving sectors.
- Rockets continue flying smoothly across Blood's linked rooms and
  stacked Build sectors. A predicted projectile that reaches a wall
  stays at the impact point until the game confirms the hit.
- Ion Fury and Aftershock respond sooner to movement and weapon sway.
  Multiplayer copies less actor data and spends less time simulating
  distant objects.
- GPU rendering batches clipped wall and floor surfaces and loads the
  tile atlas faster. Software rendering remains the default on the web.

Network protocol 22 stays compatible with 1.0.66. Update both the server
and clients for hit detection after a network stall.
