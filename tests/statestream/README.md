# State stream tests

Since 1.0.40 the host sends the state of the match to every player all the
time, and a player's game takes it at the tick it is of
(`source/glue/nnbstream.h`, `source/nnbuild/NETCODE.md` §4b). `run.sh` checks
that in every game, with the native program started several times on this
computer with no display.

```
NNB_DATA=/folder/with/the/games tests/statestream/run.sh [game...] [mode...]
```

For a real window and clipboard test on Linux, install Xvfb, xauth,
Openbox, xdotool, xprop and Python Tk. Run the following from the repository root.

```sh
NNB_DATA=/folder/with/the/games python3 tests/statestream/client.py duke sw blood rr exhumed
```

The test starts its own X display, minimizes each window for seven seconds,
then suspends the client process for three seconds as a separate test.
After recovery it edits, cuts and pastes a two-line chat message, sends
it once, then pastes the same clipboard into the console. It checks that
the server receives both lines and that the console accepts only the first
line and recalls it from command history. `--port` changes the starting UDP port.
The [bot tests](../bots/README.md) list the other games and data variables.
For a quick check without game files, use

```sh
c++ -std=c++14 -Isource/build/include tests/statestream/lineedit.cpp -o /tmp/nnb-edit
/tmp/nnb-edit
```

For a version compatibility check set `NNB_BIN` to an absolute path to the
client executable and `NNB_HOST_BIN` to the other executable. Repeat with
the paths exchanged. Without `NNB_HOST_BIN` both use the same build.
Set `OTHERS=1` and `NNB_OTHER_BIN` to the path of a previous build to test
both versions in the same match. For example, use a 1.0.69 background
player with a current Ion Fury client to exercise differences in snapshot
compression and bandwidth. Check the update rates for both clients.

Run `FURY_PIT=1 OTHERS=1 tests/statestream/run.sh ionfury clean` with
`NNB_FURY` set to either campaign to check the sector cleanup script. Two
players join below SE 102 in a generated room. Both should stay in the room.
A missing player sprite produces invalid sector errors even when every
machine agrees about the game state.

`NNB_DATA` has one folder per game with its data: `duke3d-shareware`,
`sw-shareware`, `blood-shareware`, `rr-demo`, `exhumed-demo`. Games: `duke`,
`sw`, `blood`, `rr`, `exhumed` (all of them when none is named), and `ionfury`
when `NNB_FURY` names a folder with `fury.grp` and `fury.grpinfo`. For
`nam`, set `NNB_NAM` to a folder containing `NAM.GRP` and `GAME.CON`.
For `ww2gi`, set `NNB_WW2GI` to the folder containing `WW2GI.GRP`.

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

The optional `queue` mode starts a dedicated match with one playable slot,
fills it, then adds two waiting clients. Each should see its place and take
the slot in turn. Use a hold longer than the normal connection timeout to
check that Duke keeps its place. Blood and Redneck Rampage use separate
transports and refuse full matches immediately.

```sh
NNB_DATA=$HOME/dev/build247/data QUEUE_HOLD=32 bash tests/statestream/run.sh duke sw exhumed queue
```

The optional `shutdown` mode sends a split console command to the dedicated
host. The active player and any queued player must receive a shutdown notice.
Run with `STOP=INT` or `STOP=TERM` to exercise a service manager stop,
`STOP=lobby` to quit before the first player joins, or `STOP=lost` to remove
the test host without notice. An active client must detect that last case
within 12 seconds. `STOP=gather` starts a four-slot match with three clients.
The first player waits 24 seconds for the other two, longer than the old
map and roster timeouts. All three must enter the game and receive states.
In Shadow Warrior only the host passes `-autonet`, so the test also checks
that a normal menu join and an automatic launch agree on the ready count.

`STOP=rotate` removes the original player and changes
levels with a late joiner still playing. A new process then reclaims the
vacant slot. Both clients must receive updates after changing back to
level one, with no barrier timeout or divergent ticks. The Redneck demo
only contains E1L1, so that case requests a missing map on an empty
server and checks that a new player can join and replay E1L1.

With `ROTATE_EARLY=1`, the host changes levels immediately after losing
the first player, while that player still has a place in the match.
The Redneck demo reloads E1L1 with the surviving client still in the game.
Set `ROTATE_EARLY=2` to drop two players together. Shadow Warrior must
retain both names for the departure messages on the new level.
On the return to level one the Ion Fury dedicated host must also run
the level scripts without an invalid sprite lookup in `sounds.con`.

For Duke, Ion Fury, NAM and WWII GI, `STOP=kicks` sends two kicks in one
console read and changes level during a simulated slow client frame.
Both departures must arrive before the first tick of the new map.

For the same four games, `STOP=transfer` delays a third player's
connection by 85 ms each way. After the first snapshot chunk arrives,
the host kicks both active players in reverse slot order. The newcomer
must replay the two departures in that order before entering the game
and then receive state updates without differing ticks. This check needs
a client and server with the 1.0.76 transfer fix.

```sh
export NNB_DATA="$HOME/dev/build247/data"
STOP=rotate bash tests/statestream/run.sh shutdown
ROTATE_EARLY=1 STOP=rotate bash tests/statestream/run.sh shutdown
STOP=kicks bash tests/statestream/run.sh duke shutdown
STOP=transfer bash tests/statestream/run.sh duke shutdown
for stop in lobby gather quit INT TERM lost; do
    STOP=$stop bash tests/statestream/run.sh shutdown || exit 1
done
```

Run `bash tests/statestream/run.sh burst` to bring in three more players
at once while the original player runs slowly. The first client must see
each new arrival exactly once. All four must continue taking states after
the last join. Zero reported differences alone can hide a client that
lost a player from its roster and rejected every subsequent state.

