# State stream tests

Since 1.0.40 the host sends the state of the match to every player all the
time, and a player's game takes it at the tick it is of
(`source/glue/nnbstream.h`, `source/nnbuild/NETCODE.md` §4b). `run.sh` checks
that in every game, with the native program started several times on this
computer with no display.

```
NNB_DATA=/folder/with/the/games tests/statestream/run.sh [game...] [mode...]
```

`NNB_DATA` has one folder per game with its data: `duke3d-shareware`,
`sw-shareware`, `blood-shareware`, `rr-demo`, `exhumed-demo`. Games: `duke`,
`sw`, `blood`, `rr`, `exhumed` (all of them when none is named), and `ionfury`
when `NNB_FURY` names a folder with `fury.grp` and `fury.grpinfo`.

| Mode | What happens | Passes when |
| --- | --- | --- |
| `clean` | Nothing is wrong. | States come and are taken several times a second, and **not one tick the player worked out differed from the host's**: a state taken in place changes nothing. |
| `once` | The player spoils its random numbers once. | Nobody is told anything, and a few ticks later the player is the host's again. |
| `every` | It spoils them every few seconds. | Each time it is put right, and it is still in the match at the end. |
| `behind` | The player's computer is too slow for the match for a while. | It jumps to the newest state and is fed again when it is fast enough. |
| `off` | The host was told `--staterate=0`. | No state is streamed. |

`clean` is the test of a game's in-place load under the stream. A change to
what a game saves, to its load, to its tick loop or to the shared stream code
should pass it in every game, also with `LINK="80 5 30"` (a delay of 80 ms
each way, 5% loss, 30 ms jitter) and `LINK="150 0 0"`.

The head of `run.sh` lists the environment: `SECS`, `HOSTOPT`, `PORT_BASE`,
`OTHERS`, `LINK`, `MINRATE`. `NNB_STREAMLOG=1` is set for every run: both
ends then write a line a second (states, bytes, what a state costs, late
ones, jumps, and `Net: ... small packets sent again early`).

A result line reads, for example:

```
PASS duke clean: 226 states taken in 23 s (0 let go by, 0 jumps, 15 with ticks run again, 10 keys); ticks that differed: host 0, player 0; told of it: 0 lines
```

"Let go by" are states a player did not take because taking one costs it more
than a twentieth of its time (Ion Fury, or a busy machine); "run again" are
states of a tick the player had passed already.
