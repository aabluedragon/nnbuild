# Tests for joining a running Shadow Warrior match

`latejoin.sh` starts several copies of the native game on one computer, with
no display and no sound (`SDL_VIDEODRIVER=dummy`), feeds each copy scripted
keys and reads the logs. Linux only. Nothing here runs as part of the build.

| File | What it is |
| --- | --- |
| `latejoin.sh` | The tests. One argument says which. |
| `udp_delay.py` | Holds every UDP packet between one player and the host for a while, and can drop some and hold some longer than others, so that they arrive out of order. Two copies on one computer exchange packets in no time and lose none, which hides mistakes in the order of things. |
| `clock_offset.c` | Moves the clocks that count from the computer's start on (built by `latejoin.sh` for `LJ_UPTIME`). |
| `../menus/sdlkeys.c` | Hands the game the key presses and mouse movements of a script (built by `latejoin.sh` and `prediction.sh`). |
| `prediction.sh` | Measures how a player's own view follows its keys in a network game, in Shadow Warrior and in Duke Nukem 3D under the same conditions. See [below](#how-the-own-view-follows-the-keys). |
| `viewtrace.py` | Reads the view trace a game writes with `NNB_VIEWTRACE` and prints latency, jitter, snaps (used by `prediction.sh`). |

```sh
make nnbuild
export NNB_SW_DATA=/folder/with/SW.GRP     # the shareware file will do

tests/sw/latejoin.sh join                  # about 100 seconds
LJ_DELAY=100 tests/sw/latejoin.sh join     # the same, 100 ms each way
LJ_DELAY=40 LJ_LOSS=3 LJ_JITTER=30 tests/sw/latejoin.sh join   # and 3 % lost, out of order
LJ_UPTIME=30 tests/sw/latejoin.sh join     # as on computers on for 30 days
tests/sw/latejoin.sh fault                 # must report "out of sync"
NNB_SW_DATA=/folder/with/full/game LJ_DELAY=60 LJ_JITTER=20 LJ_HOST_OPTS=--zeroping=all tests/sw/latejoin.sh stock
```

| Test | What happens | Seconds |
| --- | --- | --- |
| `join` | A host starts alone with `--startnow` among monsters. ALPHA joins after 12 s, BRAVO after 40 s. ALPHA is killed and joins again. Everybody walks and fires. | 100 |
| `fault` | As `join`, and ALPHA changes its own random numbers after 320 moves. Passes when the game reports the loss of sync. | 100 |
| `levels` | A deathmatch with a 90 second time limit. Players join on the first level, a few seconds before it ends, and while the score is shown. Nobody presses a key; the match goes on to the second level by itself. | 145 |
| `stock` | One player joins a host on a generated user map. The host runs `changelevel 2`. Both peers must load Zilla Construction and resume the state stream. Requires the full game. | 42 |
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

| `join`; `join` with `LJ_DELAY=100`; `join` with `LJ_DELAY=40 LJ_LOSS=3 LJ_JITTER=30`; `classic`; `single` (after the changes to drawing between ticks, 2026-11-29) | pass: 0 out of sync lines, sums equal at 24, 24, 23 and 13 moves |
| `prediction.sh` with `PR_BUSY=1`, both games, RTT 0, 60, 120, 200 ms, 120 ms with 30 ms jitter, 240 and 60 frames a second | 18 two-player matches, 0 out of sync lines |
| The web build (`WEB_GAMES=sw sh platform/build-web.sh`) joining a desktop host over WebTransport (`tests/webnet/game/web_mp_sw.sh … wt`), walking and turning | joins, moves and turns; 0 out of sync lines on both sides |
| `stock` with the full game, `--zeroping=all`, 120 ms round trip and 20 ms jitter | Both peers loaded the downloaded room and then Zilla Construction. The state stream resumed with no differing ticks. |

These runs do not cover Windows, a 32-bit native build or an eight-player match.

## How the own view follows the keys