Run `bash tests/statestream/run.sh spectator` to attach a read-only viewer
to an empty room, fill its playable place and check the independent
spectator limit. Use `FULL_ROOM=1` to fill both limits with real clients,
including four players in shareware Shadow Warrior and sixteen in Redneck.
This can use up to 34 processes. For a smaller run, pass one game name
along with `spectator`.

For four simultaneous players use `OTHERS=3` with `clean`. The test adds
the dedicated server slot and keeps each background player connected
through the measured session. Shadow Warrior shareware allows four slots
including the host. Set `NNB_SW_FULL` to the registered game directory for
four or more clients.

The head of `run.sh` documents `SECS`, `HOSTOPT`, `PORT_BASE`, `OTHERS`,
`LINK` and `MINRATE`. With `NNB_STREAMLOG=1`, both ends report the number
of states, bytes, processing time, late states and jumps about once a
second. Slow frames can delay a report. The rate check sums the reported
milliseconds starting with the interval that includes the first state
the player applied.

To exercise Redneck's two reliable channels during a join, use
`LINK="35 0 0" UDP_RETURN_HOLD=5:190 tests/statestream/run.sh rr clean`.
The relay holds the fifth host datagram while subsequent datagrams continue.
The host can send the first input before the client receives the join offer.
Packet grouping depends on the map transfer and transport. Check `relay.txt`
and the number of queued ticks in the player's join log when reproducing
this case. Losing one tick shifts every later delta and the periodic timing
byte, so let the game run beyond the initial 256-tick checksum delay.

Run `tests/statestream/run.sh rr rejoin` to check two sessions against one
host. This optional mode stops the first client, gives the host 15 seconds
to release its slot, then starts another client with the same name and
connection settings. Each session lasts `SECS` seconds. Both must last to
the end, take states at the required rate and agree with the host. The
first session is in `first/out.txt`, the second in `player/out.txt`.
A missing key reply from the disconnected client is expected only in
the gap between processes. The unfiltered host log is in `host/out.txt`.

Use `REJOIN_WAIT=0` to restart the process before the host detects a timeout.
PowerSlave must retire the old player, send the new process its roster and
snapshot, and keep the player in the higher slot moving. The `queue` test
also checks that timing out the first player cannot drop the next one.

```sh
export NNB_DATA="$HOME/dev/build247/data"
REJOIN_WAIT=0 REUSE_SLOT=1 OTHERS=1 bash tests/statestream/run.sh exhumed rejoin
# One departure notice, no death voice or squish on the remaining client.
REUSE_SLOT=1 OTHERS=1 bash tests/statestream/run.sh duke rejoin
QUEUE_HOLD=32 bash tests/statestream/run.sh exhumed queue
REJOIN_WAIT=0 REUSE_SLOT=1 OTHERS=2 LINK="55 1 11" bash tests/statestream/run.sh blood rr rejoin
```

In the last test the Blood server is full. A reconnect must free the old
place without creating an extra player or dropping either of the two other
clients. Redneck Rampage can send a disconnected player to the title screen
and keep running, so the test also checks that a state arrived in the last
five seconds of each process. Both games bind a fixed client port in
`rejoin` mode even when the relay is disabled.

The loopback test below restarts a client on one UDP port until all four
ENet sessions are in use. Dropping the three old connections must leave
the newest one able to receive a reliable packet.

```sh
c++ -std=c++14 -O2 -Isource/build/include tests/statestream/reconnect.cpp -o /tmp/nnb-reconnect
/tmp/nnb-reconnect
NNB_ENET_IPV4ONLY=1 /tmp/nnb-reconnect
```

The following test checks unaligned integer fields in packets and archive
indexes, including adjacent fields like a ZIP entry's offset and size.
On 32-bit ARM a single misaligned doubleword load can stop a client before
it finishes joining.

```sh
c++ -std=c++14 -funsigned-char -O2 -Isource/build/include -fsanitize=alignment -fno-sanitize-recover=alignment \
    tests/statestream/bytefields.cpp -o /tmp/nnb-bytefields
/tmp/nnb-bytefields
```

A result line reads, for example:

```
PASS duke clean: 226 states taken in 23.000 s (0 let go by, 0 jumps, 15 with ticks run again, 10 keys); ticks that differed: host 0, player 0; told of it: 0 lines
```

"Let go by" are states a player did not take because taking one costs it more
than a twentieth of its time (Ion Fury, or a busy machine); "run again" are
states of a tick the player had passed already.

On a busy host a new difference at or beyond the last state sent can
bring one scheduled write forward. The stream still observes its configured
tick rate and charges the saved time to later deadlines. The presentation
test covers stale reports, repeated differences, the one-second limit on
the gap between writes and timer rollover. For a live check, run the
`once` and `every` cases with the same `--statekb` cap on each host.
Compare the number of differing ticks per injected change as well as the
number of states taken per second.

From the repository root, run these checks for local input accounting,
camera and projectile interpolation, spawn selection, custom window sizes,
failed video mode changes and download progress.
The presentation test covers delayed frames, the 250 ms suspension cutoff,
input clock wrap, held controls, one-shot actions and the separation between
the input sample and the time the renderer reads the camera. It replays
a Fury frame that crossed two input deadlines while preparing to draw and
a Blood frame where comparing whole ticks discarded a pending mouse turn.
It also checks that a held Blood turn sampled after 2.75 ticks and again
at 3 ticks advances each movement row equally while the live view retains
the entire turn. The Shadow Warrior case exercises this timing across
angle zero with absolute headings, including a key release and a mouse
delta between two input rows.

