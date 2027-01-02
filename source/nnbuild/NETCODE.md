# NNBuild Multiplayer / Netcode

NNBuild is a NetDuke32 (EDuke32-family) fork. Multiplayer uses the classic
**mmulti** master/slave UDP transport. Every computer runs the game from the
shared inputs (a **deterministic** simulation), and since 1.0.39 the **host's
state is the truth**: a player whose game differs from the host's, or falls
behind, is given the host's state and takes it in place (§4a). This document
captures the architecture and the notable fixes so the netcode can be worked
on without reintroducing desyncs. A desync no longer breaks a match, but each
one costs a repair: keep them at zero.

---

## 0. The golden rule: determinism

Every machine runs the **identical** simulation, tick for tick, from the shared
input stream. Any divergence in game state, the RNG, actor spawning, or sprite
allocation order between machines is a **desync**.

- Sync is verified every tick by a CRC over positions, angles, health and the
  RNG streams (`sync.cpp` / `Net_GetSyncStat`). **`Desynchronized!` / `Out Of
  Sync` in the logs is the authoritative failure signal.** (Since 1.0.39 the
  player is then repaired from the host's state, §4a, and plays on; the line
  still means something made the two games differ, which is a bug to find.)
- The per-tick counter is **`movefifoplc`** (monotonic; incremented once per
  `G_DoMoveThings()` in `game.cpp`). All machines process the same ticks in the
  same order.
- To change world state mid-game you must apply the change **identically on
  every machine at the same `movefifoplc` tick**. A host-only mutation (spawn,
  kill, teleport) that peers don't replay at the same tick **will** desync.
- `krand()` (`randomseed`) is the synced game RNG. Anything that consumes it
  must consume it the same number of times on every machine. `wrand()` is a
  *non*-synced RNG for host-only choices (e.g. which map to rotate to) whose
  result is then broadcast.
- After a join, `g_syncCheckStartTick = MOVEFIFOSIZ` opens a grace window so
  in-flight packets stamped with the old tick numbering don't false-positive the
  detector.

**What belongs to one computer (Duke runtime, Ion Fury above all).** A CON
script can read things that differ between the computers of a match: which
player is "me", the clock, the screen and camera, the weapon as drawn, whether
a sound is playing, whether the menu is open. Read by the game logic, they make
each computer play the game differently. Ion Fury's scripts, written for one
player, do this all the time. So in a network game, while the **game logic**
runs (`VM_InGameLogic`, gamevars.cpp: actor code, and every event but the
drawing, menu, sound and prediction ones, `VM_EventIsLocal`):

- the `GAMEVAR_SYNCCHECK` system variables read as values every computer agrees
  on (`Gv_SimValue`): `myconnectindex`/`screenpeek` are the player the script is
  working for (the actor's nearest player, the sprite's when the script chose
  one, else `connecthead`), `totalclock` is `lockclock`, the screen is 320x200,
  the camera and `my*` values are that player's; `weaponcount` is that
  player's own (`g_simKb`, set to its `kickback_pic` as each tick starts, as
  single player's drawing leaves the global), and writes to it, `add`/`sub`
  and the other operators included, go there (Ion Fury's chaingun counts its
  spin with it);
- `player[].gm` reads without `MODE_MENU` and `MODE_TYPE`;
- sound queries (`ifactorsound`, `ifsound`, `soundonce`, `stopsound`,
  `ifnosounds`) answer from the game logic's own record (sounds.cpp,
  `S_SimSound*`): a sound the game logic started plays for its file's length
  (Ogg: last granule over the rate; looping ones until stopped), counted in
  `lockclock`; the record travels in the late-join snapshot after the game
  variables. It must be the same on every computer, so: a sound is recorded
  before the prediction's check (a player's own computer skips the sound
  itself, played already by its prediction, and used to skip the record with
  it); a sound only one computer hears (`globalsound`, and the C code's
  `snum == screenpeek` sounds) is recorded on every computer and played on
  that one (`S_PlayViewerSound`); stopping a sound's voices to start it again
  (`S_PlaySound3D`, by this computer's sound card) leaves the record alone;
  and the ambient sounds (`MUSICANDSFX`, heard from this computer's viewer)
  stay out of it. Before 1.0.34 the record drifted apart within a second of
  firing, and Ion Fury's weapon and spark scripts, which ask it, then played
  differently: a bullet hole more on the server than on the shooter's
  computer, and the next shot's random numbers parted (a lost sync, mostly
  seen in the web build);
- `rendmode` reads 0 (Ion Fury's ladder sets the view pitch, which aims, by
  it) and `htdispicnum` reads the sprite's own tile (the drawing writes the
  tile it drew there);
- the drawing of a frame (`G_DrawFrame`) and every local event put the game's
  random numbers (`randomseed`, `g_random`, `g_globalRandom`) back as they
  found them;
- a script's `save`/`savenn` does nothing (Ion Fury autosaves at every level
  start; in a network game that made every computer save the match);
- a player whose health, armour and ammo caps were never set (CON sets player
  0's only) takes `connecthead`'s at level start (`P_InheritPlayerCaps`), as a
  late joiner does;
- the variables Ion Fury keeps one player's state in (damage seen, screen
  shake, the weapon's state, buttons held), shared by every player in its
  scripts, are each player's own (`GAMEVAR_EACHPLAYER`, `Gv_EachPlayerVar`,
  gamevars.cpp; found by reading the scripts: the shared variables only the
  player's own code writes, and a few more). Code run for no player (the
  world, level start) writes every player's and reads the first player's.
  Shared, every player's code overwrote the others': the "just hurt" check
  fired every tick (red screen, shaking), and a held button counted down once
  per player;
- so are its three player arrays (`GAMEARRAY_EACHPLAYER`: the Loverboy's
  locked targets, the item pocket, dialog lines), one block per player and one
  for the local player's prediction; shared, any player not aiming emptied the
  targets every tick and the Loverboy's burst never fired;
- Ion Fury draws the local player from the game's own state, the prediction
  giving only where it stands and looks (`Net_BeginFuryDraw`, net_predict.cpp):
  the prediction does not run its player script, where most of its weapon
  logic is, and its drawing code keeps values from frame to frame in game
  variables, which the prediction's copy reset every tick (the baton shook).
  The drawing gets a copy of the game variables that keeps what the drawing
  changed until the game changes it, and nothing it writes reaches the game.
  Arrays are not copied: the few the drawing events write are marked
  (`Gv_NoteArrayWrite`, "Net: the drawing code writes the array ..." once in
  the log) and are this computer's own; the host's states leave them as they
  are (`Net_ResyncLoad`). Ion Fury's list of messages on screen,
  `display_quote`, is filled by a drawing event and counted down by
  `EVENT_WORLD`, a tick of the match: taken from a host that draws nothing,
  ten times a second, every message was gone a tenth of a second after it
  came (1.0.61). `gamestate` (its progress file) is the other;
- Ion Fury's messages: the script puts a message in its list only when it
  sees it with 99 ticks or more left, so one new to this computer's drawing
  is given with 99 at least (a frame after two ticks lost it). The zero-ping
  message of a run goes into the list at once, and the match's own, when a
  run gave it first, does not go in again (`Net_FuryQuoteForList`;
  `NNB_TESTQUOTE=<quote>` on every computer of the match gives a player that
  message as it starts a jump; with `NNB_TESTJUMP` and `NNB_FIRELOG=1`, "list
  message" lines say which went in). The multiplayer messages start below the list
  (`G_FuryMessageListBottom`): drawn in the same corner, a player who joined
  read neither;
- per-actor game variables are copied for the prediction only when it writes
  them (1.0.21): copying Ion Fury's ~550 of them for every sprite slot each
  tick cost 30-60 MB a tick. While the predicted pointers are in use
  (prediction and drawing), every write to one goes through `GV_ACTOR_WRITE`
  (gamevars.h); the first write to a variable in a tick copies its whole array
  and points the variable at the copy, which it uses whenever the predicted
  pointers are in use until `Net_ResetPredictionData`. Usually no variable is
  written. (1.0.20 logged single values instead; a busy browser frame logged
  millions and the page ran out of memory on joining.) A new write path for
  per-actor variables must call `GV_ACTOR_WRITE`, or the prediction changes
  the game;
- the prediction does not run Ion Fury's player script (actor APLAYER), and
  that script changes the jump every tick: it ends the lift at counter 720,
  dips the player on landing (`p_need_land_z`), starts a hop on landing with
  jump held and a jump just after leaving an edge (`fix_jump_physics`), pushes
  the player off the ceiling and sets `autostep`. `Net_PredictFuryPlayerScript`
  (net_predict.cpp) applies those rules to the predicted player after each
  predicted tick (1.0.22), with the prediction's own copies of the per-player
  variables; jumps were shown too high and pulled back every tick. Measure
  with `NNB_FPSLOG=1` ("re-predicted z up to": how far a correction moved the
  view) and the test hooks `NNB_TESTJUMP=<ticks>` and `NNB_TESTWALK=1`
  (player.cpp), over a delayed link (tests/sw/udp_delay.py). Also its drag
  (1.0.61): `p_lastxv`/`p_lastyv` (one pair for each player, as the variables
  of `g_furyEachPlayerVars` are) take the velocity in when 0, then take a
  sixteenth of it off, a 256th, ... and start again; left out, the predicted
  velocity was up to 6% too high every few ticks while the player sped up,
  and the view was put back by up to 170 units each time (Ion Fury moved in
  fits). The Electrifryer's swing too (1.0.61): under 16 its script adds
  2 or 3 to `kickback_pic` a tick besides the game's 1 (`baton_next`, 8 or
  15 while it swings); the prediction's 1 a tick gave the run boost over 10
  six ticks late, and the view was put back at every swing while running
  (ticks off 45 of 300 → 10, 9 units on average → 1). Not predicted: the
  other counting in the weapon scripts (the revolver's goes up four a tick
  while it reloads, the swing's later jumps to 54 and 25), none of which
  moves the player. `NNB_PREDLOG=1` (Duke and Ion Fury) lists every value of
  the player the prediction had otherwise than the match after one tick
  ("differs"), each correction of the view with where it was ("moved"), and
  every 300 ticks how far the place first predicted for a tick (eight or so
  ahead: what was shown) was from the match's ("summary";
  `goal-1220/pred/predsum.py` adds them up);
- a sound a packet sets off as it arrives (chat, a server line) stays out of
  the sound record, even when packets are read during a tick
  (`g_nnbLocalDepth`, `Net_ParsePackets`).

Also found with Ion Fury, true for every game on this runtime:

- **Projectile defaults after a load.** A saved game (and so the late-join
  snapshot) holds the script-defined projectiles as they are, not their
  defaults, which every new level copies back over them. Loading left the
  defaults empty, so on a player who had joined mid-match every scripted
  projectile did nothing after the next level change. The defaults, which come
  from the program's own CON, are kept across the load
  (`sv_keepProjectileDefaults`, savegame.cpp).
- **Chat and the player list** stay defined when a game's CON or `keyconfig`
  removes them (Ion Fury removes both).
- **`--headless` skips the intro** (`g_noLogo`): Ion Fury's logos held a
  headless server for about 40 s before its level loaded.

Nothing of this applies to a game for one player.

**Determinism test hooks:** `NETDUKE_SYNCDUMP=1` writes `syncdump-<pid>.txt`
(appended to, so a player that reconnects keeps its first session).
`NNB_SYNCLOG=1` logs every sync value computed and checked (`synclog-<pid>.txt`).
`NNB_TICKTRACE=0` writes every event and actor run of every game tick with the
random seed before and after (`ticktrace-<pid>-<start>-<n>.txt`, a new file each
time the tick count starts again); `NNB_TICKTRACE_SPRITE=<i>`,
`NNB_TICKTRACE_PIC=<tile>` and `NNB_TICKTRACE_EVENT=<id>` add every CON
instruction run for that sprite, tile or event. Two machines' files of one
session compare tick by tick (the prediction is left out). `NNB_SIMVARLOG=1`
logs a local value read by the game logic, and an event outside the tick that
moves the random numbers or a player's data.
`NNB_LJDUMP=1` writes `ljdump-<pid>.txt`: every player field by its script
name, `g_player[]` (weapon order, colour, team), the game variables, at a
late-join spawn and every 8 ticks; host and joiner lines for a tick should be
equal (`Net_DebugStateDump`, gamestructures.cpp).
`NETDUKE_SYNCDUMP=2` adds the `STAT_MISC` sprites (which the checks leave out)
to each line; `=3` adds a fingerprint of them, the deletion queue's position,
and the record of sounds (count, fingerprint and entries `sprite:sound:end`).
`NNB_TICKRING=<n>` keeps the last n ticks' trace (as `NNB_TICKTRACE=0`) in
memory and writes it to `ticktrace-ring-<pid>.txt` when a sync check fails: for
the web build, whose page reloads (and loses its files) on a lost sync, stream
the files to the console while it runs. `NNB_STATELEAK=1` logs any game state
the drawing of a frame changed, `=2` the prediction, `=3` both (game.cpp).
`NNB_TESTFIRE=1` holds fire for a second in every two (player.cpp), with
`NNB_TESTWALK=1` for a player that walks and shoots.

---

## 1. mmulti transport (`source/build/src/mmulti.cpp`, on enet)

mmulti gives Duke Nukem 3D, Shadow Warrior and Exhumed numbered player slots
and, per slot, **reliable messages delivered in the order they were sent**. Its
API (`mmulti.h`) is the one the games have always used. Since release 1.0.7 it
runs on **enet** (`source/build/include/enet.h`, the library Blood and Redneck
Rampage play over) instead of its own acknowledgement and resend scheme
(`icnt0/ocnt0/ocnt1`, `ipak/opak[512]`, the `0xaa/0xab` datagrams); that code is
gone, and git history keeps it.

**How it maps onto enet**

- One `ENetHost` per program, bound to the game port (`/p`, default 23513), on
  enet's dual-stack IPv6 socket. A player in a host-and-players match takes
  another port when its own is taken; a host and a peer-to-peer player cannot.
