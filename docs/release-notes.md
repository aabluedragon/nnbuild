NNBuild is one program for playing, hosting and building for Duke Nukem 3D and
other Build-engine games.

[NNBuild documentation](https://nnb.nukemnet.com)

NNBuild's releases are numbered from 1.0.0. The earlier 1.3.1 and 1.3.2 came
before 1.0.0, and every later release contains everything they had.

## New in this release

- Fixed a multiplayer delay that could make a thrown pipe bomb first
  appear partway through its flight. If a slow frame or an incoming
  update interrupts prediction during the throw, the client now finishes
  the launch on its next available frame. The fix applies across games
  to attacks that fire after you release the button.
- Redneck Rampage dynamite and other slow attacks keep their launch
  preview when the client spends its prediction budget during the windup.

Network protocol 22 stays compatible with 1.0.69 through 1.0.71.