The Duke E1L1 replay puts the camera by the cinema's swinging door.
It checks the initial correction, a blocked path partway through it,
an eye inside the door and a diagonal wall in the lobby. The eye must
stay visible, converge on time and preserve every new turn. A shorter
case checks an interrupted correction within one predicted tick.
Run `node --test tests/webnet/pointer.mjs` to check locked mouse input
including a cursor jump, batched reports, fast sweeps and the first
movement after a pause.

The presentation test also replays 31 inputs recorded on IOD2. The host sees the
first 16, predicts the final 15, and accounts for the exact difference
when the real inputs arrive. Both turn directions are checked.
The Blood case replays a forward input of 2048 with ten outstanding
steps. It checks that neither a continued walk nor a release takes the
entire correction at once, and that both peers account for every step.
It also tests a change of player, a teleport and the shared edge between
Blood E1M1 sectors 61 and 39 during camera recovery. A hit on this edge
once dropped a 1,913-unit correction in a single frame.
The second E1M1 replay replaces nine ticks behind a player still moving
forward. It checks continued movement, stopping, reversing, recovery
and a wall blocking the next step. A diagonal move of 310 units with
both axes below 256 also has to blend. The PowerSlave replay checks
the return from a partial predicted stride to the same standing body
when the host catches up at tick 715. Two more PowerSlave cases cover
a three-tick advance with a 56 ms frame and a correction with one
remaining prediction. They check the diagonal step, unchanged aim,
convergence, and exceptions for a changed player, a teleport or
a real turn back. A separate replay checks four
consecutive pictures of a falling Blood gib on a playing host after a
65 ms frame. The following 5.56 ms frame used to move it 1,787 units.

The `T` record after a view trace frame supplies both the time the game
read the camera and the earlier clock sample used by its input loop.
`viewtrace.py --check-turn` still checks the displayed intervals and
also reports the rate measured on the input clock. Compare the two when
a slow frame and a very short frame occur together. The check needs at
least 20 measured ticks or frame intervals. It checks reversals across
both fast and slow frames, including intervals up to 150 ms.
The deterministic camera test models a base Fury correction with
about 8 ms between input samples and 80 ms between draws. It checks
that a delayed draw cannot consume the next sample's correction.
In a PowerSlave recording the host advanced the displayed tick from
671 to 672 without advancing the input deadline. The camera must
compare both pairs of positions at the current fraction in this case.
The control case advances both the tick and the input deadline.

The transfer test uses a temporary file in the working directory.
The projectile test (`trorpath.cpp`) checks that every positive zero ping
alias enables all three fields, that the host sends both shared bits, and
that players can still turn prediction off. It also runs the shared prediction loop
with a simulated clock. It interrupts an attack once with an 86 ms delay
and once by replacing the game state between frames. Each case must keep
the remaining launch attempt and replay the player's input exactly once.
It also replays the timing of a Duke RPG shot during a 346 ms frame.
The client has sampled ten more inputs since deferring the comparison,
but the match has yet to reach the launch tick. The next frame must
complete the comparison before a new server packet can interrupt it.
Another test loads a state containing a rocket between two draws. It
checks that the real rocket takes over the preview exactly once, that
the same sprite number with a different owner or tile stays visible,
and that reaching the extrapolation limit adds no jump to the next frame.
It also simulates a missile that starts and moves between draws. Its
first frame must show the correct directional tile at the muzzle.

The delayed-volley check replays the sequence seen in Blood when the
host assigned a trigger to a later tick. The predicted launch moved
from tick 337 to 338, disappeared for a replay and returned at 343.
Three projectiles share this schedule. Each one keeps its own launch
clock. Another volley on tick 344 starts at the muzzle. Other checks
carry the visible pose across two YAX planes and a translated Blood
link before a sample from the next room exists. A wall in that room
must stop the projection.

Shadow Warrior can change the wait for a missile's first movement when
the host moves its trigger by a tick. The test replays the same throw
at all 16 combinations of waits from one through four ticks, repeats a
replay and returns to the original wait. The distance traveled must
match the elapsed time. It also checks a nearby wall before any
movement samples are available, an interpolation clock that falls
behind, and the first sample after a stall.

The trail test exercises both sprite lists. It checks an unconfirmed
missile sharing a slot with an unrelated actor, a confirmation that
uses a different slot, and a snapshot containing a puff already in the
preview. Smoke behind the rocket and effects from other sources stay
visible.

To exercise the same timing in a live Duke match, run the launcher test
with a slow display and a single long frame. Set `NNB_BIN` to the built
executable and `NNB_GRP` to a full Duke game archive.

```sh
PR_HOSTOPT=--zeroping=all PR_SCRIPT=launch PR_FRAME_MS=86 PR_HITCH_MS=346 PR_DELAYS="55 110 130" \
    PR_SECONDS=33 PR_JITTER=12 PR_LOSS=1 PR_VOICES=1 PR_CHECK_LATE=1 \
    bash tests/sw/prediction.sh duke
```

The default test requires every launch to be predicted. The forced-stall
test reports how many first appeared at confirmation and checks the same
position, trajectory, sound count and sprite orientation in both cases.

Build and run the deterministic checks from the repository root.

```sh
c++ -std=c++14 -Isource/glue tests/statestream/presentation.cpp -o /tmp/nnb-presentation
/tmp/nnb-presentation
c++ -std=c++14 -Isource/glue tests/statestream/video.cpp -o /tmp/nnb-video
/tmp/nnb-video
c++ -std=c++14 -funsigned-char -Isource/glue -Isource/build/include tests/statestream/transfer.cpp source/build/src/crc32.cpp -o /tmp/nnb-transfer
/tmp/nnb-transfer
c++ -std=c++14 -funsigned-char -DRENDERTYPESDL=1 $(sdl2-config --cflags) -Isource/glue -Isource/build/include -Isource/glad/include tests/statestream/trorpath.cpp -o /tmp/nnb-trorpath
/tmp/nnb-trorpath
```

