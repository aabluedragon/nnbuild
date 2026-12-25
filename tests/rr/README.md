# Tests for Redneck Rampage's network game

These run Redneck Rampage with no display (`SDL_VIDEODRIVER=dummy`), several
copies on one computer, press keys by script and read the logs. They test
joining a match that is already running (`--latejoin`), leaving it and coming
back. Linux only. Nothing here runs as part of the build.

| File | What it does |
| --- | --- |
| `latejoin.sh` | Starts the games of a test, waits for the log lines that mark each step, and prints what it found. |
| `udp_delay.py` | Sits between a player and the host and holds every packet for a while. |

The key presses come from `tests/menus/sdlkeys.c`; `latejoin.sh` builds it
(it needs `sdl2-config`), or takes the one named by `RR_KEYS_LIB`.

```sh
make nnbuild
export NNB_RR_DATA=/path/to/redneck   # the folder with REDNECK.GRP; the free demo of 1997 will do

tests/rr/latejoin.sh join             # a host alone; A joins, B joins, A is killed and joins again
RR_DELAY=120 tests/rr/latejoin.sh join   # the same with 120 ms each way between every player and the host
RR_HEADLESS=1 tests/rr/latejoin.sh join  # the same with a host that has no window (--headless)
tests/rr/latejoin.sh desync           # a loss of sync made on purpose must be reported
tests/rr/latejoin.sh levels           # a host with no window; the level ends every 15 seconds
tests/rr/latejoin.sh together         # a match that starts with both players present
tests/rr/latejoin.sh solo             # a single-player game
tests/rr/latejoin.sh all              # join, join with a delay, desync, levels, together, solo
```

`NNB_BIN` names the program (default: `nnbuild` in this source tree), `WORK`
the folder for the runs, `RR_PORT` the host's UDP port (the relays use the
next three), and `RR_OPTS` the host's game options (default `--coop 1 --skill
2`: a match with enemies, so that things move from the first second).

Each test prints `ok` or `FAIL` for every check, then `passed` or `FAILED`
and the folder of the run. In it every game has a folder with `out.txt`, its
log.

## What `join` does

1. The host starts with `-server --startnow --latejoin` (or `--headless
   --latejoin`) and plays alone for 12 seconds.
2. A joins. Host and A walk and fire for 25 seconds.
3. B joins. All three play for 12 seconds.
4. A's process is killed. The host must write `left the match` for it, and it
   and B go on for 10 seconds.
5. A joins again and all three play for 22 seconds.

It passes when the host's log has three joins and one leave, every player
says it joined, A and B moved (two screenshots each, taken 16 seconds apart,
differ), B saw A leave and come back, the match went on after the leave, and
no log has a line with `Out of sync`.

## How sync is checked

Every machine computes six checksums at every tick: the random numbers, the
players (twice: position and angle; view, health and sprites), the
projectiles, the enemies, and the level (sector effects, walls, floors). The
host sends its own with the inputs and compares the players' with its own; a
player compares the host's with its own. The first difference of each kind is
written to the log:

```
Out of sync: the enemies differ between player 1 (ALICE) and the host at tick 304
```

`desync` shows that the check can fail. A is started with `RR_DESYNC_AT=300`,
which spoils its random numbers at the 300th tick it runs. The test passes
when the host and A both log the loss of sync.

## What `levels` does

All three games have `RR_ENDLEVEL_AT=450`: the level ends when the host's
player has been in it for 450 ticks (15 seconds), as if someone had reached
the exit. That count is part of the state of the match, so every machine ends
the level at the same tick. The demo has one level, so the match starts it
again after the score screen. A joins in the first level, B connects while the
score screen shows and comes in when the next level runs, A is killed in the
second level, and the third starts with the host and B.

## What is not tested here

- A player on Windows, or built for another processor size, joining a Linux
  host. The state is a saved game. Its header names the kind of build
  (32-bit or 64-bit); a player of the other kind cannot load it and its log
  says why. Whether Windows and Linux builds of the same kind lay out the
  saved data the same way has not been checked.
- Custom maps and `--netfile` together with joining late.
- Packet loss. `udp_delay.py` delays packets and loses none.
- The complete game or Rides Again (only the demo's data was at hand).

## Weapon pickup slots

Run this from the repository root with a C++ compiler and SDL2 development
headers. It links the real dynamic tile initializer. No game files are
needed. The test switches between Rides Again, shareware and retail in one
process, checking the weapon artwork and death drops against the stock
pickup IDs after each switch.

```sh
c++ -std=c++14 -DNOASM -funsigned-char -DRENDERTYPESDL=1 $(sdl2-config --cflags) \
    -Isource/glue -Isource/build/include -Isource/glad/include -Isource/rr/src \
    -Isource/audiolib/include -Isource/mact/include source/rr/src/namesdyn.cpp \
    tests/rr/pickups.cpp -o /tmp/nnb-rr-pickups && /tmp/nnb-rr-pickups
```

For the network throw and detonation tests, see the
[lag compensation test instructions](../lagcomp/README.md).
