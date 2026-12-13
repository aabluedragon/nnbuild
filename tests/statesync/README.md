# State sync tests

Since 1.0.39 the host's state of the match is the truth: a player whose game
differs from the host's, or who has fallen far behind, is sent the host's
state, takes it in place and plays on (`source/glue/nnbresync.h`,
`source/nnbuild/NETCODE.md` §4a). `run.sh` checks that in every game, with the
native program started several times on this computer with no display.

```
NNB_DATA=/folder/with/the/games tests/statesync/run.sh [game...] [mode...]
```

`NNB_DATA` has one folder per game with its data: `duke3d-shareware`,
`sw-shareware`, `blood-shareware`, `rr-demo`, `exhumed-demo`. Games: `duke`,
`sw`, `blood`, `rr`, `exhumed` (all of them when none is named), and `ionfury`
when `NNB_FURY` names a folder with `fury.grp` and `fury.grpinfo`.

| Mode | What happens | Passes when |
| --- | --- | --- |
| `once` | The player spoils its random numbers once. | The host sends one state, the player takes it, and no difference is reported afterwards. |
| `every` | The player spoils them every 2.5 seconds. | Every one is repaired, the later states as differences from the one before. |
| `reload` | Nothing is wrong; the player asks for the host's state every 1.5 seconds. | Not one difference is reported: every state taken in place really was the host's. |
| `behind` | The player's computer is too slow for the match for a while. | It asks for being behind, jumps to the present, and no difference follows. |
| `clean` | Nothing is wrong and nobody asks. | No state is sent. |

`reload` is the test of a game's in-place load. A change to what a game saves,
to its load or to its tick loop should pass it.

| Environment | Meaning |
| --- | --- |
| `LINK="<delay ms> [loss %] [jitter ms]"` | Puts a relay with that delay each way, loss and jitter between the player and the host (`LINK="60 2 20"`). |
| `OTHERS=<n>` | Adds players with nothing wrong. They must get no state and report no difference. |
| `HOSTOPT=--lockstep` | The host waits for every player (the equal-delay mode). `behind` does not apply there. |
| `SECS` | How long a run lasts (default 40). |
| `PORT_BASE`, `WORK`, `NNB_BIN` | The first UDP port, where the runs' folders go, the program to test. |
| `AT`, `EVERY`, `RELOAD`, `SLOW` | The numbers behind the modes: the tick of `once`, the ticks between two of `every` and of `reload`, and `<ms>,<from tick>,<to tick>` of `behind`. |

The switches the modes use are read by the program itself and work in any
match: `NNB_DESYNC_AT=<tick>`, `NNB_DESYNC_EVERY=<ticks>`,
`NNB_RESYNC_TEST=<ticks>` and `NNB_SLOW_TICK=<ms>[,<from>[,<to>]]` on a player,
`NNB_RESYNC_EVERY=<ms>` on the host (the least time between two states for one
player, 1000 by default).

Related tests:

- `tests/desync/run.sh`: that a difference is noticed and reported at all.
- `tests/blood/statesync.sh`: Blood in a co-op match with monsters, the whole
  state compared tick by tick.
- A browser player: `tests/webnet/game/web_mp.sh` (and `web_mp_sw.sh`,
  `web_mp_enet.sh`) with `MP_QUERY="bits=32&env=NNB_RESYNC_TEST=45"`.
- A game's rejoin or late-join test with `NNB_RESYNC_TEST=45` set for the
  players: joining, leaving and reloading the host's state all at once.
