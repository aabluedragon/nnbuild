---
name: nnbuild-netcode
description: Use when working on NNBuild (NetDuke32/EDuke32 fork) multiplayer/netcode — the mmulti reliable transport, deterministic lockstep sim, late-join, rejoin, sync/desync, dedicated server, or map/file transfer. Encodes the determinism rules and the local test recipe so changes don't reintroduce desyncs.
---

# NNBuild netcode

Full architecture: `source/nnbuild/NETCODE.md`. Read it first for anything
non-trivial. This skill is the short, actionable version.

## The one rule that matters: determinism

Multiplayer is **deterministic** — every machine runs the identical sim from
the shared input stream. Desync = any state/RNG/spawn divergence between
machines. Since 1.0.38 every game is **async** by default (the host never
waits; it makes each tick's input set, with stand-ins for late players, and
players predict their own view; `source/glue/nnbasync.h`, NETCODE.md §4);
`--lockstep` waits for every player. Either way, every machine runs exactly
the host's tick inputs.

Before writing code that changes the world mid-game, ask:

1. **Same on every machine, same tick?** A host-only mutation (spawn, kill,
   move, set flag) that peers don't replay at the same `movefifoplc` tick WILL
   desync. Broadcast an event and apply it on all machines at an agreed future
   tick; don't mutate on the host alone.
2. **Does it touch `krand()`?** The synced game RNG (`randomseed`). Every
   machine must consume it the same number of times. For host-only randomness
   use `wrand()` (non-synced) and broadcast the *result*.
3. **Reliable transport?** mmulti runs on enet (reliable, ordered per slot);
   keep a big transfer's window `< 512` messages in flight;
   pump `Net_DrainReliableWindow` rather than queue a whole file at once.

`movefifoplc` (in `game.cpp`, `++` once per `G_DoMoveThings`) is the monotonic
per-tick counter all machines agree on. Tie synced events to it.

## State sync: the host's state repairs a player (1.0.39)

Determinism is still the rule, but a break of it is no longer the end of a
player's match. With a host, a player whose per-tick check differs, or who is
far behind, is sent the host's state, loads it **in place** between two frames
and runs the ticks since again from its input FIFO (`source/glue/nnbresync.h`,
NETCODE.md §4a; first state whole, later ones as a difference). What that asks
of a change:

- **Everything the game logic reads must be in the game's state** (the one a
  late joiner loads) or restored beside it. A value kept outside it survives a
  repair wrong, and the repair repeats for ever.
- **What is this computer's own must survive an in-place load**: menu, view,
  settings, the map as seen, sounds and music, the connection, the input FIFO
  and its counts. A normal load resets these; the in-place path must not.
- **A record tied to a tick** (a queued world change, a drop, a level start)
  must be put back in step when the tick counter goes back to the state's.