For a live match, `LINK="60 1 20" UDP_RETURN_STALL=13500:1600` adds a
1.6-second hold on packets coming back from the host every 13.5 seconds,
on top of the delay, loss and jitter. Input packets continue to travel to the
host during the hold.

To measure the local camera during those holds, run the movement harness in
one game at a time. For example, from the repository root:

```sh
NNB_FURY="/path/to/Ion Fury Aftershock" PR_MAP=/path/to/iod2.map \
PR_SCRIPT=recovery PR_SECONDS=38 PR_DELAYS=60 PR_LOSS=1 PR_JITTER=20 \
PR_BUSY=1 PR_HOSTOPT=--zeroping=all UDP_RETURN_STALL=13500:1600 \
tests/sw/prediction.sh ionfury
```

Set `NNB_FURY` to the base game's directory to check it separately. The same
harness accepts `duke`, `sw`, `rr`, `blood` and `exhumed`. The top of the
script lists their data paths. Use `PR_SCRIPT=keys` or `roam` and omit
`PR_SECONDS` for the full walking, firing or roaming measurements.

For sustained turning, use `PR_SCRIPT=turn PR_SECONDS=48 UDP_STALL=5500:230`.
This holds inputs going to the host for 230 ms every 5.5 seconds while the
player turns, releases the key, turns the other way and uses the mouse.
On a stationary spawn, this check fails if a short frame turns more than
2.5 degrees against the held key, or if a rendered tick exceeds 3.5 times
the median turn speed. It also fails on a mid-test disconnect or more
than one degree of camera movement from 250 to 1900 ms after a release.
The test checks both key releases and the end of the mouse turn.

Use `PR_SCRIPT=circle PR_FPS=120 PR_DELAYS=45 PR_JITTER=5` with
`tests/sw/prediction.sh duke` to hold W+D while aiming left, then W+A
while aiming right. Each sweep uses a 250 Hz mouse in a large empty
room. The test checks the actual distance travelled, camera position and
angle between successive frames, and the final heading after both turns.
Set `PR_MOUSE_RATE=113` to test slow motion with gaps between reports.
The same test accepts the other games. For Shadow Warrior use the full
game's `SW.GRP` for the custom room.

For a faster turn with fewer mouse reports than pictures, run

```sh
PR_SCRIPT=circle PR_FPS=144 PR_MOUSE_HZ=125 PR_MOUSE_RATE=1350 PR_DELAYS=45 \
  tests/sw/prediction.sh duke
```

`PR_MOUSE_HZ` controls the report frequency independently of the counts
per second and the frame cap. Try `PR_FPS=60` to check the change of
direction between ticks, or `PR_MOUSE_HZ=1000 PR_MOUSE_SMOOTH=1` to
exercise the previous poll's contribution to the preview. Use
`PR_MOUSE_HZ=60 PR_MOUSE_SMOOTH=1` at 120 and 240 FPS to catch repeated
large reports that the camera might mistake for flicks.

Use `PR_SCRIPT=strafe PR_FPS=144 PR_DELAYS=45 PR_JITTER=5` with
`tests/sw/prediction.sh duke` to hold D and aim slowly left, then hold
A and aim slowly right. No forward key is pressed. The default 28 counts
per second leave several frames between reports. The test checks the
direction and rate of the displayed turn on each regular frame, since
measuring the final angle alone can miss long pauses between counts.
Set `PR_MOUSE_RATE=10` to send just one count per 100 ms. Use
`PR_FPS=165 PR_MOUSE_HZ=60 PR_MOUSE_RATE=57` to exercise a steady
turn where some device reports contain no whole counts.
The deterministic `presentation.cpp` checks also vary the speed throughout
a turn. They cover report rates from 60 to 1000 Hz and frame caps from
60 to 240 FPS, vertical aim, pitch limits and turns near sector boundaries.

Use `PR_SCRIPT=arc PR_SECONDS=47 PR_FRAME_MS=75` for two six-second turns
while walking forward, first in one direction and then the other. The
SDL test shim adds 75 ms after each picture on the measured side, so
several movement ticks fall due together even on fast machines. The
ordinary frame cap has a minimum of 30 FPS. The
`V` records in the view trace give the clock, input tick, and world X and
Y movement for each tick. For Blood, which sends local axes, these are
the directions used in prediction. Only the first prediction of each tick
counts. For a flat Blood test without stairs or stacked sectors, create
a room with `python3 tests/lagcomp/blood_room.py /tmp/walk.map` and set
`PR_MAP=/tmp/walk.map` for the run. The same room is installed on both
peers. The check needs sustained turning in both directions. It fails
if more than 5% of successive heading changes reverse direction, fall
below a fifth of the median step (including no change), or exceed twice
the median during either turn. Duke, Fury and Redneck use a fixed turn per local
tick. In those games the test also rejects deviations above half a degree
from the median step. This catches a camera that turns smoothly while the
player follows a path made of straight segments. Use `PR_ARC_WAIT=10`
and `PR_SECONDS=72` to repeat the run after the join clock settles.

For the Blood contact check, a playing host and a client run toward
each other, retreat and run forward again in a generated room.

```sh
NNB_DATA=/path/to/build247/data PR_SCRIPT=contact PR_FPS=120 \
  PR_DELAYS=60 PR_JITTER=20 PR_LOSS=1 PR_HOSTOPT=--zeroping=all \
  bash tests/sw/prediction.sh blood
```

