NNBuild is one program for playing, hosting and building for Duke Nukem 3D and
other Build-engine games.

[NNBuild documentation](https://nnb.nukemnet.com)

NNBuild's releases are numbered from 1.0.0. The earlier 1.3.1 and 1.3.2 came
before 1.0.0, and every later release contains everything they had.

## New in this release

- Multiplayer servers now pace state updates separately for each player.
  When one player needs a larger update or a retry, other players can
  keep receiving updates at their usual rate. This helps busy Ion Fury
  and Aftershock matches with clients from different releases.
- Clients ignore delayed backup copies of a state they have already
  advanced past. This prevents unnecessary recovery during packet loss
  and keeps a late backup from rolling the game back.
- On a slow frame the client can defer extra prediction work while the
  last complete result still covers the action. New attacks, interactions
  and views carried by moving geometry keep their priority.

Network protocol 22 stays compatible with 1.0.69 and 1.0.70.
