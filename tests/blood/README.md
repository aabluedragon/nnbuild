# Tests for Blood's network game

These run Blood with no display (`SDL_VIDEODRIVER=dummy`), several copies on
one computer, press keys by script and read the logs. They test joining a
match that is already running (`--startnow`, `--latejoin`), leaving it and
coming back. Linux only. Nothing here runs as part of the build.

| File | What it does |
| --- | --- |
| `legacydata.cpp` | Tests weapon and actor ID translation, dual Tesla firing times and the limits of each local pose without game data. Build with the command at the top of the file. |
| `latejoin.sh` | Starts the games of a test, waits for the log lines that mark each step, and prints what it found. |
| `statesync.sh` | State sync and the state stream in a co-op match with monsters: the player takes the host's state in place (when its game differs; with the stream, ten times a second), and the whole state is compared tick by tick. Its header lists the modes. |
| `syncdiff.py` | Compares the state checksums two machines of one match wrote. |
| `udp_delay.py` | Sits between a player and the host and holds every packet for a while. |

The key presses come from `tests/menus/sdlkeys.c`; `latejoin.sh` builds it.

```sh
make nnbuild
export BLOOD_DATA=/path/to/blood    # the folder with BLOOD.RFF; the shareware game will do

tests/blood/latejoin.sh join        # a host alone; A joins, B joins, A is killed and joins again
tests/blood/latejoin.sh join 100    # the same with 100 ms each way between every player and the host
tests/blood/latejoin.sh lockstep 85 # admit both players and reuse the first slot in a lockstep game
tests/blood/latejoin.sh masterslave # master/slave host with a client requesting broadcast
tests/blood/latejoin.sh broadcast  # broadcast host with a default client
tests/blood/latejoin.sh desync      # a loss of sync made on purpose must be reported
tests/blood/latejoin.sh levels      # a host with no window; the level changes every 3 seconds
tests/blood/latejoin.sh plain       # a match that starts with both players present
tests/blood/latejoin.sh single      # a single-player game
tests/blood/latejoin.sh all         # all of the above
```

`NNB_BIN` names the program (default: `nnbuild` in this source tree), `WORK`
the folder for the runs, `BLOOD_PORT` the host's UDP port, and `BLOOD_OPTS`
the host's game options for `join`, `lockstep` and the packet mode tests
(default `-mp_dudes 1` for Bloodbath on the
first level with monsters; `-mp_mode 0 -mp_dudes 1` is co-op).

Each test ends with `PASS` or `FAIL` and the folder of the run. In it every
game has a folder with `out.txt` (its log) and `syncdump.txt`.

## What `join` does

1. The host starts with `-server 4 --startnow` and plays alone for 11 seconds.
2. A joins. Host and A walk and fire for 20 seconds.
3. B joins. All three play for 8 seconds.
4. A's process is killed. The host must write `left the game` for it, and it
   and B must go on.
5. A joins again and all three play for 10 seconds.

It passes when:

- the host's log has three joins (`is in the match`);
- no log has a line with `out of sync`;
- for every pair of machines, the state checksums are equal at every level
  time both have;
- every player was seen in more than one place (the scripted keys reached the
  game).

With a delay, `udp_delay.py` runs once for each player. Two games on one
computer answer each other at once, and that hides mistakes in the order of
messages.

## Predicted breakables

The shared prediction runner uses the shareware chapel in E1M1. It checks
the rendered vase on every frame, including the time between a local
shot and its confirmation. Both peers can have matching checksums even
when the client briefly predicts that the vase has broken.

```sh
NNB_DATA=/path/to/build247/data PR_SCRIPT=vase PR_FPS=60 PR_DELAYS="48 80" tests/sw/prediction.sh blood
```

## How sync is checked

Blood's own check compares the players and the random numbers every eight
ticks. Since the join work it writes a loss of sync to the log:

```
Game out of sync: player 1 (ALICE) differs from player 0 at check 36: 0
Game out of sync: this machine (player 1) differs from the host at check 36: 0
```

The numbers at the end name what differs: 0 the random numbers, 1 the player
data, 2 the player sprites, 3 the players' extra sprite data.

The tests use a second, wider check. With `BLOOD_SYNCDUMP=1` in its
environment the game writes one line per tick to `syncdump.txt`: the level,
the level time, and checksums of the random numbers, the players, all sprites
with their speeds, all sectors and all walls. Shades and palettes that the
sector lights set while drawing are left out, because they follow each
machine's own clock. `syncdiff.py` compares two such files:

```sh
tests/blood/syncdiff.py run/host/syncdump.txt run/a/syncdump.txt
# 858 ticks in common (level 1.1 time 344 to 1201), 0 different
```

`desync` shows that both checks can fail. A is started with
`BLOOD_DESYNC_AT=480`, which spoils its random numbers at level time 480. The
test passes when host and A both log the loss of sync and `syncdiff.py`
finds the difference.

## What `levels` does

The host runs as a server would: `--headless -server 4 --startnow`, with no
keys pressed, and its own player out of the game (`-mp_spectating -pname
spectator`). Every machine has `BLOOD_ENDLEVEL_AT=90`, which ends each level
after three seconds as its exit switch would. A connects while the host shows
the level statistics and comes in when the next level runs; B joins three
levels later. The test waits until the host has played the episode to its end
and started again at the first level. It passes when both joins completed, at
least eight levels were started, no log reports a loss of sync and the
checksums of all three machines agree.

## What is not tested here

- A player on Windows, or built for another processor size, joining a Linux
  host. Host and player compare the sizes of their data before anything is
  sent, and the host turns away a player that differs.
- Custom maps and `--netfile` together with joining late.
- Packet loss. `udp_delay.py` delays packets and loses none.