Both peers must report matching states. The client must log at least
30 forward-moving or pushing pictures within 512 units of its opponent.
The opponent must travel at least 1,024 units. The test pairs the local
camera and visible opponent per picture and uses Build's square collision
bounds. At contact their centers normally sit 385 units apart on the
separating axis. The client predicts its own movement ahead of the world,
so the distance can vary. A camera inside the other player's 192-unit
radius fails the check. The deterministic test also checks the exact
385-unit boundary for the projected collider. Two recorded camera
positions cover a straight push and a diagonal one where drawing the
opponent at an earlier fraction left just 172 and 128 units of clearance.
Another case starts the eye 385 units away and applies a correction
that would leave 104 units of clearance. The adjusted view keeps 240.
The test also covers two nearby players in both iteration orders,
blocked sight lines and sector height limits.
The live check rejects a jump of more than 128 units at over 16 units
per millisecond near the other player. It also checks whether a step
longer than a diameter crossed the opponent within 32 ms. Use the
input clock for these intervals when available. The deterministic
replay follows both players for seven pictures after a recorded
561-unit jump in 10.73 ms. The camera should follow the collision
boundary and return to the intended position.

The presentation test also replays a crossing on IOD2 in Ion Fury.
The opponent moved into the previous camera position and the eye jumped
187 units in 4.165 ms. The test checks the next eight frames for both
speed and clearance. It also checks a head-on charge at 180 ms RTT, a
disconnect during a correction, and movement away from a deep overlap.

The contact script creates a room with the two players facing one
another in each game. The client presses
forward while the host approaches. The test pairs the camera with the
displayed opponent on every frame. At 240 FPS on IOD2 the camera
previously jumped by a full tick when a correction ended against the
opponent's latest simulation position. The test rejects visible tick
rewinds and steps over 64 units at more than 12 units per millisecond
near the other player.
Shadow Warrior and PowerSlave also have to download the map from a
long host path, open the correct file on the first frame and stay in
sync. Shadow Warrior needs the full game for custom maps. Set
`PR_SW_RULES=2,3,0,1,0,0,0,0,0,1` to test the fallback for a missing
second cooperative start. With the default deathmatch rules, set
`NNB_HOST_BIN` to a 1.0.73 executable to check recovery of the full
map name from an older host's file transfer.

```sh
export PR_SCRIPT=contact PR_FPS=240 PR_DELAYS="60 100" PR_JITTER=20 PR_LOSS=1
NNB_FURY="/path/to/Ion Fury Aftershock" bash tests/sw/prediction.sh ionfury
NNB_GRP=/path/to/DUKE3D.GRP bash tests/sw/prediction.sh duke
NNB_DATA=/path/to/build247/data bash tests/sw/prediction.sh rr
NNB_DATA=/path/to/build247/data bash tests/sw/prediction.sh exhumed
NNB_DATA=/path/to/build247/data bash tests/sw/prediction.sh blood
NNB_SW_DATA=/path/to/shadow-warrior bash tests/sw/prediction.sh sw
NNB_NAM=/path/to/nam bash tests/sw/prediction.sh nam
NNB_WW2GI=/path/to/ww2gi bash tests/sw/prediction.sh ww2gi
```

Start a PowerSlave server on a loose map, remove two players during the
switch to level 2, admit a new player, then return to level 1.

```sh
NNB_DATA=/path/to/build247/data STOP=rotate ROTATE_USERMAP=1 ROTATE_EARLY=2 \
  bash tests/statestream/run.sh exhumed shutdown
```

A hard landing on Redneck's first level temporarily locks movement and
turning. For a test with no drops, use the retail game with a flat room.

```sh
python3 tests/lagcomp/room.py /tmp/rr-turn.map --rr
NNB_RR_DATA=/path/to/redneck PR_MAP=/tmp/rr-turn.map PR_SCRIPT=arc \
  PR_SECONDS=48 PR_ARC_WAIT=7 PR_HITCH_MS=520 UDP_KEY_STALL=2420:1120 \
  PR_FPS=120 PR_DELAYS=60 PR_JITTER=20 PR_LOSS=1 PR_HOSTOPT=--zeroping=all \
  bash tests/sw/prediction.sh rr
```

Set `PR_HITCH_MS=520` to hold one picture for an extra 520 ms, 2.7 seconds
after the first control event. This reproduces a client that stops for
longer than its input history while the host keeps playing. The trace
checks the movement after the client resumes. The injected delay itself
will still be visible in frame time measurements.

Add `UDP_KEY_STALL=3200:700` to hold outgoing packets for 700 ms in the
middle of the first curve. This exercises the host's missing inputs and
the client's subsequent camera corrections. Check `relay.txt` for the
hold and compare the camera positions in `trace.txt` across the gap.

Use `PR_LOAD_MS=75` to delay software presentation during loading instead
of delaying gameplay. A progress picture now costs more than the 50 ms
texture progress interval in Duke and Fury. A successful join must still
reach the match. The transfer test also simulates clock wrap during that
picture and checks that progress can advance directly from 0 to 75 percent.

Use `PR_SCRIPT=mouse PR_SECONDS=47 UDP_RETURN_STALL=3800:350` to hold
host updates while the player moves the mouse at a steady 1500 counts per
second. The script starts after the view opens and sweeps in both directions
for four seconds each. It schedules counts by the monotonic clock, even
when the test process runs late. The check fails if either sweep is missing
or a single frame steps backward by more than 2.5 degrees. It includes the
first frame after a stall. After each sweep, the view must settle within
250 ms and drift by at most one degree. Both sweeps together must return
to the initial heading within one degree, counting complete rotations.
Repeat with `PR_FRAME_MS=75` to exercise several game ticks in one rendered frame.
Use `UDP_RETURN_STALL=4100:980` to hit the input lead limit.

