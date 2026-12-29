# Bot match checks

`run.py` starts the game in temporary folders with dummy SDL drivers. Each host
uses a local master address. Only `--join` opens a game server, on the selected
UDP port. The client connects over loopback. Run on a machine where the game
port is private. Use separate ports if running tests in parallel.

## Argument checks

Check the count, legacy shortcuts, mode and slot handling without any game
data. Invalid options in the last few cases should print an error.

```sh
c++ -std=c++14 -Wno-narrowing -Isource/build/include -Isource/glue \
    tests/bots/args.cpp source/build/src/nnbbots.cpp source/build/src/nnbround.cpp -o /tmp/nnb-bot-args
/tmp/nnb-bot-args
```

Check the scoreboard probe in all three cases. A bot, a human with a
zero millisecond round trip and a slot with an unknown ping have different
labels. This check also covers the older host flags and a 16-bot server.

```sh
c++ -std=c++14 -funsigned-char -DRENDERTYPESDL=1 -DSDL_TARGET=2 $(sdl2-config --cflags) \
    -Wno-attributes -Wno-narrowing -Isource/build/include -Isource/glue -Isource/glad/include \
    tests/bots/score.cpp source/build/src/nnbbots.cpp source/build/src/nnbround.cpp -o /tmp/nnb-bot-score
/tmp/nnb-bot-score
```

## Game files

Set `NNB_BIN` to a built NNBuild executable. It defaults to `nnbuild` at the
repository root. Each data variable points to a directory containing a local
installation, including its matching scripts and data files. For the first
five entries, setting `NNB_DATA` to the parent of the listed subdirectories
also works. Game data and recordings are not part of this test.

| Argument | Directory variable | Main archive | Subdirectory of NNB_DATA |
| --- | --- | --- | --- |
| duke | NNB_DUKE | DUKE3D.GRP | duke3d-shareware |
| sw | NNB_SW | SW.GRP | sw-shareware |
| blood | NNB_BLOOD | BLOOD.RFF | blood-shareware |
| rr | NNB_RR | REDNECK.GRP | rr-demo |
| exhumed | NNB_EXHUMED | STUFF.DAT | exhumed-demo |
| atomic | NNB_DUKE_FULL | DUKE3D.GRP | |
| nam | NNB_NAM | NAM.GRP | |
| ww2gi | NNB_WW2GI | WW2GI.GRP | |
| ionfury | NNB_FURY | fury.grp | |
| aftershock | NNB_AFTERSHOCK | fury.grp | |

## Run matches

From the repository root, try a single local game, then the main suite.

```sh
python3 tests/bots/run.py duke --local --bots 1 --campaign --mode dm --smoke --seconds 15
python3 tests/bots/run.py
python3 tests/bots/run.py atomic ionfury aftershock nam ww2gi
```

With no game arguments the test runs the first five games in all three modes.
Each run prints the directory containing the commands and logs. Set `WORK`
to an existing directory to keep the results there. The default competitive
test uses the small generated arena from `tests/lagcomp/room.py` for Duke,
Ion Fury and Redneck Rampage. Other matches use the first built-in level.
`--campaign` always uses built-in levels. Allow more time for large maps.

