# Lag compensation tests

The shared tests for firing feedback and input-clock recovery run without game
data from the repository root.

```sh
c++ -std=c++14 -Isource/glue tests/lagcomp/feedback.cpp -o /tmp/nnb-feedback-test
/tmp/nnb-feedback-test
```

## Single shots at a wall

Run this two-process check with the full Duke game and an SDL display.
The host stays still in a generated room while the client fires twelve
separate pistol shots at a solid wall over a delayed, lossy connection.

```sh
NNB_BIN="$PWD/nnbuild" NNB_GRP=/path/to/DUKE3D.GRP \
    PR_SCRIPT=wall PR_SECONDS=47 PR_DELAYS=60 PR_JITTER=20 PR_LOSS=1 \
    PR_FPS=120 PR_HOSTOPT=--zeroping=all bash tests/sw/prediction.sh duke
```

`impacts.py` pairs every confirmed shot with its preview and visible smoke.
The sprite trace includes the original preview tick, so two separate
shots can have smoke on screen together. A second puff for the same
shot fails the check. It also checks both state streams and requires at
least six visible, confirmed shots. The room has no monsters or other
sources of smoke.

Add `PR_TAPS=1 PR_FRAME_MS=75` to use twelve 5 ms clicks with at least
75 ms between consecutive pictures. Both click events can be waiting at
the next input poll. This variant requires twelve distinct shots with
one visible impact each.
Add `PR_VOICES=1` with a working audio device (the SDL dummy device
is sufficient) to require one actual mixer start per shot. With
`PR_TAPS=1` each individual click must produce its own sound before
the next click. A repeated sound followed by a silent shot cannot
pass merely because the total number of sounds is correct.
Set `PR_TAP_GAP=0.46` to check two distinct smoke trails that can
overlap in time. For a delayed confirmation at a low frame rate,
combine it with `PR_FRAME_MS=139 UDP_STALL=1120:280`.

## Projectile launches and confirmation

These headless checks use a delayed connection to a dedicated host. Duke
needs the full game for the open firing range. Shadow Warrior can use the
shareware episode.

```sh
NNB_BIN="$PWD/nnbuild" NNB_GRP=/path/to/DUKE3D.GRP \
    PR_SCRIPT=launch PR_DELAYS="60 95" PR_JITTER=12 PR_LOSS=1 \
    PR_HOSTOPT=--zeroping=all bash tests/sw/prediction.sh duke
NNB_BIN="$PWD/nnbuild" NNB_SW_DATA=/folder/with/SW.GRP \
    PR_SCRIPT=launch PR_DELAYS="60 110" PR_FRAME_MS=43 NNB_AHEADBUDGET=1 \
    PR_HOSTOPT=--zeroping=all bash tests/sw/prediction.sh sw
```

`launch.py` checks the actual rendered positions of five rockets through
server confirmation and all three stars in each of four throws. It pairs
each puff with its own rocket using the parent recorded in `NNB_TSWATCH`.
The straight firing lane makes duplicate puffs at the same X coordinate
and smoke more than 32 map units ahead of the rocket test failures.
Each rocket must leave visible smoke. The last puff of the previous shot
can still be on screen when the next rocket launches.

For Duke64, provide the mod locally with the full Duke GRP. This fixture
uses the mod's launcher in slot 8 and checks its `MISSILELIGHT` sprite
instead of the stock smoke animation. After the first movement tick there
must be exactly one light within one unit of the rocket on each axis. A
light left over after impact also fails the test.

```sh
NNB_BIN="$PWD/nnbuild" NNB_GRP=/path/to/DUKE3D.GRP \
    PR_DUKE64=/path/to/duke64_nd32_beta3.pk3 PR_SCRIPT=launch \
    PR_DELAYS="25 80" PR_JITTER=8 PR_LOSS=1 PR_HOSTOPT=--zeroping=all \
    bash tests/sw/prediction.sh duke
```