Use `PR_SCRIPT=turn PR_VISITOR=1 PR_SECONDS=58 PR_DELAYS=84 PR_JITTER=8`
with `tests/sw/prediction.sh` to connect another player while the first
client turns. This checks that the new player joins before the key comes
up and that the first camera never reverses or drifts during the join.

The mouse script logs each relative delta as a `D` record in `keys.txt`.
The reported age of unshown input estimates how long the oldest motion
missing from each rendered frame has been waiting. The calculation uses
the actual event timestamps and the measured sensitivity of each sweep.
Compare this with frame times. A large turn can correspond to a burst of
events after a scheduling delay. A long wait across several rendered
frames instead points to a delay in applying the input.

To reproduce a link outage through the first key release, replace
`UDP_STALL` with `UDP_KEY_STALL=13500:800`. The relay times this one
outage from the first SDL key press. It holds the last 500 ms of the
14-second turn and the first 300 ms of idle input together. A run that
never holds a packet fails.

Use `PR_SCRIPT=menu PR_DELAYS=60 PR_JITTER=20 PR_HOSTOPT=--zeroping=all`
with the same harness to test multiplayer Pause and Escape. The player
waits for the first picture, presses Pause, turns left, opens the menu for six seconds, closes it and
turns right. With no keys held at spawn the scripted view may turn toward
center, but reversing by over three degrees in the first 450 ms fails the
test. The test checks the live state stream and measures both later turns
from the SDL key event to the first change in the rendered view. It fails
on a missing turn, a delay over 250 ms, or a gap over three seconds in the
one-second state reports. The checks use the recorded time of the Pause
key so a slow map transfer cannot consume the test window. Leave the
client running for the default 50 seconds.

To put a whole Escape press and release between two frames, stall the
client for 640 ms. Use 5640 ms to interrupt opening the menu and 11900 ms
to interrupt closing it. These offsets start at the Pause input. The first
turn confirms that input worked before the menu opened. The second turn
requires the game to be back in play. A missed Escape leaves the menu open
even though the client still receives states.

```sh
for offset in 5640 11900; do
  NNB_FURY="/path/to/Ion Fury" PR_SCRIPT=menu PR_FPS=120 \
    PR_DELAYS=60 PR_JITTER=20 PR_LOSS=1 PR_HOSTOPT=--zeroping=all \
    PR_HITCH_MS=640 PR_HITCH_AT_MS=$offset PR_WORK="/tmp/fury-menu-$offset" \
    bash tests/sw/prediction.sh ionfury || exit 1
done
```

The same test works with the other games. PowerSlave reads menu input
after presenting the picture. Check both timings there as well.

The trace summary includes repeated positions over the full walking
gesture. It counts a stationary frame only if the frames on both sides
show movement in the same direction and fast enough to rule out rounding.
On an open route use `python3 tests/sw/viewtrace.py trace.txt --check-walk`
to fail on any repeated position or missing movement. This complements
the jitter measurement, which stops at the first apparent wall.

## Dedicated console

Run `python3 tests/statestream/launch-help.py ./nnbuild` without any game
files to compare the launch guide's terminal fallback with the command
reference and check that every entry has a description and an example.
On Linux, append `--window` to search for each option and alias, open
the first result with Enter, and compare its copied example with the
terminal guide. This runs on a private display and needs Xvfb, xauth,
xdotool and Python's Tk bindings.
To check the window on a desktop, open `./nnbuild -h`, search for `-dd`,
open the result and copy the first example. It should copy
`nnbuild --dedicated`. Use Escape to return and **Documentation** to
open the launch reference in the default browser.

Run the console check with the same game folders and `NNB_BIN` as above.

```sh
python3 tests/statestream/server-console.py duke sw blood rr exhumed
python3 tests/statestream/server-console.py --startup wait duke sw blood rr exhumed
python3 tests/statestream/server-console.py --startup default duke sw blood rr exhumed
python3 tests/statestream/server-console.py --startup bare duke atomic sw blood rr exhumed
python3 tests/statestream/server-console.py --startup play duke atomic sw blood rr exhumed
```

Each match runs without scripts. The test reads stdout separately from
stderr, sends CRLF commands before and after a client joins, and checks
that broadcasts and private messages reach the intended slot exactly once.
The guest occupies slot 2. A message to slot 1, the host, a partial name
or a nonexistent player must never appear on that guest's screen.

The other startup variants use a single guest in slot 1. `wait` fills the
lobby with that guest and checks that commands become available in the
match. `default` launches a fresh profile with `--dedicated` and no network
parameters. `bare` runs only `nnbuild --dedicated`, selects a level through
stdin and checks that the first player joins that level. The Linux `play`
variant starts a private Xvfb display and uses the dedicated console to
open a real player window. It verifies the level and a private message,
closes the window and checks the host still accepts commands. It needs
Xvfb and python-xlib. Keep UDP ports 23513 and 23514 free for `default`
and `bare`, and 23513 and 23530 for `play`.

## Built-in player skins

With `NNB_DATA` set, check the installed edition and the actual tiles
drawn by the viewer and a late joiner. Use a comma-separated list to
switch the wearer between several characters during the match.