Also check one-on-one play. A crowded arena can hide problems finding an
opponent. Of 100 distinct demo links in the [Duke3D Online archive](https://duke3donline.com/Demos/)
sample, 92 filenames listed two player scores.

```sh
python3 tests/bots/run.py --campaign --mode dm --bots 2 --seconds 100
python3 tests/bots/run.py nam ww2gi --campaign --mode dm --bots 2 --seconds 145 --min-sectors 15 --max-stall 20
```

Check that the bots switch to a useful weapon when starting a duel with
the wrong one. Give them rocket launchers at close range and shotguns at
long range. Check both the selection input and the resulting weapon in
the first second. At close range neither bot should fire a rocket.
The supply check starts them with pistols. Each should pick up and equip
a nearby shotgun across several floor seams while under fire.
The team check starts the player next to an enemy in a narrow hallway.
A teammate given a rocket launcher must take a pistol shot and avoid
choosing or firing the launcher for the opening three seconds.

```sh
python3 tests/bots/run.py duke atomic --arsenal close --seconds 9
python3 tests/bots/run.py duke atomic --arsenal far --seconds 9
python3 tests/bots/run.py duke atomic --arsenal supply --seconds 6
python3 tests/bots/run.py duke atomic --arsenal ally --seconds 7
```

The boost and hologram checks give each player an inventory pickup at spawn.
In the first second, each should press its shortcut once after seeing the
opponent, on a separate tick from a weapon selection.

```sh
python3 tests/bots/run.py duke atomic rr --arsenal boost --seconds 7
python3 tests/bots/run.py duke atomic --arsenal holo --seconds 7
```

Compare the same opening with Blood's napalm launcher. With the default
bot seed, the first shot should come in the opening half second in a
clear lane. With TNT barrels flanking the lane, the bots should wait for
clearance before firing, then still fire within the first second.
When both players collect Shadow Cloaks they should lose sight of one
another across the room. They can still hear each other and get close.

```sh
python3 tests/bots/run.py blood --arsenal clear --seconds 6
python3 tests/bots/run.py blood --arsenal barrels --seconds 6
python3 tests/bots/run.py blood --arsenal cloak --seconds 7
```

In PowerSlave, give just one player the Unseen Eye and 300 magic. The
bot has to turn aside to pick up another 100, spend it and disappear.
Check that the other player loses the target as soon as the sprite
becomes invisible.

```sh
python3 tests/bots/run.py exhumed --arsenal eye --seconds 7
```

In NAM and WWII GI, drop a bomb 2,000 units in front of one bot. Check
that it backs up in the first second and avoids taking damage. Both games
use the same tile that gives Duke a health pickup. In the WWII GI
duels, the bots should put the Rocket Garand away at point-blank range
but keep using the twin Colts at the same distance.

```sh
python3 tests/bots/run.py nam ww2gi --arsenal airstrike --seconds 6
python3 tests/bots/run.py ww2gi --arsenal garand --seconds 6
python3 tests/bots/run.py ww2gi --arsenal colts --seconds 6
```

Check that a lone co-op bot can find a player waiting beyond a blind
corner and settle near them. The corridor is empty, so the bot should
never acquire a target or fire. The test checks the final three positions
to distinguish waiting beside the player from just passing by. Shadow
Warrior shareware only loads its built-in levels and is excluded here.
Add `--obstacles` to put two alternating barriers in the last room. Bots
must steer around both even though the next sector never changes.
With `--lift`, the bot starts downstairs and the test checks its actual
ascent in the cab. The lift must be called and operated in the Duke
family, Redneck Rampage and Blood. PowerSlave's platform cycles by itself.
With `--locked`, the bot has to leave the direct route, pick up a key and
get through the locked door to join the player.

```sh
python3 tests/bots/run.py duke rr blood exhumed --escort --seconds 14
python3 tests/bots/run.py atomic ionfury aftershock nam ww2gi --escort --seconds 14
python3 tests/bots/run.py duke atomic blood rr exhumed --escort --obstacles --seconds 19
python3 tests/bots/run.py duke atomic nam ww2gi ionfury aftershock rr blood exhumed --escort --lift --seconds 18
python3 tests/bots/run.py blood exhumed --escort --locked --seconds 19
```

A long detour can hide a bot circling one corner. `--max-stall` checks
positions once per second throughout each life. It fails if the bot stays
within 2,100 Build units (sum of X and Y distances) of a sample without
seeing an opponent for the specified time. Use this check in competitive
matches. Co-op escorts may intentionally wait for their leader.

Test recovery from solid scenery in Blood and repeated team spawns on
Toxic Dump, The Abyss and Faces of Death. Some enemies wait in sealed
passages. On The Abyss, a crouching trooper stands in a recess where
a player cannot get far enough past the lip to jump. The game must
keep its authored starts and skip these positions as extra starts.

```sh
python3 tests/bots/run.py blood --mode tdm --level 1 --max-stall 20 --min-sectors 7 --seconds 64
python3 tests/bots/run.py duke --mode tdm --level 4 --max-stall 19 --seconds 74
python3 tests/bots/run.py duke --mode tdm --level 5 --max-stall 25 --seconds 81
python3 tests/bots/run.py atomic --mode tdm --level 7 --max-stall 22 --min-sectors 7 --seconds 96
```

Test two exits from isolated rooms. On Death Row a team can start on
the wrong side of a force field. Shooting the charge from a safe
distance opens the wall to sector 41. The drop beyond it has a
tripwire. On Area 51, escaping the tall shaft requires a jump onto a
high sill. Both tests use the default seed.

```sh
python3 tests/bots/run.py duke --mode tdm --level 3 --reach 41 --seconds 59
python3 tests/bots/run.py atomic --mode tdm --episode 4 --level 11 --max-stall 25 --seconds 64
```

Check a few harder routes on the shareware levels. These runs exercise
underwater switches and air management in Toxic Dump, the slime stream in
the Abyss, the floor fan in Launch Facility, the gong at the Shrine
entrance, teleporters in Dark Woods and a crowded PowerSlave spawn.

```sh
python3 tests/bots/run.py duke --mode coop --level 4 --seconds 115 --min-sectors 10
python3 tests/bots/run.py duke --mode coop --level 5 --seconds 90 --min-sectors 8
python3 tests/bots/run.py duke --mode tdm --level 6 --seconds 115 --min-sectors 7 --max-stall 18
python3 tests/bots/run.py sw --mode coop --level 3 --seconds 110 --min-sectors 8
python3 tests/bots/run.py sw --mode tdm --level 4 --seconds 156 --min-sectors 7
python3 tests/bots/run.py exhumed --mode dm --level 3 --seconds 110 --min-sectors 2
```

On Seppuku Station, check that a bot can jump onto the high ledge,
take the gold key, reach the remote monitor and collect the silver key
from the car. `--keys` requires one bot to hold both keys, recorded from
the game's player inventory. Sector 278 is the monitor. These sector
numbers and inventory masks are test assertions for this map.
The second seed reproduces a ninja deciding what to do after a kill
from a blocked position. An infinite loop at the end of the Uzi burst
used to stop the server at about 102 seconds, before the squad could
reach the monitor.

```sh
python3 tests/bots/run.py sw --mode coop --level 1 --reach 278 --keys 0x30 --seconds 315
NNB_BOTSEED=6 python3 tests/bots/run.py sw --mode coop --level 1 --reach 278 --keys 0x30 --seconds 378
```

Use the Atomic Edition to check three specific routes on Lunar Apocalypse.
On Spaceport, someone needs to turn off a force field and go through.
Occupied Territory has a gate that closes again after the party spawns.
On Tiberius Station the first player has to shoot a recessed grate and
jump into the vent. Getting through sector 30 requires the squad to
operate a switch on a wall. `--reach` samples every tick, including short visits
to the passage. Sector numbers refer to the unmodified Atomic maps.

```sh
python3 tests/bots/run.py atomic --mode coop --episode 2 --level 1 --reach 96 --seconds 85
python3 tests/bots/run.py atomic --mode coop --episode 2 --level 5 --reach 111 --seconds 100
python3 tests/bots/run.py atomic --mode coop --episode 2 --level 6 --reach 303 --seconds 60
python3 tests/bots/run.py atomic --mode coop --episode 2 --level 6 --reach 30 --seconds 115
```

The sector check counts each bot's distinct sectors at the sampled positions.
Brief visits between log lines do not count. Use a longer run if the bots are
still working their way out when the test ends.

In Blood's first level the squad starts in the cemetery. Opening the
crypt and then the passage below the stairs requires operating both a
sliding wall and a pair of solid sprites. Check that the whole team got
through alive.

```sh
python3 tests/bots/run.py blood --mode coop --level 1 --reach 65 --first-life --seconds 65
```

Blood's *Wrong Side of the Tracks* has two breakable walls on opposite
sides of a train car. A bot needs to find TNT, aim and charge the throws,
and give the barrels time to explode. The squad has to jump through the
opening and reach the station. With `--first-life`, every bot must make
it to that sector before its first respawn.

```sh
python3 tests/bots/run.py blood --mode coop --level 2 --reach 298 --first-life --seconds 115
python3 tests/bots/run.py blood --mode coop --level 2 --reach 298 --first-life --seconds 115 --bots 1
```

The scripts check the bot slots, movement, mode, target teams and firing.
A dedicated host must never be an opponent. Cooperative targets must be
non-player actors. The small arena also checks for respawns. `--smoke`
skips the combat and respawn requirements for short launch tests.
In runs of at least 30 seconds, the host must still produce bot inputs
in the final 20 seconds, even if it reached every objective earlier.

```sh
python3 tests/bots/run.py --mode tdm --join --rotate
python3 tests/bots/run.py --mode tdm --join --lockstep
python3 tests/bots/run.py --mode dm --join --active-peer
python3 tests/bots/run.py --mode tdm --join --wait
python3 tests/bots/run.py --mode coop --join
```

`--join` starts a second game process and checks the client's sync reports.
The host alone should run the bots. Use `--active-peer` for a guest who
walks, fires and respawns. In the generated arena, at least one bot must
spot the guest. `--lockstep` exercises the older input path.
`--wait` plays as the host and waits for the guest. `--rotate` asks the
dedicated server to load another level partway through the match, then checks
for bot inputs on the new level and fresh client updates. The Redneck demo
restarts its only map.

The test defaults to `NNB_BOTSEED=0`. Set it to another integer to try
different decisions. Ordinary matches use a varying seed. This setting only
controls the bots' private random stream. It does not fix game randomness,
network arrival times or human input.

## Compare input timing

Run `python3 tests/bots/test_dmo.py` to check the decoder, interleaved
input deltas and unit conversion with synthetic data.

`dmo.py` reads local proDuke multiplayer recordings with format byte 151 or
152. It decodes the Build compressed blocks and per-player input deltas.
It also reads complete Shadow Warrior recordings in classic format or
[Kuro v2 format](https://github.com/earwigsinyourveins/Kuro/blob/master/source/sw/src/demo.cpp).
Neither needs names, chat or game resources. The second command reads a Duke
or Shadow Warrior host log collected with `NNB_BOTLOG=2`, which prints every live bot input.
`NNB_BOTLOG=1` is enough for the match checks above.

```sh
python3 tests/bots/dmo.py /path/to/recordings/*.dmo
python3 tests/bots/dmo.py --bot-log /path/to/duke-host.log
```

The timing sample came from [NukemNet's demo archive](https://nukemnet.com/demos),
including a search for team games. The profiler uses the mode in each
recording, drops matches shorter than a minute and ignores player tracks
with fewer than 50 movement inputs. It reports input-weighted totals. A
burst counts consecutive ticks with the trigger held, even when the weapon
is cycling. A gap counts released ticks. Direction changes count starts,
stops and changes of more than 158 Build angle units in one tick. The turn
histogram counts nonzero mouse or keyboard turns in Build angle units
(2,048 per revolution). Each proDuke turn unit corresponds to two in NNBuild.
The fast movement count uses 1.16 times the speed of a full forward run,
so sustained diagonal runs stand out. The table covers proDuke.

| Mode | Matches | Player inputs | Moving | Trigger down | Moving while firing | Median burst | Median gap |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Deathmatch | 34 | 1,377,440 | 74.13% | 17.98% | 86.34% | 6 | 17 |
| Team Deathmatch | 19 | 802,052 | 82.94% | 13.47% | 87.94% | 8 | 25 |
| Cooperative | 4 | 86,283 | 62.47% | 6.30% | 62.32% | 7 | 31 |

Moving while firing counts movement inputs during trigger presses divided
by all inputs with the trigger held. This helps distinguish a sustained
strafe in a duel from covering a co-op teammate from a stationary position.

Times in the table are ticks at 30 Hz. The proDuke players requested a
weapon 6.41 times per minute in DM, 6.49 in TDM and 3.15 in co-op. The
most frequent direct choices were the shotgun (key 3) and RPG (key 5),
with 1,231 and 1,060 requests respectively in DM. The profiler counts
changes to a nonzero selection, including previous and next weapon. A
selection can still fail or coincide with a pickup. Bots consider loaded
short-range and long-range weapons between bursts. They check for allies
near the target and the expected impact before using explosives.

In eight Shadow Warrior deathmatches
from the same archive, 224,265 active inputs at 40 Hz showed 88.15% movement,
23.40% trigger down and a median burst of 14 ticks (350 ms). A separate
two-player recording on Seppuku Station in classic format had 149,992
inputs, 87.76% movement, 6.56% trigger down and a median eight-tick burst.
Across all nine, the median Jump press lasted eight ticks, with the
middle half lasting six to ten. These recordings also contained 109 smoke
bomb presses. The proDuke deathmatches had 181 steroid and 24 HoloDuke
presses. These are button presses, including unsuccessful attempts. The
bots check their inventory and wait until they actually see an opponent.

SW bots keep Jump down during the part
of the ascent where holding it still increases the height. NNBuild
converts reaction and burst durations to each game's input rate.
Use the distributions as references when reviewing changes. Maps, player
counts and weapons can change them substantially. Bot logs cover live
inputs only and approximate world velocity from the local axes. The
cooperative sample is small. No recording is loaded by the AI at runtime.
