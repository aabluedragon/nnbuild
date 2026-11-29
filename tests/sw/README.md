# Tests for joining a running Shadow Warrior match

`latejoin.sh` starts several copies of the native game on one computer, with
no display and no sound (`SDL_VIDEODRIVER=dummy`), feeds each copy scripted
keys and reads the logs. Linux only. Nothing here runs as part of the build.

| File | What it is |
| --- | --- |
| `latejoin.sh` | The tests. One argument says which. |
| `udp_delay.py` | Holds every UDP packet between one player and the host for a while, and can drop some and hold some longer than others, so that they arrive out of order. Two copies on one computer exchange packets in no time and lose none, which hides mistakes in the order of things. |
| `clock_offset.c` | Moves the clocks that count from the computer's start on (built by `latejoin.sh` for `LJ_UPTIME`). |
| `../menus/sdlkeys.c` | Hands the game the key presses of a script (built by `latejoin.sh`). |

```sh
make nnbuild
export NNB_SW_DATA=/folder/with/SW.GRP     # the shareware file will do

tests/sw/latejoin.sh join                  # about 100 seconds
LJ_DELAY=100 tests/sw/latejoin.sh join     # the same, 100 ms each way
LJ_DELAY=40 LJ_LOSS=3 LJ_JITTER=30 tests/sw/latejoin.sh join   # and 3 % lost, out of order
LJ_UPTIME=30 tests/sw/latejoin.sh join     # as on computers on for 30 days
tests/sw/latejoin.sh fault                 # must report "out of sync"
```

| Test | What happens | Seconds |
| --- | --- | --- |
| `join` | A host starts alone with `--startnow` among monsters. ALPHA joins after 12 s, BRAVO after 40 s. ALPHA is killed and joins again. Everybody walks and fires. | 100 |
| `fault` | As `join`, and ALPHA changes its own random numbers after 320 moves. Passes when the game reports the loss of sync. | 100 |
| `levels` | A deathmatch with a 90 second time limit. Players join on the first level, a few seconds before it ends, and while the score is shown. Nobody presses a key; the match goes on to the second level by itself. | 145 |
| `churn` | BRAVO joins and stays. ALPHA joins six times and is killed after 0.4 to 5 seconds, so also in the middle of joining. Then two players join at the same moment. | 100 |
| `pair` | The host starts with `--latejoin`, waits for ALPHA, the two start together, BRAVO joins later. | 60 |
| `quit` | ALPHA joins, quits from the game's menu (Esc, QUIT, Y) and joins again. The host must see it leave by itself, not take it out. | 45 |
| `classic` | Host and two players, all there from the start, no `--startnow`. | 45 |
| `single` | One player, no network: a level, a saved game written and loaded. | 30 |

Each test prints the lines that matter from every copy's log and ends with
`PASS` or `FAIL` (exit status 0 or 1). A test passes when

- no copy logged `Game out of sync with the other players` (`fault`: when one
  did),
- no copy crashed,
- the players the test expects got into the match, and the host took out the
  ones that were killed,
- the copies agree on the state of the game. With `NNB_SW_NETTRACE=120` in its
  environment the game logs, every 120 moves, sums over the players, every
  sprite and its game data, the sectors and the walls. Copies in one match
  print the same line for the same move. The test compares those lines; it
  fails when there is no move that two copies both logged.

Environment, besides `NNB_SW_DATA`:

| Name | Meaning |
| --- | --- |
| `NNB_BIN` | The program. Default: `nnbuild` in this source tree. |
| `LJ_WORK` | Where runs go. Default: a folder under `$TMPDIR` or `/tmp`. Each run gets a folder; `out.txt` in a copy's folder is its log. |
| `LJ_PORT` | The host's UDP port, default 30300. Players and relays use ports above it. |
| `LJ_DELAY` | Milliseconds each way between each player and the host, default 0. |
| `LJ_LOSS` | Percentage of the packets the relay drops, each way. Default 0. |
| `LJ_JITTER` | Up to this many milliseconds more, at random, for each packet, so that packets overtake each other. Default 0. |
| `LJ_UPTIME` | Days. Every copy runs as on a computer that has been on that long. The game's millisecond clock is 32 bits: from 25 days on it is negative as a signed number, from 50 days on it has started again at 0. |
| `LJ_RULES` | The `-autonet` rules. Default `2,0,2,1,0,0,0,0,0,1`: co-operative, first level, monsters. The second number picks the level (0 to 3 with shareware data), the first 0 makes it a deathmatch. |
| `LJ_REJOIN` | `join`: `same` (default) brings ALPHA back from the port it had, `other` from another one. |
| `LJ_OPTS` | More options for every copy, for example `-allsync` (the game then compares eight sums instead of one). |
| `LJ_HOST_OPTS` | More options for the host, for example `--headless`. |
| `LJ_HOST_ENV` | `join`: one `NAME=value` for the host's environment. `SDL_AUDIODRIVER=none` gives a host with no sound among players that have it. |

The game reads two more names itself, for tests only:

| Name | Meaning |
| --- | --- |
| `NNB_SW_DESYNC_AT=<n>` | This copy adds to its random seed after its n-th move of a network game. |
| `NNB_SW_NETTIMEOUT=<ms>` | Host: how long to wait for a silent player's input before taking it out of the match. Default 5000. |

## What has been run

On Linux x86-64, 64-bit build, Shadow Warrior shareware 1.2, all copies on one
computer:

| Test | Result |
| --- | --- |
| `join`, directly and with `LJ_DELAY=100` and `120` | 0 out of sync lines in 4 logs; 1000 to 2800 sync checks compared per copy; sums equal at all 24 moves compared |
| `join` on each of the four shareware levels (`LJ_RULES=2,<0..3>,2,1,0,0,0,0,0,1`) | the same |
| `join` as a deathmatch with `-allsync`, ALPHA back from another port | the same, 23 moves |
| `join` with a host that has no sound device | the same |
| `fault` | out of sync reported by the host and by ALPHA at the check after the change; sums differ at 11 moves |
| `levels`, directly and with `LJ_DELAY=100` | 0 out of sync lines; sums equal at 37 moves on two levels |
| `churn`, directly and with `LJ_DELAY=150` | 0 out of sync lines; host and BRAVO play on through all of it |
| `pair`, `classic`, `single` | pass |
| `join` with `LJ_HOST_OPTS=--headless`, directly and with `LJ_DELAY=120` | 0 out of sync lines in 4 logs; sums equal at all 24 moves compared |
| `fault`, `churn` with `LJ_HOST_OPTS=--headless` | as without it |
| `levels` with `LJ_HOST_OPTS=--headless LJ_DELAY=100` | 0 out of sync lines; sums equal at 36 moves on two levels |
| `quit` | pass: the host saw ALPHA leave by itself and took it in again |
| `join` with `LJ_HOST_OPTS=--headless` and `LJ_UPTIME=30`; and with `LJ_UPTIME=50 LJ_DELAY=30 LJ_LOSS=2 LJ_JITTER=20` | 0 out of sync lines in 4 logs; sums equal at all 24 moves compared. Before the fix for long uptimes no player got in. |
| `join` with `LJ_HOST_OPTS=--headless LJ_DELAY=40 LJ_LOSS=3 LJ_JITTER=30` | the same |
| `churn` with `LJ_HOST_OPTS=--headless LJ_DELAY=20 LJ_LOSS=3 LJ_JITTER=30` | 0 out of sync lines; ALPHA in and taken out 3 times; sums equal at 14 moves |
| `pair` with `LJ_LOSS=2 LJ_JITTER=20` | pass, sums equal at 17 moves |
| `levels` with `LJ_HOST_OPTS=--headless LJ_UPTIME=30 LJ_DELAY=50 LJ_LOSS=2` | 0 out of sync lines; sums equal at 37 moves on two levels |

Not run: Windows, a 32-bit build, the web build, a user map (the shareware
data cannot load one), a match with eight players.