- Test with `tests/statesync/run.sh <game>`; `reload` (nothing is wrong, the
  player reloads the host's state every 1.5 s) is the test of the in-place
  load. Also once with a browser player:
  `MP_QUERY="bits=32&env=NNB_RESYNC_TEST=45"` with `tests/webnet/game/web_mp.sh`.

## The state stream, lag compensation, early copies (1.0.40)

- **The host streams its state** to every player about ten times a second
  (`source/glue/nnbstream.h`, NETCODE.md §4b; `--staterate`, `--statekb`):
  keys (whole states both ends hold) on the reliable lane, snapshots
  (differences from a key) as datagrams that may get lost. A player takes a
  snapshot at its tick, goes back a few ticks for a late one, jumps when far
  behind. A divergence lasts a tenth of a second. That is a safety net, not
  a licence: a game that diverges costs every player a load and re-run ticks
  each time, and `tests/statestream/run.sh <game> clean` fails ("ticks that
  differed" must be 0 on both ends).
- Under the stream the in-place load runs ten times a second, so what is this
  computer's own includes everything the **drawing** code keeps: the places
  it blends from, lights made while drawing, a model's animation clock. And a
  tick that is run again must say and play nothing.
- **Lag compensation** (`source/glue/nnbrewind.h`, §4c; `--nolagcomp`): four
  bits of every input say how old the shooter's view was, the host bounds
  them, every machine records each player's place at the start of every tick
  and tries a player's hitscan shot against where the others were. A new
  hitscan weapon must go through the game's rewind bracket. Putting players
  back and returning them must change nothing but their places for the length
  of the trace (a sector's sprite list keeps its order), the same on every
  machine. The record (32 ticks) is never rubbed out: a tick run again after
  a state was taken must find the places its first run found (§4c, "A tick
  that is run again"; `DELAY=140 JITTER=40 MODES=on tests/lagcomp/sw.sh` must
  say 0 ticks differed).
- **Early copies** (`enet_protocol_send_reliable_copies` in `enet.h`, §1): a
  small reliable packet is sent again before it can be known lost, so
  duplicates on the wire are normal. `NNB_NET_COPIES=0` turns it off.
- Tests: `tests/statestream/run.sh [game] [clean|once|every|behind|off]`
  (`LINK="80 5 30"` for a bad line), `tests/lagcomp/run.sh` (Duke; one script
  a game beside it).

## Zero ping's projectiles and environment (1.0.57)

`--zeroping` has three fields (NETCODE.md §4d): hitscan (this computer's own),
projectiles (the host's choice rides in two bits of every input; a new
projectile is moved forward by the shooter's lag on every machine with the
others rewound) and environment (the match is **run ahead** on this computer,
`glue/nnbahead.h`, and what this player's keys change is drawn from the run).
What that asks of a change to a game:

- **A run must change nothing of this computer's own.** While `g_nnbAhead` is
  set the game plays no sound, shows no message, touches no palette, sends
  nothing, records nothing (lag compensation, sync check, demo, interpolation,
  the ledger). New code that does any of that in a tick needs a gate. Check
  with `NNB_AHEADLEAK=1` (prints what changed in memory across a run).
- **A tick of a run is a tick of the match**: anything the match reads must be
  in the state the game's `save`/`restore` keep (its stream state), or the run
  and the match part ways.
- **A new projectile weapon** goes through the game's catch-up (`NNB_FfMove`)
  like the others; `NNB_FIRELOG=2` prints "projectile made" and "caught up".
- Tests: `tests/statestream/run.sh <game> clean` with
  `HOSTOPT="--zeroping=all"` must still say 0 ticks differed.

## JavaScript/TypeScript mod boundary

The `nnb` API is an embedded local runtime, not a network replication layer.
`on('frame')`, CON-event handlers, component updates, spawning, gamevar writes,
and actor mutations run on each peer. Therefore a mod that changes gameplay in
multiplayer must obey the same lockstep rules above: make the same decision on
every peer at the same tick, consume synced RNG identically, or send a
deterministic network event and replay it everywhere. Do not use `fetch`, TCP,
UDP, local filesystem state, wall-clock time, or host-only callbacks as direct
inputs to synchronized gameplay.

When changing the JS/TS surface, update `source/glue/NNBJS.md` and the generated
`nnb.d.ts` in `NNBJS_GenerateProject()` together. The generated VS Code setup uses
DAP port 4714 and game debug port 8501; source breakpoints are the supported
debugging mechanism. See `source/glue/NNBJS.md` for the supported API and the
per-game compatibility boundary.

## Where things live

- `source/build/src/mmulti.cpp` — player slots with reliable ordered messages,
  on enet since 1.0.7 (one peer per slot, channel 0, `CTRL_ASSIGN` gives a
  player its slot, `MAXPAKSIZ=8192`, `mmulti_dropslot`, reconnect-notify
  callback, the lobby probe and old-release answers in `net_intercept`;
  NETCODE.md §1).
- `source/build/src/webnet*.cpp`, `platform/web/` — players in a web browser:
  a host answers WebTransport and WebRTC on its game port and passes their
  datagrams to mmulti (NETCODE.md §7d). The web build (`PLATFORM=EMSCRIPTEN`)
  is a client only, has no threads and no socket; code that waits must call
  `handleevents`/`gameHandleEvents` so the browser gets a turn. A change to
  mmulti or to joining should also pass `tests/webnet/game/web_mp.sh` (see
  `tests/webnet/README.md`).
- `source/build/src/enet.cpp` — the same browser players for Blood and
  Redneck Rampage, which play over enet: socket hooks on a desktop host, and
  the page's connection as enet's socket in the web build (NETCODE.md §7d).
  Test with `tests/webnet/game/web_mp_enet.sh`.
- `source/nnbuild/src/oldnet.cpp` — late-join, rejoin, ready barrier
  (`Net_WaitForPlayers`), file transfer (`Net_SendFile`/`Net_HaveFile`), admin.
- `source/nnbuild/src/sync.cpp` — per-tick desync detection.
- `source/nnbuild/src/game.cpp` — `G_MoveLoop` / `G_DoMoveThings`.
- `source/nnbuild/src/osdcmds.cpp` — console commands (`map`, admin).

## Landmines (already fixed — don't reintroduce)

- **Same-slot rejoin** needs all of: separate enet connections that cannot
  take each other's datagrams (enet's checksum, seeded per connection, is on),
  reconnect-notify (mmulti), the ready-barrier fast-exit (skip
  `g_pendingKickSlot`), the clean-quit `mmulti_dropslot` in
  `Net_CheckPlayerQuit`, and **not** decrementing `numplayers` on a late-join
  host.
- **Snapshot transfer speed** = enet's in-flight window per round trip; the
  throttle must not slow down on loss (`net_peer_setup`: deceleration 0).
- **macOS headless crash**: never call `Bgetappdir()` at `app_main` top
  (CoreFoundation before Cocoa init corrupts startup). Resolve lazily.
- **Late-join spawn**: must run on master + joiner + peers at the frozen tick;
  it uses `krand()`, so all three stay aligned.
- **Late-join snapshot is a savegame**: it carries saved settings, not what
  `G_EnterLevel` derives from them. A joiner never runs the level start, so
  `G_LoadPlayer` must derive those again (`G_UpdateWeaponStay` sets the
  weapon-stay bit in `Gametypes[]`; without it a joiner desyncs on its first
  weapon pickup).
- **No sprites while predicting**: `A_InsertSprite` returns -1 when
  `oldnet_predicting` is set. There is no exception: what zero ping shows of
  one's own shots (`glue/nnbzeroping.h`, NETCODE.md §4d, every game, on by
  default) is drawn into the picture only, with `krand()` put back.
- **Demos** (`glue/nnbdemo.h`, §4e) play the recorded inputs again. A change of
  the world that is not an input must be told to the recorder
  (`NNB_DemoRecCut`), and nothing may write to the game while a picture is
  drawn. After a netcode change run `tests/demo/run.sh <game>`, and record a
  match at both ends and play it: "0 ticks did not start in the recorded world".
- **Shadow Warrior user map**: sending the map file is not enough; the host
  also names the match's user map (`PACKET_TYPE_USER_MAP`), and joiners load
  that, whatever their own `-map` says.
- **Sixteen slots**: a match may use all `MAXPLAYERS` (16) slots, numbered
  0–15. The joining side must accept a slot count equal to `MAXPLAYERS` in the
  `0xab` answer; with `<` instead of `<=` there, nobody can join a `/n0:16`
  host and the joiner only shows "Waiting for the server - retrying". NukemNet
  asks for 16 slots for a dedicated room with 15 players. Test the top slot
  with `/mnt/storage/claude-tmp/nnb/tests/fullhouse.sh`-style runs (15 players).
- **Start on a level (`-v`/`-l`, everyone in from the start)**: only the host
  starts the match; the other players enter the level on its NEW_GAME message.
  That message can arrive after a player is through its own start-up (a host
  slow to open its window or sound device, real network delay). The player
  must wait for it (`Net_WaitForHostStart`), never enter the game loop without
  a level: the first frame dereferences prediction pointers that no level set
  up. One computer hides this, because the host's ready and start messages
  then travel in one packet. Test with
  `/mnt/storage/claude-tmp/nnb/plat/early_ready.sh`-style timing, not only
  with two fast local copies.

- **Blood (enet, `source/blood/src/network.cpp`, NETCODE.md §11)**: at a join
  every machine saves and loads the state, not only the joiner, because a
  Blood load re-initialises AI states and thrown things. The game's RNG seed
  (`wrandomseed`) is not in a saved game and travels in `PKT_JOINSTATE` with
  the other unsaved state. A lost player leaves through an input the host
  makes for it, never by a host-only removal. Test with
  `tests/blood/latejoin.sh` and compare `syncdump.txt` files.

- **Web build against desktop**: no `float`/`double` C-library calls (`tanf`,
  `sinf`, ...) in the simulation: the web build's musl and glibc/Windows
  differ in the last bit (Blood's aim did; `playerLookToHoriz`). And nothing
  a late join's saved game holds whole may depend on build options such as
  `POLYMER` (Redneck Rampage's `actor_t` did).

- **The engine's `swap` and the C++ library**: `pragmas.h` has `swap(&a, &b)`
  swapping what two pointers point to. As a function template it was found by
  the C++ library's own unqualified `swap` of two pointers (libc++ 22+, the
  web build's): every `std::vector` of a struct of the global namespace lost
  its contents the first time it grew, and the heap with it (a browser late
  join crashed in 1.0.35, a browser state load in 1.0.39). It is an object
  now, which that lookup does not find. Never add a function named `swap`,
  `move`, `begin`... to the global namespace; and a crash only in the browser
  build is worth one run under `-fsanitize=address`
  (`CUSTOMOPT="-fsanitize=address -g"`, own `obj=` folder).

## Build

```
make nnbuild
make PLATFORM=WINDOWS CROSS=i686-w64-mingw32- obj=obj-win32 HAVE_FLAC=0 nnbuild
```

The make target and the output exe share the name `nnbuild`, so make prints
a harmless "circular dependency dropped" note on macOS/Linux and links normally.

## Test EVERY netcode change (2 local instances)

```
# dedicated server, 4 slots, E1L1, start now
./nnbuild -usecwd -name SERVER -dedicated -startnow -v1 -l1 -net /p23513 /n0:4
# client joining 127.0.0.1
./nnbuild -usecwd -ns -nm -name PLAYER -net /p23514 /n0 127.0.0.1:23513
```

Then confirm **zero** desyncs across: a fresh join, ~15 s of sustained play
(enemies moving), and a leave/rejoin cycle:

```
grep -ciE "Desync|Out Of Sync" nnbuild.log   # must be 0
```

Notes: `-usecwd` puts `nnbuild.log`/`.cfg` in the cwd. To drive the
dedicated console from a script, feed commands to its **stdin via a FIFO**
(`mkfifo`; a background `( sleep N; echo "map e2l1"; sleep M ) > fifo &`);
SIGTERM/SIGINT kill too hard to exercise the graceful `SK_GAMEQUIT` quit path.
Kill leftover instances with `pkill -9 -f nnbuild`.

## Definition of done for a netcode change

Builds on both platforms, the 2-instance test shows 0 desyncs through
join + sustained play + rejoin, and `tests/statestream/run.sh <game> clean`
says "ticks that differed: host 0, player 0". If it can't pass that, it
isn't done.