```sh
SKIN_ENEMY="Babe,Ninja,Wash Babe" SKIN_ABSENT="Girl Ninja,Car Babe" SKIN_DISABLED=1 tests/statestream/run.sh sw skins
NNB_SW_FULL=/games/sw SKIN_ENEMY="Girl Ninja,Babe,Mechanic" tests/statestream/run.sh sw skins
SKIN_ENEMY="Pig Cop,Octabrain" SKIN_ABSENT="Alien Beast" tests/statestream/run.sh duke skins
SKIN_ENEMY="Billy Ray,Coot" SKIN_ABSENT="Biker,Vixen" tests/statestream/run.sh rr skins
SKIN_ENEMY="Axe Zombie,Cultist" tests/statestream/run.sh blood skins
SKIN_ENEMY="Anubis,Mummy" SKIN_ABSENT="Wasp,Roach" tests/statestream/run.sh exhumed skins
```

Set `SKIN_SECOND` to a different character to check that two players
see each other wearing distinct skins while the first changes outfits.
For example, try `SKIN_ENEMY="Babe,Ninja" SKIN_SECOND="Wash Babe"`.

Use `SKIN_MISSING_TILE` to remove a required frame on the late joiner.
The player should keep the selected character on the original viewer.
The late joiner should exclude just that character and show the next
skin correctly after the switch. Try removing a corpse or attack frame.

```sh
NNB_SW_FULL=/games/sw SKIN_MISSING_TILE=1512 SKIN_ENEMY="Guardian,Babe" tests/statestream/run.sh sw skins
SKIN_MISSING_TILE=2060 SKIN_ENEMY="Pig Cop,Octabrain" tests/statestream/run.sh duke skins
```

Use `NNB_DUKE_FULL`, `NNB_RR_DATA`, `NNB_BLOOD_DATA` or `NNB_PS_DATA`
to substitute another edition. For manual checks, `NNB_SKINLOG=frames`
logs pose changes, selected tiles, repeats, world Z and the foot position.

On Linux with SDL2 development headers, use one name and `SKIN_POSES=1`
to drive the actual movement and fire controls in a flat arena. The second
client checks the drawn idle, crouch, attack, jump, run and death frames,
then checks that the final body stays at floor height. The Shadow Warrior
combat room needs the full edition for user maps.

```sh
SKIN_POSES=1 NNB_SW_FULL=/games/sw SKIN_ENEMY=Babe tests/statestream/run.sh sw skins
SKIN_POSES=1 NNB_SW_FULL=/games/sw SKIN_ENEMY="Girl Ninja" tests/statestream/run.sh sw skins
SKIN_POSES=1 SKIN_ENEMY="Pig Cop" tests/statestream/run.sh duke skins
SKIN_POSES=1 SKIN_ENEMY=Anubis tests/statestream/run.sh exhumed skins
SKIN_POSES=1 NNB_BLOOD_DATA=/games/plasma SKIN_ENEMY="Beast" tests/statestream/run.sh blood skins
```

With a local web build and the browser prerequisites in
[webnet](../webnet/README.md), use a real browser wearer and a native
observer. This exercises the standalone launcher, WebTransport, joining
late, edition-specific artwork and the sprite drawn by another client.
For the original Ion Fury set `WEB_GAME=ionfury-base`.

```sh
SKIN_WEB=1 SKIN_DISABLED=1 SKIN_ENEMY=Babe tests/statestream/run.sh sw skins
SKIN_WEB=1 SKIN_ENEMY="Billy Ray" tests/statestream/run.sh rr skins
NNB_NAM=/games/nam SKIN_WEB=1 SKIN_ENEMY=Rifleman tests/statestream/run.sh nam skins
NNB_WW2GI=/games/ww2gi SKIN_WEB=1 SKIN_ENEMY="SS Officer" tests/statestream/run.sh ww2gi skins
```

## Custom skins

```sh
NNB_DATA=/folder/with/the/games tests/statestream/run.sh duke skins
```

The test generates original player ART in a ZIP. It also checks that empty
frames, missing pixels and corrupt ZIP lengths stay out of the menu. A
dedicated server without skins hosts a wearer and a viewer, toggles the
live policy, then accepts a third client without a copy of the pack.
All clients must agree on the simulation.

For Duke, set `SKIN_VOICE=on` or `SKIN_VOICE=off` to run a small CON
module that makes only the wearer speak and take an audible hit. The
wearer uses a compressed ZIP and the viewer installs the same files in
a folder. Check the viewer's selected recordings and actual sound starts,
including during policy changes. Both settings must retain pain sounds.
Use `SKIN_VOICE=toggle` for a dedicated server and just one client.
It mutes and restores quips during play, then switches to the game's
own voice while muted. The test checks which samples actually start.
For example, with `NNB_DATA` and `NNB_DUKE_FULL` set, run

```sh
SKIN_VOICE=on tests/statestream/run.sh duke skins
SKIN_VOICE=off SKIN_DISABLED=1 tests/statestream/run.sh duke skins
SKIN_VOICE=toggle tests/statestream/run.sh duke skins
```

Set `SKIN_DISABLED=1` to start with skins off. To test a local player
pack, set `NNB_TEST_SKIN` to its absolute ZIP path. With `SKIN_LOOSE=1`
the test installs the ZIP's single matching ART file directly under
`skins` and in a subfolder on the viewer. The ART and ZIP names must
then have the same stem.

## Deathmatch equipment

Use a private host and two players. Check a fresh join, a death followed by
respawn and a level change while alive. In each case compare the starting
equipment before the first pickup with the fresh join. Move the test away
from any spawn pickup or check the spawn log. The other player must keep
their own equipment when the first one dies.

- For PowerSlave, run `python3 tests/exhumed/loadout.py` with
  `NNB_EX_DATA` set to the folder containing STUFF.DAT. Also run
  `WEAPON=4 tests/lagcomp/exhumed.sh` with `NNB_DATA` pointing to the
  parent of `exhumed-demo` for two kills with real pickups.
