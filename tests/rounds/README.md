# Multiplayer round checks

The deterministic test needs a C++14 compiler and no game files. It covers
the empty-server clock, clock wrap, net scores, team totals, ties, truncated
packets, countdown updates and the single request to change levels. It also
checks that the clock fits above the scores across screen sizes, aspect
ratios and rounds lasting an hour or more.

```sh
c++ -std=c++14 -Wall -Wextra -Werror -Isource/glue \
    tests/rounds/round.cpp source/build/src/nnbround.cpp -o /tmp/nnb-rounds
/tmp/nnb-rounds
```

The [bot argument and score tests](../bots/README.md) cover the shared
command-line parser and compatibility with the original ping packets.

## Two real processes

Set `NNB_BIN` and the [game data variables](../bots/README.md) for your
local copies. Each test uses fresh directories and dummy video and audio.
Allow two local UDP ports starting at 36718 or supply `--port`. The test
exits after the second result. The host and the guest must agree on both
results with the full countdown in between.

```sh
python3 tests/rounds/live.py duke sw blood rr exhumed
python3 tests/rounds/live.py duke rr blood --frags --teams --delay 1
python3 tests/rounds/live.py duke sw blood rr exhumed --spectator
python3 tests/rounds/live.py duke sw blood rr exhumed --listen
python3 tests/rounds/live.py duke sw blood rr exhumed --countdown
```

For a real ten-minute test run
`python3 tests/rounds/live.py atomic --minutes 10`. This starts the host
with `--timelimit 10 --fraglimit 20`, checks the time result on both
processes and waits for the next round's clock to start.

The first command also checks that the joining player gets one private
welcome across both rounds. Use `--script /path/to/server.ts` to test a
specific Vienna script. The second runs bots in small test rooms and
requires an actual frag result before the longer time limit. The third
connects the second process as a viewer of two bots. A viewer receives
results independently of the player input stream. The fourth uses a playing
host, checks a draw and verifies the guest's welcome stays off the host's screen.
The last connects during the countdown and checks that the original winner
stays on screen until the next map. PowerSlave needs two occupied slots to
start, so a bot plays that opening round on a dedicated host.

## Browser guest

With the [web test tools](../webnet/README.md) set up, run

```sh
python3 tests/rounds/live.py duke sw blood rr exhumed --web 32
python3 tests/rounds/live.py duke --web 64
python3 tests/rounds/live.py atomic --web 32 --away
```

Use `--dist /path/to/dist` for builds outside this tree. These checks serve
local data on loopback, verify the loaded WebAssembly architecture, and wait
for two matching results and one private greeting over WebTransport.
Between results the browser must show a consistent destination and draw
a loading bar that advances from 0% through an intermediate value to 100%.
With `--away` Chrome opens another tab across the first result and map
change. The returning player must take a current state within four seconds
of switching back, without waiting for the host's eight-second retry.