The `seek` test uses Duke64's heat-seeking ammo and a second player on a
listen server. The host strafes across the edge of the lock cone while the
fire input travels over the delayed connection. The test checks the
predicted launch, the turn toward the moving player, vertical oscillation,
continuity through confirmation, the attached light and the nine-frame
smoke animation.
Set `PR_SEEK_ALLY=1` for the co-op variant. The late joiner's missile
should spiral to the wall without ever steering toward the teammate.

```sh
NNB_BIN="$PWD/nnbuild" NNB_GRP=/path/to/DUKE3D.GRP \
    PR_DUKE64=/path/to/duke64_nd32_beta3.pk3 PR_SCRIPT=seek \
    PR_DELAYS="95 120" PR_JITTER=6 PR_FPS=100 PR_HOSTOPT=--zeroping=all \
    bash tests/sw/prediction.sh duke
```

The rocket speed check uses the picture timestamp from `NNB_AHEADLOG=2`.
This is when prediction samples the rocket position. For older traces it
uses the camera sample before drawing the room. A slow room draw can delay
the sprite log by several ticks. The sprite timestamp still identifies
the rocket and its smoke in the same pass.

The Shadow Warrior check follows each volley until the first possible
ricochet. To exercise both movement phases and a postponed trigger, run
at 120 FPS with `PR_DELAYS="45 100" PR_JITTER=4 UDP_KEY_STALL=1080:385`
and leave `PR_FRAME_MS` unset. A second case at 144 FPS uses
`PR_DELAYS="100 110 90 120" PR_JITTER=12 PR_LOSS=1 UDP_KEY_STALL=1040:390`.
The firing tick can vary with scheduling. `checkRetimedMovement` in
`tests/statestream/trorpath.cpp` exercises both directions of the
phase change deterministically.

For a late Duke trigger, use
`PR_DELAYS=25 PR_JITTER=5 PR_LOSS=0 UDP_KEY_STALL=2040:485 PR_VOICES=1`.
This holds the first firing input while the host substitutes empty rows.
The rocket must continue from its existing position when the host assigns
the click to a later tick.

Use `PR_SCRIPT=throw` with `duke` or `rr` to check three throws and their
server confirmations. Both games use an open room. Set `PR_THROW_LEVEL=1`
to repeat it in the first level, where a bomb can bounce back and kill
the tester. Redneck defaults to the demo's dynamite on key 6. Set
`NNB_RR_DATA` to a retail Redneck or Rides Again directory to test key 5.
To reproduce a late release under sustained load, set
`NNB_AHEADBUDGET=1 PR_FRAME_MS=13 PR_DELAYS="40 65 95"`. This limits
prediction to a 1% time budget. Redneck's dynamite takes twelve weapon
frames to leave the hand, so a client that spends its entire budget at
the start of the animation can miss all three throws.

## Using a keycard while moving

Use the wall command above with `PR_SCRIPT=card`. The client walks toward
a blue access switch, presses Use and keeps walking through the start of
the hand animation. The test compares the rendered hand with the confirmed
switch events and checks forward travel, camera pullback, animation order
and both state streams. A stationary player cannot satisfy the test.

## Moving targets

Since 1.0.40 a shot that hits at once is tried against where the shooter saw
the other players, not where they have got to since
(`source/glue/nnbrewind.h`, `source/nnbuild/NETCODE.md` §4c).

`run.sh` (Duke Nukem 3D; it needs the full game, because the free episode
cannot load a map of its own) starts a host with one large empty room
(`room.py`), a player that runs in a circle, and a shooter that reaches the
host through a delay, turns to where it **sees** the runner and fires, with
the aiming help off. The host logs every such shot (`NNB_REWINDLOG=1`). Two
runs: as the game is, and with the host told `--nolagcomp`.

```
NNB_DUKE_FULL=/folder/with/the/full/DUKE3D.GRP tests/lagcomp/run.sh
DELAY=100 tests/lagcomp/run.sh
DELAY=60 LOSS=3 JITTER=20 MODES=on tests/lagcomp/run.sh
```

