# Tests for Duke Nukem 3D's network game

These run Duke Nukem 3D with no display (`SDL_VIDEODRIVER=dummy`), several
copies on one computer, press keys by script (`tests/menus/sdlkeys.c`) and read
the logs. Linux only. Nothing here runs as part of the build.

| File | What it does |
| --- | --- |
| `rejoin.sh` | A dedicated host runs a match; player after player joins it into the same slot, picks up weapons the host puts in front of it, walks, fires and is stopped. Counts the lines that report a loss of sync. |

```sh
make nnbuild
export NNB_GRP=/path/to/DUKE3D.GRP   # the shareware file will do

tests/duke/rejoin.sh 30                  # 30 players, one after the other, in slot 1
DUKE_KEEP=1 tests/duke/rejoin.sh 30      # a second player stays in the match all along
DUKE_DELAY=40 DUKE_LOSS=5 DUKE_JITTER=30 tests/duke/rejoin.sh 30   # through a lossy, reordering line
```

`NNB_BIN` names the program (default: `nnbuild` in this source tree), `WORK`
the folder for the runs, `DUKE_PORT` the host's UDP port, `DUKE_OPTS` the game
options (default `-noffire -wstay -y5 --skill 1`, weapons stay where they lie).

## What `rejoin.sh` does

1. The host starts with `-dedicated -startnow -v1 -l1`; slot 0 is the host
   itself, which does not play.
2. With `DUKE_KEEP=1`, a second player joins first and stays. It fires most of
   the time, so its weapons run dry while the others come and go; the host
   puts weapons in front of it too.
3. Each round, a player joins (into the same slot every time), and while it
   walks, turns and fires, the host puts 3 to 6 random weapons in front of it
   (`spawn <weapon> <slot>`). Then the player leaves, at random: killed
   (SIGKILL), ended with SIGTERM (both: the host drops it after 5 silent
   seconds), or it quits the game itself (Escape, Quit, Y: the clean way out). The host
   must report it gone before the next round.

It passes when every round's player joined and no log (host, players) has a
line with `Desynchronized` or `Out Of Sync`. A player that loses sync
reconnects by itself, so a round with a loss of sync shows `joined=2`.

`NNB_LJDUMP=1` in the environment makes every game write `ljdump-<pid>.txt`:
each player's fields by their script names, the per-player game variables and
the weapon order, at the late-join spawn and every 8 ticks after. Lines of the
host and a player for the same tick should be equal.

## Results

Release 1.0.5 (4b3de8d9a): with `DUKE_KEEP=1` and a second player that
fires, 5 of 63 rounds lost sync (`Sync_PlayerData`, then everything), on a
plain line and on a lossy one alike; always a moment after the second
player's weapon ran dry. `NNB_LJDUMP` showed where: the joiner held zeros for
the second player's weapon order and took the knee where the host took the
pistol. Without a second player that fires (86 rounds, also lossy) no round
lost sync, but every joiner inherited the earlier player's list of weapons
taken (`weapreccnt` 2, 4, ... at its spawn).

With the fix, 0 lines of lost sync in 131 rounds: 30 one player at a time
(10 of them clean quits), 30 + 8 with the second player, 30 + 30 with the
second player through `DUKE_DELAY=40 DUKE_LOSS=5 DUKE_JITTER=30`, 3 with
`DUKE_OPTS="--skill 2"`. The dumps of host and joiner were equal at every
dumped tick. In one of the lossy runs, 2 joins late in the run (snapshots of
over 520 pieces, the level full of weapons left lying) got no data after the
first messages and timed out; the other lossy run had snapshots as large and
no such case.