```sh
export NNB_SW_DATA=/folder/with/SW.GRP NNB_GRP=/path/to/DUKE3D.GRP
tests/sw/prediction.sh both                    # SW and Duke, RTT 0, 60, 120, 200 ms
PR_DELAYS=60 PR_JITTER=30 tests/sw/prediction.sh sw
PR_BUSY=1 PR_FPS=60 tests/sw/prediction.sh both  # another player walks about; 60 frames a second
```

The Seppuku Station tests use a private copy of the shareware GRP under
`PR_WORK`. They move the player starts to a remote station or a breakable
light. The lamp test also moves the Uzis to the start. The toy car must
steer in both directions and its flag must stay within the car's turning
radius of the rendered line of sight. The lamp and its shadow must
disappear in one transition. Both tests compare the client's state to
the host's throughout the run.

```sh
PR_SCRIPT=toycar PR_DELAYS="0 60 100" PR_JITTER=8 tests/sw/prediction.sh sw
PR_SCRIPT=lamps PR_DELAYS="0 60 100" PR_JITTER=8 tests/sw/prediction.sh sw
```

To test inventory browsing, give the host and player different HUD sizes.
Press right twice and left twice. Every frame should use the local icon and
selector positions, show exactly the sequence 1, 2, 1, 0 with no extra
changes, and finish on the item confirmed by the match. These runs cover a
late first press, a packet gap before or during a press, and a tap that
begins and ends inside a long frame.

```sh
(
  export PR_SCRIPT=inventory PR_DELAYS=60 PR_JITTER=8 PR_FPS=120
  UDP_KEY_STALL=0:1200 tests/sw/prediction.sh sw
  UDP_KEY_STALL=700:600 PR_INV_HUD=1 tests/sw/prediction.sh sw
  UDP_KEY_STALL=900:600 PR_INV_HUD=2 tests/sw/prediction.sh sw
  PR_HITCH_AT_MS=790 PR_HITCH_MS=570 tests/sw/prediction.sh sw
)
```

For each game and delay a host with no player on the screen (SW
`--headless`, Duke `-dedicated`) runs a match, and one player joins through
`udp_delay.py`. The player, with no display and no sound, holds W, S, A, D,
the arrow keys, Space and LCtrl and moves the mouse on a script, three
rounds of about 24 seconds, and writes each frame it draws to a view trace
(`NNB_VIEWTRACE`, `source/build/include/viewtrace.h`); `sdlkeys.c` writes the
time of each key to `NNB_KEYLOG`. Both games draw at `r_maxfps` (`PR_FPS`,
default 240). SW plays its fourth shareware level (`PR_SW_LEVEL`): the first
one starts in a room too small to walk in for long. `viewtrace.py` prints one
line per run:

| Value | Meaning |
| --- | --- |
| `lat` | Milliseconds from a key press (or the start of a mouse movement) to the first frame whose view has moved. |
| `jit` | How far each frame's view strays from the straight line between the view 20 ms before and 20 ms after (build units, or degrees), root mean square, while a key is held. Close to 0 is smooth. |
| `cv`, `stall` | The spread of the speed from frame to frame (standard deviation over the mean), and the frames that show the same view as the one before while moving. |
| `other back`, `stall` | With `PR_BUSY=1` the host plays too and walks about: the frames in which it is drawn a step back against the way it goes, or standing still, while it moves. |
| `snaps` | Frames that jump: a step three times the steps around it and over 24 units or 3 degrees. |
| `corrections` | SW: ticks at which the prediction was wrong and was made again. |
| `hitches` | Frames more than four times the usual time apart (the computer was busy). |

Results on 2026-11-29 (`PR_BUSY=1`, one run each; "before" is the code
before the changes to drawing between ticks, the own view was the same):

