# Playing with bots

In NukemNet, select **NNBuild** and set **Bots** to the number of computer
players you want. Leave it at zero to play without bots. Every bot plays
as soon as the match starts.

On the command line, run NNBuild in your game directory. For example, to play
Duke Nukem 3D against three opponents on this computer, run

```sh
nnbuild --game duke --bots 3
```

With a bot count and no host options, NNBuild runs a local match. Nobody
else can connect. Your player is additional to the number you chose, so this
example has four players.

## Choose a match

| Option | How bots play |
| --- | --- |
| `--match dm` | Deathmatch, the default. Bots look for weapons, patrol rooms and fight one another and you. |
| `--match tdm` | Team Deathmatch. Bots take sides, look for opposing players and try to avoid shooting through teammates. |
| `--match coop` | Cooperative. Bots follow the party, help fight monsters and leave room for nearby teammates to pick up items. |

The options work across the Duke family, including World Tour, NAM,
NAPALM, WWII GI, Ion Fury and Aftershock. They also work in Redneck
Rampage, Blood, Shadow Warrior and PowerSlave (Exhumed). For example,

```sh
nnbuild --game sw --bots 3 --match tdm
nnbuild --game blood --bots 2 --match coop
nnbuild --game exhumed --bots 1 --match coop
```

You can also use the game's usual map and multiplayer options. When setting
the game type, use either `--match` or the game's own switch.

## Play alongside bots

In a local Team Deathmatch with three bots, you get a teammate and two
opponents. Look for `BOT` in the scoreboard's ping column. Teammates
try to sidestep for a clear shot and switch away from rockets when
someone on their team is near the target. In Duke, watch for them to
jump over tripwires or shoot a charge to open a blocked exit.

Bots use inventory shortcuts during fights. For example, a Shadow Warrior
bot can use a smoke bomb. A PowerSlave bot can detour to collect the magic
it needs for the Unseen Eye. Invisibility stops opponents from aiming at
the hidden player, though they can still hear movement and gunfire. The
translucent cloaks in Blood and Shadow Warrior are easier to spot up close
or with the right vision powerup.

In co-op, choose a map with monsters. Move ahead to lead the party. If
you stop and have more than one escort, one may scout nearby rooms.
Bots look for keys, use doors and lifts, and can shoot switches and
breakable grates. In Blood, they can use TNT to open a cracked wall and
wait for the explosions to stop before moving in. Stay clear of the throw.
In Shadow Warrior, a scout can use a remote monitor to drive a key
carrier into reach. Stand by the monitor to take the controls yourself.
Bots can still miss a jump or lose the group. Lead them through puzzles
and choose when to leave the level.

## Add bots to a server

Only the host sets the bot count. Each bot takes a player slot. Leave enough
room for people, including yourself if you are playing. Each edition keeps
its usual limit. For example, Shadow Warrior shareware allows four players.

For a Duke match with two bots, the host playing, and room for one more
person, run

```sh
nnbuild --game duke --bots 2 --match dm --startnow -net /p23513 /n0:4
```

Keep `-net` and its arguments last. The joining player uses the usual
[connection options](playing-online.md). On a dedicated server, the
coordinator takes its own slot and never controls a bot. See
[Hosting a match](hosting.md) for the start and wait rules for each game.

The host creates the bots' movement, aim, weapon and action inputs. The game
applies its normal collision, ammo, damage, death and respawn rules. Joining
players and match recordings receive the same inputs.
