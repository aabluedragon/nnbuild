NNBuild is one program for playing, hosting and building for Duke Nukem 3D and
other Build-engine games.

[NNBuild documentation](https://nnb.nukemnet.com)

NNBuild's releases are numbered from 1.0.0. The earlier 1.3.1 and 1.3.2 came
before 1.0.0, and every later release contains everything they had.

## New in this release

- Players joining a busy match can catch up from a recent snapshot.
  This reduces repeat downloads and keeps movement updates flowing
  while someone connects, especially on large Ion Fury maps.
- Lobbies keep accepting players while they fill. You can leave a
  waiting room, reconnect, or return to the menu after a server shuts
  down. The web client explains connection failures on the page.
- Ion Fury and Aftershock keep the correct weapon animation when you
  join a match. Software and GPU rendering do less work in complex
  rooms. Web builds still start in Software mode by default.
- Shadow Warrior supports startup video commands and persistent key
  bindings. Its menus and chat no longer trigger gameplay bindings.
  Duke co-op levels in Shadow Warrior now load the correct artwork and
  map music when joining through a dedicated server.
- Map music keeps playing when you mute sound effects. Music and effects
  can be switched independently during a match.
- All dedicated servers accept terminal commands. The optional
  `--server-auto-update` waits for an empty server and defers the update
  if a player connects during the download. It shows progress and
  restarts the server with the same launch arguments.

Network protocol 22 stays compatible with 1.0.68.
