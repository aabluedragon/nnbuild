# Tests for Exhumed's network game

These run Exhumed (PowerSlave) with no display (`SDL_VIDEODRIVER=dummy`),
several copies on one computer, press keys by script and read the logs. They
test joining a match that is already running (`--latejoin`), leaving it and
coming back. Linux only. Nothing here runs as part of the build.

| File | What it does |
| --- | --- |
| `latejoin.sh` | Starts a host and three players, lets two of them join the running match, makes one leave and come back, and checks the logs and screenshots. |

Use `python3 tests/exhumed/loadout.py` with the same `NNB_BIN` and
`NNB_EX_DATA` to test deathmatch across two campaign slots. A player
collects a revolver, an ammo belt, a heart, magic and a key before the host
switches maps. The test checks the inventory at spawn. On the second map,
the player stands beside two venom bowls and a berry twig for a full
respawn interval. The test checks the player's health with item respawn
enabled and disabled.
Use `WEAPON=4 tests/lagcomp/exhumed.sh` with `NNB_DATA` for the same check
after two kills, before the victim can pick up a dropped weapon.

The key presses come from `tests/menus/sdlkeys.c`; `latejoin.sh` builds it
(it needs `sdl2-config`).

```sh
make nnbuild
export NNB_EX_DATA=/path/to/powerslave   # the folder with STUFF.DAT

tests/exhumed/latejoin.sh stagger 10     # players start 0, 1 and 2 seconds apart; ten runs
tests/exhumed/latejoin.sh together 10    # the three players start at the same moment
tests/exhumed/latejoin.sh crash 5        # the leaving player is killed instead of quitting
EX_HOST_OPTS=--headless tests/exhumed/latejoin.sh stagger   # a host with no window
EX_HOST_OPTS=--lockstep tests/exhumed/latejoin.sh stagger   # lockstep, not async
EX_DELAY=60 NNB_ASYNCLOG=1 tests/exhumed/latejoin.sh stagger # 60 ms each way; logs the prediction check
```

`NNB_BIN` names the program (default: `nnbuild` in this source tree),
`EX_WORK` the folder for the runs and `EX_PORT` the host's UDP port (the
players use the next three). `EX_DELAY` holds every packet between each
player and the host that many milliseconds each way, through a relay per
player (`tests/rr/udp_delay.py`, on the ports from `EX_PORT`+11). Two tests can
run at the same time with different `EX_WORK` and `EX_PORT`.

## What a run does

1. The host starts with `--startnow --latejoin` and 4 places. The match
   starts as soon as player A is connected.
2. B and C connect while the match runs (in `together`, at the same moment
   as A, so some of them may still make it in at the start). The host lets
   them in one at a time: it stops everybody at an agreed tick, sends the
   newcomer the state of the match, and everybody counts ticks from 0 again.
3. Everybody walks, turns and fires for about 20 seconds.
4. B leaves: it types `quit` in the console (in `crash` it is killed, and
   the host drops it after 12 seconds of silence). B then starts again from
   the same port and is let back into its old place.
5. At the end every copy takes two screenshots with a turn between them, and
   the host is stopped first.

A run passes when no copy reports `Out Of Sync`, nobody is dropped for
silence (in `crash`, only B, once), A, B and C all got into the match, B got
back in, and in every copy the two last screenshots differ, which they do
only if the match was still running. The script prints one line per run and
ends with `PASS` or `FAIL`.

## What it found

- After the host let a player in, the next packets (the host's first inputs
  of the new count of ticks, and those of the newcomer) were read by the
  other players in the same go as the host's "go" message, before they had
  started counting from 0 themselves. Their input for tick 3 looked like one
  for a tick long past and was thrown away, and every machine then waited for
  it until the host dropped the newcomer for its silence. A machine now stops
  reading packets at the "go" message and goes on after it has acted on it.
- A player who quit was still connected for a moment, and the host took that
  old connection for the player coming back. The real return then waited for
  two minutes. The host now lets go of the connection of a player who quit.
- `quit` in the console left without telling the other players, so they
  waited 12 seconds before dropping the player. It now says goodbye, as the
  menu's quit does.
- A player who quit named, as the first tick without it, its current tick
  plus the input delay. When a tick had run since it last sent input, that
  left one or two ticks for which nobody ever got its input, and the match
  stopped there (about one run in ten). It now names the first tick it has
  not sent input for.

## The game's sounds

`sounds.sh` starts the game alone with sound on (SDL's `dummy` audio driver,
so no sound device is needed) and `NNB_SOUNDLOG=1`, which makes the game name
every sound it asked for and did not find. It passes when none of those
names is a file in the game's data.

```sh
NNB_DATA=$HOME/dev/build247/data tests/exhumed/sounds.sh
```

What it found: the sound names in an animation file (`.seq`) are eight
characters with nothing to end them. A name of all eight ran on into the
bytes after it, which held what was left of the file's own name
(`GRN_BOOM.seq`) or of the stack (`RASPRIT2` and some odd characters). The
full game ended at start with "Unable to open sound"; the demo, which may
miss sounds, played on without them. The other tests here did not see it: a
host without a window loads no sounds at all.

## Multiplayer stairs, cobra staff and mouse wheel

The stairs test walks up and down a flight in both directions. It checks
the phase and size of the weapon swing as the player crosses each step.
The cobra test fires the staff three times at a wall. It checks that each
shot has one audible flight, that the loop stops on impact and that a kick
doesn't repeat once the 256-tick input history wraps.
The wheel test sends SDL wheel events to a player with a sword, revolver
and M60, then verifies each drawn weapon and wraparound in both directions.

```sh
export NNB_DATA=$HOME/dev/build247/data PR_DELAYS="0 60 100" PR_JITTER=8
PR_FPS=60 PR_SCRIPT=stairs bash tests/sw/prediction.sh exhumed
PR_FPS=60 PR_SCRIPT=cobra bash tests/sw/prediction.sh exhumed
PR_FPS=60 PR_SCRIPT=cobra PR_HOSTOPT=--zeroping=off bash tests/sw/prediction.sh exhumed
PR_FPS=60 PR_SCRIPT=wheel bash tests/sw/prediction.sh exhumed
# Delay the first trigger beyond its normal prediction window.
UDP_KEY_STALL=0:500 PR_DELAYS=60 PR_FPS=60 PR_SCRIPT=cobra bash tests/sw/prediction.sh exhumed

# Test both sides of the usual 60 FPS limit with a 120 ms round trip.
for fps in 30 144 240; do
    PR_FPS="$fps" PR_DELAYS=60 PR_SCRIPT=stairs bash tests/sw/prediction.sh exhumed
done
```
