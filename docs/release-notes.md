NNBuild is one program for playing, hosting and building for Duke Nukem 3D and
other Build-engine games.

[NNBuild documentation](https://nnb.nukemnet.com)

NNBuild's releases are numbered from 1.0.0. The earlier 1.3.1 and 1.3.2 came
before 1.0.0, and every later release contains everything they had.

## New in this release

- Pushing against another player is smoother in multiplayer. The camera
  now follows the visible player between server ticks. This fixes a jump
  reproduced in Ion Fury and applies to all supported games.
- PowerSlave shows the current custom map title in the server browser,
  including the first map while the server waits for players.
- Browser players can see which connection the game is trying and can
  cancel a join. If WebTransport opens but game packets cannot get through,
  the browser tries WebRTC automatically when joining by IP address.
- Slow browser connections have time to reach the server before the game
  starts its join timeout. This fixes a case where Blood returned to the
  menu before the browser could finish connecting.
- The web server browser matches each ping to its reply so late packets
  no longer make a distant server look closer.
- When a server is full, Duke Nukem 3D, Ion Fury, Aftershock, NAM,
  World War II GI, Shadow Warrior and PowerSlave show your place in the
  queue. You can wait past the usual connection timeout and join
  automatically when your turn comes.

Network protocol 22 stays compatible with 1.0.67. Update both the server
and the player for queue positions and numbered ping replies.
