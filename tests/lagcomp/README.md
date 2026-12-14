# Lag compensation tests

The shared tests for firing feedback and input-clock recovery run without game
data from the repository root.

```sh
c++ -std=c++14 -Isource/glue tests/lagcomp/feedback.cpp -o /tmp/nnb-feedback-test
/tmp/nnb-feedback-test
```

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