- In Blood, try both `-mp_mode 1` and `-mp_mode 2`. Set
  `BLOOD_ENDLEVEL_AT=900` on all peers and advance through the results
  screen. A server `changelevel` command skips this continuation path.
  Check the pack, armor and ammo. With `-mp_spawnweap 3` the starting
  Tommy gun should come back with 50 rounds. As a control, a surviving
  player in co-op should still keep their equipment on a normal exit.
- In Shadow Warrior, die while browsing the inventory. Check the selection
  frame disappears with the icons, then check the next life starts with
  the sword, fists, 30 stars and an empty inventory.
- In Duke and Redneck, check a weapon, spare ammo and a usable item.
  In both Ion Fury campaigns also check pocket items and active powerups.
  In Aftershock pick up both shell types, die, then pick up the Disperser
  again. Ensure switching ammo types cannot recover the old supplies.
- Repeat in team deathmatch where supported.

## Moving platforms

The WWII GI test checks the landing craft in the first level. The relay
delays a baseline packet by half a second so it can also check whether
tick traffic continues during a retransmission. The Duke and Redneck tests
generate a small subway track with four turns. They compare the stationary
rider's position and heading to a wall of the car on every rendered frame.

```sh
NNB_WW2GI=/path/to/ww2gi PR_SCRIPT=ride PR_DELAYS=80 PR_JITTER=3 \
  UDP_BASELINE_HOLD=500 bash tests/sw/prediction.sh ww2gi
NNB_GRP=/path/to/DUKE3D.GRP PR_SCRIPT=subway PR_DELAYS=60 PR_JITTER=12 \
  PR_LOSS=1 UDP_BASELINE_HOLD=500 bash tests/sw/prediction.sh duke
NNB_DATA=/folder/with/the/games PR_SCRIPT=subway PR_DELAYS=60 PR_JITTER=12 \
  PR_LOSS=1 UDP_BASELINE_HOLD=500 bash tests/sw/prediction.sh rr
NNB_GRP=/path/to/DUKE3D.GRP PR_SCRIPT=marker PR_DELAYS=55 PR_JITTER=6 \
  PR_FPS=120 bash tests/sw/prediction.sh duke
```

The marker test collects an item in the car, then checks the position of
its respawn marker relative to the moving wall. It requires samples during
the handover from predicted to confirmed motion. The `trorpath.cpp` fixture
also checks that an object moving independently inside the car keeps its
own correction as the train turns.

Repeat the subway tests with `PR_ROLE=host` to watch another player join
the moving car. This checks both riders during the file transfer and verifies
that a previously unused spawn point moved with the car. Repeat with
`UDP_RETURN_STALL=4600:300` on a client to check that catching up after
a burst of delayed packets keeps the camera in the train. Both the largest
step and the cumulative drift relative to the walls are checked. The
`trorpath.cpp` fixture also fires a missile in a turning train and checks the
muzzle, interpolated flight and confirmation in the car's visible frame.
It checks that rising hitscan smoke stays attached to a turning car while
smoke from a shot through its window stays attached to the tunnel wall.

`PR_SCRIPT=lift` generates a working elevator for each game and checks
eye height relative to the drawn floor on both ascent and descent. The
test reports the distance travelled in each direction and the 95th
percentile and peak drift in standing height. Set the normal data paths
for the game being tested. Shadow Warrior needs the retail game for this
fixture.

```sh
for game in duke ionfury rr sw blood exhumed; do
  PR_SCRIPT=lift PR_DELAYS="0 60" PR_JITTER=8 bash tests/sw/prediction.sh "$game"
done
```

## Changing snapshot keys

This checks queued and in-flight snapshots across a key change, alternating
between the old and new keys while bodies grow and shrink. It also covers
wrapped key IDs, a level change and the lag compensation history used
after a jump. The history test includes teleports, deaths, extreme
coordinates, old hosts, truncated sections and invalid sectors.
The client also receives a late state between simulation ticks. The test
checks that repeated polls keep the current picture, that the next tick
starts the replay, and that a current state can supersede a queued one.
The host test sends a slow client through two key changes, checks the
byte window on legacy and separate channels, and forces a snapshot larger
than 48 datagrams while the second player joins. It checks that existing
players keep receiving updates.
Run from the repository root.

```sh
for lib in lz4 miniz miniz_tdef miniz_tinfl; do
    cc -O2 -Isource/build/include -c "source/build/src/$lib.c" -o "/tmp/nnb-$lib.o"
done
c++ -std=c++14 -O2 -funsigned-char -DRENDERTYPESDL $(sdl2-config --cflags) \
    -Isource/glue -Isource/glad/include -Isource/build/include \
    tests/statestream/baselines.cpp /tmp/nnb-lz4.o /tmp/nnb-miniz.o \
    /tmp/nnb-miniz_tdef.o /tmp/nnb-miniz_tinfl.o -o /tmp/nnb-baselines
/tmp/nnb-baselines
```

## Renderer changes while connected

The following headless test exercises multi-argument video bindings and the
texture packer used on the first change from Software to GPU. It checks
texture units, vertex and index buffer changes, and reuse of deleted GL
names. It also compares the shared wall ordering with the original second
pass and checks classic sprite clipping against a full reverse scan at
different depths and screen positions. It needs the SDL2 development
headers but does not open a window.

```sh
c++ -std=c++14 -O2 -funsigned-char -DRENDERTYPESDL $(sdl2-config --cflags) \
    -Isource/glad/include -Isource/build/include tests/statestream/render.cpp \
    source/build/src/tilepacker.cpp -o /tmp/nnb-render
/tmp/nnb-render
```