| RTT | fps | walk lat SW / Duke | mouse lat SW / Duke | walk jit SW / Duke | other back, SW before / after / Duke |
| --- | --- | --- | --- | --- | --- |
| 0 | 240 | 19 / 17 ms | 1.8 / 16.5 ms | 0.9 / 3.7 u | 1.0 / 0.5 / 3.7 % |
| 60 | 240 | 14 / 13 ms | 1.9 / 28.0 ms | 0.9 / 3.7 u | 0.5 to 17 / 0.4 / 1.3 % |
| 120 | 240 | 21 / 30 ms | 3.0 / 19.4 ms | 0.5 / 3.9 u | 3.7 to 9.5 / 0.7 / 1.9 % |
| 200 | 240 | 19 / 30 ms | 3.3 / 10.0 ms | 0.5 / 3.8 u | 15 to 17 / 0.9 / 3.0 % |
| 120, 30 ms jitter | 240 | 20 / 14 ms | 2.7 / 21.4 ms | 0.6 / 1.3 u | 2.4 to 9.6 / 0.9 / 2.8 % |
| 120 | 60 | 13 / 41 ms | 6.3 / 27.2 ms | 2.3 / 1.5 u | 2.1 / 1.8 / 0.1 % |

The weapon's sway (`PR_BUSY=0`, 240 frames a second), from a walking key's
press to the weapon's first move, and from its release to its rest:

| RTT | SW before | SW after | Duke |
| --- | --- | --- | --- |
| 120 | 141 / 761 ms | 18 / 633 ms | 88 / 422 ms |
| 200 | 244 / 859 ms | 19 / 632 ms | 128 / 415 ms |

Around fire and weapon keys pressed while walking (the 800 ms after each
press, 240 frames a second, frames out of sight left out): the largest step
of the weapon from one frame to the next, and the largest change of that step
(a jump shows in it, a fast smooth move hardly does). Duke's figures are its
weapon as rotatesprite draws it, between ticks (`RS_LERP`).

| RTT | SW before | SW after | Duke |
| --- | --- | --- | --- |
| 120 | step 36 px, change 36 px | step 10 px, change 4 px | step 3 px, change 4 px |
| 200 | step 49 px, change 49 px | step 8 px, change 3 to 6 px | step 8 px, change 4 px |

SW's sword swing crosses the screen in a quarter of a second (30 pixels a
tick), so its steps stay larger than those of Duke's pistol; the step change
is the same. Between runs it varies by a pixel or two.

SW's weapon comes to rest only where its swing crosses the middle, up to
half a swing (about 0.7 s) after the player stops; that is the game's own
rule, now without the round trip on top.

The SW "before" range for "other back" is over the runs made: how often the
game's ticks fell halfway through the input clock's count depends on how the
two computers' clocks happen to line up.

Other settings include `PR_LOSS` (percent), `PR_ROLE=host` (the host plays and is
measured), `PR_SCRIPT=roam` (a minute of walking about the level),
`PR_SW_RULES` (SW's whole `-autonet` rules), `PR_VERBOSE=1` (a line per key),
`PR_WORK` and `NNB_BIN`.

Use `PR_SCRIPT=turn PR_VISITOR=1` to join a second client during a
held turn. In an asynchronous Shadow Warrior match the test also checks
the host's first input report for each joining slot. The number of
substitute inputs must fit the time since that player joined.

Use `PR_SCRIPT=boarding` with Shadow Warrior shareware on the first level,
23 seconds at 120 FPS with `PR_HOSTOPT=--zeroping=all`. This test compares the
camera's path with the confirmed player positions at the same ticks as
the player steps onto the train, rides it and steps off. It requires samples
of all three phases and permits 16 map units of error. Try
`PR_DELAYS="0 40 75 120" PR_JITTER=25 PR_LOSS=2`.

Use `PR_SCRIPT=swing` with Duke or Redneck and `PR_HOSTOPT=--zeroping=all`.
The generated room puts the player next to a swinging door. The test
opens it, strafes against the moving panel, then backs away. It checks
the initial push and limits the camera displacement per frame throughout
the swing and the return to normal movement. At
`PR_DELAYS="35 70 110 150" PR_JITTER=25 PR_LOSS=2` the door can even
finish opening locally before the server reports that it started.

For Ion Fury and Aftershock, run
`NNB_FURY="/path/to/game" PR_SCRIPT=sway PR_DELAYS="0 90" PR_JITTER=8 tests/sw/prediction.sh ionfury`.
The player starts and stops four times. The test requires at least three
measurable starts and a median of at most 200 ms from a walking key to
the first movement of the gun. This allows time for the player to reach
the game's speed threshold, while detecting a wait for server confirmation.

