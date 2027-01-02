NNBuild is one program for playing, hosting and building for Duke Nukem 3D and
other Build-engine games.

[NNBuild documentation](https://nnb.nukemnet.com)

NNBuild's releases are numbered from 1.0.0. The earlier 1.3.1 and 1.3.2 came
before 1.0.0, and every later release contains everything they had.

## New in this release

- Internet matches on the public lobby also appear among
  [NukemNet's game rooms](https://nukemnet.com/rooms), in every game and for
  dedicated servers too. NukemNet tries the match's port first, and the host's
  console says whether players can reach it or that it has to be forwarded.
- A Redneck Rampage match with a password says so on the lobby's list.

Multiplayer still uses protocol 23.

## Also in 1.0.106

- Duke64's heat-seeking missiles follow moving targets in multiplayer
  and keep their spiral as the server confirms the shot. The glow stays
  on the missile until impact, even on a slow frame, and the smoke
  follows its turns. Ordinary rockets still fly straight.
- Joining a co-op or team match now gives mod scripts the correct team
  rules, so Duke64 missiles ignore teammates.
- On Android, a single tap of Backspace now deletes just one character
  when the keyboard sends two delete events.

Multiplayer still uses protocol 23. Update both the server and clients
for the full missile fix.

## Also in 1.0.105

- On phones and tablets the whole game and its editing controls fit in the
  space above the on-screen keyboard, even in landscape and full screen.
  Tap the keyboard icon to open it. Tap again to close it and keep your
  draft, then reopen it to continue typing.
- **Backspace** on the touch controls erases one character per tap. Hold it
  to keep deleting. The same button goes back when browsing a menu.

## Also in 1.0.104

- Blood's browser client accepts chat after extended movement. Press **T**
  and start typing without having to open and close the console first.
- Across all games, **Shift+Enter** adds a line to a chat message. Long
  lines wrap as you type. Use the arrow keys to edit earlier lines, paste
  multiple lines, then press **Enter** to send or **Esc** to cancel.
- In Duke64 multiplayer, the missile launcher's glow stays on the rocket
  for the shooter and other players, even during overlapping shots.
- A prop destroyed before the first prediction update stays out of view
  while the client waits for the server to confirm the hit.

## Also in 1.0.103

- Blood's shotgun now uses the same spread on the client and host. This
  fixes objects that appeared to shatter and then come back. Across all
  games, a broken prop stays out of view during prediction even when
  debris takes its place.
- The multiplayer match clock sits just above the player names and scores
  at the top right. Its translucent background lets the game show through.
- Duke64 BEB and other Duke mods with custom HUDs show a single pickup
  notice. Picking up several items quickly keeps the notices in order.
- [Build247](https://build247.nukemnet.com/) lists the available multiplayer
  servers for each game and edition. Check the player count and choose
  a server to join or spectate.

## Also in 1.0.102

- Starting a local Duke match with bots no longer sends connection dots
  across the screen. The FPS display shows the lag meter only when a
  remote peer is connected, and limits its width during a stall.
- Cosmic Duel in the Duke64 BEB Deathmatch episode plays its music again,
  including when you switch back to it from another map. The MIDI player
  now skips three legacy controller markers in the original file.

## Also in 1.0.101

- Return to a match after minimizing the game or switching browser tabs.
  Updated clients and hosts can skip thousands of missed inputs in one
  message. Longer recoveries show progress and an estimated time remaining.
  If the browser freezes the tab and drops the connection, the game tries
  to rejoin when you return.
- The match clock shows players and spectators how much time remains.
  `--timelimit 10` and `--timelimit 10m` both mean ten minutes.
  Combine either with `--fraglimit 20` to finish at the first limit
  reached. Duke matches can declare a winner while another player joins.
- In chat and the in-game console, use Ctrl+Left or Ctrl+Right to move
  by word, hold Shift to select text, and copy, cut and paste with the
  system clipboard. Paste takes the first line. Press Enter to submit it.
- Duke's automap keeps its zoom online. HoloDuke and steroid trails use
  your chosen skin. Wounded players no longer sound dead, and the jetpack
  loop stops when its wearer dies or turns it off.
- StrikerDM's railgun trails and LameDuke cannon explosions retain their
  intended size online. Picking up a weapon shows its name once.
- With full prediction, lethal explosions show debris immediately. Blood
  props such as fire extinguishers stay destroyed while the client waits
  for confirmation.
- JavaScript and TypeScript mods now run in separate sandboxes with
  private storage. Server operators should move administration scripts
  to `--server-js` and grant only the access they need. See
  [script permissions](https://nnb.nukemnet.com/modding/permissions.html).
- Multiplayer still uses protocol 23. Update both the host and the client
  for fast recovery and the match clock.

## Also in 1.0.100

- The Duke64 HUD stays in place when you join an online game, including
  when the BEB Deathmatch episode is loaded. You can also join a server
  running the previous version.
- Dedicated servers show events and player chat in the terminal and accept
  commands on standard input, including while waiting for players. Run
  `nnbuild --dedicated` from your Duke folder to host four players on UDP
  port 23513. On Windows, the server opens a console if needed.
- A Duke dedicated server starts on E1L1 by default. Type `levels` to see
  the available maps and `map E1L2` to start Red Light District before
  anyone joins. PowerSlave remembers your lobby level choice and an empty
  Shadow Warrior server skips the score screen when changing levels.
- In every game, type `play` at the dedicated console to join as a player
  or `spectate` to watch. Closing the separate game window leaves the
  server and its console running.
- `nnbuild -h` opens a searchable [launch guide](https://nnb.nukemnet.com/reference/command-line.html)
  with game and category filters. Click an option for its description and
  copyable examples. Use `nnbuild --help` for the terminal version.
- Use `listplayers` to see player slots, `say Hello everyone` to broadcast
  or `tell 1 Welcome` to message just one player. You can also use a name
  in quotes, as in `tell "Player Two" Welcome`. The alias `sayto` works too.

## Also in 1.0.99

- Respawn markers stay in place as the train moves and turns in Duke
  Nukem 3D's Rabid Transit. The client now accounts for the train's motion
  when it hands a predicted sprite back to the server.
- Windows dedicated servers open an interactive terminal on the desktop.
  Read chat, type commands and see the results. Type `spectate` to watch
  the match in a separate window. Closing the viewer leaves the server running.
- In the Duke family, `--mapcycle-start 1` starts the server on the first
  entry in `maplist.txt`. Use `mapcycle start 2` to switch to the second
  entry while running. Custom maps can include matching music and art,
  including a single `arena.art` beside `arena.map`.
- Multiplayer loading screens show the destination and an advancing
  percentage bar across all games. Using the exit in Hollywood Holocaust
  now shows Red Light District. Duke servers also wait for a player who
  is finishing a join before acting on a map change.

## Also in 1.0.98

- All games now predict hitscan shots, projectiles and interactions with the
  environment by default, just like the Vienna servers. The native and web
  builds use the same settings. The host still decides hits and damage.
- `--zeroping`, `--zeroping=on` and `--zeroping=all` select the full set.
  Use `--zeroping=hitscan` for the previous default or `--zeroping=off` to
  switch off zero ping. You can still combine fields with `,` or `+`.

## Also in 1.0.97

- Hosts can set `--timelimit 10 --fraglimit 20` to end a deathmatch at
  ten minutes or 20 net frags, whichever comes first. Team games use team
  scores. Use `0` to turn off either limit, or try `--timelimit 90s` for
  a short match.
- Players and spectators see the winner or draw, final scores and an
  eight-second countdown before the next map. Joining or leaving during
  the countdown cannot change the result.
- When a map or mod is missing, NNBuild checks NukemNet's database before
  downloading from the game server. The progress display identifies the
  file and source. Verified downloads go into `netcache`, keeping your
  own same-named maps safe, including in Redneck Rampage.
- Player shadows follow the selected skin between shots. Ion Fury and
  Aftershock use the game's intended shadow height and palette.
- Server scripts can welcome a player privately with `playerJoined`'s
  `reply` function. A delayed greeting stays with the original connection.
- Multiplayer still uses protocol 23. Update the host and clients to see
  the new results screen.

## Also in 1.0.96

- Multiplayer movement stays smoother when a server correction arrives
  near a door or corner. The camera follows a clear path while you aim.
- The web client filters sudden cursor jumps during a steady turn and
  keeps the surrounding mouse movement, even after a slow frame.
- In every game, **Player Setup** now has a **One-liners** switch below
  **Skin**. Turn it off to mute player quips and taunts on your device.
  Pain, exertion and death sounds still play. The game saves your choice.
  You can also use `cl_oneliners 0` or `cl_oneliners 1` in the console.
- This release remains compatible with 1.0.95 multiplayer servers.

## Also in 1.0.95

- Play as one of 75 built-in enemies and characters across the supported
  games. The Skin menu and `listskins` show only choices with the required
  artwork in your edition. Shadow Warrior has nine choices in shareware
  and fifteen in the full game. Try `skin Babe` or `skin "Girl Ninja"`.
- Other players see your character move, crouch, attack and fall. Players
  keep their usual hitboxes, weapons and abilities. Characters without
  dedicated poses use their closest available artwork.
- Custom skin packs can include voice recordings and turn one-liners off.
  The editable skin template includes instructions. The server can disable
  imported art and voices while keeping the built-in choices available.
- Start a local match with `--bots 3` or add bots to a hosted match.
  Bots play Deathmatch, Team Deathmatch and Cooperative games. The host
  controls their movement, aiming, equipment and objectives.
- Turning while moving is smoother in multiplayer. Horizontal and vertical
  mouse movement are tracked separately, including at low report rates.
  Browser games also handle late display refreshes more smoothly.
- Use 1.0.95 on both the host and the clients for the new bot modes,
  character choices and custom voices.

## Also in 1.0.94

- Slow mouse turns are smoother in multiplayer, especially when strafing
  right while aiming left or strafing left while aiming right. The camera
  spreads each small movement across frames without changing where you
  shoot. Quick turns and changes of direction still respond immediately.
- Browser games preserve small mouse movements when you resize the window
  or go fullscreen. Mouse sensitivity now stays consistent across canvas
  sizes, so it may feel different at your usual window size.
- Update your client to get these fixes. Players and spectators on 1.0.94
  can join 1.0.93 servers.

## Also in 1.0.93

- Blood keeps the match running when a player joins or leaves just as
  the server changes maps. The server finishes the roster change before
  starting the next map, so a dropped connection can't leave a player
  behind or hold up the match.
- Blood players still connecting when the host switches to a custom map
  now receive that map before entering the game.
- Players and spectators on 1.0.93 can join 1.0.92 servers. Update the
  Blood server for the map change fix.

## Also in 1.0.92

- Blood frees the player slot if the first person joining an empty
  server closes the game while connecting. A player could previously
  stay in the match and on the server list after disconnecting.
- Blood matches keep running if a new player disconnects before the
  other players have seen them spawn. Older clients also benefit when
  the server is updated.
- Multiplayer clients now process every arrival when several players
  join together. A slow client could miss players and, in Blood, stop
  accepting updates from the server.
- Duke and Ion Fury keep a departed player's body out of the match
  when a snapshot arrives during the disconnect.
- Browser games use the screen refresh timestamp for movement and aim.
  This smooths out strafing in a circle while turning, especially when
  multiplayer updates arrive partway through a frame.
- **Watch** and `--spectator host:port` connect straight to the server.
  Duke Nukem 3D and Atomic Edition previously played their opening
  movies before connecting, leaving the browser waiting for up to
  22 seconds in our tests.
- Players and spectators on 1.0.92 can join 1.0.89 servers.

## Also in 1.0.89

- Watch a live match in any supported game. Turn on **Spectator** in
  Multiplayer, launch with `--spectator host:port`, or type
  `spectate host:port` in the console at the main menu. On Build247,
  choose **Watch**.
- Switch players with the left and right arrows or the on-screen buttons.
  Tab hides the live bar. Esc or **Leave** returns to the menu. A viewer
  can wait in an empty room and stay connected across level changes.
- Each room has as many spectator places as player places. Viewers do
  not spawn, vote, appear on the scoreboard or hold up a level change.
  Redneck Rampage keeps password-protected matches private.
- Vienna now has room for 4 players in Shadow Warrior shareware, 16 in
  Redneck Rampage and 8 in each other game. The dedicated host has a
  separate slot.
- Slow mouse turns while strafing are smoother in multiplayer. The
  camera keeps fine turn increments between game ticks.
- All games now show a compact list of active players and scores at
  the top right. Chat wraps clear of the list.
- Deathmatch and team deathmatch start each life and each map with
  the intended equipment. This includes PowerSlave maps in campaign
  slots, Blood level exits and Ion Fury's alternate ammo and pockets.
- PowerSlave respawn ankhs spin in place over the pickup. Berry twigs
  now grow back when item respawn is enabled. All weapons, supplies and
  ammo amounts on Vienna's three maps match the shareware game.
- Redneck Rampage keeps stacked rooms consistent on clients and
  spectators. Reconnecting to a server by address is more reliable.
- Blood accepts `-noinstancechecking` when you start a player or
  spectator alongside a dedicated server on the same Windows PC.

**Use 1.0.89 or later for both the server and the clients.** The extra
slots changed the multiplayer protocol. Use the same game edition and
mods when watching a match.

## Also in 1.0.85

- In Shadow Warrior multiplayer, the camera follows the toy car you are
  steering. Its body and attachments move together. Breaking a lamp no
  longer brings it back for a few frames when debris takes its place.
- In the original Ion Fury, multiplayer weapon sway keeps subpixel motion.
  Intact windows use the installed glass artwork and shatter when shot.
- In Duke, impact smoke stays where the bullet struck while a train moves.
  Shots through a window still leave smoke on the tunnel wall.
- Disconnects no longer play a death sound or spray blood. Leaving a
  dedicated match also preserves the inputs of the other players.
- PowerSlave starts with the crosshair on. Scroll up for the next weapon
  and down for the previous one. Custom bindings and saved crosshair
  settings are preserved. A long packet delay no longer restarts the
  cobra staff's rattle.

## Also in 1.0.84

- In Shadow Warrior multiplayer, the inventory opens on the first press
  and stays on the item you chose while waiting for the server. A slow
  frame or a delayed packet no longer makes the selection flicker or
  counts a held key twice.

## Also in 1.0.83

- PowerSlave keeps the weapon swing steady walking up and down stairs in
  multiplayer. The cobra staff kicks when it fires and its rattle stops
  when the projectile hits.
- You can reconnect after closing the game during a world download. The
  server restarts the transfer for the new connection. This also fixes a
  PowerSlave server crash during a reconnect at level start.

## Also in 1.0.82

- Import an edited skin ZIP, BMP or ART from player settings in any game.
  Drop a skin or a player config into a running game, including during
  multiplayer. Build247 can open the selected game's settings directly.
- Menu entries activate on release with a mouse or touchscreen. Drag off
  the entry to cancel. Sliders still track the pointer while dragging.
  Android touchpads keep horizontal and vertical aim aligned with the screen.
- Multiplayer level changes show the map name and a progress bar. Downloads
  report speed and an estimated time remaining as data arrives.
- Multiplayer riders keep their eye height on elevators. In Duke and Redneck
  the rider, pickups, respawn markers and shots travel with the train.
- Ion Fury and Aftershock use the local player's movement for weapon bobbing.
  Base Ion Fury also shows shotgun and other bullet trails at firing time.
- Fixed Duke's idle voice playing on join and the second inventory bar in
  Shadow Warrior. Predicted pickup notices check the player's visible
  position. PowerSlave's circle stays under the player's feet.
- Public servers can opt into listing connected names in the lobby with
  `NNB_LOBBY_ROSTER=1`. Build247 shows each server's roster when you hover
  over or focus its Multiplayer button.

## Also in 1.0.81

- PowerSlave players can respawn after a weapon kill. An ordinary death
  could select the mummy weapon and leave the player stuck. The killer
  now gets the point, including when a flamethrower victim dies from
  lingering fire.
- PowerSlave has a Settings menu for game and HUD options, key bindings,
  mouse and controller input, video, display, sound and player setup.
  Settings stay connected during multiplayer, including while rebinding keys.
- Shadow Warrior predicts weapon switches immediately. Pickup notices
  last as long as in single player and the green flash uses the same intensity.
- Duke's rocket smoke follows the missile through corrections and Blood's
  alternate napalm shot splits at the right point in its flight.
- Ion Fury waits for a confirmed player hit before showing blood and
  stops repeating the status bar message on incoming game updates.
- All games recover movement more reliably after a long network stall.
  Dedicated servers leave the server connection out of player counts.
  Open the console to review multiplayer messages.
- Choose a built-in or custom skin in Multiplayer, with `skin` in the
  console or with `--skin` on startup. Create an editable skin template
  from the menu, with `skintemplate` or with `--skin-template`.
  The web client downloads the template as a ZIP file.

## Also in 1.0.80

- Fixed a missed Escape tap that could leave a multiplayer menu open
  and block movement after a slow frame. All games now register the
  tap even if the player releases Escape before the next picture.

## Also in 1.0.79

- Fixed a brief reversal of Shadow Warrior throwing stars when the
  server moves a delayed throw to a different tick. The stars keep
  moving from the time the shooter first saw them leave the hand.
- A predicted missile that reaches a nearby wall before its first
  movement update now stays at the wall. A slow frame no longer
  sends it back to the launch point.

## Also in 1.0.78

- Multiplayer rockets and thrown weapons keep their launch position when
  a slow frame or state update skips the original firing tick. A delayed
  input can move a shot to a later tick without restarting its flight.
- Duke RPG smoke follows the rocket on screen. Receiving a snapshot
  during a shot no longer adds a second copy of the same puff.
- Fixed a Blood rocket jumping back toward the player at a linked
  ceiling. The client checks the flight in both rooms.
- Shadow Warrior stars now follow the same movement schedule as the
  game, including throws made just after the missile update.

## Also in 1.0.77

- Fixed a script error when a dedicated server changes maps in Ion Fury
  and Aftershock. A screen sound still counts in the simulation. Only a
  viewer with a player slot needs the playback event.

## Also in 1.0.76

- A player leaving during a join no longer cancels the game state
  download in Duke Nukem 3D, Ion Fury, Aftershock, NAM or WWII GI.
  The newcomer replays departures in order as the match continues.
- In those games, a kick or ban takes you back to the menu with
  the reason. A server closing the connection during a join also
  returns you to the menu promptly, including in Shadow Warrior
  and PowerSlave.
- Fixed game file detection on 32-bit Linux and a crash on 32-bit
  ARM when reading archive entries at odd byte offsets.

## Also in 1.0.75

- Redneck Rampage, Route 66 and Rides Again use the correct weapon
  pickups for death drops. The compact weapon view and the icons over
  other players use the same artwork.
- Dynamite collected from a fallen player no longer creates a new
  respawn point. Dynamite placed on the map keeps its respawn timer.

## Also in 1.0.74

- Across all games, a late network update no longer pulls the camera
  back before the next simulation tick. Other players move more
  smoothly when several updates arrive together, especially as they stop.
- Running into another player now gives a smoother stop. Shadow Warrior
  and Redneck Rampage also recheck your pending moves when someone
  steps into your path.
- Shadow Warrior gives joining co-op players a separate start on maps
  that have multiplayer starts but lack extra co-op starts.
- Shadow Warrior and PowerSlave verify the host's map before play.
  PowerSlave starts on the host's chosen level even when the client
  selected a different one. Shadow Warrior can join a host whose map
  lives deep in a folder, including hosts running 1.0.73.
- Blood, Shadow Warrior and PowerSlave accept game files only from
  the host. A slow PowerSlave download can finish while it is still
  making progress.

## Also in 1.0.73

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

Network protocol 22 stays compatible with 1.0.69 through 1.0.77.
Update both the server and clients for all of these fixes.
