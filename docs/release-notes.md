NNBuild is one program for playing, hosting and building for Duke Nukem 3D and
other Build-engine games.

[NNBuild documentation](https://nnb.nukemnet.com)

NNBuild's releases are numbered from 1.0.0. The earlier 1.3.1 and 1.3.2 came
before 1.0.0, and every later release contains everything they had.

## New in this release

- Restarting a client on the same connection no longer leaves an old
  session in the way. A queued player can also take a vacated PowerSlave
  slot without being removed by the previous player's disconnect.
- Map changes handle lost connections sooner while clients that are
  still receiving data keep their loading time. PowerSlave now tracks
  readiness correctly for players who joined on different levels.
- Duke Nukem 3D, Ion Fury, NAM and WWII GI process multiple departures
  in order, even during a slow frame or a map change. The server
  also honors consecutive kicks from the console.
- Shadow Warrior keeps player names across map changes and clears all
  departing actors when several players leave on the same tick.
  PowerSlave clears disconnected player markers and hides the floor
  marker along with a player using invisibility.
- Redneck Rampage keeps the current match running if a requested map
  is unavailable, including on an empty demo server. The server console
  now shows player slots, names and addresses with the listplayers command.
- Hit registration diagnostics count shots made in the match once,
  excluding speculative replays on the client.

Network protocol 22 stays compatible with 1.0.69 through 1.0.72.
Update both the server and clients for all of these fixes.