- Each slot is one `ENetPeer` (`slotpeer[]`). `peerslot[]` maps back.
  Tick inputs and control messages stay in order on reliable channel 0.
  Channel 1 carries unsequenced snapshots. Channel 2 carries reliable
  state stream keys when both peers support it.
  The first byte says what follows: `MSG_GAME` (the game's message) or
  `MSG_CONTROL` (mmulti's own). enet cuts a message larger than a datagram into
  pieces and puts it together again; a message may be up to `MAXPAKSIZ` (8192).
- The host's MTU is `NET_MTU` = **1200** (the web build's 1099): many internet
  paths drop IP fragments, and one measured path lost every datagram above
  about 1400 bytes. 1200 fits the smallest IPv6 path MTU (1280) with headers.
  Two changes to the vendored `enet.h` go with it: a host never takes a
  connection MTU above its own (`enet_protocol_handle_connect`; the peers' MTU
  is also set again after `nethost->mtu` changes, since `enet_host_create`
  gave them the default 1400, which once made every message larger than 1200
  bytes vanish), and enet reads datagrams into its whole 4 KB buffer instead of
  `host->mtu` bytes (a WebTransport opening packet of 1200 bytes and more on
  the same socket arrived cut short).
- The mmulti transport enables ENet's CRC32 checksum, seeded with the
  connection ID. Across all transports the host also chooses a session ID
  unused by any live connection to the same address, port and remote peer
  number. A new process often reuses peer zero before the old one times
  out. Even a disconnect for that old peer must stay in its own session.
  Blood and Redneck Rampage retire the old player through normal match
  inputs before admitting the new one. See `tests/statestream/reconnect.cpp`
  and the `REJOIN_WAIT=0` tests.
- enet's throttle is told never to slow down (deceleration 0): a late join's
  state or a mod file has to arrive in seconds on a line that loses and
  reorders packets, and the games send little otherwise. enet's in-flight
  window (64 KB per round trip) paces large transfers.
- The shared transport allows 60–120 s for loading and joining. During play
  the Duke family, Shadow Warrior and PowerSlave return to the menu after
  eight seconds without a game packet from the host. A gap of over a second
  in the client's own event loop restarts that clock. Redneck Rampage uses
  six seconds during play, including after a snapshot join. Blood uses five.
  A clean server stop sends a reason immediately, including to queued peers.
  ENet preserves the timeout event type even when a game services the socket
  and reads events in separate calls.
- **Early copies of small reliable packets** (1.0.40,
  `enet_protocol_send_reliable_copies` in `enet.h`; every game, also the two
  that talk to enet themselves). A reliable packet that gets lost was sent
  again when its time-out ran out: the round trip plus four times its
  variance, 150 to 400 ms on an ordinary line, and everything behind it on the
  channel waited. The tick inputs travel this way, so one lost datagram was a
  freeze of a quarter of a second for that player, and its inputs reached the
  host in bursts. Now a reliable packet of at most 512 bytes that has not been
  acknowledged goes out **again before anybody can know it was lost**: with the
  next datagram to that peer (15 ms after it at the earliest), or alone after
  40 ms, and once more the same way. A lost datagram costs the time to the
  next one, a tick. It is what "send the last three inputs with every input"
  does in other games, done once in the transport for everything small that
  must arrive. Only the sender changed (the receiver drops and acknowledges a
  packet it has, as enet always did; the round trip is measured per datagram),
  so old and new programs talk to each other. Large packets (a state, a file)
  are not copied, and at most 32 KB a second of copies go to one peer. On a
  line with a round trip under 15 ms acknowledgements come first and nothing
  is copied; otherwise it is about 60 small packets a second each way, 2 to
  4 KB. `NNB_NET_COPIES=<n>` in the environment sets the number of copies (0:
  enet as it was), and `NNB_STREAMLOG=1` counts them ("Net: ... sent again
  early"). Measured with `tests/lagcomp/run.sh` at 60 ms each way: with 3%
  loss and 20 ms jitter a shooter's view was 10.3 to 10.9 ticks old without
  the copies and 8.4 to 8.5 with them (6 on a clean line); with 8% loss 12.1
  and 8.6, and the share of its shots that hit went from 49% to 84%.

**Joining (host and players, `/n0`).** The player connects with connect data
`"NB"` (`CONNECT_MAGIC`), `MMULTI_PROTOCOL` and `0xff`. On enet's connect event
the host chooses the slot exactly as the old `0xaa` handling did
(`net_tryassign`): the ban check (`mmulti_setcallbacks`), the slot this address
already holds before a free one, else the first free one. A full host queues
new arrivals in order (`PEER_PENDING`) and checks for free places every 250 ms.
An optional `MSG_CONTROL CTRL_QUEUE [position]` reports a change of position.
Older clients ignore it. A queued client stops requesting NAT punches and
keeps its place past the normal connection timeout. While the host gathers
the initial players, `MSG_CONTROL CTRL_WAIT` reserves each slot and shows a
cancellable wait. If someone leaves, the host releases the slot immediately.
Clients start their content and roster timers only when the host reaches
its requested starting count. On admission, the host
sends `MSG_CONTROL CTRL_ASSIGN [slot][player count][protocol]` before any
game packets on the same reliable channel. The player is
`netready` when it has it. A slot count up to and including `MAXPLAYERS` (16) is
accepted: a match may use every slot.

- **Reconnect-notify:** a new connection from the address of a player already
  in the match (its program started again) calls the reconnect callback. When
  that returns nonzero the game drops the old slot, and the new connection
  waits for that removal. PowerSlave uses `mmulti_retireonreconnect` to
  schedule the same removal as a disconnect. The host holds the slot until
  the tick that retires the player. A queued connection can then take it
  and receive a fresh roster and snapshot. A zero return lets the new
  connection take over immediately.
- A host refuses a different `MMULTI_PROTOCOL` with `DISC_VERSION`; the player
  shows "The server runs another version of NNBuild."
  (`mmulti_connecterror()`, which the games' connect loops check).
- `mmulti_dropslot(slot)` lets the slot's connection go (`enet_peer_disconnect_later`:
  what was already given to enet, such as a kick's reason, still goes out),
  throws away what had arrived from it and empties the slot. It must run
  whenever a player leaves, including a **clean** quit (see §3).
- `mmulti_slotgone(slot)`: enet reported the connection ended: at once for a
  browser player whose page closed it, otherwise after enet's long timeout.
- `mmulti_setextraslot(slot)` lets `mmulti_getpacket` hand out the messages of
  a slot that is not in the connect list yet (a late joiner during the
  transfer); messages of other slots outside the list wait in `slotin[]`.
- `mmulti_getoutputcirclesize()`: messages given to enet and not yet
  acknowledged, for the busiest peer (counted with each packet's free callback;
  messages waiting for a connection to open count too). Senders of large
  transfers keep it bounded with `mmulti_drainoutput` (Duke's
  `Net_DrainReliableWindow`, SW's `LJ_WINDOW`, Exhumed's window), though enet
  has no 512-entry ring to overflow any more.
- A message goes on the wire at once unless the last datagrams left less than
  `1000/packetrate` ms ago (console `packetrate`, default 250); then it goes
  with the next `mmulti_getpacket`, which services enet.

**Peer-to-peer (`/n1`).** Every player knows every address and its own slot from
the command line. Each connects to the players **before** it in the order (so
everyone to slot 0) with its slot in the connect data, and sends a hole-punch
datagram once a second to those after it until they have connected. A player
takes an incoming connection for the slot it names when the address matches the
listed one (with `-stun`, `natfree`, the port may differ). Slot 0 assigns as a
host does (`CTRL_ASSIGN`) and starts when every slot is connected. Messages for
a player whose connection is not open yet wait in `slotout[]`.

**Outside enet, on the same socket** (`net_intercept`, enet's intercept
callback, sees every datagram first):

- `MMULTI_PROBE_QUERY` (8 bytes, the lobby's "are you there?") is answered with
  the 9-byte `MMULTI_PROBE_REPLY` as always; a 9-byte question (the 8 and
  `MMULTI_PROTOCOL`) gets 10 bytes, the last being the host's protocol. Only the
  host answers; no slot is used.
- `"NBPH"` hole-punches and `"NBMS"` lobby messages are dropped.
  `mmulti_punchto_str` and `mmulti_sendraw_str` send from enet's socket
  (`enet_socket_send`), so the lobby still sees the real game endpoint.
- **Older releases (up to 1.0.6).** They speak the old protocol, which enet
  cannot read. A host recognises an old player's `0xaa` (9 bytes, valid CRC16)
  and answers in the old format: an `0xab` ("player 1 of 2") and one old-format
  datagram carrying the game's message as the first of the host's stream
  (`mmulti_setlegacyreject`): Duke a `PACKET_TYPE_VERSION` with another version,
  which stops the old program with "You cannot play with different versions of
  NNBuild!"; Shadow Warrior an `LJ_ANNOUNCE` with an unknown snapshot format
  ("the host runs another build or other game data"); Exhumed, which has no
  such message, a server line saying to update; it gives up waiting for the
  match's roster after 15 s and carries on at its title screen. (Checked with
  1.0.6 under Xvfb. Without a display, SDL's dummy video driver, the Exhumed
  title screen crashes in either release, network or not: not this.) The
  other way round, a new player asks an old host the probe both ways while it
  connects: an old host answers only the 8-byte one, and after six such answers
  with no enet connection the player stops with "The server runs an older
  version of NNBuild."

`NNB_MMDEBUG=1` logs enet's connection events and, from oldnet, each slot's
state once a second (`mmulti_logslotstate`: round trip, messages in flight,
waiting, unread, packets lost).

---

## 1a. Starting together on a level (`Net_WaitForHostStart`)

When a host is started with a level (`-v`/`-l`) and all players are in from the
start, only the host starts the match. Its settings tell the other players that
it will (`ud.warp_on`), and they enter the level when its `NEW_GAME` message
arrives.

The host sends `NEW_GAME` only after it has opened its window and its sound
device. A player can be through the same steps sooner. Such a player must not
enter the game loop: without a level the first frame uses prediction pointers
that nothing has set up, and the game crashes. The player waits in
`Net_WaitForHostStart()` instead, which shows WAITING FOR PLAYERS until the
message has entered the level.

This does not show with two copies on one computer. There the host's last
"ready" and its `NEW_GAME` leave in one packet (the transport holds a message
back when it has just sent another to the same peer), so the player is still
inside the ready barrier when the level arrives. A Windows host, whose tick
counter is coarse, sends the "ready" at once and the `NEW_GAME` later. To get
that timing in a test, pump the host's network right after its ready barrier
and delay its window.

---

## 2. Late join (`Net_MasterCheckLateJoin` / `Net_LateJoinCatchUp`)

A client may join a match already in progress. Since 1.0.28 (protocol 10)
the match **goes on** while it does; it stops only at the end, for about a
round trip. (Before, it froze from the handshake to the end: 6.6 s on the
Vienna Ion Fury server, most of it the joiner loading the game.)

1. Master notices an empty slot completed the handshake (`!connected &&
   mmulti_slotconnected`) and offers the startup packs; the match runs on.
2. The joiner checks the local file size and CRC before requesting any bytes,
   mounts the packs, compiles CON and loads art, then sends `LATEJOIN_READY`
   from its main loop.
3. The master sends the current user map and the other players' info. Its
   waits for the joiner's answers keep the match going
   (`G_PumpMatchDuringTransfer`: inputs relayed and due ticks run, only while
   `g_pumpMatchDuringTransfer` is set around those two transfers; pumping from
   inside packet parsing re-entered the parser and froze the host for 45 s).
4. The master writes the state at the tick it has simulated to, T0
   (`Net_BuildLateJoinState`: savegame, RNG, `TICK`), without stopping, and
   sends it in `SNAPSHOT_CHUNK`s a few a frame (at most 192 in flight). From
   T0 on it sends the joiner every player's input for each tick it broadcasts
   (`LATEJOIN_INPUTS`, full values, 8 ticks a message) and the world changes it
   schedules (`HOST_EVENT`).
5. The joiner loads the state (`Net_LoadLateJoinState`, `g_netLateJoiner` 3),
   keeps the state's roster and tick numbering, and simulates the ticks whose
   input has come, up to 40 ms a frame (`Net_LateJoinCatchUp` from
   `G_MoveLoop`; sound off, a loading screen), reporting its tick
   (`LATEJOIN_CAUGHTUP`).
6. When it is at most 6 ticks behind, the master stops the input flow
   (`g_lateJoinFreeze`) at the last tick it sent, T; peers stop there by
   themselves. Once the joiner reports T, the master broadcasts `LATEJOIN_GO`
   (slot, roster mask, RNG seeds, input epoch, T) and integrates and spawns
   it; peers drain to T and do the same; the joiner, at T, checks its RNG
   against the GO's (a mismatch is logged as out of sync) and does the same.
7. All meet at the `Net_WaitForPlayers` ready barrier (`playerreadyflag`).
   The host logs how long the match stopped ("the match stopped for N ms").

**No stop at all (1.0.60, protocol 20, async matches; `--lockstep` keeps the
stop above).** Steps 6 and 7 are gone: nobody waits for the newcomer. The host
writes the state at a tick and names the tick at which the newcomer comes in,
one it has not yet sent (Duke and Ion Fury `movefifosendplc`); every machine
takes the newcomer into the match right before it runs that tick (Duke
`oldnet.cpp`, RR `net.cpp`, SW `latejoin.cpp` `HostTakeInNoStop` /
`SW_NetBeforeTick`, Blood `network.cpp`, PowerSlave `nnbnet.cpp`
`ExNet_NoStopAdmit` / `ExNet_NoStopEnter`). The newcomer holds the host's tick
packets that come while it loads (`s_heldTicks`, and its state stream packets,
`s_heldStream`, in RR and Blood; Blood reads no packet while `gNetJoining`) and
plays them after the load. Its inputs are numbered from the come-in tick, on
the host (`NNB_AsyncArrived` from there) and on the newcomer alike (RR and Duke
step the input clock back by the held ticks): numbered from the tick the state
was taken, every later input of the newcomer's was filed a few ticks wrong and
played before its own prediction did (Blood's crouch jumped). An async host
keeps no buffer of ticks in Duke, RR and SW (it drew its own player from the
prediction a tick ahead, and lost a tick of view at every leave). PowerSlave's
late-join state has `RWND` (lag compensation's record) and `RSPN`
(`--respawn`); test with `jl-exhumed.sh`-style runs: host and a first player,
that player quits, a second joins into the freed slot. `tests/sw/udp_delay.py`
`UDP_STALL=<every ms>:<ms>` holds the line now and then.

The state stream (§4b) waits for the newcomer's own first input
(`NNB_StreamHostNewcomer` when the host names it, `NNB_StreamHostHeard` at
every input that comes, in all six games). In 1.0.60 the host sent it the
stream's key as soon as it was in the host's list, while the newcomer was
still loading the state it came in with; that load drops the pieces of a key
that came before it (`NNB_ResyncPlayerNewCount`), so over a line that loses
packets, where the key was still on its way then, it never came whole and the
newcomer had no stream until the host sent the key again eight seconds later
(Blood: "never answered the key it was sent", `tests/statestream/run.sh blood
clean` with `LINK="60 2 20"`).

**What the catch-up needs that the old join did not.** The joiner now runs
game ticks on the loaded state, so anything those ticks read that a load does
not restore has to match the host's (each of these desynced or crashed it):
`everyothertime` (walls animate and cyclers run on alternate ticks; a load
resets it, so it goes in the state's `TICK` section); `g_player[].connected`
(the per-player loops, `ALL_PLAYERS`, go by it: the joiner's own slot is
not in the match until the GO); the prediction's pointers to the game
variables (`Net_InitializePrediction` after the load: with the old ones,
each tick's prediction reset put Ion Fury's weapon variables back to empty
arrays); the game clock `lockclock` (a load resets the timers; the logic
reads it as `totalclock` and the record of sounds keeps each sound's end in
it, so with it at 0 Ion Fury's player script, asking whether a sound still
plays with `ifactorsound`, went another way: kept from the state while the
joiner catches up, reset by everyone at the GO). Likewise the ticks the host
runs while it waits on the newcomer (`G_PumpMatchDuringTransfer`) are often
inside packet reading, where a sound counts as this computer's
(`g_nnbLocalDepth`); the pump clears it, so those ticks' sounds go in the
record as on every other machine. Sync checks start only 256 ticks after a
join, so a joiner that went its own way is caught late, often after the next
join. Test: `tests/duke/rejoin.sh` with `DUKE_KEEP=1` and
`DUKE_DELAY=25`, Duke and
`DUKE_GAME=ionfury`; the joiner's log says "caught up on N ticks" and must not
say "our RNG ... (out of sync)".

Deterministic spawn: `P_SpawnLateJoiner` runs on master, joiner and peers at the
identical RNG state of tick T, so its `P_RandomSpawnPoint` (`krand()`) lands on the
same spot everywhere.

**What the snapshot does not carry.** The snapshot is a savegame, and a
savegame holds the saved settings, not what `G_EnterLevel` works out from them
at the start of a level. A joiner never runs that level start, so anything
worked out there has to be worked out again in `G_LoadPlayer`. The case that
bit: the weapon-stay bit in `Gametypes[]` comes from `ud.dmflags`
(`G_UpdateWeaponStay`). A joiner kept the table's built-in value, and the
first weapon it picked up vanished on its machine and stayed on the others
(`ifgotweaponce`): `Sync_Engine` and `Sync_Actors` at that tick. When a rule is
read from a table or a global that is filled at level start, check that a
loaded game fills it too.

The CON variable `gametype_flags` points into that table. Restore the
local script pointers first, then refresh them for the newly loaded mode.
Restoring them last reselected the previous mode's flags, so a client
joining co-op could see a Duke64 missile lock onto a teammate.

**What the other players chose.** Each player's name, options (colour, team,
skin) and weapon order are in `g_player[]`, not in the player structs, so they
are not in the snapshot either. A player sends them once, at its start, and the
master passes them on to whoever is connected then; a later joiner never got
them and kept zeros. The weapon order is game state: when a weapon runs dry,
`P_CheckWeapon` picks the next one by `g_player[].wchoice` (and a pick-up does
with `cl_weaponswitch` 4); a skin changes what a gibbed player leaves. A joiner
that had zeros took the knee where everyone else took the next gun, and lost
sync (`Sync_PlayerData`) the moment another player's weapon ran empty, often
right after a pick-up. So the master now sends the joiner every other present
player's name, options and weapon order (`Net_SendPlayerInfoTo`) just before
the snapshot, on the same ordered stream. Test: `tests/duke/rejoin.sh` with
`DUKE_KEEP=1`.

**A slot used before.** A joiner takes a slot an earlier player of the match
may have had; the player struct keeps that player's records, and the snapshot
carries them faithfully, so every machine agrees, but the new player inherits
them. `P_SpawnLateJoiner` clears what a level start clears: notably the list of
weapons taken in weapon-stay mode (`weaprecs`), which kept the new player from
picking up the earlier player's weapons, and once full, any weapon.

**Host commands that change the world** (`spawn`, `monsters`:
`Net_ScheduleHostEvent`) are sent to every peer with a tick a little ahead and
fire at that tick everywhere (`Net_RunHostEvents`). Events due at one tick fire
in the order the host scheduled them; the queue keeps that order. It used to be
compacted by moving its last entry into a hole, so the order of same-tick events
depended on what else was queued, and a peer (which still holds events the host
has fired) applied two spawns in the other order: different sprite numbers, lost
sync. The host also refuses an event when 128 are waiting, rather than sending
one it could not queue; a peer queues up to 1024.

---

## 3. Rejoin (leave + rejoin), reliability fixes

Making leave/rejoin work **every time, regardless of timing**, took four
independent fixes — the transport, the barrier, the quit path and the roster:

1. **Transport clamp** (§1) — stopped the stale-ack deadlock on same-slot
   rejoin. Since 1.0.7 enet's per-connection ids and checksum keep an old
   connection's datagrams apart from a new one's, so there is no clamp.
2. **Reconnect-notify** (§1) — the host re-admits a hard-killed client that
   connects again while its old slot is still live.
3. **Ready-barrier fast-exit** — `Net_WaitForPlayers` skips any slot already
   scheduled for removal (`g_pendingKickSlot`). Otherwise, if a client left
   while the host was in the barrier integrating it, the host sat out the full
   10 s timeout before it could re-admit — the joiner saw "waiting for the state
   snapshot" hang.
4. **Clean-quit slot reset** — a normal in-game quit reaches
   `Net_CheckPlayerQuit` (via the `SK_GAMEQUIT` sync bit) which cleared the
   game presence but **not** the mmulti slot. The host must `mmulti_dropslot`
   there, or `otherip` stays set (host immediately treats the stale connection
   as a late joiner) and the sequence counters stay high (the relaunched client
   deadlocks). The kill/crash path already reset via reconnect-notify; the clean
   path was the gap.
5. **`numplayers` stability** — on a late-join host, `Net_CheckPlayerQuit` must
   **not** decrement `numplayers`/`ud.multimode`. The slot stays reserved for a
   rejoin; nothing ever grows the count back, so after a few leave/rejoin cycles
   it fell below 2 and `Net_WaitForPlayers` early-returned — the host stopped
   the ready handshake and the next joiner hung forever on "WAITING FOR
   PLAYERS".

---

## 4. Async vs lockstep

The jitter buffer (`bufferjitter`, `Net_HandleInput`): the game runs up to
that many ticks behind this computer's own input, so that every player's input
for a tick is here when it runs. It aims at the worst lag of the last stretch
**plus one** (a player lagging `lag` ticks is covered by `lag + 1`), grows by
at least one tick when it is short, and shrinks a step at a time when it is
long. Until December 2026 it aimed at the lag itself and could not grow by a
single tick, so it stayed a tick short: on any uneven connection a tick waited
several times a second and other players and the world were drawn a tick back
and forward again (`tests/sw/prediction.sh duke` with `PR_JITTER=25`: from
3.3% of frames to 0.0%).

- **Lockstep** (`--lockstep`, `-lck`): every tick waits for all players'
  inputs. Sync-clean; slow clients stall everyone.
- **Async** (`--async`, `-as`; **every game's default since 1.0.38**, the
  host's choice, sent to the players with the rules): the host never waits.
  Input FIFO: `inputfifo[MOVEFIFOSIZ][MAXPLAYERS]`,
  `movefifoplc/movefifosendplc/movefifoend`.

### Host-controlled players

`--bots N` reserves slots 1 through N for the match. Slot 0 remains the
playing host or dedicated coordinator. Only the host sets `nnbots::count`.
The shared code in `source/build/src/nnbbrain.cpp` reads a view of the
current level and produces controls. Each game's input code converts them
into the same rows a person could send. Bot decisions use a separate random
sequence. Replays, joining clients and resimulations use the original rows
without running the decision code again.

Include bots in the active roster, scoring, snapshots and input history.
Exclude them from admission, peer timeouts and acknowledgement masks with
`nnbots::controls(slot)` or `nnbots::mask()`. A bot cannot acknowledge a
level change or a freeze. The bot count in the ping table is for display
only. A level change resets navigation and aim with `nnbots::reset()`.
Disconnecting ends ownership with `nnbots::leave()`. See the
[bot match checks](../../tests/bots/README.md) for reproduction commands.

### Async in detail (`source/glue/nnbasync.h`, every game)

The shared rules live in `nnbasync.h`; each game wires them into its own
input FIFO (Duke `oldnet.cpp`, RR `net.cpp`, SW `network.cpp`, Blood
`network.cpp`, Exhumed `nnbnet.cpp`).

- **Numbering.** A player's inputs are numbered from the start of the count of
  ticks (a level, a player taken in); input *n* is meant for tick *n*. The
  host counts arrivals (`NNB_AsyncArrived`); the transport is reliable and in
  order, so the count is the number. The count restarts with the FIFO
  (`Net_ClearFIFO`, `InitNetVars`, `netResetState` and the state load in
  Blood's `loadsave.cpp`, `ExNet_AsyncReset`), on every machine.
- **Resuming after a stall.** A state key advertises support for skipping
  input numbers already covered by the host. Once a client is back on
  the live state, `nnbresume.h` can replace at least 32 obsolete inputs
  with one ten-byte message on the reliable input channel. It carries a
  type, the stream epoch, and the first and end input numbers. The host
  accepts only the current epoch, the sender's exact next number, and an
  exclusive end no later than its own input clock. This advances one
  player's counter without replaying actions or altering the delta codec.
  The client restarts clock correction from a fresh latency sample.
  Older servers still receive the individual inputs in bounded batches.
  At a level change the host waits for each async player's first input
  on the new level before streaming its first key to that player. A tab
  can finish the level handshake while still clearing old packets.
  Other players receive states independently.
- **Host.** Ticks go at the pace of the host's own input. A player whose input
  for the tick is missing gets a **stand-in**: its newest input with the
  one-off presses and isolated mouse deltas removed. After three steady
  turn or look deltas the host continues that axis for up to the observed
  duration minus one tick, capped at eight ticks. Successive nonzero
  deltas may differ by up to 1% because device polling jitter makes a
  held turn vary slightly. A reversal or release resets the count.
  Late input accounts for
  the turn actually used. The host distributes any remaining aim
  correction over subsequent ticks. Fresh mouse deltas apply in full.
  When successive movement vectors rotate at a steady speed for at least
  two steps, the host follows the curve for up to the number of steps
  it observed. Only real input establishes the curve. The host measures
  how far to turn from the newest real input's tick, even when it arrived
  late. Each interval observed with the trigger held allows one missing
  interval of continuous fire. Two consecutive samples permit one such
  interval, even when both sampled the same short click.
  A single tap fires on its own row or in the next available tick if
  that row came late. Only the rising edge carries forward. A delayed
  second sample of the same click arriving with the release used to
  fire the weapon a second time after its cooldown. Straight movement
  and other held buttons continue as usual. After
  `NNB_ASYNC_HOLD_TICKS` (15) ticks of silence the host uses a still input.
  A **late** input fills no later tick: what its
  stand-in lacked (its turning, its presses, a weapon chosen if the next tick
  chose none) is carried into the player's next tick, and since 1.0.61 its
  walking too: what it walked more or less than its stand-in (the host keeps
  what each stand-in had, `NNB_AsyncStandInMade`, `NNB_AsyncCarryLate`;
  each game names its values through an accessor: Duke, RR `fvel`/`svel`,
  SW `vel`/`svel`, Blood `forward`/`strafe`, PowerSlave `xVel`/`yVel`).
  Both peers remember the larger absolute component of the last nonzero
  movement input. Differences within that step fit on the next tick.
  When more is owed, apply one step per axis or a sixth of the remaining
  difference, whichever is larger. This keeps ten missing steps from
  arriving as a single impulse and stops small corrections from dragging
  on after release. The host accumulates outstanding input in 32-bit
  counters and narrows only the part that fits on the current tick.
  Seventeen missed Blood steps of 2048 overflow a signed 16-bit field.
  Truncating their sum left 2049 units that the client kept predicting
  after release. The input format on the wire is unchanged.
  Before, a player that started, stopped or turned its way while its inputs
  were late (a line that stalls a moment, a few times a minute on a home
  connection) was somewhere else in the match than on its own screen, and
  its view was pulled there: Duke corrections of about 110 units three ticks
  running at a 220 ms stall, against 74 at most with the walking carried
  (`PR_SCRIPT=toggle` with `UDP_STALL` in the prediction test). Walking is
  speed given to the player (PowerSlave: its way for the tick), so given a
  few ticks later it takes it about as far. The host decodes each
  player's input against that player's previous input (Duke, RR and SW send
  changes), not against the FIFO row, which may hold a stand-in.
- **Pending input** (`nnb_asyncowed_t`) tracks the difference between the
  player's predicted inputs and the host's confirmed rows. The player has
  already seen the entire turn. The first unconfirmed prediction row
  includes the remaining difference so each new host row preserves the
  predicted heading, even when the key is released during a packet stall.
  When no unconfirmed row remains, `NNB_AsyncAimAt` keeps the difference
  in the local view. Host inputs beyond the displayed tick are excluded.
  When the next local row absorbs a previous turn, the camera includes
  that turn at the start of the interpolation interval as well as at the
  end. Only newly sampled aim moves across that interval. The original
  turn sent to the host stays unchanged. Duke, Fury, Redneck and
  PowerSlave also use this endpoint for world-space movement. Otherwise
  a steady turn could produce several steps in the same direction and
  then a right-angle change as the host caught up.
  Shadow Warrior sends absolute facing. It projects walking from the
  preceding local packet, since a host stand-in may have changed the
  predicted body to a much earlier heading. A change to the camera from
  outside the input loop resets this reference.
- **Player.** Its own input goes into its own FIFO at once, so the prediction
  plays it, and to the host. The host's tick inputs carry what the match used
  for it, and that replaces it (a row already replaced is not written over
  by a later local input). A tick waits only for the host's inputs: the
  readiness check leaves the player's own slot out. The player's own
  `movefifoend` stays its own count of inputs.
  A client making several overdue rows puts a new trigger press on the
  newest row. A short click would otherwise fire for the whole catch-up
  interval, long enough to predict a second shot. Triggers already held
  stay down for every row, including when another trigger is pressed.
- **Starting a live join.** The host keeps sending ticks while the joining
  player loads the level and the first snapshot. `NNB_AsyncCatchUp` accounts
  for those inputs in batches of at most 16. The first batch can finish
  before the backlog does, so the client remembers that it still needs to
  establish its lead. It uses the shortest measured acknowledgement time
  on this connection. The transport's rolling average starts at 500 ms
  and takes too long to settle on a LAN. The extra rows contain no
  movement, shots or turns. Shadow Warrior supplies the current heading
  and PowerSlave uses its empty item value. The ordinary lead reports take
  over once the first real inputs are in flight.
  Shadow Warrior also preserves the newcomer's network queue across player
  initialization. That queue is part of the player structure and already
  contains ticks when the player enters the simulation.
- **Timing.** In the byte that lockstep uses for the lag, the host reports
  each player's **lead**: by how many ticks its inputs arrived before the host
  sent their ticks (the least of a report's stretch; when some came late, the
  newest input's lead, or one short if that one came in time, because the
  older ones were sent before the player's last move of its clock or in a
  burst after a stall). The player moves its clock to keep the lead in
  [`NNB_ASYNC_LEAD_LOW`, `NNB_ASYNC_LEAD_HIGH`] = [1, 2]: forward when late
  and back by half the excess above two ticks when early, acting on a report
  as soon as it comes, and not on the reports while a move is being made nor
  on the one after (`nnb_asyncclock_t`). The input clock drives both movement
  and the camera. `timerSlewClock` applies a correction over at least 750 ms
  using elapsed time since the adjustment began. Its rate can slow by up to
  an eighth or speed up by up to a fifth. A delayed report can request up to
  200 ms of correction. The next fresh report accounts for any remainder.
  Earlier versions applied shifts above four game ticks immediately. In a
  measured Fury turn that advanced the camera by five extra ticks in one
  frame. PowerSlave's own view ratio (`ExNet_OwnSmooth`) also
  reads the clock's fraction, not its whole units (it moved the view in
  quarters of a tick). The reports come every 32 ticks (Blood,
  Exhumed: 16) and once early, at tick 8 of a count (`NNB_AsyncReportDue`, the
  same rule on both sides), because at the start of a count a player's inputs
  come late until its first move: at 60 ms each way that took the first
  second (about 37 late inputs after each join in RR), now a quarter of one
  (about 14). On one computer at 120 ms round trip and 25 ms jitter the lead
  settles in three reports and no input is late after that (Duke, SW:
  `tests/sw/prediction.sh` with `NNB_ASYNCLOG=1`, which logs each report on
  the host).
- **Exhumed** had no host-made ticks: in lockstep every machine publishes its
  own input to all. In async a player sends its input to the host alone
  (`EXNET_PT_INPUT`, numbered), at the pace of its own clock
  (`ExNet_WantsInput`, `s_inputAt`), and the host sends every tick's inputs to
  all (`EXNET_PT_TICK`, with the leads every 16 ticks). It had no prediction
  either: `ExNet_PredictView` turns, looks and walks the view on from the
  match's last tick with the player's own inputs the match has not run
  (walking with `clipmove_old`/`pushmove_old` as `movesprite` does, the
  player's own sprite not blocking), and `ExNet_MoveAngle` makes the walking
  go where the view looks. With `NNB_ASYNCLOG=1` a player logs a line a
  second ("predict: ... predicted places off") comparing where the view put it
  after each input with where the match's tick put it;
  `EX_DELAY=60 tests/exhumed/latejoin.sh stagger`: 22 of 4410 off, all in a
  player's first second in the match. A player stops making inputs at a tick the match
  stops at (a level change, a player taken in), and the host takes an input
  only if it has the number it expects next, so an input of before a restart
  of the count is not counted in the next one. A player who quits leaves at
  the first tick the host has not made, named by the host (`EXNET_PT_DROP`).
- **Where async is off.** Peer-to-peer (`/n1`), Blood's `-broadcast`, and SW's
  `-f2/-f4/-f8` (several ticks a packet): lockstep whatever was asked.
- **Versions.** `MMULTI_PROTOCOL` 14, RR `NETVERSION` 7, SW `GameVersion` 23,
  Blood `kNetVersion` 0x24c, and the state formats a joiner receives, so an
  older program is refused (a 1.0.37 Duke player read the lead as a lag and ran
  its clock away).

**The lag countdown (`Net_LagUpdate`, Duke and Ion Fury).** When the host's
match has not moved for 500 ms it names the players it waits for and starts a
30 s countdown (`LAGWAIT_COUNTDOWN_SEC`, `NETDUKE_LAGSECS` for tests); a vote
or the end of the countdown drops them (`Net_DropLaggard`, "dropped (lag)").
Since 1.0.33:

- It runs only while somebody is held up (`Net_LagHoldsSomeoneUp`): the host's
  own player, another player who is not stalled, or a joiner ready to come in.
  A dedicated server with one slow player waits for it; up to 1.0.32 it
  removed it, and on Vienna's Ion Fury server ("you were removed" every few
  minutes) a player whose browser ran slowly, or a joiner that stalled the
  match, set it off.
- It closes once the match runs again at a third of its speed or more over 3 s
  (`LAGWAIT_LOOK_MS`), not only when it is caught up: a slow player who keeps
  up in bursts does not run it down to the end.
- The silence time-out (`Net_MasterCheckTimeouts`, 5 s) keeps watching while a
  joiner is being let in; the host's own stall is measured before that check.
- `PACKET_TYPE_DROP_PLAYER` carries the reason (32 bytes after the tick; older
  programs ignore it), and the removed player's game says it ("the match
  waited 30 seconds for your game to go on", `Net_RemovedWhy`).

---

## 4a. State sync: the host's state is the truth (`source/glue/nnbresync.h`, every game)

Since 1.0.39. Every computer still runs the game from the shared inputs
(§0), because that costs no bandwidth and no delay, and it is what the
prediction of a player's own moves runs on. What changed is what happens when
a player's game is **not** the host's any more, or cannot keep up:

- **Before:** the match was "out of sync" for that player for good. Duke left
  the match and joined again (a few seconds of a loading screen); the other
  games showed a warning and played on wrongly.
- **Now:** the host writes its state down at one tick and sends it to that
  player only. The player **takes it in place**: it loads the state between
  two frames, makes the state's tick the next tick to run, and its own tick
  loop runs the ticks played since again from the inputs it already holds,
  with no sound. The match does not stop, nobody else notices, and the player
  sees one long frame (Duke: 16 ms; Ion Fury: about 0.2 s).

The host's state wins every time, so a difference cannot grow, whatever
caused it (other game data, a faulty mod, a float that rounds differently on
another processor, a bug). `Desynchronized!` / `Out of sync` in a log still
says a difference was **found**; it no longer says the match is broken.

**Who asks.** Both ends compare the same values (`nnbsynccheck.h`). The
player asks (ASK) when its values differ from the host's; the host starts one
itself when it sees the difference first (`NNB_SyncPlayerDiffers`). A player
also asks when it is **far behind** (90 ticks for 1.5 s: a computer too slow
for the match, a long stall): it then gets the state of *now* and jumps to it
instead of running every missed tick. A player that cannot use what it got
(a base it does not hold, a damaged message, inputs that are gone) says so
and gets a whole state; after three failures in a row the game falls back on
what it did before 1.0.39.

**The message** (`NNB_ResyncWrite` / `NNB_ResyncRead`). The state is what the
game writes for a newcomer (`nnbstate.h`, §2), with two differences: its
blocks are stored unpacked (Duke: `g_dfStore` makes `dfwrite`/`kdfread` raw),
and the container is not packed either. That is what makes the **second**
state a player needs small: it goes as its difference from the first (the
two bodies XORed, runs of zeros written as counts, then LZ4). Duke: a whole
state is about 200 KB, a difference 1 to 4 KB; Ion Fury 2.4 MB and 15 KB.
Both ends keep the last state (packed) as the base of the next. The CRC is of
the whole body in its zero-run form, so it also proves that a difference put
on the base came out as the host's state.

**What it costs the host**, in which the match waits: Duke 15 ms, Ion Fury
about 100 ms (its state is 83 MB unpacked). So: a state is written once a
frame for every player that needs one; at least a second passes between two
repairs of one player (`NNB_RESYNC_EVERY` on the host changes it); and not
more than a tenth of the host's time goes into it, however many players ask.
The state is written straight to memory on every system (`g_dfSink` in
vfs.cpp: `dfwrite` hands its bytes to the game's block), not through
`egamlj.sav`.

**The two sequencers** are shared: `NNB_ResyncHostRun` and
`NNB_ResyncPlayerRun`, called once a frame **between two ticks** (never from
inside packet reading). A game passes its own actions: write the state, send
a packet, load a state in place, sound off and on. The packets are the
game's own: ASK `[why 1][tick 4][base 4]`, the pieces
`[id 1][piece 2][pieces 2][bytes 2][data]`, DONE `[tick 4][at 4][ok 1]`.
DONE tells the host from which tick to compare that player again
(`NNB_SyncForgive`); the player's own check starts again at the state's tick
(`NNB_SyncRewind`).

**What a game's in-place load has to get right** (each of these was a bug in
some game on the way):

- Keep what is this computer's own: the menu, whose view, local settings,
  the map as far as seen, the connection, the input FIFO **and its counts**.
  A normal load of a state resets several of these.
- The inputs from the state's tick on must still be in the FIFO (the ring is
  256 ticks in every game); if not, refuse, and the player asks again.
- Everything the game logic reads has to be in the state or restored beside
  it: the random numbers, per-tick counters (`everyothertime`), the game
  clock the logic reads (`lockclock`).
- World changes tied to a tick that do **not** come through the input FIFO
  (Duke: the host's scheduled events, `Net_RunHostEvents`) are kept for a
  while and queued again when they fall after the state's tick.
- Reset the prediction to the state's tick.
- Sounds and music go on: a state taken in place does not stop them as a
  loaded game does. Duke stops only a sound whose sprite is another one after
  the load (`S_ResyncStopStrayVoices`).
- A new count of ticks (a level, a newcomer taken in) drops a repair on its
  way on both ends (`NNB_ResyncHostNewCount`, `NNB_ResyncPlayerNewCount`).

Where there is no host between the players (Duke's peer-to-peer `/n1`),
nothing changes: there is no one whose state could be the truth.

**The equal-latency switch.** `--lockstep` (`-lck`), off by default, is
unchanged in what it does: every tick waits for every player's input, so all
players feel the same delay, the slowest one's. State sync works there too.

**Tests.** `tests/statesync/run.sh [game...] [mode...]`: `once` (the player
spoils its random numbers once and must be repaired), `every` (again and
again: every time, the later states as differences), `reload` (nothing is
wrong, the player asks every 1.5 s: **every load must leave it in sync**;
this is the test of whether a state taken in place really is the host's),
`behind` (a computer too slow for the match), `clean` (no state may be
sent). `LINK="60 2 20"` puts a delay, loss and jitter between them;
`OTHERS=2` adds players with nothing wrong, who must not be touched. Test
switches: `NNB_DESYNC_AT`, `NNB_DESYNC_EVERY`, `NNB_RESYNC_TEST`,
`NNB_SLOW_TICK` (players), `NNB_RESYNC_EVERY` (host). The strongest check of
a game's in-place load is its rejoin test with `NNB_RESYNC_TEST=45` set:
players join, shoot and leave while everyone reloads the host's state all
the time (Duke: 208 loads, Ion Fury with a map cycle: 73, no difference).

**What came next.** Since 1.0.40 the host does not wait to be asked: it
sends its state to every player all the time (§4b), and state sync is what
is left when a host turns that off (`--staterate 0`) and the piece of it that
carries the stream's keys. The players' computers still run the game logic
between two states, which keeps the delay at zero.

Powerslave's and Blood's parts are in §10 and §11.

### State sync in Shadow Warrior (`source/sw/src/latejoin.cpp`, `save.cpp`)

- **The state is the in-memory saved game "spread out"** (section `SPRD`):
  every sprite and every User record has a slot of its own and the parts of
  varying length are padded, so that two states differ little (1.8 MB raw,
  about 169 KB the first time, 1 to 10 KB as a difference; SW in Duke's
  levels 6.6 MB raw). A late join still sends the plain stream (`SAVE`). The
  host writes into the state's block (`SW_SaveNetState`, `NNB_StateBeginIn`)
  and the player reads it in place: about 5 ms on the host, 1 ms to load.
- **SW's check value tagged k is the state after k-1 ticks**, so the player
  rewinds its check to `tick + 1`, and DONE's `at` is at least `tick + 1`.
- **Kept as this computer's own** over the load: the input FIFOs and their
  counts, the ready flags, its view and aim flags, the screen fade of the
  viewed player, what a pause did, the talk and nuke voice handles, the three
  "boss was seen" flags (the level's music comes back for a boss that died in
  ticks stepped over), the list of 3D sounds; the status bar is drawn again.
- **Sounds go on** (`Sounds3DKeepBegin`/`Sounds3DKeepEnd`): while the level
  is taken away and put back, `StopFX`, `Terminate3DSounds` and the two
  `DeleteNo...Owner` functions do nothing; afterwards only a looping sound
  whose sprite is gone or another thing is ended. Silent in the ticks run
  again: `PlaySound`, `Set3DSoundOwner`, `DoUpdateSounds3D`, `adduserquote`,
  the draw clock.
- **A state ahead of the player's own input** (async): at one input per
  packet, `NNB_AsyncCatchUp` sends the skipped rows in order without
  sampling the controls again. Grouped packets still advance the clock.
  The host numbers inputs as they arrive. A silent jump would leave the two
  counts apart and the prediction ahead by that much. `UpdateInputs` counts
  the input lead with a sign (unsigned, a game ahead of its input stopped all
  input for good).
- **`MoveLoop` returns to the renderer between blocks of overdue ticks.**
  Async clients use the shared 8 ms budget. The host and lockstep games
  retain the 100 ms safeguard. A player stuck in the loop used to stop
  sending and reading packets and time out before any state could reach it.
- **When the host finds the difference first** and repairs at once, the
  player logs `Game out of sync with the other players (the host found it
  first), before move N`. Nothing shows on screen while repairs work; after
  three states of no use the old message is back.
- **Limits:** `PLAYER_OPTIONS`/`NAME_CHANGE` apply on receipt, so a state
  written before the host got them can undo them on that player until the
  next state. On-screen text older than the ticks run again is gone. Boss
  levels were not run (they need the full game).
- **SW co-op in Duke levels.** The bridge restores a player sprite to its
  original SW status list only once, even if a Duke actor moved it to
  Duke's `STAT_MISC`. Test with `SW_DUKE_LEVEL=E1L1 OTHERS=2` and
  `tests/statestream/run.sh sw rejoin`. Set `NNB_SW_FULL` and `NNB_DUKE_FULL`
  to the registered game folders. The test also checks that the late
  joiner starts the level soundtrack with a headless host.

### State sync in Redneck Rampage (`source/rr/src/net.cpp`, `savegame.cpp`)

- **The state is the newcomer's saved game with nothing packed.** RR packs
  its blocks itself (`dfwrite_LZ4`), so `sv_stored` writes them raw (header
  `ptrsize` 1) and the game variables have a stored form
  (`GV_PORTABLE_STORED`); the engine's `g_dfStore` is not used. `sv_inplace`
  makes the load reset nothing: a normal load resets interpolation, auto aim,
  the palette, the screen peek, music and sound. 6.0 MB raw, about 136 KB the
  first time, 0.4 to 4 KB as a difference; under 1 ms to write
  (`G_SaveNetSnapshotInto`, into the state's block) and to load
  (`G_LoadNetSnapshot(..., inPlace)` through `kopenmem`).
- **Sections:** SAVE (first, written in place), PLYR (weapon choices), HOST,
  ASYN, MORE (`g_chickenPlant`, which a saved game never held; network
  version 8).
- **A sync value is numbered one tick late** (`Net_GetSyncStat` runs behind
  `movefifoplc++`): `NNB_SyncRewind(tick + 1)`, `NNB_SyncForgive(at + 1)`.
- **Where the service runs:** in the main loop behind `Net_CheckLateJoin`,
  and for a player also in `G_MoveLoop` before every tick: the host's reports
  of late inputs keep moving a slow player's clock on, so it never left that
  loop and never asked. It is skipped while a newcomer's "go" waits. In
  lockstep the host hands out the pending ticks before it writes.
- **A quit and a pause are input bits**, so ticks run again repeat them;
  `Net_PlayerLeaves` says nothing the second time. `playerquitflag` is put
  back to its value on receipt after a load (the host's delta-coded tick
  packets are read by it), and the game logic no longer reads it: it is
  cleared when the quit packet comes, not at the quit's tick, and a leaver
  stood still in ticks run again (`P_ProcessInput`).
- **Kept as the player's own:** `gm`, the view from behind, the map zoom, the
  scream voice, auto run, god, music, the user map, the clouds' place, the
  seen map, the board's file name. Of MUSICANDSFX sprites: T2 always; T1 and
  T5 for the echo and the sounds of a place; a door's sound keeps the host's
  T1 and T6.
- **Silence in ticks run again** is `Net_ResyncQuiet()` in `S_PlaySound` and
  `S_PlaySound3D`, not the sound setting: MUSICANDSFX sprites start again
  when that setting changes.
- **Only this computer's, and so in no comparison:** actor `dispicnum`,
  `show2dsector`, player `visibility`, sprite `cstat` bit 32768 on UFOBEAM
  (the drawing code sets it).
- **Limits:** a host without glibc (Windows, macOS) writes the state through
  the file `nnbjoin.tmp` (as Duke does through its own); players read from
  memory everywhere. A computer too slow for the match shows no frame while
  it is behind. Player option packets (aim mode, weapon order, colour, team)
  apply on arrival, not at a tick: one that comes between a state's pieces
  and its load can be undone until the next state. Demo recording records
  ticks run again twice.
- **Test aids:** `RR_STATECHECK=1|2` (the host's state loaded and written
  again is compared byte by byte: 0 bytes differed in 88 loads),
  `RR_RESYNC_HOLD=<n>` (the player takes its steps once in n ticks, so n
  ticks are run again), `NNB_DESYNC_EVERY`, `NNB_SLOW_TICK`.

## 4b. The state stream: the host's state, all the time (`source/glue/nnbstream.h`, every game)

Since 1.0.40. State sync (§4a) repaired a player **after** a difference was
found. The state stream does not wait for one: about ten times a second the
host writes its state down and every player gets what changed in it, whether
anything is wrong or not. This is the "state model" of modern netcode (the
host has the one true world and tells everybody what it is), built on top of
what was there:

- **The host's state is the match.** The next state the client applies
  replaces the state it worked out locally. The default interval is a
  tenth of a second. Bandwidth, load and lost packets can extend it.
  The checks count differences (`NNB_STREAMLOG`) and can bring that
  update forward without displaying an "out of sync" message.
- **The players' computers still run the game logic** from the inputs the
  host sends, between two states. That is where a player's own sounds and
  messages come from, it is what the prediction of its own moves runs on, and
  it fills the ticks between two states exactly instead of blending two
  pictures a moment late. So nothing got slower: the delay a player feels is
  what it was.
- **`--staterate <n>`** on the host: states a second (default 10, at most
  60). `--staterate 0` disables the stream and uses §4a for on-demand repair.
  **`--statekb <n>`** sets the steady-state budget for each player (default
  48 KB/s). Since 1.0.71 the host accounts for each player's actual
  snapshot size, recovery fragments and incremental key transfers. A
  reliable retry or an older client using a larger encoding slows only
  that player's updates. The host can share one capture across players
  whose updates are nearly due. It counts any time borrowed against
  their next update. Initial downloads and catch-up transfers have their
  own limits. The CPU budget for writing the game state remains shared.

**State transfers**

- **Keys** are whole states that both ends hold. The host sends a full
  key (`NNBK`) on the first transfer and after a new count of ticks.
  Subsequent transfers can encode the difference from the previous key.
  The player verifies it and answers with the game's DONE packet.
  A lost key fragment used to delay every subsequent tick until ENet
  retransmitted it. Since 1.0.66 each game negotiates one additional
  reliable channel for these pieces. Older peers keep the original
  channel. Full resyncs still follow inputs in order because the client
  needs those inputs to catch up from a restored state.
  Since 1.0.69 the host reserves a quarter of the reliable window for
  live traffic, counting both queued and unacknowledged bytes. It sends
  at most 16 pieces per batch (four on the legacy channel) and paces
  subsequent batches at one piece per two milliseconds. At minimum
  throttle one piece may wait behind the pending inputs.
- **Snapshots** carry the difference between one tick and an acknowledged
  key. The host encodes runs of zeros in the XOR, compresses the result and
  cuts it into 1000-byte datagrams. Each snapshot can be opened independently
  with its key. A missing datagram does not hold up the next snapshot.
  The default codec is LZ4. Since 1.0.70, DONE bit 17 advertises support for
  raw DEFLATE (snapshot byte 3, bit 1). The host tries it once per large
  snapshot, for up to 256 KiB of runs, and uses it if it saves 128 bytes
  or more. Reliable keys and older clients continue to use LZ4.

DONE bit 16 advertises that a player can retain a checked snapshot as
the next key. The host offers this in snapshot byte 3, bit 0, for a
sequential change of key on the same level. The player checks the sum
before acknowledging the new key and keeps the reversible difference for
packets still in flight. If the answer has not arrived after 450 ms, the
host sends the usual reliable change. A late copy of the same key is
acknowledged without applying it twice. A verified change received without
its snapshot goes through the normal tick, admission and effect checks.

The host retains up to four compressed changes between consecutive keys,
each at most 192 KiB, shared by all clients. If an initial transfer spans
several key changes, the client can catch up one verified change at a time.
The host discards this history when the level changes or a gap occurs.
It sends a complete key if no path remains. It accepts an acknowledgement
only for the outstanding key in the current level.

When a client receives a new delta key, the host still uses the previous
key until the acknowledgement arrives. More snapshots based on that key
can already be in the queue or in flight. The client keeps the verified
change between these two keys (up to 1 MiB) and can apply it in either
direction. `NNB_StreamPlayerBare` undoes the snapshot first and then, if
needed, the change of key. A full key replaces both, and a new level or
join epoch prevents snapshots from the old timeline being applied.

When everyone can retain snapshots and has acknowledged the current key,
the host can refresh an 8 KB or larger snapshot after 450 ms. This keeps
fast-changing rooms within the datagram limit. Otherwise a new key is made
when it pays (`NNB_StreamHostState`). Some of a state
changes every tick whatever the key, so a snapshot is never smaller than the
one right after a key; the host measures that one itself in the round after
it made the key (`firstBytes`). What has been added since is what a new key
takes away from every snapshot after it, and a new key costs what a snapshot
does now (it travels as its difference from the key before). So: a new key
when the snapshots against the newest key have grown by half (and by 500
bytes), and what that saves in three seconds is more than it costs; not
sooner than a second after the last, and not before every player holds the
last (or has had five seconds to). Duke makes one every second or two at the
start of a level and every ten seconds once it has settled. Every
key and snapshot carries the count's number (the **epoch**, one byte); a
player takes no snapshot of a count it has no key of.

**A player takes a snapshot at the tick it is of.** The host writes a state
right after a tick, so in the usual case the player's game has just run to
that tick: the state replaces what the game worked out and the tick loop goes
on. One whose tick has gone by (up to 6 ticks) is taken all the same: the
game goes back to it and runs the ticks since again, without sound, as state
sync did. A player 8 ticks or more behind the newest snapshot it holds
**jumps** to the newest one whose inputs it has: a computer too slow for the
match no longer falls behind, it skips.

Between ticks, network polling can apply a snapshot for the current tick
or jump forward when the necessary inputs are available. An older
snapshot stays queued until the next simulation step. That step restores
the snapshot and replays the intervening inputs before drawing. This
keeps other players and projectiles from briefly moving backward when a
late packet arrives on a frame without new inputs.

**A jump skips ticks, and with them the starts and stops of looping sounds**
(a door's grind, a lift's hum): one that jumped over a door's last tick heard
the grind for the rest of the match. Once the state is the present's again
(right after a jump, or once the ticks after a late one are run again) the
game's optional `settled()` makes what plays agree with the state
(`NNB_ResyncSettled`, `glue/nnbresync.h`): loops the state has off stop, those
it has on start. Where the state says which loops are on differs by game:
Duke, Ion Fury and Redneck Rampage keep a record of the sounds their game
logic plays (`g_simSounds`, `S_ResyncSettleLoops`). What the game logic does
must not hang on whether this computer loaded a sound, which a server without
sound never does: Duke's search for a sector's sound sprite (`S_FindMusicSFX`,
which a door's `T1`, whether its sound is on, goes by) asked for a loaded
sound until 1.0.61, so on a server without sound that state never changed,
and ten times a second the stream put it back on its players: their doors
played their sound again at the end of each move (E1L2's magazine store door
on Vienna). It asks whether the game defines the sound now
(`S_SoundIsDefined`). For the same reason a Lo Wang or Shelly skin's cry is
picked from the tick, not from `krand()`: the pick is made while a sound is
played, and a draw there put a server without sound out of step with its
players at every cry. Blood and Shadow Warrior
note each loop their game logic starts and stops on a sprite
(`glue/nnbsimloops.h`), on every computer whether it plays sound or not, and
the record travels in the state (Blood: section `LOOP`; Shadow Warrior: the
saved game's network part); PowerSlave's loops are its lifts' and sliding
doors', and whether each one moves is in the state already
(`ObjectLoopsOfState`). `NNB_LOOPLOG=1` tells each change of the record and
each loop stopped or started after a state.

**Every state carries a sum of its bytes** that can be brought up to date
from the bytes that changed, so a player knows a difference put on its key
came out as the host's state without reading megabytes for it. A snapshot
that does not fit (another key, another epoch, damaged) is dropped as it
comes, and a player that cannot use what it gets asks for a whole key.

**What it costs.** Measured on one machine with two players who walk and
fire, nothing wrong, at the default of ten states a second (the middle value
of a 25 second run after the first key):

| Game | State | First key | Host, per state | To one player | Player, per state |
|---|---|---|---|---|---|
| Duke Nukem 3D (E1L1) | 5.9 MB | 115 KB | 1.8 ms | 10 KB/s (5 to 25) | 1.0 ms |
| Redneck Rampage | 6.0 MB | 136 KB | 2.0 ms | 6 KB/s | 0.8 ms |
| Shadow Warrior | 1.8 MB | 169 KB | 1.1 ms | 10 KB/s | 0.7 ms |
| Blood | 5.3 MB | 94 KB | 1.9 ms | 5 KB/s; 41 KB/s in a co-op fight (9 states a second) | 0.9 ms |
| Exhumed | 1.0 MB | 177 KB | 0.2 ms | 24 KB/s, a key about every second | 0.2 ms |
| Ion Fury | 20.6 MB | 0.9 MB | 11 to 13 ms | 48 KB/s (the budget): 4 states a second | 10 ms |

(The times are from an idle machine; with the machine busy they double.)

Three budgets keep it there (`NNB_StreamHostState`, `NNB_StreamPlayerTick`):

- **The host's time** targets 15% for writing states (`NNB_STREAM_BUDGET`).
  A slow host sends fewer. A single slow write can delay the next attempt
  by up to one second, including the time already spent on that write.
- **Bytes**. `--statekb` charges snapshots and key updates to players
  already receiving the stream. An initial key or a catch-up transfer
  for one player leaves everyone else's update schedule alone. When
  a snapshot exceeds the 48-datagram limit the host skips it without
  charging the bytes and sends a new reliable key as soon as the
  one-second minimum interval allows.
- **The player's time**: taking a state may cost a player 5% of its time
  when nothing is wrong (`NNB_STREAM_LOAD_PERCENT`); the states in between
  are let go by ("let go by" in the test's result). As soon as one of its
  check values differs from the host's, the next state is taken whatever it
  costs, and one is taken every second in any case. The client smooths the
  effective wait, capped at one second, using elapsed time between samples.
  A single long load on joining no longer slows down the stream for many
  seconds after ordinary load times return.

On a new disagreement at or after the last snapshot's tick, the host
can send one scheduled snapshot early. It still respects the interval
set by `--staterate`. `nnb_streamwrite_t` charges the time saved to
subsequent updates and allows no further advance until that time has
been accounted for. A late report about a tick the last snapshot already
covered has no effect on the schedule. The host uses the same stream
and snapshot format for this update.

**Duke and Ion Fury: the lean state.** The saved game Duke writes holds the
compiled scripts and every script variable with its name and flags: 83 MB in
Ion Fury, most of it the same on every machine for the whole match. A state
for a player **in** the match (`g_dfStore`: state sync and the stream)
leaves the scripts out and writes the variables as values only
(`Gv_WriteLive` / `Gv_ReadLive`, gamevars.cpp: per-actor variables by the
rows of the sprites in use, as 32-bit numbers, so a 32-bit player and a
64-bit host agree). The reader consumes the columns for `GAMEVAR_NOMULTI`
without replacing the client's values. A dedicated host never draws the HUD
and cannot set a client's animation clocks. A local prediction checkpoint
still restores those variables when rolling back speculative work.
The reader keeps its own tables and refuses a state
whose counts do not fit ("the host's state does not fit this game's script
variables"). 83 MB became 20. A newcomer still gets the full saved game: it
has nothing to keep.

**What a game needs for it**, beyond §4a's in-place load:

- The view must survive a state taken at its own tick: what the drawing code
  blends from (the positions of the tick before, the interpolation notes)
  and what is this computer's alone (lights made while drawing, a model's
  animation clock) is kept or made again. Duke: `Net_InitializePredictionKeepView`;
  Blood: `LoadSave::LoadNetRepair` keeps the sector lighting; Redneck
  Rampage: the drawing values are kept across a state.
- When a new player joins a running game, Duke, Fury, NAM and WWII GI
  preserve the existing players' predicted views while updating the
  roster. The newcomer still initializes from the host. Resetting the
  view on every peer briefly reversed a held turn by a full round trip.
- A tick that is run again says and plays nothing.
- The key's pieces arrive around a new count of ticks: the game must tell
  the stream of every new count exactly once (`NNB_StreamHostNewCount`,
  `NNB_StreamPlayerNewCount`).
- A lossy lane of datagrams of at least 1004 bytes to each player, and from
  the host's point of view after the tick and before the next tick's inputs
  leave.

**Tests.** `tests/statestream/run.sh [game...] [mode...]`: `clean` (two
players walk and fire; states must flow at the rate asked for and the
**host's count of ticks a player had worked out differently must be 0**:
that is the test that a state taken in place changes nothing), `once` and
`every` (the player spoils its random numbers: the stream must repair it
without anybody being told), `behind` (a computer too slow for the match:
it must jump and stay in), `off` (`--staterate 0`: no state may flow).
`LINK="80 5 30"` puts delay, loss and jitter between them, `OTHERS=2` adds
players, `HOSTOPT=--lockstep` runs it in lockstep, `MINRATE` sets the
percent of the asked rate that must arrive (Ion Fury: 15). Switches for
looking: `NNB_STREAMLOG=1` (one line a second on both ends: states, bytes,
costs, late ones, jumps), `NNB_STREAM_KB`, `NNB_STREAM_HZ`, and
`NNB_STREAMDUMP=<folder>` (a player writes the states it could not use).

**What it is not.** A player's own shots, doors and pickups are shown when
the match has played them, one round trip after the key was pressed; only its
own movement is predicted (and its shots are tried against what it saw,
§4c). Showing them at once means running the whole world ahead on the
player's computer and taking it back when the host says otherwise
("rollback"), which needs a state that can be taken in well under a
millisecond; the Duke family's cannot be. The tick inputs still travel on the
reliable lane, with the early copies of §1 against loss: a lost datagram
costs a tick, not a time-out.

### The state stream in Redneck Rampage (`source/rr/src/net.cpp`, `savegame.cpp`, `sounds.cpp`)

The host sends the state of the match to every player all the time
(`source/glue/nnbstream.h`): ten times a second, `--staterate <n>` for
another rate, `--staterate 0` for the match of 1.0.39 (state sync only).

- **The state and the load are state sync's**: `Net_WriteMatchState(true)`,
  6.0 MB not packed, and `Net_ResyncLoad` in place. About 3 ms to write a
  state and make its difference on the host, about 1 ms to load it.
- **Two ways to a player.** Keys go as the pieces of a state sync message
  (`PACKET_RESYNC_STATE`, answered with `PACKET_RESYNC_DONE`, which
  `NNB_StreamHostAck` reads first). Snapshots go on an enet channel of their
  own, `CHAN_STREAM`: unsequenced packets of at most 1040 bytes, host to
  player only, so a lost one is not sent again and holds nothing up. The
  channel is counted in `CHAN_MAX`, which every enet host and connection is
  made with. Network version 9.
- **Where it runs.** Host: `Net_ResyncService` runs `NNB_StreamHostPump` in
  place of `NNB_ResyncHostRun`; `Net_StreamAfterTick`, right behind every
  tick in `G_MoveLoop`, writes the state when one is due and flushes enet.
  Player: packets of `CHAN_STREAM` go to `NNB_StreamPlayerDatagram` as they
  are read; `Net_StreamTick`, before every tick in `G_MoveLoop`, takes the
  state of that tick, and the loop looks again whether the tick can be run.
- **A host hands out a tick's inputs before it runs that tick** (its jitter
  buffer), so the state of a tick leaves a few milliseconds behind that
  tick's inputs. A player that has run the tick by then goes back to the
  state and runs that one tick again, silent.
- **No "out of sync" while a player is fed**: `g_rrSync.streamMask` (host:
  every player; player: the host, while it holds a key). The values are
  still compared and counted.
- **The view.** A state of the stream leaves the prediction alone: the copy
  the view is drawn from (`mypos`, `omypos`...), the records of the predicted
  ticks and their count. `Net_CorrectPrediction` after the next tick starts
  the copy again only if the state put the player somewhere else. (State
  sync's load starts it again every time.)
- **Kept as this computer's own across a state**, besides what state sync
  keeps: of a player `visibility`, `orotscrnang`, `fta`, `ftq`, `pals` and
  the `drug_*` fields; of a sprite `dispicnum`, the clock of its model's
  animation (`mdanimcur`, `mdanimtims`) and its Polymer light, when the
  sprite is the same one still (`G_NetSnapshotKeepOwn`,
  `G_NetSnapshotOwnBack`). A load in place does not make Polymer build its
  copy of the level again, and a host does not put its lights out when it
  writes its state for a player. `level_end_timer`, which each computer
  counts in its own player, is taken from the host's.
- **Sounds.** A sound whose sprite was gone before the state plays to its
  end. After a state of a tick gone by, the sounds are looked at once the
  ticks since have been run again (`S_ResyncSettleVoices`): one is stopped
  only when its sprite is not the same one any more. A tick that is run
  again does not stop all sounds a second time (diving, the end of a level).
- **A place that changes hands** is not "there" for the stream until the
  host's next round (`s_streamLeft`), so the one who had it is forgotten
  first.
- **Tests:** `tests/statestream/run.sh rr`, and `RR_STATECHECK=2` with it or
  with `tests/rr/latejoin.sh` (`RUN_ENV`): what differs between a player's
  own state and the host's at every state taken, by block.

## 4c. Lag compensation (`source/glue/nnbrewind.h`)

Since 1.0.40, in async netplay. A player sees the others where they were a
few ticks ago: the newest tick its own computer has run. The input it makes
now is played by the match several ticks later (the round trip, and the
little its inputs are sent ahead). Measured in Duke, 30 ticks a second: 4 to
5 ticks at a round trip of 40 ms, 6 at 120 ms, 10 at 200 ms. So a shot that
hits at once, aimed dead on at a running player, always missed: in the test
below, **0%** of such shots hit at any delay.

Now the match tries such a shot against where the others were **when the
shooter saw them**:

1. **The input says how old the view was.** Four spare bits of every input
   hold the number of the input less the ticks the player's computer had run
   (`NNB_RewindOwn`, at most 15).
2. **The host bounds it** when it takes the input into the match: not more
   than the player's round trip in ticks, plus how far ahead of its tick the
   input arrived, plus 3 (`NNB_RewindAllowed`). A changed program cannot
   claim half a second. What the host sends on is the bounded number, so
   every computer has the same for the tick.
3. **Every computer keeps where every player was** at the start of each of
   the last 32 ticks (`NNB_RewindRecord`; cleared when a player dies or is
   moved by a teleporter). 32 and not 16, because a view can be 15 ticks old
   and a game may trace the shot a tick after the input that fired it
   (Exhumed's bullets).
4. **For the length of a player's shot that hits at once** (a trace: bullets
   and what is struck from close by) the other players are put back to where
   they were that many ticks ago, the shot is tried, and they are put back
   (`NNB_RewindAt`). Not for rockets and other things that fly (they fly in
   the present), not for monsters' shots, not while predicting.

All of that is part of the deterministic tick (the bits are in the input as
the host sent it, the places are recorded at the same point of the tick on
every computer), so it costs no sync. The places kept are not part of the
state: a computer that takes a state keeps its own.

`--nolagcomp` on the host turns it off: the bits are cleared there, so
nobody's shot goes back in time. In lockstep (`--lockstep`) there is nothing
to compensate: the bits are zero.

**The price**, as in every game that does this: a player who has just run
behind a corner can still be hit by someone who saw them in the open a
moment ago, by as much as the shooter's lag (bounded as above, at most half a
second at 30 ticks).

**Test.** `tests/lagcomp/run.sh` (Duke; needs the full game for its own
map): a host, a player that runs in a circle, and a shooter behind a delay
that turns to where it **sees** the runner and fires the pistol, with the
aiming help off. It counts the shots fired in sight at a middling distance
and how many hit, with and without `--nolagcomp`:

| Delay each way | Hit, with | Hit, without |
|---|---|---|
| 20 ms | 96% | 0% |
| 60 ms | 79 to 86% | 0% |
| 100 ms | 100% | 0% |
| 150 ms | 77% | 0% |
| 60 ms, 3% loss, 20 ms jitter | 57 to 82% | 0% |

`NNB_REWINDLOG=1` logs each shot during match ticks, including replays
after a correction. The log gives the age of the view, the number of
players rewound and the distance from the aim line to each target before
and after rewind. It excludes speculative shots in both prediction passes.

### In each game

The shared part (`nnbrewind.h`) is the record, the age and the host's bound.
Each game says where the age travels, which place of a player is recorded,
and which shots are traces.

| Game | The age travels in | Compensated | Not compensated |
|---|---|---|---|
| Duke Nukem 3D (and what runs on it) | four spare bits of the input (`oldnet.cpp`) | pistol, shotgun, chaingun, the kick, the Expander; custom projectiles that work as a trace or as the kick (`A_Shoot` in `projectiles.cpp`) | RPG, pipebombs, Shrinker, Devastator, Freezer, tripbombs |
| Ion Fury | the same | every weapon whose projectile is a trace or a melee strike in the game's scripts (Loverboy, Disperser shells, Penetrator, Chaingun, Electrifryer) | bowling bombs, grenades, the Ion Bow's bolts, cluster pucks |
| Redneck Rampage | a byte of its own in the input, sent only when it changes (flag 512 of `Net_InputChanges`; all of `bits` and `extbits` are taken) | pistol, scattergun, rifle and the motorcycle's gun, crowbar, ripsaw, the sling blade of Rides Again (`A_ShotHitsAtOnce` in `player.cpp`) | dynamite, crossbow, alien gun, teat gun, powder keg, bowling ball |
| Exhumed | bits 9 to 12 of the input's buttons (`kButtonRewindMask`) | the sword (`MoveWeapons`), pistol and M-60 (`MoveBullet`, traced the tick after the input) | flamethrower, grenade, cobra staff, manacle; the Ring of Ra has no trace |
| Shadow Warrior | the four top bits of the input's view angle (`q16ang` uses 27; read through `SW_InputAng()`) | Uzi (`InitUzi`), riot gun (`InitShotgun`), sword, fists | everything that is a missile sprite, the rail gun among them; the guns of vehicles and turrets (they turn in the match and are seen as late as their targets) |
| Blood | bits 4 to 7 of the item keys' byte (`USEFLAGS::rewind`) | every vector shot of a player (`actFireVector`): pitchfork, sawed-off, tommy gun, the beast's slash, the voodoo doll; and the search for what such a weapon is aimed at (`UpdateAimVector`) | flare, napalm, dynamite, spray can, Tesla, life leech |

Notes:

- **Redneck Rampage.** The byte lies in the padding of `input_t`, whose size
  is what it was (demo files store inputs raw). The free demo takes no map of
  its own and its one level's deathmatch starts are out of each other's
  sight, so `tests/lagcomp/rr.sh` plays co-operative with friendly fire in
  the start yard. Measured with the pistol: 88 to 97% of the shots hit at 60
  and at 100 ms each way, none without.
- **Exhumed.** In classic mode the pistol and the M-60 have an aiming help
  that cannot be turned off: the player's own computer names the sprite
  nearest the middle of its screen in the input, and the bullet hits it at
  once. Those shots hit what the shooter saw before 1.0.40 too. Lag
  compensation is for the sword always, and for bullets when no target was
  named. `tests/lagcomp/exhumed.sh` therefore runs the shooter with the
  testing aid `NNB_TESTNOAIM=1`: 90 to 97% at 60 and 100 ms each way, 0 to 1%
  without. Not run: the remaster's mode (`KexPlayerMacheteTrace` is wired),
  a player under water (its double in the sector above moves with the body).
- **Shadow Warrior.** `tests/lagcomp/sw.sh` needs the full game
  (`NNB_SW_FULL`): the free episode loads only its own levels and its players
  start without a gun. Measured with the Uzi: 94 to 97% at 60 ms each way, 93
  to 95% at 100 ms, 91% at 150 ms, against 10 to 16% without (not 0 as in
  Duke: the runner's circle is small, and while it runs towards the shooter
  or away a shot at where it was seen still hits). 15 ticks are 375 ms here
  (40 ticks a second), which covers a round trip of about 300 ms.
- **Blood.** A shot fired as the button is pressed uses the view of that
  tick's input. A shot the running animation fires (the tommy gun's following
  bullets, the shotgun's blast) goes where the tick before left the player's
  aim, so it is tried against the view of the tick before
  (`netRewindAimOfLastTick`). Putting a sprite back keeps its exact place in
  its sector's list (`InsertSpriteSectBefore`). `tests/lagcomp/blood.sh`
  (free data; the host needs `-mp_spawnweap`, and the shooter `cl_autoaim 0`,
  because `-noaim` is overruled by the settings): 96% at 60 and at 100 ms
  each way with the tommy gun, 92% with the shotgun, 94% at 150 ms, none
  without.
- **Only the weapon each test fires was measured** (a pistol, the Uzi, the
  tommy gun and Blood's shotgun, Exhumed's M-60). The others go through the
  same wrapper in each game.

### A tick that is run again

A player's computer takes a state of an earlier tick several times a second
and runs the ticks since again (§4b). Those ticks must put the others back
exactly where their first run did, and where the host did, or a game that
was right comes out wrong. Two things in `nnbrewind.h` see to that:

- **32 ticks are kept**, for views up to 15 ticks old: a tick run again, up
  to 6 ticks back, still finds the oldest place it asked for.
- **Nothing is rubbed out when a player dies or teleports.** Each place says
  since which tick the player has walked without a break (`since`), and
  `NNB_RewindAt` asks the newest place up to the tick being run. A death in a
  tick that is about to be run again has, for that tick, not happened yet.
  (The first build rubbed the history out at the death: in Shadow Warrior at
  140 ms each way with 40 ms of jitter, 81 ticks a minute then differed on
  the host's count. Now none do.)

**Catching up after a stall.** A client eight or more ticks behind can
skip to a newer snapshot. Its local ring lacks the players' positions
on the skipped ticks. A shot made immediately after the jump may need
one of those positions. The optional `RPOS` section in
`glue/nnbrewindstate.h` carries the last 17 positions of each living
player, stopping at a death or teleport. The first position is absolute.
Later samples store changes to velocity, so steady motion compresses
well. PowerSlave also recovers the firing input's view age from its
received inputs when a bullet was already in flight.

Only a forward jump replaces the local ring. Same-tick updates and
replays keep their history. Older clients ignore the extra section.
With an older host, the client retains its local history and cannot
rewind into ticks it skipped.

### Versions

1.0.40 does not play with 1.0.39: `MMULTI_PROTOCOL` 16, Shadow Warrior
`GameVersion` 25 (24: the stream; 25: the age in the angle), Blood
`kNetVersion` 0x24f, Redneck Rampage `NETVERSION` 10, Exhumed
`kNetworkSnapshotVersion` 11.

## 4d. Zero ping: one's own doing at once (`source/glue/nnbzeroping.h`, `nnbzpfields.h`, `nnbahead.h`, every game)

`--zeroping` enables **hitscan**, **projectiles** and **environment** by
default (`nnbzpfields.h`). A bare switch, `all`, `on`, `true` and `yes` all
select the full set. Use `,` or `+` between field names, or `off` to disable it.
Hitscan is this computer's own: it changes nothing in the match, and each
player decides for themselves. Projectiles change the match (below), so the
host decides for everybody: its choice rides in two bits of every input
(`NNB_ZpMatchStamp` where the host bounds the view's age; Duke and Ion Fury
`EXTBIT_ZPMATCH_*`, RR `NET_ZPMATCH_SHIFT`, SW `SW_INPUT_ZP_*BIT`, Blood
`SYNCFLAGS::zpMatch`, Exhumed the input's low byte; none in lockstep), and
every computer takes them as the match plays the tick (`NNB_ZpMatchPlayed`).
Environment is drawn only: the host's turns it on for everybody in its match,
a player's own for itself. A player's `off` turns all of it off for that
player. What is shown: `NNB_ZpShown()`. `MMULTI_PROTOCOL` 18, Blood
`kNetVersion` 0x251.

### Hitscan

Async prediction runs the player's own movement ahead of the match; this runs
their **weapon** ahead too and shows what comes out: the gun's animation, its
sounds, and the spark or blood of a shot that hits at once. Nothing of it is
part of the match: no sprite is added, `krand()` is put back, damage,
switches, glass and bullet holes stay the match's.

- **The ledger** (`NNB_ZpAhead`, `NNB_ZpNote`, `NNB_ZpMatch`): the same shot
  comes by many times (run ahead, run ahead again after every tick or state,
  then played by the match). Each thing shown is written down under its tick
  and what it is, so it is shown once. A tick that runs again must come to the
  same entries, or a sound is heard twice. `nnbzpledger.h` keeps the
  original preview tick and the latest predicted tick separately. Each
  trace owns its impacts, including every pellet in a burst. Retiming a
  trace moves the pending confirmations together. Duke and Fury also
  identify the first shot and its local firing sound by the input that
  pressed Fire. The player's weapon and the world preview share this
  record, even when the host assigns the shot a later tick. If a
  returned row removes Fire from an already predicted tick, the next
  extension first rebuilds the weapon up to its previous input head.
  Otherwise a single prediction can process both the original and the
  rescheduled trigger. Only the sound of the displaced press moves.
  If the host has already sent rows past the click, none of those
  rows can contain it. Count the matching window from the first row
  still open. Keep the four previous presses for callbacks delayed
  past another click, even when the new weapon preview is already
  visible. When only a silent correction ran the weapon locally,
  the confirmed shot supplies the sound once.
  The first returned firing row anchors its confirmation window without
  extending the animation or suppressing later rounds of a held gun.
- **The impacts** are drawn as `tsprite`s on this computer's clock; the match's
  own spark for that shot is left out of the picture (`NNB_ZpHide`; a child of
  a sprite left out may be left out too: Blood's trail of blood, Ion Fury's
  blood splat). If a nearby snapshot would jump past a pending impact
  or a confirmed trigger whose first weapon step has yet to run,
  the client runs the intervening inputs so the shot callback can hide
  the confirmed sprite. For jumps over 24 ticks, the client loads the
  snapshot and discards local previews of skipped shots. Confirmed
  effects and newer shots survive.
- **The ledger's kinds** (`NNB_ZpKind`, `NNB_ZpIsKind`): the tiles of the
  impacts it drew and of the match's sprites it left out, and what a game
  names (Ion Fury's trail). The run ahead (below) shows what else a shot
  makes (Ion Fury's spark throws bits; Duke's bullet hole), and never a sprite
  of these kinds, which would be drawn twice.
- A new weapon that hits at once needs the same two calls as the others of its
  game: look for `NNB_Zp` in its source.

### Projectiles (as UT99's NewNet does it)

The match moves a player's new projectile (a rocket, a grenade, a fireball, a
thrown bomb) forward by that player's lag the tick it is fired, on every
machine: `NNB_FfSteps(age, ticksASecond)` steps of the game's own move function
(`NNB_FfMove` in `nnbrewind.h`), age the input's four bits of view age
(§4c), at most `NNB_FF_CAP_MS` (120 ms). Each step puts the others back where
the shooter saw them (the lag compensation's record), so what it hits is what
the shooter saw; if it hits something on the way, it explodes there.
`NNB_FfMoved` (`nnbahead.h`) logs "projectile caught up" with
`NNB_FIRELOG=1`. Per game: Duke and Ion Fury `A_ProjectileCatchUp`
(`actors.cpp`), RR the same in its `actors.cpp`, SW `SW_MissilesCatchUp`
(`weapon.cpp`, the sprites a weapon made: `NNB_ZpWatch`), Blood
`WeaponCatchUp` (`weapon.cpp`; `actProcessMissileMove` and
`actProcessThingMove` are one sprite's step of `actProcessSprites`), Exhumed
`Bullet_CatchUp` (`bullet.cpp`).

On the shooter's screen the projectile leaves the gun at once: the run ahead
draws it. On the others' screens the match's projectile first shows up that far
from the gun; it is drawn from where it left and goes twice as fast until it is
where it is (`NNB_ZpCatchUpBy`), so it is never seen to jump.

**Duke64 heat-seeking missiles.** The mod picks a target in the first
`EVENT_GAME` only. If that event sees the opponent's current position
before the catch-up steps see its past positions, a strafing opponent can
leave the search cone before the first check. `G_MissileGameEvent` runs
that check in the shooter's view, using the same host-bounded input age
as hitscan. Both the sprite and the player's eye height follow the rewind.
The cap on extra projectile movement still applies. The local prediction
keeps a private copy of player history and uses the same target ticks.
Beyond the last received movement input, the missile can follow a steady
strafe for up to eight ticks in the same sector with clear line of sight.
This estimate only affects the preview. CON controls ammunition, targeting,
team rules, turns and the spiral.

The shooter keeps the actual catch-up samples for the first picture after
confirmation. A full snapshot can skip the launch event, in which case
the missile's script counter provides its flight age. Corrections compare
the two paths at the same age so a deliberate turn stays visible. Incoming
missiles remain on the match timeline even if moving the local player
changes their course in the prediction.

### Environment: the match run ahead (`nnbahead.h`)

What a player does to the world (a door, a switch, a lift, an item picked up,
a turret turned, an enemy hit or killed, a projectile on its way) is shown
before the host has played it. Once for each new input of this player's, the
game keeps the match's state (`save`), runs the match's next ticks on this
computer, quietly, and takes the state back (`restore`): once with the inputs
it has of the others (none after those) and none of this player's newer than
the match, and once with them too. What differs between the two, and is this
player's doing (its owners lead to the player, to something it touched, or to
something shown before), is drawn from the run instead of the match: sprites
(`tsprite`s as the game's own sprite pass makes them), sectors (doors, lifts),
walls; its sounds and messages play now, and the match leaves them out when it
gets there (ledger keys `NNB_ZP_SOUND` for the player's own sprite,
`NNB_ZP_ENV`, `NNB_ZP_QUOTE`, `NNB_ZP_SPRITE`). A message the match gives
first is noted as its own (`NNB_ZpMatchOrOwn`, through
`NNB_AheadQuotedBefore`): a run behind the match, one in two parts a frame
apart, gave it again when it got to that tick. A sprite the run showed is
held on the screen as the run had it until the match's copy is there, then
slides over (`NNB_AHEAD_HANDOVER_MS`). Another player alive stood still in the
run, so it is never drawn from it (`mayShow`).

- **What a game passes** (`nnb_aheadgame_t`): save, restore, the next tick,
  the end of this player's inputs, one tick of the run, the player's sprite,
  whether there is something to run for (a use or fire key, an item or enemy
  near, a turret it is on), its sprite pass, a sound and a message played now,
  and optionally the owner of a sprite, `mayShow`, `isProjectile`, a hash of
  its own sprite data. Duke, Ion Fury and RR share `glue/nnbahead_eduke.h`;
  each game has a `net_ahead.cpp`.
- **In a run** (`g_nnbAhead` 1, or 2 for the run without the player's
  inputs) the game must do nothing that is not part of its state: no sound
  (`NNB_AheadHeard`), no message (`NNB_AheadQuote`), no palette change (the
  engine's palette functions return), no network, no demo, no record of ticks
  (lag compensation, sync check, ledger), no interpolation record. The match
  then asks `NNB_AheadPlayedBefore` / `NNB_AheadQuotedBefore` before a sound or
  a message.
- **Restore leaves this computer's own as it was**: prediction, sync check,
  sounds heard, the picture's glides, the map as seen, input FIFO, what the
  view adds to the next input. Test with `NNB_AHEADLEAK=1`: it compares the
  program's memory before and after a run and prints "aheadleak:" lines with
  the offsets that changed (map them to symbols with the program's symbol
  table). Expected: the engine's changed-flags, the run's own buffers.
- **Cost**: at most `NNB_AHEAD_MAXTICKS` (16) ticks, within
  `NNB_AHEAD_BUDGET_PCT` (10%) of the time. Measured with two players on one
  computer and 120 ms round trip: SW 1.6–3 ms a run, Duke 3, RR 2.4, Blood
  2.7, Exhumed 0.8, Ion Fury 7–9 (its scripts); Ion Fury then runs for about
  every second input.
- **Splitting environment prediction**. Each pass of `NNB_AheadRunPart`
  starts from its own copy of the match. Short comparisons can run after
  successive page flips. At a mean cost of 8 ms or more, the passes instead
  run immediately before and after the same draw. This reduces the chance
  of new network input invalidating the first pass. The second part is run
  only if the match is where it
  was at the first: the same tick, no state taken in place since
  (`g_nnbStateLoads`, counted by `nnbresync.h` and `nnbstream.h`), none of the
  others' inputs come since (the game's `inputsSeen`); else the first part is
  left and the next run starts again. Not while this player's own view is the
  run's (it would be a picture behind), and only for a game whose runs take
  `NNB_AHEAD_SPLIT_MS` (4 ms) or more on average (Ion Fury, Duke on a busy
  map): Shadow Warrior's took 1.7 ms, and in two parts its match was copied
  twice and two pictures waited instead of one. A run is made at every other input
  of this player's, unless the newest pressed a key that does something to
  the world (`intent` returns `NNB_AHEAD_WHY_KEYS`). Movement
  (`NNB_AHEAD_WHY_MOVE`) can start an environment comparison when the
  player could interact with a nearby actor. Looking around uses local
  view prediction alone unless an earlier action still needs simulation.
  Once only known changes remain, one pass keeps objects like lifts moving
  without comparing the entire world again. An accepted run publishes
  both camera samples together so interpolation uses a single timeline.
  During an active flight a client over its prediction budget can refresh
  the path halfway through the eight-tick extrapolation window. This keeps
  a missile moving during a transient frame spike. The displayed extension
  stops at the last visible point when the path reaches a wall.
  Fury checks reach using the scripts' distance measure so walking past
  scenery outside pickup range doesn't keep simulating the whole level.
  In Duke and Ion Fury the
  per-actor script variables are left out of the run's copy
  (`g_localPredictionCheckpoint`): the run's ticks log every write to them through
  `GV_ACTOR_WRITE` (and `loadmapstate`'s through `Gv_AheadLogArray`), and the
  restore takes the log back (`Gv_AheadUndo`, gamevars.h). Ion Fury's are
  4.5 MB of its 11.5 MB. Measured roaming on hollywood.map, 120 ms round
  trip, at 240 pictures a second: a run of Ion Fury's took 10.8 ms in one go
  (copy 1.7, each restore 1.5), and nearly every run made a picture late;
  turning, the view's step from picture to picture varied by 0.32 to 0.42
  degrees (0.01 with no run). In two parts, 4.2 ms each (copy 0.6, ticks
  3, restore 0.7); the turn varies by 0.01 degrees, as with no run.
- **Timing** (1.0.59; every game): the run is drawn blended by this
  player's own input clock, the one its predicted view uses (Duke and RR
  `ototalclock`, Blood `gNetFifoClock`, SW `camsmoothratio`, PowerSlave
  `ExNet_OwnSmooth`), never the match's ticks, which come a round trip later
  and unevenly (SW's turret stood still and jumped). A run takes milliseconds:
  `NNB_AheadFrame` reads the clock again after it, and the game reads its
  picture's clock after the run, never before (else the first picture after a
  run is drawn for a moment gone and the next one leaps). Duke, Ion Fury, RR,
  Blood and PowerSlave run right after a new input, just after a picture, so
  the run fills the time to the next one (Ion Fury on DWANGO: no more view
  leaps). A copy of the weapon drawn ahead (SW's panel) is made again at the
  next run after a state load, not dropped: dropped, the match's weapon was
  drawn for one picture (`pWeaponAheadAgain`).
- **A display that tells no refresh rate** (1.0.61): Duke, Ion Fury and
  RR's `calc_smoothratio` (baselayer.h) worked out the picture's place
  between two ticks through the display's refresh rate, and a display that
  says 0 (Xvfb, some virtual machines and Wayland set-ups) made it 0: every
  picture was drawn at the tick, and everything moved in steps of a tick. It
  needs no refresh rate now. (Tests on Xvfb before this measured steps.)
- **Floors drawn ahead carry what stands on them** (`NNB_AheadFloorMoved`,
  `NNB_AheadViewFloorMoved`): the player's view on a lift it started, and the
  match's sprites on it.
- **Moving doors and trains.** The `worldView` callback asks the scheduler
  to keep simulating geometry that can carry the camera. Near a swinging
  or sliding door, the movement predictor otherwise tests every pending
  step against the same confirmed wall. Duke and Redneck use the player's
  position from the same two simulation ticks as the moving walls. They
  keep doing so until the match has caught up with the swing, even if a
  fast door has already stopped locally. Shadow Warrior follows the same
  principle while boarding a moving sector, riding it and stepping off.
  `NNB_AheadTouchGeometry` includes the shared portal endpoints on the
  neighboring side.
- **Projectiles crossing stacked rooms.** Blood's paired links translate
  the room coordinates. `NNB_ZpLinkSample` measures movement relative to
  each side's plane. If the last two samples span a crossing, the rendered
  missile can continue in the new room until the next sample arrives.
  Connected YAX sectors share coordinates, so `NNB_ZpYaxSample` walks
  their common planes to select the sector containing the interpolated
  point. An unrelated teleport still switches directly between samples.
- **A state load is not a reset** (`NNB_AheadHold`): when the match goes back
  a few ticks to take the host's state, what the run showed stays and the next
  run goes on from it; only a new level or game resets it.
- **Projectiles drawn from the run** (1.0.60): a run's two pictures are
  blended only between the same object, the same sprite number made at the
  same tick (`ts_t::born`, `NNB_AheadSameTs`): a projectile that ended in a
  tick and a new one made in its slot in that tick were blended into each
  other (PowerSlave's flames swept back 1700 units). The hand-over to the
  match's copy prefers the run's sprite of the same number before the nearest
  (the cobra staff's eight parts slid 400 units), and a slot held for a
  hand-over is let go when the match makes a new sprite in it at a later tick
  (`matchTickNow`; a new flame in an old flame's slot skipped its hand-over and
  leapt). PowerSlave draws its grenades and snakes from the run (statnum
  200–202; a snake's owner is a run record: `Ahead_OwnerOf`), and blends every
  sprite between ticks in classic sessions too (the KEX bridge,
  `KexView_SnapshotSprites`); a player's `tclocks` is set from the wall clock
  when ticks run, so the blend is not pinned at the newest tick.
- **Pieces of what this player broke** (1.0.61): a sprite made in a run is
  shown when its owner chain leads to this player or to something it touched
  (`NNB_AheadOrigin`). The pieces a thing throws when it breaks have no owner
  (Blood's gibs: `GibFX`, `GibThing`, and what `actActivateGibObject` drops),
  so a vase went at once and its shards came a round trip later (234 ms at
  60 ms each way). The code that makes them names what they are pieces of
  (`NNB_AheadCause`, run only), `NNB_AheadOwner` follows that where the owner
  says nothing, and the run marks what it changed of the match's sprites
  before it looks at what it made (a vase can come after its pieces in the
  sprite list). Test: `bloodvase.py`/`vase.sh`/`vasecheck.py` (goal-1220
  folder): the shards are drawn in the picture the vase goes in.
- **What the match makes later is the cause's too** (1.0.61): pieces and
  trails a thing makes in the match at a later tick (Blood's burning
  napalm, its gibs from a timed event or an animation's callback) name what
  they come from (`NNB_ZpCauseBegin`/`End` around Blood's `evProcess` and
  `seqProcess` callbacks; `nnb_zeroping_t::cause1`), so `NNB_AheadOwner`
  finds this player through them in the match as in a run.
- **A projectile's trail is not drawn ahead of it** (`NNB_ZpCatchTsprites`,
  1.0.61): while a projectile is drawn sliding over from where it was to where
  the match has it, what it left behind (Duke's rocket smoke, made at the
  match's place) was drawn ahead of it, and the rocket flew into its own
  smoke. A tsprite made by the sliding projectile (`NNB_AheadTsMaker`) that
  lies ahead of the drawn projectile on the rest of the slide is left out of
  that picture. Test: `goal-1220/rpg/rpg.sh` and `smoke3.py` (smoke more than
  64 units ahead of its rocket: 21 of 21 rockets before, none after).
- **Local flights and their trails** (1.0.78). A delayed trigger may
  have no launch in one replay. `NNB_AheadDelayedTrigger` preserves
  visible missiles when a host row replaces the client's firing input.
  Games with an explicit press ID keep using that ID. The other games
  match the tile and volley order inside a bounded interval. A snapshot
  can confirm an existing path without running the local spawn callback.
  If the match runs a launch before any preview, the first picture uses
  the recorded muzzle position with the game's own directional sprite.
  While waiting for the next sample, `NNB_AheadClearFlight` checks the
  route through linked ceilings and floors in each room's coordinates.
  The local flight and remote catch-up passes mark hidden effects in
  `nnb_zpcull_t`. Only after both have checked the parent in the correct
  sprite list can the renderer remove those entries. This keeps smoke
  behind the displayed missile without changing collision or damage.
  See `tests/statestream/trorpath.cpp` and `tests/lagcomp/launch.py`.
- **First movement after a delayed throw** (1.0.79). Shadow Warrior
  moves a missile once every two or four ticks. A star first drawn on
  an odd tick may wait one tick for movement, then wait two in a
  replay of the same input on an even tick. `NNB_AheadFlightPose`
  remembers the initial wait and shifts the sample time by the change
  in that wait. It preserves the elapsed flight time across replays
  and through the limit on extrapolation. Before the first measured
  step, the launch velocity can supply up to two ticks of movement.
  The same visibility check as for a measured segment keeps the
  projectile at the last clear point if it encounters a wall.
- **A projectile keeps its way between runs** (`NNB_AheadKeepWay`, 1.0.61):
  each projectile drawn from the run is followed from picture to picture
  (`drawn_t`: place, speed per millisecond, which run). When a new run puts it
  more than 24 units off the way it was going, the difference is eased out
  over 120 ms (`NNB_AHEAD_EASE_MS`) instead of shown at once (Ion Fury's
  grenades, which a run every third tick put 300 units further on). Each
  visible sprite carries its own residual offset. A second correction
  compares against the partially blended picture and replaces this offset
  so the old one cannot move a projectile twice. The
  hand-over to the match's copy starts from where the last picture drew the
  stand-in, worked out at the next picture (`pend_t`), so it does not leap
  back to a place of an older picture. A slide of the match's copy of an
  object of the run (`NNB_ZpCatchTsprites`) moves only the match's tsprites
  of that number, not the run's (a star thrown just after another took that
  one's slide and leapt 1150 units). Projectiles go into a run's picture
  before anything else, and a picture holds 1024 tsprites
  (`NNB_AHEAD_TSPRITES`; a room of smoke filled the 512 and the rockets went
  missing for a picture). Test: `goal-1220/projsteps2.py <out> <tiles>`
  (each projectile's first tsprite only, so not its floor shadow): steps
  over 1.8 times the usual, steps that stand or go back, in flight only, and
  apart from pictures where several do at once (a late picture). Ion Fury's
  grenade 4 leaps a run before, none after; SW's stars, Blood's napalm and
  flares, RR's and PowerSlave's shots none but bounces.
- **The view is the run's** (`NNB_AheadViewFromRun`, 1.0.60): while this
  player's view comes from the run (SW on a turret, `SW_AheadView`; a lift it
  rides, `NNB_AheadViewFloorMoved`) the budget is four times as large. Left out
  for lack of time, the turret's aim coasted on the last turn for 80 ms and
  then leapt 28 degrees.
- **Test aids**: `NNB_SKINLOG=1` (Duke, Ion Fury: each change of the action
  a player in a skin is drawn with, such as its attack while it fires),
  `NNB_FRAMELOG=<ms>` (Duke, Ion Fury: where the time between
  two pictures further apart than that went: ticks, runs ahead, the picture,
  the rest), `NNB_AHEADLOG=1` (each run: ticks, times, what differed),
  `NNB_AHEADLEAK=1`, `NNB_AHEADOFF=1` (no run), `NNB_AHEADBUDGET=<percent>`,
  `NNB_AHEADONEPART=1` (every run in one go, not in two parts),
  `NNB_FIRELOG=1/2/3` (the ledger; 2 "projectile made"; 3 in Blood every
  sprite a weapon made), SW `NNB_TESTSO=<player>` (puts that player on the
  first turret at tick 80) and `NNB_TESTGIVE=1` (every player gets every
  weapon and its ammo; also Duke, Ion Fury and Redneck Rampage, where Ion
  Fury's Disperser comes loaded with grenades, tile `P_BOMBETTE` 6806, and
  its key switches to shells), `NNB_VIEWLOG=1` (Duke and SW: the view, picture by
  picture, with the blend; RR and Blood too), SW `NNB_PANELLOG=1`,
  `NNB_SOUNDLOG=1`, `NNB_TSWATCH=<tile>`, Ion Fury `NNB_RESPAWNLOG=1`, SW
  `NNB_TESTFACE=3` (a steady turn, the other way every 60 ticks),
  `NNB_TESTAT=<player>,<tick>,<x>,<y>,<z>,<angle>` (Duke, Ion Fury, RR:
  `glue/nnbtestat_eduke.h`; Blood by frame, with `NNB_LINKLOG=1` listing the
  level's links), `NNB_TESTCROUCH=<ticks>` (Duke, RR, Blood: into water and
  out). Going under water and out is predicted in every game: Duke and RR
  copy the water's transports on the prediction's copy, Blood its links
  (`fakeCheckLink`, moving the eye's spring and the picture's blend with the
  player, as `playerCorrectInertia` does), SW and PowerSlave run their own
  code on the copy.

## 4e. Demos (`source/glue/nnbdemo.h`, every game)

A demo (`.dmo`) is the inputs of every tick, a check value of the world at the
start of every tick, and the state of the match every 4 seconds: the same state a
late joiner is sent (§2, `glue/nnbstate.h`). Playing it is running the same
ticks; going to a moment is loading the nearest state before it and running the
ticks from there without a picture. What that asks of a change:

- **Anything that changes the world and is not an input** (a player who joins or
  leaves, a saved game, a cheat, a repair by the host's state) must tell the
  recorder: `NNB_DemoRecCut`. It then writes a state, which the player takes at
  that tick. The recorder finds most of these by itself, because the world at
  the start of a tick is not the one the last tick left; a game tells it
  when it knows.
- **A player's recording holds the last 45 ticks back**, because a state from
  the host may have them run again (§4b).
- The check value is the game's own sync check and, for every game alike, each
  sprite, wall point and sector height whole (`NNB_DemoCheck`).
- The player puts the world right at the next state when a check value differs,
  and says at the end how many ticks did. **It must say 0.**
- **A picture must change nothing in the game.** In a match the local player is
  drawn from the prediction's copy, which is thrown away. The player of a demo,
  and a view of somebody else in a match, draw the game itself: in Duke's family
  `Net_BeginWatchDraw` and `Net_EndWatchDraw` (`net_predict.cpp`) put back the
  players, sprites and game variables that the scripts' drawing events wrote.
- Each state is a difference from the one before it, every eighth one from the
  last whole state, and a whole one comes after 40. A part of a state that grows
  in its middle moves all that is behind it and makes such a difference as large
  as the state (Duke's per-actor variables have spare rows for that reason).
- The level, its map and the mods are named with size and MD5
  (`vfsUsedFiles`). A change of level or mods begins another file.
- **A recording ends as it should at any end of the program but a crash**: at
  exit (`atexit` in `NNB_DemoRecStart`), and on SIGINT or SIGTERM, which only
  ask for it (`NNB_DemoOnSignal`): the next recorded tick exits, and an alarm
  ends the program 10 s later if none comes. A demo without its `DONE` is
  played as a match that is still going on.
- **A demo that cannot begin** (another version of the game's data, every state
  damaged) goes back to the menu: a game's `end()` must take down only what its
  `load()` set up (Shadow Warrior: `SW_DemoEndLevel`).
- A live stream is the same file, read while it grows. It is only ever added to.
  Every key state (a whole one, or a difference from one) begins with an index of
  the states so far, and every block of ticks points back to the last one, so a
  viewer who comes late reads the beginning, the last 64 KB and what those point
  to (`glue/nnbdemofeed.h`). `--stream-demo` adds to the file on a web server
  (`glue/nnbdemolive.h`); the last chunk of a file names the part the match goes
  on in, also across a server's restart with another mod (`NNB_DemoCarryArg`).
- One timeline for a match on a web site: a finished part ends with its `DONE`
  (24 bytes: its ticks, the part it goes on in), so the feed asks for each other
  part's last 24 bytes alone (`Range: bytes=-24`; a server that gives no part of
  a file sends all of it, which also works) and `outline()` gives the lengths of
  all of them. A part still being recorded has no `DONE` yet: its length when it
  was left, grown with the time since. A moment in another part is gone to with
  `goTo()` and then the moment in it (`jumpTo`, `jumpAt` in the player);
  `stay()` takes such a jump back while it is still loading.
- The container and the list of its chunks: `glue/nnbdemofile.h`.
- **Tests:** `tests/demo/run.sh [game...] [play|jumps|live|endless|file|late]`, and a match with
  two players and a bad line recorded at both ends. `NNB_DEMOVERIFY=1` compares
  the player's world with every state, byte by byte (`tests/demo/README.md`).

## 5. Game data, packs, and map cycles

Use `-gamegrp /path/to/DUKE3D.GRP` to select Duke Nukem 3D 1.3D or Atomic
Edition. Each player needs a local copy of the server's base GRP. When the
server identifies a known edition, the client selects that edition from its
installed data. Use the same NNBuild build on the server and clients.

Enter these commands in a master/slave server console.

```text
map E1L3
map "maps/User Arena.map"
mod "packs/arena.pk3" E2L1
map "maps/User Arena.map" "packs/arena.pk3"
mod base E1L1
```

Use `map` to change levels within the current pack, optionally supplying a
different pack after the level. `mod <pack> [level]` selects a pack and defaults
to E1L1. Packs use GRP, ZIP, PK3, PK4, or SSI format, with resources at the
paths the game expects. A pack can supply `EDUKE.CON` or `GAME.CON`, definitions,
episode maps, art, sounds, and music. Episode identifiers follow the active
pack's CON definitions.

A pack change validates the target in a separate process, then starts a fresh
match on the same address. Connected players reconnect automatically. New and
returning players fetch missing packs before compiling CON and loading art.
User maps and same-name map art, map hacks, and music go into a content cache.
The server checks which files each player already has and sends the missing
files. The running match stays open if pack validation fails.

Use `sv_maprotation 1` for sequential rotation on level completion,
`sv_maprotation 2` for random rotation, and `sv_maprotation 0` to disable
automatic rotation. `nextmap` advances the cycle on demand.

```text
mapcycle add base E1L1
mapcycle add "packs/arena.pk3" E2L1
mapcycle add "packs/arena.pk3" "maps/User Arena.map"
mapcycle list
```

For a persistent cycle, put the entries in `maplist.txt`, one per line. A
single level or map path uses the current pack. With two fields, the first is
the pack path, `base`, or `current`. Quote paths with spaces and use `#` for
comments. `mapcycle reload` rereads the file. Console edits stay active through
pack changes and last for the server session.

---

## 6. Dedicated server

- `-dedicated`: headless (`g_forceHeadless` — dummy video, no draws, no sound),
  slot 0 is a non-playing spectator (`g_netServerDedicated`, hidden from the
  scoreboard/fragbar), stdin console (`g_netServerConsole`).
- `OSD_PollStdin` reads complete lines without blocking the simulation.
  The dedicated console accepts `quit` while waiting for the first player.
  During a match, `quit`, SIGINT and SIGTERM give peers a shutdown notice
  before the process exits. The host allows up to 400 ms for acknowledgments
  across all peers. A content switch retains its separate reconnect path.
  With `--mcp-stdio` the MCP service owns standard input.
- Host commands include `kick`, `ban`, `unban`, `listban`, `listplayers`,
  `map`, `mod`, `mapcycle`, and `nextmap`.
- Use `--mcp-http PORT` or `--mcp-stdio` for MCP server status and the same
  console commands. See [MCP controls](MAP_EDITOR.md#control-the-game-server-or-local-editor).
- **macOS note:** `Bgetappdir()` must not be called at `app_main` top — spinning
  up NSBundle/CoreFoundation before Cocoa init corrupts later SDL/Cocoa startup
  and crashes headless servers. Resolve such paths lazily.

### Startup commands and scripts

`-c` and `--cmd` take a command or a quoted multiline argument. `-cf` and
`--cmd-file` take a text file with a command per line. Repeat these options to
combine them. The server runs the commands in argument order once its game
console is ready. The legacy `-c1`, `-c2`, and `-c3` game mode options still work.

```sh
./nnbuild -dedicated -startnow -c2 --cmd-file startup.txt --cmd "echo Server ready" \
  --server-js ./server.ts --js-allow console -net /p23513 /n0:4
```

Gameplay scripts loaded via `--js` or `autojs` run in separate sandboxes.
Use `--server-js` to register player commands or send private replies.
Add `--js-allow console` for trusted administration scripts that need to run
commands. See [Script permissions](../../docs/src/modding/permissions.md).
Server-only world changes should use synchronized
host commands such as `spawn` and `monsters`. JavaScript state and timers are
initialized again on a pack change.

```ts
import { registerCommand, sendMessage } from 'nnb';
import cvar from 'cvar';

const minute: number = 60_000;
setInterval(() => {
    sendMessage('The map changes in one minute.');
    setTimeout(() => cvar.run('nextmap'), minute);
}, 10 * minute);

registerCommand('help', ({ reply }) => {
    reply('Commands: !help, !rules');
});
registerCommand('rules', () => 'Play the objective and keep chat friendly.');
```

Players enter `!help` in the usual multiplayer chat box. A message beginning
with `!` goes to the server command handler. The handler receives
`{ player, command, args, reply }`. Calls to `reply(text)` and returned strings are
delivered only to the requesting player.

---

## 7. Local test recipe

Build:

```
make nnbuild
# Windows cross:
make PLATFORM=WINDOWS CROSS=i686-w64-mingw32- obj=obj-win32 HAVE_FLAC=0 nnbuild
```

Two local instances (server + client) on E1L1:

```
# dedicated server (4 slots, start immediately)
./nnbuild -usecwd -name SERVER -dedicated -startnow -v1 -l1 -net /p23513 /n0:4
# client, joining self
./nnbuild -usecwd -ns -nm -name PLAYER -net /p23514 /n0 127.0.0.1:23513
```

- `-ns -nm` = no sound / no music (quieter test clients). `-usecwd` keeps
  config/log in the working dir (`nnbuild.cfg`, `nnbuild.log`).
- **Desync check:** `grep -iE "Desync|Out Of Sync" nnbuild.log`. Zero = good.
- Feed the dedicated console from a script via a FIFO on stdin (signals like
  SIGTERM kill too hard to trigger the graceful `SK_GAMEQUIT` path).

---

## 7b. Masterserver, lobby & STUN

A standalone public directory + NAT-punch rendezvous, run with
`nnbuild -masterserver [port]` (default **23519**) or as the separate program
`nnbuild-lobby [port]` (`source/tools/src/nnbuild-lobby.cpp`, built with
`make nnbuild-lobby`; it compiles `masterserver.cpp` and needs no SDL). Own UDP
protocol, independent of the game transport: 4-byte magic `"NBMS"` + 1 type byte.

The default lobby everywhere is `NNB_DEFAULT_MASTERSERVER`
(`source/glue/nnbdefaults.h`), the public `nnb.ms.nukemnet.com`. NukemNet's server
answers there with an implementation of its own (TypeScript,
`server/src/open-servers/nnbuild-lobby.ts` in NukemNet), and each match is also an
entry of NukemNet's server list. **A change of the protocol below has to be made
there too**, or the public lobby does not have it.

- **Can players reach the host?** (`MS_STATUS`, `0xBC`, lobby to host:
  `[serverId u32 LE][msliststate_t u8]`): NukemNet's lobby asks each match's game
  port from a port the host has not written to (mmulti's `MMULTI_PROBE_QUERY`; for
  Blood and Redneck Rampage the start of an ENet connection, taken back at once)
  and answers every report with what it found: checking, listed, unreachable,
  refused. `ms_liststate` logs each change, `Masterserver_ListState()` has the
  last one. `Masterserver_AdvertisePulse` reads the advertise sockets
  (`Masterserver_HostPump`), so every game hears it, those without a pump of
  their own too. `nnbuild-lobby` never sends it, and hosts from before ignore it.
  Test: `tests/lobby/status.py`.

- **Abuse limits** (server side, `ms_rate_ok` / `MS_MAX_PER_ADDR`): 60 packets
  per 10 s per source address (IPv6: per /64), the rest dropped unanswered, so
  a forged source address cannot use the big list answer to flood someone; 8
  entries per address; names and maps reduced to printable ASCII.

- **Advertise** (`MS_ADVERTISE`/`_STOP`): a host started with `-advertise <addr>`
  pulses name/gameport/players/map from `Net_HostAdvertise` each frame; the
  master keys the entry off the packet source. `-advertise` must precede `-net`.
- **Games** (`Masterserver_SetGame`): one lobby holds every game's matches.
  `MS_ADVERTISE` ends with the game's name (`Net_LobbyGameName()` for the Duke
  family: `duke`, `duke13`, `duke-shareware`, `duke-worldtour`, `nam`, `napalm`,
  `ww2gi`, `ionfury`; `sw` / `sw-shareware`, `blood`, `rr`, `exhumed` are set by
  those games with `NNB_SetLobbyGame`). `MS_LIST_REQ2` carries the wanted name
  and `MS_LIST_RESP2` returns only matching entries, each with its name.
  `Masterserver_QueryList` asks for the program's own game;
  `Masterserver_QueryListAll` (the `serverlist` command) asks for all. An older
  lobby ignores `MS_LIST_REQ2`; after 600 ms the client falls back to
  `MS_LIST_REQ`, which lists everything without names. An older host has no
  name and is left out of named lists.
- **Info** (`Masterserver_SetInfo`): what a match says about itself, as
  `key=value` lines (the keys are listed in `masterserver.h`: `port`,
  `portver`, `edition`, `maptype`, `maptitle`, `mods`, `mode`, `monsters`,
  `skill`, `skillname`, `web`, `password`, `bits`). They travel at the end of
  `MS_ADVERTISE`, after the game's name, where an older lobby does not read.
  The lobby stores them untouched (480 bytes at most) and returns them with
  `MS_LIST_REQ3` / `MS_LIST_RESP3`: the list in pages (`[total][first][count]`
  and the entries), at most `MS_LIST3_PACKETS` packets per request, the
  client asking again from where it stopped. The client asks the three ways
  newest first, 400 ms apart, and reads the first kind of answer that
  arrives. `Masterserver_Info` reads one value, `Masterserver_DescribeMatch`
  makes the lines the menu and `serverlist` show. Duke sets its facts in
  `Net_SetLobbyInfo` (oldnet.cpp) before every report.
- **For web pages** (`ms_http_*`): the lobby also listens on TCP on its port
  number and answers `GET /list.json[?game=...]` with the same list as JSON
  (`Access-Control-Allow-Origin: *`). Connections are handled in the same
  `select` loop and never waited on. The web build's
  `Masterserver_QueryListBegin` / `...Poll` are the page's `fetch` of that
  (`platform/web/webnet-lib.js`, `nnb_lobby_list_*`): `https://<lobby>/list.json`
  from a page on https (a web server in front of the lobby passes it on, see
  `docs/deploy/nginx-nnb.ms.nukemnet.com.conf`), the lobby's own port from a
  page on http.
- **List** (`MS_LIST_REQ`/`_RESP`): the `serverlist` console command calls
  `Masterserver_QueryListAll` (blocking). The in-game **JOIN GAME** menu
  (menus.cpp case 20020) uses `Masterserver_QueryListBegin` / `...Poll`, which
  run the same query on a worker thread so the menu never waits on DNS or the
  lobby.
- **STUN / hole-punch (IPv4 + IPv6)** (`MS_PUNCH_REQ` → `MS_PUNCH_NOTIFY` +
  `MS_STUN_RESP`, marker `"NBPH"`): when a client's direct connect stalls it
  sends `MS_PUNCH_REQ` **from its game socket** (`mmulti_sendraw_str`, so the
  master sees the real game endpoint), contacting the master over the **same
  family as the join target** (`MakePunchReq` picks v4/v6 to match). The master
  tells the server to punch toward the client (`Masterserver_HostPump` →
  `mmulti_punchto_str`) and tells the client the server's address; both address
  strings carry `[ipv6]` or `a.b.c.d`. The master sends each reply/notify out
  the socket matching the destination family (`ms_send_family` over `g_msSock4/
  6`). Both sides fire packets from the game socket to open the path; mmulti's
  enet connection then goes through. The join relaunch carries the master via
  `-masteraddr` so the connecting client punches through the same one.
- **Join flow**: menu join → the **CONNECTING** screen (menus.cpp case 20022)
  drives `Masterserver_JoinBegin` / `JoinPoll` / `JoinCancel`, a non-blocking
  state machine polled once a frame. It opens an IPv4 and an IPv6 socket on
  `NET_JOIN_PORT` (23530, the port the match will use, so an opened NAT path
  carries over) and sends the **probe** `MMULTI_PROBE_QUERY` + 4 random bytes to
  each listed address every 400 ms. The host's mmulti answers
  `MMULTI_PROBE_REPLY` + the same bytes + its free-slot count, statelessly (no
  slot is claimed, the answer is no bigger than the question). From 1.2 s on it
  also sends `MS_PUNCH_REQ` to the lobby from the same sockets, per family.
  Decision: IPv6 wins when it answers; after an IPv4 answer IPv6 gets
  `MSJOIN_V6_GRACE_MS` (2.5 s) more; `cl_preferipv6 0` = first answer wins; no
  free slot → "is full"; nothing in `MSJOIN_TIMEOUT_MS` (25 s) → back to the
  list. Then `Net_LaunchAddress` relaunches the process as a client (`execv`)
  with `-net … host:port` + `-punchtarget host:port`. If that connection still
  fails (~28s) `Net_LaunchMenu` relaunches back with `-joinerror <msg>`.
  A typed host name skips the screen (asking first would need a DNS wait).
- The master and lobby handle **IPv4 and IPv6** (separate `AF_INET`/`AF_INET6`
  sockets; exact per-family `addrlen` — macOS rejects `sockaddr_storage` len for
  v4). A server advertises over **both** families when it can: `SetAdvertise`
  resolves the master's A + AAAA records, opens a v4 and v6 advertise socket, and
  tags each pulse with a random `serverId` so the master merges the two into one
  listing carrying both endpoints. IPv4 is mandatory; IPv6 is optional.
- **The game transport (mmulti) itself is dual-stack** — see §7c. Which address
  of a lobby row is used is decided by the CONNECTING screen (above).

## 7c. IPv4 + IPv6 game transport (mmulti)

mmulti's enet host uses enet's dual-stack `AF_INET6` socket (`IPV6_V6ONLY` off),
which carries both families. Where the system has no IPv6 sockets, or will
not turn `IPV6_V6ONLY` off, `enet_socket_create` falls back to an `AF_INET`
socket (`enet_socket_create_dual` in the vendored `enet.h`, Unix and Windows;
Blood and Redneck Rampage get it too). enet still holds every address as an
IPv4-mapped IPv6 address; `enet_sockaddr_for` / `enet_address_from_sockaddr`
translate for such a socket, `enet_socket_is_ipv4()` says which kind a socket
is (the log says `IPv4 only`), and a datagram for a real IPv6 address on it is
dropped like a lost one. enet.cpp's WebTransport/WebRTC output does the same.
Test: an `LD_PRELOAD` that makes `socket(AF_INET6, ...)` fail, or
`NNB_ENET_IPV4ONLY=1`.

- Every peer is identified by its full socket address (`sockaddr_in6`), not a
  32-bit IPv4 + port. IPv4 peers are held as **IPv4-mapped** addresses
  (`::ffff:a.b.c.d`), as enet gives them; `sin6_family == 0` marks an empty slot.
  Helpers: `addr_valid/addr_eq/addr_eq_ip/addr_set4/addr_get4/addr_to_str/
  addr_from_enet/addr_to_enet`.
- Peer specs (`/n0 host`, manual entry) resolve via `getaddrinfo` (`resolve_peer`):
  `a.b.c.d[:port]`, `[ipv6::addr]:port`, bare IPv6 literals, and hostnames; an
  IPv6 result is preferred when a name has both. (Not enet's own
  `enet_address_set_host`, which on Windows knows IPv4 names only.)
- The IPv4-oriented ban/`getslotip` code keeps its 32-bit view through
  `addr_get4` (returns 0 for a real IPv6 peer); `mmulti_getslotaddrstr` gives the
  full address for logs / the connected-players list.

Files: `source/nnbuild/src/masterserver.cpp` / `.h` (protocol + rendezvous),
`oldnet.cpp` (advertise/pump/launch), `menus.cpp` (Host/Join UI).

---

## 7d. Players in a web browser (WebTransport and WebRTC)

The web build (`PLATFORM=EMSCRIPTEN`, `docs/src/building/web.md`) can join a
match. A page cannot send UDP, so a host also answers **WebTransport** (QUIC
datagrams) and **WebRTC** (a data channel) **on its game port**, and hands the
game datagrams it gets that way to enet as if they had come by UDP. Nothing
above enet's socket knows the difference: a browser player is a slot with an
address like any other, and the reliable stream, late join, rejoin and desync
checks are the same code. Since 1.0.7 Duke Nukem 3D, Shadow Warrior and Exhumed
reach the transports exactly as Blood and Redneck Rampage do (below): mmulti's
enet host is attached with `enet_webnet_attach`.

Build: `USE_WEBNET` (GNUmakefile; on for Linux, Windows, macOS and BSD hosts,
never for the web build). Run time: a host takes browser players whenever it
hosts in master/slave mode; `--noweb` (`mmulti_allowwebplayers(0)`) turns it off.

**Host side** (`source/build/include/webnet.h`):

- `webnet.cpp` sits between enet and the two transports. enet's socket hook
  (`enet.cpp`) offers it every datagram that is not from a native player's address:
  - from a known browser peer's address: it goes to that peer's transport;
  - from an unknown address: a STUN message (cookie `2112A442` at byte 4) is
    offered to WebRTC, a QUIC long-header packet of 1200 bytes or more to
    WebTransport; anything else is enet's (a native player's connection request).
- `webnet_rtc.cpp`: ICE lite (answers STUN checks; fixed ufrag and password,
  `webnet_rtc_ids.h`), DTLS 1.2 through Mbed TLS (`source/mbedtls`), its own
  small SCTP, one data channel (id 0, negotiated, unordered, no retransmits).
- `webnet_wt.cpp`, `webnet_wt_h3.cpp`: QUIC through quicly with picotls
  (`source/quicly`, `source/picotls`), the little of HTTP/3 that a WebTransport
  session needs, and its datagrams.
- Neither uses threads or sockets of its own: enet's socket sends for them
  (`webnet_host_io::udp_send`) and `webnet_tick` runs their timers from the
  socket hook.
- Their own limits, apart from the game's: 32 connections each; a connection
  that does not finish opening is dropped after 10 s (WebTransport) or 15 s
  (WebRTC), a silent one after 30 s; WebTransport accepts at most 8 new
  connections a second. The game's 5 s silence time-out acts long before the
  30 s one for a player who is in a match.
- Both were fed malformed and replayed traffic under the address and
  undefined-behaviour sanitizers (`tests/webnet/*/fuzz.py`). They parse bytes
  from anyone who can reach the port; `--noweb` removes that surface.
- **Certificates** (`webnet_certs*`, `platform/gen-webnet-certs.py`). A host has
  no certificate from an authority. Every host shows the same built-in ones and
  the page names them by SHA-256: one long-lived certificate for WebRTC, and for
  WebTransport (which refuses one valid for more than 14 days) one per 10-day
  window for ten years ahead. The page offers the previous, current and next
  window. The key is public; this gives encryption, not proof of who the host is.
  Chrome refuses a WebTransport certificate that has no extensions block, so
  those carry a subjectAltName.

**Wrapping** (`webnet_frag.h`, used by both ends). A browser connection carries
datagrams of at most `WEBNET_MAX_DATAGRAM` (1100) bytes, so each starts with one
byte: `0` a whole game datagram, `1` one piece of a larger one (number, index,
count), `2` the "hello" below. enet in the web build keeps its MTU at 1099
(`WEBNET_GAME_DATAGRAM`), and a host takes the smaller MTU of the two when the
connection opens, so enet's datagrams travel whole.

**Web build side** (`#ifdef __EMSCRIPTEN__` in mmulti.cpp, `platform/web/`).
There is no socket. enet's socket calls are replaced (`#ifdef __EMSCRIPTEN__`
in `enet.h`, `enet.cpp`), `/n0 <address>` is kept as text and given to enet as
the host's name. In automatic mode, `webnet-lib.js` tries WebTransport.
If the host has not answered after 1.2 seconds, it also tries WebRTC.
An immediate failure starts the next attempt immediately. The first
transport to deliver the host's hello carries the match. The others close
without requesting a player slot. ENet's connection timeout starts when
the game receives the greeting. Browser negotiation alone can take longer
than Blood's five-second timeout.

The lobby uses the same transport selection. It appends a sequence byte
to each hello so a late reply cannot count toward the next ping. A host
echoes that byte after the pointer size and match status. With older hosts
the lobby falls back to one unnumbered request at a time.

The `/w<n>` values are 0 for automatic, 1 for WebRTC, 2 for WebTransport,
and 3 for a WebSocket bridge used in tests. Explicit choices disable
fallback. WebRTC needs no signalling server. All fields in the host's
session description are known, so `webnet-rtc.js` writes it locally.

**32-bit and 64-bit.** A late joiner's snapshot is the same bytes from a
32-bit and a 64-bit program, in every game: pointers travel as indices,
`intptr_t` values (CON variables, script entries) as 64-bit numbers, and
structs that hold pointers field by field (Duke `savegame.cpp`, SW
`savesnap.h`, generated by `savesnap_gen.py`, Blood `loadsave.cpp`, RR
`savegame.cpp`; Exhumed's was already fixed-width). Normal savegames keep
their old layout. Each game sets `mmulti_portablesnapshot`. The page still
sends "hello" before any game packet and the host answers with its pointer
size, but with that flag set the web build joins as it is, so a browser
without 64-bit WebAssembly (Safari) can join a running match too. Read-only
CON variables mirror the engine and must stay local. For example, the
representation of `rendmode` depends on whether OpenGL was compiled in.

**Saved structures must not depend on build options.** The web build supports
Software and Polymost. The desktop build also supports Polymer. Anything a
late join's saved game holds whole must have the same layout in both. Redneck Rampage's
`actor_t` had Polymer's light fields only `#ifdef POLYMER`, so a 64-bit page
could not load a 64-bit desktop host's state ("read -233, expected 16384").
They are now in every build (`source/rr/src/actors.h`), as Duke keeps its in a
separate `practor_t` and Blood in `gPolymerLight[]`.

**The C library is not the same.** The web build has its own maths library
(musl's), the desktop builds glibc, Windows' or Apple's. A float function in
the simulation may give a different last bit: Blood's `tanf` in the aim
(`playerLookToHoriz`, §11) did for 13% of its inputs. Keep `float`/`double`
library calls out of anything every machine must compute alike; the IEEE
operations themselves (`+ - * /`, `sqrt`) are the same everywhere.

**Blood and Redneck Rampage (enet).** These two do not play over mmulti but
over enet (`source/build/include/enet.h`, §11). The same transports serve them:

- *Desktop host:* `enet_webnet_attach(host)` (`source/build/src/enet.cpp`,
  `enet_webnet.h`), called when the game creates its server host, installs
  socket hooks (`ENET_SOCKET_HOOKS` in `enet.h`). Receiving on that socket
  first takes the game datagrams that browsers sent (`webnet_receive`), then
  reads UDP and offers to `webnet_input` every datagram that is not from a
  connected enet peer's address, exactly as `netread` does. Sending to the
  address of a browser player goes through `webnet_send`. A browser
  connection that ends (`webnet_next_closed`) makes that enet peer a zombie,
  so the game gets the usual disconnect event at once. The game says whether
  the match runs (`enet_webnet_set_running`) for the page's "hello". Native
  peers' datagrams are untouched; `--noweb` (`mmulti_allowwebplayers(0)`, also
  parsed by `netargs.h` and Blood) turns it off.
- *Web build:* enet's socket functions are replaced (`#ifdef __EMSCRIPTEN__`
  in `enet.h`): `enet_address_set_host` keeps the host's name, every
  datagram goes to mmulti.cpp's web client (`webclient_enet_open/send/read`,
  the same connection, hello and wrapping as above), and `enet_socket_wait`
  yields through `nnb_webWait`. Navigation wakes any suspended wait and
  releases the WebAssembly stack so repeat visits cannot retain old matches.
  The page passes the kind of connection as `Module.nnbNetKind`. A browser
  enet host keeps its MTU at 1099 so that datagrams travel whole.
- Late join, rejoin and the desync checks are each game's own, unchanged: to
  them a browser player is an enet peer at an address.

**Starting again.** `Net_LaunchAddress`, `Net_LaunchMenu` and
`Net_ClientReconnect` re-exec the program on desktop. In the web build they call
`Module.nnbRestart`, and the page reloads with `?join=`, `?joinerror=` or
`?bits=` in its address.

**Leaving.** A browser cannot send the game's goodbye when its tab closes. The
page closes the connection on `pagehide`; the transport reports it
(`webnet_next_closed`), mmulti marks the slot (`mmulti_slotgone`) and
`Net_MasterCheckTimeouts` removes the player at once. A browser that vanishes
without a word is dropped by the usual silence time-out.

**No threads in the web build.** `NetKeepAliveWhileBlocked` does nothing there,
and waits must give the browser a turn (`handleevents` does). The wait for the
host's "match in progress" announcement in `G_InitMultiplayer` is measured in
real time for that reason: the game clock jumps ahead after the long startup,
and one look at the network is not enough when packets only arrive between
turns.

Test: `tests/webnet/` (its README lists what was run). `game/web_mp_sw.sh`
does the same as `web_mp.sh` for Shadow Warrior. `game/web_mp_enet.sh`
does it for Blood and Redneck Rampage: a native `--headless --startnow` host,
the page joining while the match runs, a reload and a second join; for Blood
it also compares the page's whole-state checksums with the host's
(`BLOOD_SYNCDUMP`, the page's `?env=`). `game/web_mp.sh` runs
the web build in a headless browser against a native host: join, sustained
play with a native player in the same match, reload, rejoin, on both
transports, and the desync counts must be 0. Chrome with the policy
`WebRtcIPHandling=disable_non_proxied_udp` gathers no ICE candidates at all;
test WebRTC in a browser without it.

---

## 8. Key files

| File | Role |
|------|------|
| `source/nnbuild/src/oldnet.cpp` | netcode core: handshake glue, late-join, rejoin, ready barrier, file transfer, admin |
| `source/nnbuild/src/masterserver.cpp` | masterserver protocol, lobby list, STUN/NAT hole-punch rendezvous |
| `source/build/src/mmulti.cpp` | numbered slots with reliable ordered messages, on enet (dual-stack IPv4+IPv6); the web build's side of a browser connection |
| `source/build/src/enet.cpp`, `source/build/include/enet.h` | enet (vendored), and its socket hooks for players in web browsers |
| `source/build/src/webnet*.cpp`, `source/build/include/webnet*.h` | host side for players in web browsers: WebTransport and WebRTC on the game port (§7d) |
| `platform/web/` | the web build's page and its connection code |
| `source/nnbuild/src/sync.cpp` | per-tick desync detection |
| `source/nnbuild/src/game.cpp` | sim loop `G_MoveLoop` / `G_DoMoveThings`, `movefifoplc` |
| `source/nnbuild/src/premap.cpp` | `P_SpawnLateJoiner`, `P_RandomSpawnPoint` |
| `source/nnbuild/src/osdcmds.cpp` | console commands (`map`, admin) |
| `source/exhumed/src/nnbnet.cpp` | the whole Powerslave/Exhumed netcode (see §10) |
| `source/blood/src/network.cpp` | Blood's netcode on enet, with joining a running match (see §11) |
| `source/glue/netshared.h`, `source/glue/netargs.h` | masterserver client, file transfer and the shared `--flag` set, used by every game |
| `source/glue/nnbsimclock.h` | Interpolates world sprites between irregular match ticks in Shadow Warrior and Blood. See §9.6 for Duke and Fury's input clock. |
| `source/glue/nnbsynccheck.h` | the desync check of every game: values tagged with their tick, sent with the input, compared when both ends have them; `NNB_DESYNC_AT` for the tests |
| `source/glue/nnbpredict.h` | predicting the local player: the count of predicted ticks, where each put the player, the check and the running again, easing the view over a correction (Duke/Ion Fury, Shadow Warrior, Blood, Redneck Rampage) |
| `source/glue/nnblockstep.h` | the lockstep loop's timing: when a tick may run, the jitter buffer, the player's clock kept in step with the host's (Duke/Ion Fury, Shadow Warrior, Blood, Redneck Rampage) |
| `source/glue/nnbstate.h` | the state of a match as a newcomer gets it, one format for every game: an "NNBS" header (game, the game's format id, the freeze tick, CRC-32, optional LZ4) and tagged sections (`SAVE`, `RNG `, `PLYR`, ...) |
| `source/glue/nnbpacket.h` | writing and reading a message's bytes, for every game: little-endian, every read checked against the message's end (`nnb_writer_t`, `nnb_reader_t`) |
| `source/glue/nnblatejoin.h` | taking a player into a running match: the host's and the newcomer's steps (`NNB_JoinHostService`, `NNB_JoiningService`), the state sent in pieces (`NNB_ChunkSend`, `nnb_chunkin_t`), the ready barrier (`nnb_barrier_t`), who has gone quiet (`nnb_silence_t`) |
| `source/glue/nnbsynccrc.h` | the desync check's CRC-16 table and update (Duke/Ion Fury, Redneck Rampage, Shadow Warrior) |
| `source/glue/nnbscore.h` | scoreboard pings (`NNB_PingOf`, `NNB_PingHostHeadless`), every game but Duke |
| `source/glue/nnbxfer.h` | file offers, replies, checksums, progress and atomic writes for every game |
| `source/glue/nnbdownload.h`, `source/build/src/nnbaddons.cpp` | local cache, NukemNet catalogue and game server fallback |
| `source/glue/nnblobby.h` | what a match says about itself in the lobby's list: `NNB_SetMatchInfo` (edition, map, mode, monsters, skill, web) and `NNB_SetHostInfo` (port, version, bits), for Duke/Ion Fury, Shadow Warrior, Blood and Redneck Rampage; `NNB_LobbyTitleCase` |
| `source/glue/nnbchatpipe.h` | NukemNet's lobby chat over a named pipe (Windows), for Duke/Ion Fury and Blood; each game keeps only its pipe's name (`NNBuild`, `NotBlood`: NukemNet looks for those) and how a line is shown |
| `source/glue/netargs.h` | the shared multiplayer flags; Duke reads `--advertise`, `--noweb` and `--lobbylist` through it, and keeps its own `--startnow` (which also lets players join the running match) and `--dedicated` (which reads console commands) |

Shared by every game on mmulti (`mmulti.h`): `mmulti_drainoutput` (keep a
stream's reliable window bounded, give up when nothing is acknowledged for a
while), `mmulti_connectlist_set` (the list of players from a mask of slots, at
a roster change) and, in the web build, `mmulti_webrestart` (the page loads
the game again: to the menu, to join, as the other web build). In
`netshared.h`, `nnb_netfiles_t` is the list of files a host offers joiners
(Shadow Warrior, Blood, Redneck Rampage, Exhumed). A game's own copy of one of
these is a bug waiting to happen: use the shared one.

Joining players check local copies, then the NukemNet add-on catalogue.
`nnb_download_t` polls HTTP from the networking loop so an outstanding lookup
does not block a match. Only a verified copy is published in `netcache`.
Duke uses paths in its map bundle. The other games use session-only read
aliases to keep the filenames that appear in network state. The aliases
never redirect writes. Blood maps carry a checksum at the end of the file,
so an offer includes the checksum of the map data before that footer as well.

Duke uses its existing file replies. For the other games, ENet negotiates
an extra channel for replies and the host sets `NNB_XFER_ASK` in the offer.
Each peer can have one outstanding offer. `HAVE` advances the batch. `NEED`
requests chunks on the existing ordered lane, followed by `SAVED` after
verification. A rejected file or unanswered offer ends that join. A host
waits for the batch before sending the level or admitting the player.
With a legacy peer the host still pushes the chunks. A new client holds
that stream until the database lookup completes. An old Blood host cannot
identify a particular checksummed map revision, so its pushed copy wins.

See `tests/netfile/README.md` for catalogue, cache, native join and browser tests.
`DUKE_LEVEL="-map ..." tests/duke/rejoin.sh` exercises Duke's map bundles.

Shadow Warrior and PowerSlave send the selected map's basename, size
and checksum from the same offer used for the transfer. Host directory
names stay on the host. A PowerSlave client checks the selected map
before the first frame, even when it already had a local copy. The
file completion marker carries either the numbered level in one extra
byte or the selected map's offer. An older host sends just the marker.
Switching to a numbered level clears the previous user map on the same
tick for all players.

Blood also sends the user map the match plays (`netSendUserMap`): to every
player when the host's `map <file>` changes level, and to each joiner after
the `--netfile` files. Its `map` and `changelevel` share one network path
(`netChangeLevel` in osdcmd.cpp), taken by a server even alone, which keeps
the start packet's level and user map right (both used to keep the user map
of the match's start).

The desync check is one implementation for every game,
`glue/nnbsynccheck.h`. Each machine records a few check values per tick (the
game's own functions over its own state: what is worth checking differs), tags
them with the tick, sends the ones not sent yet with its next packet
(`[n][tick 4][values]...`) and compares what comes in with its own values of
the same tick, at once or as soon as it gets there. Who compares with whom
follows who hears from whom: with a host in between, the host compares every
player and a player compares itself with the host. Duke/Ion Fury, Redneck
Rampage and Shadow Warrior send one byte a check every tick, Blood four
32-bit sums every 8 frames, Exhumed one 32-bit CRC every 8 ticks in a packet of
its own. `NNB_DESYNC_AT=<n>` makes a machine spoil its random numbers at its
n-th tick; `tests/desync/run.sh` checks for every game that a loss of sync is
reported (a Duke player that loses sync leaves at once to join again; the host
sees it leave for that) and that a clean match reports none.

Predicting the local player (`glue/nnbpredict.h`) keeps, for every game that
predicts (Duke/Ion Fury, Shadow Warrior, Blood, Redneck Rampage), the count of
predicted ticks, where each tick put the player, the check against the game
when the game runs that tick, and the running again from the game's player;
`NNB_PredictEase` slides the view over a correction. Since 1.0.61 every game
does: `NNB_PredictEaseChange` takes the view before and after a correction
(the same tick, or a tick on: a correction often comes as the copy takes its
next input, and Duke then drew the whole correction at once) and
`NNB_PredictEaseCamera` adds what is still to fade to the camera, where it
can be seen from there; Blood (`viewCorrectPrediction`) and PowerSlave
(`ExNet_PredictView`, whose walk is predicted again every frame: the places
of the same ticks against the last frame's) drew a correction at once
before. A critically damped correction preserves the existing camera velocity
when a new position arrives. A correction from rest has about 40% of its
offset left after 70 ms. What a
tick of prediction does stays each game's movement code. Duke, and Blood
outside vanilla mode, start the copy again every tick (their copy holds more
than the player); the others only when it had the player wrong.

On trains (sector effectors 6, 14 and 30), Duke and Redneck compare the
two views in the same car position and heading. The rendered camera uses
the interpolated walls of the car, including bends. See `glue/nnbtrainview.h`
and `glue/nnbmovingwalls.h`. Same-tick updates preserve the previous geometry.
Spawn points travel with the sector regardless of the current player count.
The host finishes any queued tick before drawing during a map transfer.

A host snapshot can advance past the last input sampled on a client. Each
game accounts for those already simulated ticks in packet order before sending
fresh controls. The replacement inputs carry the movement the host used and
clear turns and one-shot actions.

Each async client uses `NNB_InputBatch` to count the input rows due at
the start of the pass. It sends these before spending the frame budget
on world ticks. Input polling can advance the clock, so a batch has a
fixed end. If a render mode change or suspension puts the next input more
than 250 ms overdue, the client resumes with one current sample.

Check again after predicting effects and polling events, just before
interpolating the camera. In Duke, both Fury editions and Redneck,
`NNB_RefreshViewInput` publishes any newly due rows and advances the local
player. The world can catch up after the picture. Keep this input outside
the code that restores the random state after drawing. A delayed frame
can otherwise reach the end of the last available tick, hold the camera
there and give the next picture several ticks of motion at once.

Use the difference between the two fractional clocks for both the
deadline and the row count. The whole tick values can be equal while
the input is still due later in the tick. Blood retains all controls
until there is a row to send. After publishing, a newly due input
always gets a device poll, even if the last poll was less than a
millisecond ago. Otherwise the cleared input buffer could send a stop
while the player was still holding forward. When a snapshot rebuilds the predicted
player, the live view includes the unsent yaw and pitch as well.

Movement in world coordinates has to follow the heading of each input
tick. Reusing the heading at the start of a batch makes a walking turn
change direction in visible steps. Duke, both Fury editions and Redneck
advance the predicted player between rows. Shadow Warrior also divides
the turn to the live view across the remaining rows, following the short
arc across angle zero. PowerSlave records the X and Y velocity of its
120 Hz control polls and uses the sample at each 30 Hz input deadline,
including the last one if the frame ends partway through the next tick.
After a suspension the control poll and its network deadline restart
together. The first input completes only the polls still due for that
tick. Three polls taken before the interruption leave one to take on
resume, so the first turn still covers four polls.
Blood transforms forward and strafe when simulating each tick. The local
prediction keeps a copy of the original turns alongside the input FIFO.
It works back from the camera's pending turn to find the movement heading
at the start of each row. This also handles a host packet replacing an
already predicted turn and moving it to a later tick. The game still uses
the host's input for simulation. For a held
turn, Blood and Shadow Warrior measure elapsed time at the end of the
device poll. The live view includes the fraction since the last input
deadline and sends it with the next row. After a suspension the first
poll finishes only the remaining fraction. If another deadline passed
while polling, the elapsed time since the restart also counts.
Otherwise a 2.75-tick frame followed by a
quarter-tick frame would publish two oversized turns and a short one.
Releasing the key or stick, or moving the mouse, sends the remaining yaw.

During catch-up Duke, both Fury editions
and Redneck Rampage poll controls once per tick. The first poll can contain
an entire delayed frame of mouse input. `nnb_tickmouse_t` distributes it
over the ticks already due, including any fractional remainder on the last
tick. Moving the input clock forward after a stall preserves any unconsumed
motion. Duke and Fury also leave mouse input queued while their input ring
is full. For all three games, `CONTROL_PeekMouse` lets the view see these
counts between network ticks, including touch control input in the browser.
It preserves both the queued counts and the mouse smoothing history.
`NNB_PreviewMouse` subtracts the part of the last mouse sample already
visible through interpolation. The remaining keyboard and scripted turns
still interpolate. A position correction across a gap in server updates
must leave a live mouse turn alone, including the first frame after release.

Held keys and controllers still contribute on every tick. Blood
accumulates controls between frames. It divides the accumulated turn across
the due ticks, repeats held controls and sends a newly pressed action once.
Blood and Shadow Warrior advance their local prediction from any newly
due input before interpolating the view. Both measure the interval since
the last poll so one extra picture never adds a tick's worth of stick
movement. PowerSlave finishes
the 120 Hz control polls due before drawing the view in either renderer.
It publishes each overdue tick's share of the turn, leaving the unsent
part visible in the local view. `PlayerPreviewAim` interpolates the last
120 Hz keyboard and controller step between polls and includes the queued
mouse counts. PowerSlave removes one-shot buttons and the selected inventory
item from later rows of the same sample.

When strafing and aiming the other way, the camera keeps moving sideways
even on frames with no mouse event. At 28 counts per second a steady turn
delivers a count about once every five pictures at 144 Hz. Ending the turn
after 18 ms left the view alternating between no turn and a full count.

Every game uses `nnb_mouseturn_t` in the local multiplayer view. It tracks
horizontal and vertical mouse counts independently. The camera includes
any preview and subtracts it from the next sample so each count contributes
once. With `cl_mousesmooth` on, a poll includes half the previous poll's
motion. The preview includes that half in proportion to the elapsed part
of the tick. Showing all of it at the tick boundary caused a recurring
jump even with a high polling rate. With a 60 Hz mouse and 120 FPS the
preview can alternate between a small step and a step three times as
large. The camera recognizes recurring batches and avoids recalculating
the speed from a pair of frames shorter than the 18 ms smoothing window.

A mouse reporting at 125 Hz can deliver more than a degree at once
during an ordinary sweep. At 144 FPS there will also be pictures with no
new report. The camera spreads the received motion over these pictures.
The usual four-unit allowance grows with the speed and variation in
report size, up to 32 Build units. The limit decays as reports settle.
Each report sets a deadline of 18 to 100 ms to finish the remaining
motion, based on the recent intervals. Frames without input cannot
extend it. Near one count per device poll, a report can be empty even
on a steady turn. Slow sweeps allow for a second poll, up to 36 ms,
when setting that deadline. A missed refresh can leave time for a short
frame before the deadline. The camera saves a fraction of the count
for it. The view never extrapolates beyond the input. The first
movement, flicks and reversals go straight to the screen. Pitch stops
discard excess motion. Movement vectors, recoil and firing direction
keep the full gameplay input.

The local camera also follows a shallow curve when consecutive predicted
steps turn the same way at similar speeds. Straight lines between ticks
put an entire tick's direction change in one picture. `nnb_cameraarc_t`
uses the lateral change in velocity to round that corner, keeping the
tick endpoints exact. The adjustment peaks halfway through the tick and
is limited to eight map units. It must remain visible and in the same sector.
The usual player contact checks still run afterwards.

In the browser, pointer-locked movement goes to the same relative mouse
accumulator as on desktop. SDL's web backend would otherwise convert it to
canvas pixels, rounding small deltas to zero on a scaled canvas. The page
applies the tablet axis mapping first and stops propagation only when the
game accepts the relative movement. Menus still use absolute coordinates.

On Windows the canvas requests unadjusted mouse input so the browser can
avoid recentering a locked cursor. If the browser lacks this option, the
page retries ordinary pointer lock. A denied request stays denied.
For adjusted input, a cursor warp can appear as one screen-sized delta in
the middle of a steady turn. Check the original pointer reports when the
browser batches them together. Reject an isolated spike only during recent
motion and only if it dwarfs the preceding deltas. Reset this history on
every lock change. This is a heuristic for adjusted input. Device counts
from an unadjusted lock always reach the game unchanged.

Use `PR_SCRIPT=strafe` in `tests/sw/prediction.sh` to check both directions
at low speed or `PR_SCRIPT=circle` to include forward motion. Both check
the final heading after the mouse stops.

In the browser, compare motion between consecutive display refreshes.
Measuring velocity against the time of a poll can hide uneven movement.
For example, loading a snapshot 5 ms into one frame and polling immediately
in the next makes the first stride longer and the next one shorter.
For paced frames the page supplies the animation timestamp to
`timerUpdateClock`. Input ticks and the interpolated view use the same
sample. The 25 ms wait starts when the game first sees the new frame.
After a timeout the clock advances by the time past the deadline. A jump
to wall time could put the next refresh in the past, especially on a
30 Hz display. Hidden tabs, frames at least 100 ms old and uncapped play
use real time. Transport timers always use real time.

The camera completes the interpolation of a held tick
once. When a snapshot skips over the displayed tick, the camera blends from
the last picture while the new input continues to move it. This blend checks
visibility between the two positions and lasts at most 250 ms. Check
both the predicted tick and the confirmed game tick. A snapshot can
replace eight or more pending ticks while the input cursor advances
by just one. In that case, blend a horizontal distance exceeding both 256
units and 12 units per millisecond of sampled time. During ordinary
ticks a correction exceeding 768 units can also cross the normal
easing limit. Blend that step only if the confirmed player is still
nearby and the vertical change is small. Use the unblended positions
for this test so a long correction never restarts its own timer.
When both pictures still include predicted input, a collision can also
cut short an ordinary correction between samples of the same or adjacent
ticks. Blend a displacement over 128 units only when it exceeds both
12 units per millisecond and the expected stride over the sample interval.
When the host catches up to the last predicted step, it can leave the
confirmed body standing still. Ease a return to that same position if
it would reverse the displayed movement. PowerSlave keeps the local
walk on the same input clock across this boundary, using the last two
confirmed positions when there are no outstanding steps.
If the host supplies several ticks in one picture and overtakes the
local input, compare the distance to the time actually sampled. Blend
an excessive move over the skipped ticks only when the same player
could have walked between the two confirmed positions. A single
remaining input can still be a retraction if its step points forward
but the correction would pull the eye back toward the standing player.
Keep an intentional change of direction immediate.
Changing players or teleporting during recovery discards the previous
view offset and velocity, even when both positions are in the same room.
Keep the current aim while the position catches up. To identify a
prediction skip, compare the tick difference to the interval between samples of the
input clock (`timerGetClockSampleMs`). Drawing can stall after reading
that clock. Time spent there belongs to the next sample. Counting it
against the previous sample caused normal movement to look like a skip.
Use that same timestamp when starting and advancing corrections to
position and aim. In a recorded Aftershock frame, the game sampled
10 ms of movement but reached the camera 94 ms after the previous draw.
Advancing the correction by 94 ms moved the eye 291 units. Advancing
it by the sampled interval moved it 15 units and left the remaining
time for the next pose.

When the host overtakes the local input cursor, it can replace both
endpoints by the next confirmed pair without changing the local input
deadline. In this case compare the two paths at the same fraction.
Comparing only the previous endpoint with the new starting point
would count an entire extra step. Keep the usual endpoint comparison
if a new input actually advanced the clock.

At the start of a visible gap, `NNB_GapProgress` projects the last
camera velocity onto the path to the new position. This lets a moving
view take its first step immediately, limited to the elapsed share of
the blend. Sometimes a snapshot moves the entire path behind a player
who is still walking forward. If projecting onto the correction would
hold the view still, use the motion common to the last picture and the
most recent predicted walking step. Limit this to half a tick and
64 units. The new point must be visible from both positions. A stationary
camera, a stopped player or a reversal gets no additional step.
Both kinds of position correction use `NNB_PredictVisiblePoint`. When
a point lands on a shared edge, Build can resolve it to the neighboring
sector while the sight line ends in the original one. Resolve the point
from the camera's sector first. If the sectors still disagree and the
visibility test fails, try one map unit closer on each horizontal axis.
The adjusted point must also have a valid sector and a clear line of sight.

At a corner, the line from a corrected position to the eye can graze an
open door. Dropping the whole offset at that instant makes the camera jump.
`NNB_PredictCameraOffset` tries a shorter offset and projections to either
side. A candidate must be visible from the corrected position and from the
last displayed eye. Keep the original deadline and the player's current
aim. If no path is clear, use the corrected position immediately.

In Redneck Rampage the scripted look at spawn travels separately from
input yaw so a late frame cannot concentrate all of it into one tick.

All async clients check `NNB_StreamFrameDue` between simulation ticks. After
8 ms they give input, network service and rendering another turn. A single
tick can take longer. The check lets the client finish a silent replay before
showing the world again. The host continues to set the match's pace.

For remote players and moving effects, `nnb_spritemotion_t` follows elapsed
time across fractional clock wraps and packet bursts. Both clients and
playing hosts sample that clock once per picture. A late host frame can
also hit the end of one interpolation interval and consume most of the
next interval only a few milliseconds later. When a tick is late, an effect can travel up
to seven eighths of a tick beyond its last position. Remote bodies also
have a 96-unit distance limit. The entire extension has to stay visible in
the current sector, between floor and ceiling. The simulation, collision
tests and speculative captures keep the actual positions.
At close range a delayed picture can put a retreating opponent inside
the local player's first-person view. In the same sector and at the
same elevation, shorten the interpolation toward the current position
if it would leave less than one and a half clip radii of separation.
Use the square collision bounds and stop at the current position if
it is already closer than that.

The eye can also move into another player while easing a correction.
`nnb_viewpath_t` shortens the horizontal offset from the uncorrected
eye to leave a quarter radius of margin outside a blocking player.
If the eye already starts closer, preserve its starting clearance.
Recheck nearby players after shortening the path, since the new
endpoint can be close to a different player. Apply a change only
within the sector, between its floor and ceiling and in sight.
The adjustment updates the camera's history without moving either
player in the simulation.

Use the other player's interpolated position for this test. On IOD2
an approaching player moved about 120 units per tick. Clipping the eye
to the newest tick while drawing that player between ticks pushed the
camera back the whole 120 units in one picture. `nnb_contact_t::at`
moves a copy of the collision bounds by the same fraction as the sprite
before applying the final clearance around the camera. A teleport uses
the current bounds directly. The shared check runs in every game.

Two clear positions can still be on opposite sides of an opponent.
For abrupt changes near a blocking body, check the segment from the
last displayed eye. If it crosses the square, advance to the nearest
reachable corner on the way to the target. Bound this step and the
remainder of that correction by elapsed time. An approaching opponent
can move over the last eye position between frames. Spend the first
part of the step getting clear along the nearest face, then use the
remaining distance to slide. If a single step cannot get clear, require
the new eye to be farther from the body. Check walls and other players
before accepting the result. Finish the correction even if the opponent
leaves the sector or disconnects. A long pause or teleport starts a new
camera history.

Shadow Warrior and Redneck Rampage check pending movement against
other players even when the predicted position on the confirmed tick
was correct. If an opponent has stepped into the pending path, the
client repeats those movement inputs with the new blocking position.
This keeps a head-on charge from passing through a player and then
coming back from the other side.

An opponent can stop on the first of two ticks that arrive together.
Both interpolation endpoints then hold the stopped position.
`nnb_spritemotion_t` keeps the previous picture for one frame and
limits a sudden horizontal change until the sprite catches up. The
camera and mirror passes use the same history. Corrections stay within
192 units, in the same sector and in sight of the destination. A
missing player, a large jump or a pause discards that history. Hit
detection and world positions always use the simulation.

Blood predicts a nearby opponent's blocking sprite for up to three
input ticks. During a push the velocity can stay high while a blocked
axis has stopped moving. Limit movement to the smaller of velocity and
observed travel in the same direction, up to 96 units per axis. The
separating axis must keep the sum of both clip radii plus one unit.
Otherwise Build can start inside a sprite and skip its collision edge.
Clip against the level, reject slides that put the opponent inside the
local body, then restore the original positions after each prediction
step. When interpolation history is unavailable, use the actual sprite.

When a host has repeatedly received identical turn samples, it can predict a
short continuation during packet loss. It records exactly what it predicted
for each tick. The arriving sample pays back only the difference and spreads
late yaw or pitch across later ticks. A fresh mouse delta applies in full.
A single flick does not establish a held turn.

Duke, Fury, Redneck Rampage and Blood capture the outstanding turn with
the predicted pose (`NNB_AsyncCaptureAim`). A packet may replace the input
that generated a pose before its first draw, or between two draws. The old
pose still contains the original turn. When extending it, add newly sampled
motion and subtract only the rows actually simulated in that extension.
Restarting prediction from the game rebuilds the balance from the current
input ring. This is local camera state and does not change the wire format.

The interpolated cameras compare the old and corrected endpoints at the
same instant, in wrapped yaw and pitch. This keeps a replay from instantly
rotating an already drawn camera. Blood also reads aim between ticks.
Its live camera keeps all input
accumulated since the last frame and eases the remaining difference when
prediction replaces the heading. Shadow Warrior's default mouse view and
PowerSlave read live local aim.


The view before a correction is of the tick the copy had reached then:
`NNB_PredictCheck` puts the copy's tick back to the game's, and keeps the one
it replaced in `nnb_predict_t::shown` (also `NNB_PredictRestartFrom`, a
game's own restart). Blood, Redneck Rampage and Shadow Warrior read the tick
after the check, so the two views seemed several ticks apart and nothing was
eased: Blood's view leapt 80 units a tick on a slope its copy does not slide
down. Blood also predicts this player's new input before the picture that
follows it (the main loop predicted only at the top of a round, and a
picture drawn in the round that made the input showed the view a tick back,
then leapt on).

The lockstep loop's timing (`glue/nnblockstep.h`) was the same 3D Realms code
in Duke, Shadow Warrior, Blood and Redneck Rampage, each copy with its own
faults: a tick runs when every player's input for it is here
(`NNB_LockstepReady`), the game runs up to `jitter` ticks behind this machine's
own input (`NNB_LockstepDue`), `jitter` follows the worst lag seen
(`NNB_LagNote`, `NNB_LagUpdate`: aim at lag + 1, grow by one or two, always come
down), and a player moves its clock to stay in step with the host
(`NNB_LagReport`, `NNB_LagClockShift`). The fixes found in Duke (§9) now hold
for all four.

In async matches the host schedules one spawn at a time. A client that
falls behind can read several announcements before playing the first spawn
tick. `nnb_pendingjoins_t` in `glue/nnblatejoin.h` keeps them in order.
The input decoder accounts for each slot from its announced tick. The game
adds that player's body immediately before simulating the tick. A snapshot
jump must stop short of the next scheduled roster change. In Duke and Fury
the change happens before the snapshot reader runs, so a snapshot from
the end of the preceding tick must also be retired. The `burst` test in
`tests/statestream/run.sh` checks all the names on the slow client and
requires all peers to keep accepting new states.

In Blood a spawn tick belongs to one map. `netRequestNewGame` keeps a
host's new settings separate from the current ones. Between ticks the
host finishes any announced spawn and any pending logoff, then sends
the new map and start packet. A player still loading gets the new map
before the first snapshot. An established client that has received the
new player's first inputs but has yet to play them adds that slot to
the level waits without spawning a body on the old map. For older
clients the host also checks how far they have played past a recent
join before announcing the change. See `MP_CHANGE_JOIN` in
`tests/webnet/game/web_mp_enet.sh` for both a continuing and a
disconnecting player.

Taking a player into a running match (`glue/nnblatejoin.h`): the host's steps
(pick a newcomer, offer it a place until it answers, prepare it, stop the match
at a tick everyone agrees on, send the state, take it in) and their times are
`NNB_JoinHostService`; the newcomer's are `NNB_JoiningService`; each game passes
its own actions (how its state is written down, how a player is put in, its
packets). The state goes in pieces through the reliable window
(`NNB_ChunkSend`, `nnb_chunkin_t`); the wait for every machine at a level start
or after a join is `nnb_barrier_t` (a count per player, master/slave or every
player with every other; a game whose message carries the count says it again);
a player that has gone quiet is noticed with `nnb_silence_t`.

All five games take a newcomer through those two sequencers, send the state
with `NNB_ChunkSend` and put it together with `nnb_chunkin_t`. Blood and
Redneck Rampage send the pieces on the same reliable ENet channel as what
follows the state (so the "go" stays behind them), and their drain (`NNB_EnetDrainPeer`, `glue/netshared_enet.h`) waits while
more than 128 KB to the newcomer is unacknowledged, giving up when the
connection ends or nothing is acknowledged for 10 s. Their hosts also watch
every player with `nnb_silence_t` in the frames of a running match: one silent
longer than the game's patience (Blood 5 s, Redneck Rampage `NET_PATIENCE_*`)
leaves the way a player whose ENet connection ended does, and a stall of the
host's own over 1 s is excused; ENet's peer timeout stays behind that. Blood
and Redneck Rampage run the whole join inside one call between two frames, so
they call the host sequencer until it stops moving.

Stopping the match at a tick every machine agrees on is the freeze record
every game shares (`nnb_freeze_t`): the tick, the freeze's number and who has
answered. Which tick a game names is its choice: Duke, Blood and Redneck
Rampage the last tick the host sent (the players stop there by themselves, no
answer needed); Exhumed a tick 60 ahead (every player answers when it is
there); Shadow Warrior asks every player to stop, and names the tick once all
have answered (the last one everybody's input is here for).

The state a newcomer receives is one format in every game (`glue/nnbstate.h`):
a header saying which game wrote it, in which of its formats (a build's
savegame layout, the sizes of its tables), at which tick the match stopped,
how big it is, its CRC-32 and whether the body is LZ4; then sections, each a
four-letter tag and its bytes. What a section holds stays each game's own
(Duke's savegame, Shadow Warrior's snapshot, Blood's join header and saved
game, Redneck Rampage's snapshot, Exhumed's EXSN image, the random seeds and
player choices that are not in a savegame); putting it together, checking it
and unpacking it is one implementation, and a newcomer that can not use it is
told why in the same words in every game. It travels with `NNB_ChunkSend`.
Every late-join and control message is written and read with
`glue/nnbpacket.h`: the fields stay each game's, the bytes and the checks of a
short message are shared.

Exhumed's lockstep runs on the same buffer as the others (`nnb_lag_t`,
`NNB_LockstepReady`): it publishes its input ahead of the tick being run, and
how far ahead is the buffer, never less than 3 ticks, more when the others'
input comes in late or unevenly. Only how far ahead this machine's own input
goes changes; every tick still gets exactly one input from every player,
tagged with its tick.

---

## 9. Rules of thumb before touching the netcode

1. Will this run **identically on every machine at the same tick**? If not, it
   desyncs. Broadcast an event tied to a `movefifoplc` tick, don't mutate on the
   host alone.
2. Does it touch `krand()`? Every machine must consume it the same way. Use
   `wrand()` + broadcast for host-only randomness.
3. Large transfers keep the reliable window bounded (`mmulti_drainoutput`; Duke's `Net_DrainReliableWindow`,
   under 512 messages in flight). enet no longer has a ring to overflow, but an
   unbounded queue holds a whole mod file in memory and delays everything
   queued after it.
4. After any change, run the two-instance test and confirm **0** desyncs across
   a join, sustained play, and a leave/rejoin cycle.
5. Code that runs while predicting (`oldnet_predicting`) works on a copy of the
   sprites that is thrown away after every pass, and on nothing else: it must
   not change walls, sectors, other actors' data, queues or scores.
   `A_InsertSprite` refuses to add a sprite while predicting and returns -1,
   so a caller that gets there has to stop before it. There is no exception:
   what zero ping shows of a shot (§4d) is drawn into the picture only.
6. Shadow Warrior predicts differently (`source/sw/src/predict.cpp`): a copy
   of the local player (`ppp`) runs only its movement action with
   `Prediction` set, against the real world, and its sprite, `User` and
   `randomseed` are put back afterwards. Actions that would change anything
   else return at once while predicting (death, ladders, boats, tanks,
   turrets); the view is then drawn from the game's own player
   (`PredictionCanFollow`). A frame is drawn by two counts: the predicted view
   by `camsmoothratio` (this computer's input clock, whose ticks are the
   prediction's), everything the game moves by `smoothratio` from
   `SimSmoothRatio` (an even clock that follows the game's ticks as they run,
   `glue/nnbsimclock.h`). Blood uses this clock for network world sprites
   too. When several match ticks arrive together, the last blend begins
   by the time the final tick runs. Otherwise a timestamp in the future
   freezes a projectile or a falling sprite at the previous endpoint.
   Duke and Ion Fury do not use that clock: their
   adaptive jitter buffer (`bufferjitter`) already holds ticks back so that
   they run when the input clock ticks, and ticks often run several at once.
   Drawn by the game-tick clock, the other player stood still in 37% of the
   frames with 25 ms of jitter, against under 4% by the input clock
   (`tests/sw/prediction.sh duke`, PR_BUSY=1, December 2026).
   Mixing them up makes things jump a tick ahead and back. The weapon in the
   hand is drawn with a sway of its own from the predicted movement
   (`PredictWeaponBob`) only where the game has it at rest plus its sway,
   and between the game's ticks otherwise, with the hand-over between the two
   faded; the panel sprites themselves are game state and are not touched. All of this is
   drawing only: nothing in it may be read by a tick (`tests/sw/prediction.sh`
   measures it; `tests/sw/latejoin.sh` checks the game stays in sync).

---

## 10. Powerslave / Exhumed (`source/exhumed/src/nnbnet.cpp`)

PCExhumed shipped with `network.cpp` stubbed out (empty function bodies), so the
Exhumed netcode is written from scratch rather than ported. It reuses this
document's transport (mmulti) and the shared glue in `source/glue/`, but **not**
Duke's `oldnet.cpp` sim plumbing — Exhumed's simulation has a much simpler shape.

Since 1.0.38 an Exhumed match is async by default (the host makes every tick,
a player predicts its own view; see §4, "Async in detail"); what follows is
the lockstep mode, `--lockstep`, and what both share.

**Why fixed-delay lockstep and not Duke's FIFO.** Exhumed runs exactly one
`GameMove()` per tick, and everything that tick consumes is in
`sPlayerInput[0..N-1]`. So the exchange is: each machine publishes its own
`PlayerInput` for tick `T + EXNET_INPUT_DELAY` (3 ticks ≈ 100 ms at the 30 Hz
sim rate), and no machine runs tick `T` until it holds every live player's input
for `T`. Publishing is driven by **simulation** progress, not the wall clock —
one new input per tick actually run — which makes the pipeline self-regulating:
if a peer stalls us we stop producing too, and nothing runs away.

| Piece | Where |
|---|---|
| Per-tick input exchange, ring `s_ring[kMaxPlayers][256]` | `ExNet_Update` / `ExNet_LoadTickInputs` |
| How many ticks may run right now | `ExNet_MoveFrames` (called from the game loop in `exhumed.cpp`) |
| Desync detection: FNV-1a over each player's x/y/z/ang + health, `RandomGetSeed()`, `totalmoves` | `ExNet_EndTick`, every 8 ticks |
| Level-start barrier (tick 0 is the same moment everywhere) | `ExNet_LevelStart` |
| Master/slave proxy relay (a slave only has a link to the master) | `ExNet_Broadcast` / `ExNet_Recv`, packet type `EXNET_PT_PROXY` |
| Silent-peer watchdog: master broadcasts `EXNET_PT_DROP` after 12 s and calls `mmulti_dropslot` | `ExNet_CheckTimeouts` |
| Masterserver advertise / lobby / NAT punch | `ExNet_HostAdvertise`, `ExNet_ClientPunchAttempt`, `ExNet_ResolveAutoJoin` |
| Host→joiner file transfer (`--netfile` GRPs, user maps) | `ExNet_SendGameFiles` / `ExNet_ReceiveGameFiles` |
| Chat (HUD only, never simulated) | `ExNet_ChatUpdate` / `ExNet_ChatDraw` / `ExNet_ChatSendText`, plus the `say` console command |

Three things here are worth knowing before changing them:

1. **Turning needs two things, and both are easy to miss.** The symptom of
   getting either wrong is identical: a networked player can walk and shoot but
   never *turn*.
   - `Exhumed_faketimerhandler()` refuses to call `PlayerInterruptKeys()` while
     `bInMove` is set, and the networked branch keeps `bInMove` set for its whole
     body — so that branch calls `faketimerhandler()` explicitly at the top,
     before setting the flag. (Calling it rather than `PlayerInterruptKeys()`
     directly keeps single-player's 120 Hz throttle, so the turn rate matches.)
   - Gathering local input **consumes** the accumulators.
     `PlayerInterruptKeys()` does `nPlayerDAng += q16avel` at 120 Hz, and only
     every 4th call contributes the keyboard's share; `GetLocalInput()` zeroes
     `nPlayerDAng` after copying it. The game loop runs orders of magnitude
     faster than either rate — **measured at ~10,000 passes per published tick**
     — so gathering on every pass discarded all but ~0.01% of the turn the
     player had accumulated. Gather only when a tick's input is actually due
     (`ExNet_WantsInput()`); single-player has the same structure and gates the
     same way, on a tick boundary.
2. **Files must land before `InstallEngine()`.** `NNB_RecvFileChunk` mounts a
   received GRP the moment it completes, so a joiner blocks in
   `ExNet_ReceiveGameFiles()` until the host's `EXNET_PT_FILES_DONE` arrives —
   if it mounted after the ART was read, a mod GRP would have no effect.
3. **The barrier counts level starts; it does not latch a flag.** A joiner
   drains the host's game-file stream before loading ART, and the host announces
   READY while the joiner is still in `InstallEngine()` — so a peer's READY
   routinely arrives *before* this machine reaches the barrier. The old code
   cleared a `s_ready[]` flag on entry and therefore threw that packet away and
   waited out the full 30 s timeout. READY now carries a generation
   (`s_levelGen`, incremented once per level start, identical on every machine)
   and the barrier waits for `s_readyGen[p] >= s_levelGen`, which also makes a
   straggler's re-announce for the level we just left harmless. The re-announce
   is edge-triggered for the same reason rule of thumb 3 exists: the barrier
   loop spins thousands of times per second while `totalclock` moves at 120 Hz,
   so an `elapsed % 120 == 0` test queued hundreds of duplicate READYs and
   filled mmulti's output ring (before 1.0.7; now enet's queue).
4. **Rule of thumb 3 applies here too.** `ExNet_SendCb` drains the reliable
   window (`EXNET_RELIABLE_WINDOW_MAX 480`) before every chunk. Before 1.0.7
   (mmulti's own transport), without it a file past ~512 KB wrapped mmulti's
   512-entry per-peer ring, chunks a peer never
   acked were overwritten, and the joiner waited forever for something that will
   never be resent — verified: with the drain disabled a 2 MB `--netfile`
   transfer never even delivered its header and the joiner was dropped by the
   watchdog.

`nVertPan[]` is the one piece of per-player state that is written outside
`sPlayerInput`, but it only feeds the local camera (`player.cpp:381`/`435`,
guarded to `nLocalPlayer`) and the local machine's own `horizon` publish, so it
cannot diverge; `PlayerList[p].q16horiz` and `Ra[p].nTarget` are both assigned
straight from the synced input.

### State sync (§4a) in Powerslave

`ExNet_ResyncService` runs once a pass in `ExNet_Update`, never from packet
parsing, and drives the shared sequencers; the packets are
`EXNET_PT_RESYNC_ASK`, `_PIECE` and `_DONE`. The host writes the image
straight into the state's block (`ExNet_ResyncWrite`,
`LoadSave::SaveNetworkSnapshotMemory`): about 985 KB, 177 KB packed the first
time, 2 to 3 KB as a difference; under 2 ms to write and 5 ms to pack. The
player reads it where it lies (`ExNet_ResyncLoad`,
`LoadNetworkSnapshotInPlace`) in well under a millisecond, and the ticks
since are run again at once, 16 a pass, with the sound off
(`ExNet_MoveFrames`).

- **What stays this computer's own** on an in-place load is read with
  `ReadMine` (a value is stepped over, not taken): the status bar, the map
  and what was seen of it, `gotpic`/`gotsector`, the clocks (`tclocks`,
  `totalclock`, `moveframes`), the camera and its target, the torch flag,
  the creepy timer, the ambient channel, the local player's look while
  alive. `initx…inita` are made again from the local player's sprite.
- **Records tied to a tick.** `s_gone`/`s_goneTick` go back to "pending"
  when the state is older than the drop. Lockstep's `s_ringHave` marks are
  put back for the ticks run again and cleared for the ticks stepped over. A
  state from before `s_levelTick` or `s_freeze.tick` is refused.
- **The async ring is 256 ticks.** A player further behind keeps the newest
  inputs and runs nothing until the state comes (`s_ringFrom`); before
  1.0.39 it dropped them and stood still for good.
- **The check is three values** every 8 ticks (`EXNET_PT_SYNC`): the players
  (as before), every used sprite (index, place, angle, sector, statnum,
  owner, speeds, tags, and the head of the free list) and the level (every
  sector's floor and ceiling height, every wall's place). With a host, a
  player's values go to the host only and are compared with the host's only.
- **Pitfalls found on the way** (each one made two computers differ):
  - Never put `initx/inity/inita` into the world: they are the local
    player's. `BuildBubble` gave bubbles that angle, and a late joiner's
    save point was each computer's own player's place.
  - An idle `PlayerInput` needs `nItem = -1`; all zeros is "use the first
    item". The ticks seeded at a level start used a heart for every player.
  - In lockstep nobody publishes input for the first `EXNET_INPUT_DELAY`
    ticks of a count (`ExNet_SeedIdleTicks`).
  - A late joiner never runs `LoadLevel`, so what is built there has to be
    in the image (`nTrapInterval[]`); every player's `nTemperature[]` and
    manacle state is in it too, not only the local player's (snapshot
    format 9).
  - Lockstep: when a silent player is dropped, the others' silence clocks
    start again; the match had stood still for them as well, and they were
    dropped right after.
- **Not covered:** Kex mode keeps state outside the image and seeds a random
  number from the timer, and the finale's statics are not in the image
  (neither was tested with a repair). During the silent re-run only sound is
  held back: a status message or palette flash of those ticks can show
  twice.
- **Test aids:** `NNB_EXNET_STATESUMS=<n>` writes `exnet-statesums.txt` (every
  value of the image and every sprite field) for a comparison of two
  computers; `NNB_EXNET_RESYNC_HOLD=<ticks>` holds a state back so that ticks
  really are run again.

Test recipe and the full option list: `source/exhumed/EXHUMED_UNIFY.md`.

---

## 11. Blood (`source/blood/src/network.cpp`)

Blood keeps NBlood's netcode: enet (the single-header fork in
`source/build/include/enet.h`), a host and clients, **not** mmulti. Players
are a linked list (`connecthead`, `connectpoint2[]`), at most 8. In the
default packet mode (master/slave, `PACKETMODE_1`) a client sends its input
to the host (packet type 1) and the host sends every player's input for a
tick in one packet (type 0); a client can only run a tick the host has sent.
`netWaitForEveryone()` is the barrier: each machine counts its own rounds in
`gPlayerReady[]` and waits until everyone has counted as far.

**Joining a running match** (`--startnow`, `--latejoin`; the long comment
above `netLateJoinUpdate()` has the steps):

| Piece | Where |
|---|---|
| New connection while the match runs: slot, `BLOOD_SERVICE_LATEJOIN` | `netServerAcceptLate` |
| The joiner asks for the state when it has loaded the game | `netLateJoinClient`, packet `kNetPktJoinReady` |
| Stop at one tick on every machine | `netLateJoinHost` / `netLateJoinPeer`, `netJoinDrain`, packet `kNetPktJoinFreeze` |
| Add and spawn the player, the same code everywhere | `netJoinAddPlayer`, `playerLateJoin` (player.cpp), packet `kNetPktJoinGo` |
| Save to memory and load again, on **every** machine | `netJoinReload`, `LoadSave::SaveNetSnapshot` / `LoadNetSnapshot` |
| State to the joiner, one enet packet | `PKT_JOINSTATE` + `playerNetState*` + the saved game, packet `kNetPktJoinState` |
| A lost player leaves at one tick everywhere | `netInputForLostPlayers`, `s_playerGone[]`, packet 249 |

In async play the host schedules a spawn and sends the world to the new
player at that tick. A host running alone had no remote inputs to publish.
At the first guest's spawn, `netLateJoinBeforeTick` must finish that input
row before `ProcessFrame` consumes it. Otherwise a disconnect can place the
quit flag in a tick the host already played.

An existing client can receive packet 249 while still playing the ticks
before the announced spawn. Keep the notice with the pending admission.
On the removal tick the survivors still exchange ready messages before and
after unlinking the player. Once the host has the first ready from every
survivor, it repeats packet 249 for clients that discarded an early notice.
Only the quit input removes the player. Run the two `MP_ABORT_JOIN` cases
in `tests/webnet/README.md` to check empty and occupied matches.

The following save and reload details apply to the stopped match path.

1. **Everybody loads, not only the joiner.** Loading a Blood saved game is not
   the inverse of saving: `actInit(true)` and `aiInit()` start the monsters'
   AI states again (`XSPRITE.aiState` is a pointer and is not restored),
   reset the seqs of dudes and zero the speed of things. A joiner can only
   load. So at the join tick every machine saves and loads; all then hold the
   same state. Loading also sets `gFrame`, the input FIFOs and the checksum
   FIFOs to 0 everywhere, which is the new input numbering.
2. **What a saved game does not hold** goes to the joiner next to it
   (`PKT_JOINSTATE`): `wrandomseed` (the game's RNG is `wrand()`; the saved
   game stores the unused `randomseed`), `randSeed`, `gChokeCounter[]`,
   `gProfileNet[]`, the randomizer seeds (db.cpp), and the round/lives/kill
   state of player.cpp (`gPlayerNetState[]`). The base-point table is saved
   whole in this mode. When a rule is read from a global that only the level
   start sets, add it there.
3. **Players have no AI state.** `XSPRITE::CalcChecksum()` adds the address of
   `aiState`. A load gives player sprites one (`aiInit`), and with ASLR the
   address differs per process: machines in sync reported `OUT OF SYNC`. With
   two players the two addresses mostly cancel in the XOR, with three they do
   not. `PlayerLoadSave::Load` clears it in snapshot mode.
4. **Do not write tracked structs outside the map arrays.** `spritetype`,
   `sectortype` and `walltype` are tracked: a write to a local copy marks
   memory by its address. Copy into `uspritetype`/`usectortype`/`uwalltype`.
5. **A lost player.** This enet reports a silent peer as
   `ENET_EVENT_TYPE_DISCONNECT_TIMEOUT`, not `..._DISCONNECT`, and its time is
   `timeoutMaximum` alone (`netPeerSetTimeout`: 5 s). The host must not take
   the player out by itself: it makes one input with the quit flag for it
   (`ProcessFrame` then removes it at that tick on every machine) and tells
   the others not to wait for it in barriers. The input has to be made before
   `netGetInput`'s "200 ticks ahead" test, or the host never gets as far.
6. **`netUpdate()` runs inside `netSendPacket()`**, whose caller is often
   still using the shared `packet` buffer. Anything sent from an event handler
   needs its own buffer.
7. **Player numbers are not 0..n-1** once somebody has left. Use
   `netPlayerInGame()` or walk the list; `i < gNetPlayers` is wrong.
8. **Only the host really compared checksums.** A client stores the host's
   sums for every other player. It now compares its own with the host's, and
   both write `Game out of sync` to the log.
9. **The aim is computed without the C library.** `ProcessInput` turned the
   look angle into the horizon with `100*tanf(...)`. `tanf` differs in its last
   bit between C libraries (glibc, Windows', the web build's musl: 13% of the
   look angles), and with it the aim of shots. `playerLookToHoriz` computes it
   from the game's own sine table instead (at most 1/65536 from the old value),
   the same on every machine.

Test: `tests/blood/latejoin.sh` (README there). `BLOOD_SYNCDUMP=1` writes
checksums of the whole state per tick to `syncdump.txt`;
`tests/blood/syncdiff.py` compares two machines.

### State sync (§4a) in Blood

A join makes every machine save and load (above), because a Blood load is
not the state it saved: it starts the AI and the thrown things again. A
repair cannot work that way, as only one player takes the state. So a repair
has a state of its own, `LoadSave::SaveNetRepair` / `LoadNetRepair`
(`bNetRepair`), which is the host's in everything and resets nothing. With a
join-style load in its place the `reload` test gave 287 lost-sync lines and
1167 of 1211 ticks different.

- **What a repair state has over a saved game:** no `actInit`/`aiInit` after
  the load; each `XSPRITE.aiState` goes as a number in a generated list of
  the 308 `AISTATE` objects (`aistates.h`, made by `source/blood/aistates.sh`;
  `--check` says whether it is current: **run it when a state is added**);
  the velocity tables go whole; running seqs are kept, not started again; the
  AI's three "last place" tables (`gSpriteStuckage`, `gSpritePrevLoc`,
  `gSpritePrevSect`); each player's `dudeInfo` is made again with the state's
  clipdist; `Numsprites` is counted again. The event list is padded to a
  multiple of 256, so that the tables after it keep their place and two
  states differ little.
- **Sections:** SAVE (first, written in place), TICK (the FIFO tick, the
  level's start count, the player list, the choke counters), RNG, PNET.
  `gProfileNet` stays local. The format number is a CRC of the newcomer's
  format, the count of AI states and a layout number.
- **Packets** 236 ASK, 237 piece, 238 DONE (network version 0x24d). Pieces
  are taken in `netUpdate`, as the game's 576-byte packet buffer would drop
  them; `netGetPackets()` is drained before a complete state is loaded, so
  that the inputs before it are in the FIFO.
- **The sequencers count in `gFrame`**, the sync check's unit; the FIFO tick
  travels in TICK (the two part while paused and at a join).
- **`netResyncUpdate`** runs once a frame and also inside the tick loop while
  it is behind the clock: a computer too slow for the match stays in that
  loop for seconds with no frame in between. `netResyncNewCount` is called
  from `netResetState` and `LoadGame`.
- **A quit is an input**, but every machine waits once at that tick: a state
  from before a quit cannot be played on from after it. The player-list
  comparison refuses such a state and the next one comes whole (a window of 1
  to 3 ticks; seen and recovered in tests that asked every 3 ticks).
- **Sizes and times:** 5.3 MB raw; 94 to 245 KB the first time; differences
  0.2 to 0.6 KB without monsters, 3 to 20 KB with; about 1 ms to write, 3 to
  6 ms to pack, 1 to 2 ms to load.
- **Limits:** a custom dude's AI state is not in the list (`NOONE_EXTENSIONS`
  is off in this build): the host logs it once and writes no state. Blood's
  own check covers the players and one random stream every 8 frames, so a
  difference in the monsters alone is noticed when it reaches those. A sound
  stopped and started again inside the ticks run again loses its restart.
  `qrand` is each machine's own and in no check; `wrand` is the game's.

Test: `tests/blood/statesync.sh [reload every once behind clean leave]`: a
co-op match with monsters on E1M4, host and player walking and firing, a
third player who gets no state, and the whole state compared tick by tick
(`BLOOD_SYNCDUMP`, which gained `ai=`, `seq=` and `monsters=`).
`NNB_DESYNC_AT` counts the machine's own ticks, `BLOOD_DESYNC_AT` level time.