Set `TARGET_STALL=2800:680` to hold incoming updates to the moving target
for 680 ms every 2.8 seconds. The shooter's link still uses `DELAY`,
`LOSS` and `JITTER`. With lag compensation enabled, `skipped.py` checks
that at least one jump occurred and compares view age, number of players
rewound and hit or miss on every shot both the host and target simulated.
This tests the first shots after a jump even when a later state repairs
the difference before the next sync check. Run it with prediction enabled.
`NNB_REWINDLOG` includes replays of actual match ticks and skips the two
temporary prediction passes. A client can preview a remote shot several
times before it receives the inputs for that tick.

```sh
export NNB_BIN="$PWD/nnbuild" TARGET_STALL=2800:680 MODES=on
export HOSTOPT=--zeroping=all
NNB_DUKE_FULL=/folder/with/the/full/DUKE3D.GRP bash tests/lagcomp/run.sh
for game in blood rr exhumed sw; do bash "tests/lagcomp/$game.sh"; done
```

For Shadow Warrior shareware, use
`NNB_SW_DATA=/folder/with/SW.GRP SW_LEVEL=2 bash tests/lagcomp/sw.sh`.
This compares individual Uzi shots after stalls on a built-in level.
The open-room hit-rate test still needs the full game.

It passes when, with lag compensation, at least half of the counted shots hit
and at least twice as many as without, and nobody was told of a lost sync.
Without it none hit, at any delay: that is the fault it repairs.

The other games have a script each beside it, with the same environment
(`DELAY`, `LOSS`, `JITTER`, `SECS`, `MODES`, `HOSTOPT`, `PORT_BASE`, `WORK`)
and the same result lines:

| Script | Data | The match | Weapon |
| --- | --- | --- | --- |
| `run.sh` | full Duke Nukem 3D (`NNB_DUKE_FULL`) | deathmatch in `room.py`'s room | pistol |
| `sw.sh` | full Shadow Warrior (`NNB_SW_FULL`): the free episode loads only its own levels, and its players start without a gun | deathmatch in `swroom.py`'s room | Uzi |
| `blood.sh` | free (`NNB_DATA/blood-shareware`) | deathmatch in `blood_room.py`'s room | tommy gun (`WEAPON=3`: shotgun) |
| `rr.sh` | free (`NNB_DATA/rr-demo`) | co-operative with friendly fire in the first level's yard: the demo takes no map of its own | pistol |
| `exhumed.sh` | free (`NNB_DATA/exhumed-demo`) | the first level | M-60 (`WEAPON=2`: pistol), with the game's aiming help off (`NNB_TESTNOAIM=1`) |
| `WEAPON=4 tests/lagcomp/exhumed.sh` | free (`NNB_DATA/exhumed-demo`) | generated arena | The shooter earns two kills from ongoing fire. The victim collects weapons, ammo and items, waits for the full death sequence and respawns twice with a fresh inventory and no score penalty. |

For Blood, `WEAPON=5`, `8` or `9` switches the check to Napalm, Tesla or Life
Leech projectiles. The test compares launch ticks, tiles and velocities on
the host and both clients. Set `BLOOD_DATA` to an installation folder and
`BLOOD_CLIENT_DATA` to a second one to test different editions together.
To check the charged dual Tesla shot, run
`WEAPON=8 ALTFIRE=1 AKIMBO=1 SECS=24 bash tests/lagcomp/blood.sh`.
Use `SHOT_FRAME_MS=73` to run multiple ticks per picture. A predicted
missile must hand off on a tick where the shooter actually fired.

Measured at 60 ms each way: Duke 79 to 86% (none without), Shadow Warrior 94
to 97% (10 to 16% without: the runner's circle is small there), Blood 96%
(none), Redneck Rampage 88 to 97% (none), Exhumed 95 to 98% (0 to 1%).

`sw.sh` with `DELAY=140 JITTER=40 MODES=on` is the check of ticks that are
run again (NETCODE.md §4c, "A tick that is run again"): its line must say
that 0 ticks differed on the host's count.

The same test also measures a link: the line of a run says how old the
shooter's views were, in ticks. That is the round trip and the little a
player's inputs are sent ahead; on a line that loses packets it grows by what
a lost packet costs. `NNB_NET_COPIES=0` turns the early copies of small
reliable packets off (`enet.h`) to compare.
