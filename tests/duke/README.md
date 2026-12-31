# Tests for Duke Nukem 3D's network game

These run Duke Nukem 3D with no display (`SDL_VIDEODRIVER=dummy`), several
copies on one computer, press keys by script (`tests/menus/sdlkeys.c`) and read
the logs. Linux only. Nothing here runs as part of the build.

| File | What it does |
| --- | --- |
| `rejoin.sh` | A dedicated host runs a match; player after player joins it into the same slot, picks up weapons the host puts in front of it, walks, fires and is stopped. Counts the lines that report a loss of sync. |
| `ambience.py` | Checks random ambience cooldowns on Hollywood Holocaust and Red Light District and continuous wind playback on the Hollywood Holocaust rooftop while a headless host streams snapshots. Run with the shareware `DUKE3D.GRP`. |
| `skin-shadows.sh` | Compares the player and shadow frames in the E1L2 bookstore while standing, firing, moving and changing skins. Also checks restoring Duke and disabling shadows. |
| `fury-shadows.sh` | Checks the floor shadow palette and height after Ion Fury's animation scripts run. Set `NNB_FURY` to the base game or Aftershock folder. |
| `server-cycle.py` | Exercises the admin terminal, the first two custom maps and their companions, and the level name and percentage bar after pressing Use on an exit. |
| `strikerdm.py` | Fires the railgun and LameDuke cannon through a delayed connection and checks sprite scales after the mod's render event. Set `NNB_DUKE_FULL` to the Atomic folder and `NNB_SDM` to your `StrikerDM-r245.pk3`. |
| `voices.py` | Forces a low-health hit, a jetpack correction and a death on the host. Checks the remote client's playback. Set `NNB_DUKE_FULL` to the Atomic folder. |

Run `NNB_DUKE=/path/to/shareware python3 tests/duke/server-cycle.py`
or `NNB_DUKE_FULL=/path/to/atomic python3 tests/duke/server-cycle.py --atomic`.
The script uses two loopback ports starting at 39082 (override with `--port`).
The Atomic run generates a temporary E1L1 with a working exit. Shareware
reads the built-in E1L1 from its archive and tests `changelevel 2` instead.

```sh
make nnbuild
export NNB_GRP=/path/to/DUKE3D.GRP   # the shareware file will do

tests/duke/rejoin.sh 30                  # 30 players, one after the other, in slot 1
DUKE_KEEP=1 tests/duke/rejoin.sh 30      # a second player stays in the match all along
DUKE_DELAY=40 DUKE_LOSS=5 DUKE_JITTER=30 tests/duke/rejoin.sh 30   # through a lossy, reordering line
```

`NNB_BIN` names the program (default: `nnbuild` in this source tree), `WORK`
the folder for the runs, `DUKE_PORT` the host's UDP port, `DUKE_OPTS` the game
options (default `-noffire -wstay -y5 --skill 1`, weapons stay where they lie),
`DUKE_FILL=n` puts n more weapons about before the first round (spawned in
front of the second player, many at a time). `DUKE_MAPCYCLE` lists map
files, separated by spaces: before each round the host changes to the next
one, and with `DUKE_KEEP=1` the second player has to follow every change
(this found the Ion Fury memory lost at each level change, fixed in 1.0.29).

Two switches of the game help here, given to every process through the
environment: `NNB_SNAPCHUNK=300` cuts the late-join state into pieces of 300
bytes (about 800 pieces instead of 240: a transfer of more than 512 messages
without a huge level), and `NNB_MMDEBUG=1` logs each connection's reliable
stream counters once a second (`mmdbg` lines).

```sh
NNB_SNAPCHUNK=300 DUKE_KEEP=1 DUKE_DELAY=40 DUKE_LOSS=8 DUKE_JITTER=30 tests/duke/rejoin.sh 40
```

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
first messages and timed out.

That was the transport (NETCODE.md §1, "Acks only from `ocnt0` on"): an ack
datagram that arrived late cleared the ring slot of a newer message once over
512 had been sent. With `NNB_SNAPCHUNK=300` (every snapshot 800+ pieces) on
8 % loss it happened at every join (4 of 4 joiners and the second player
itself gave up), and `NNB_MMDEBUG` showed the joiner waiting for message 546
while the host counted everything up to 827 as received. After the fix:
40 rounds with `NNB_SNAPCHUNK=300` and 40 ms + 8 % loss + 30 ms jitter
(snapshots of 818 to 1686 pieces), 40 rounds with 5 % loss (240 to 529
pieces), 30 rounds on a clean line, all with the second player: every join
went through, 0 timeouts, 0 lines of lost sync.

`DUKE_FILL=4000` (4000 `spawn` commands in a row) once put the second player
and the host out of step: spawns due at the same tick fired in a different
order on a peer. With the host event queue kept in order, `DUKE_FILL=3000`
gave 0 lines of lost sync.

## Client-local HUD state

```sh
NNB_DUKE=/path/to/shareware python3 tests/duke/local-hud.py
NNB_DUKE_FULL=/path/to/atomic python3 tests/duke/local-hud.py --atomic
```

The client joins a running server. A small CON script counts HUD frames
in global, player and actor variables. Variables marked `GAMEVAR_NOMULTI`
must advance on every frame across incoming states. Ordinary variables
must still be restored. A second event ends a branch with an operand whose
bits look like an opening brace. The compiler must keep the branch and
locate the following HUD event correctly. With a 120 ms round trip, the
custom HUD must also receive a predicted pickup before confirmation. It
hides the built-in notice and restores the quote after drawing, as Duke64
does. The test uses three local UDP ports and requires no mod files.
Use `NNB_BIN` to select the client and
`--host /path/to/nnbuild` to check against a compatible older server.

## Local multiplayer and map music

```sh
NNB_DUKE=/path/to/shareware python3 tests/duke/local-match.py
NNB_DUKE_FULL=/path/to/atomic python3 tests/duke/local-match.py --atomic --meter
```

The test starts fresh bot matches on a generated map. Its silent MIDI
companions exercise ordinary controllers, Cosmic Duel's legacy markers,
running status and malformed tracks. No mod files are needed.

Use `--meter` with either edition to check the rendered FPS display.
It requires Xvfb, xauth, xdotool and Python Xlib. The test checks for
zero lag dots with only bots, briefly suspends a local dedicated server
to check the meter's upper bound, then verifies recovery. The server and
client use UDP ports 39438 and 39439 by default. Use `--port` to change
the first port.
