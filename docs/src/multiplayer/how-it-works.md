# How multiplayer works

This page explains, in plain language, what happens between the computers in
a match. You do not need it to play or to host. It is here for players and
server owners who want to know why NNBuild behaves the way it does.

It describes the Duke Nukem 3D family; the other games work the same way
where this page does not say otherwise. The technical version, written for
people who work on the code, is
[NETCODE.md](https://github.com/aabluedragon/nnbuild/blob/multiplayer/source/nnbuild/NETCODE.md).

## Every computer runs the whole game

In many online games one server works out what happens and tells everyone the
result many times a second. NNBuild does that too, since 1.0.40: the host's
game is the one that counts, and the host sends every player what it looks
like about ten times a second, as
[described below](#the-hosts-game-is-the-truth).

But NNBuild does not stop there. Every computer in the match also runs the
complete game itself: every monster, every door, every rocket. For that the
computers send each other what each player pressed. It is what lets your game
show every step of the match exactly, also the ones between two messages from
the host, and show your own moves the moment you press.

The game moves forward in small steps, about 30 each second. For each step the
host collects the input of every player and sends the full set to everyone.
Each computer then works out that step from the same starting point and the
same inputs, and so arrives at the same result.

Nobody can work out a step until they have its full set of inputs. The host
decides what is in each set. In the normal **async** mode the host never
waits: a player whose input is late keeps doing what it was doing for that
step, and the late input is used in the next one. Your own game shows your own
moves at once and corrects itself when the host's step comes out differently.
In **lockstep** mode the host waits for every player's input, so one slow
connection can hold up the whole match; NNBuild softens this with a countdown
and a vote. Both are described in
[Hosting a match](hosting.md#async-and-lockstep).

## Why everyone needs identical data

Because every computer works the game out for itself, every computer must
start from the same material. The maps, the game's rule scripts and the art
all take part in the result. If one player's copy of a map has one extra
monster, that monster exists on that computer only, and from then on that
computer is playing a different game.

The same is true for chance. When the game rolls dice, for example to decide
where a shot lands, every computer must roll the same numbers in the same
order. NNBuild keeps one shared sequence of random numbers for this. Anything
that uses a number from it on one computer must use it on all of them.

This is why NNBuild checks files so carefully when you join. It compares the
name, size and checksum of every mod pack and custom map with the host's, and
downloads what is missing or different. It is also why each player needs the
same edition of the base game as the host.

It also explains what happens when a server changes its mod pack. A pack can
replace the game's rules, and the rules are read once, when the game starts.
So the server starts again with the new pack, and every player's game
restarts, fetches the pack and joins the new match.

## The host's game is the truth

Every computer works the match out for itself, but only one of them decides
what really happened: the host.

About ten times a second the host writes down the whole match as it stands,
the same way a saved game is made, and sends every player what has changed in
it. Each player's game takes that over while it plays. Whatever a player's
computer had worked out differently is gone a tenth of a second later. This is
the **state stream**, new in 1.0.40, and every game has it: Duke Nukem 3D, Ion
Fury, NAM, World War II GI, Shadow Warrior, Blood, Redneck Rampage and
Powerslave.

Why would a player's game come out differently at all? Different game files, a
mod that does something on one computer only, a processor that rounds a number
the other way, a bug. Such a difference is called a **desync**. It may start
small: a monster one step to the left. But every later step builds on the one
before, so left alone it grows until the player is no longer in the same
match.

- Before 1.0.39 a game that had drifted could not be steered back. Duke Nukem
  3D and Ion Fury restarted the player's game to join again; the other games
  showed `OUT OF SYNC` and carried on wrongly.
- In 1.0.39 the host sent its match to a player **after** a difference was
  found, and the player's game took it over.
- Since 1.0.40 nobody waits for a difference to be found. The host's match
  arrives all the time, so a difference cannot last, and no message about it
  is shown. The computers still compare short check values of their games on
  every step, but only to count how often it happened.

### What is sent

The first time, a player is sent the whole match (100 to 200 KB packed; in
Ion Fury 0.9 MB). The host and the player both keep that copy: it is their
**key**.

After that the host sends only how the match now differs from the key. That
is small, one to a few network packets, and it is sent like a radio
broadcast: nobody confirms it, and one that gets lost is not sent again. The
next one, a tenth of a second later, says the same and more.

As the match moves on it differs more and more from the key, and the messages
grow. When a fresh key would make them enough smaller to be worth it, the host
makes one (every one to ten seconds; it costs about as much as one of the
messages) and sends it the careful way, confirmed.

| Game | To each player, in an ordinary match | The first time |
| --- | --- | --- |
| Duke Nukem 3D | about 10 KB a second (5 to 25) | 115 KB |
| Redneck Rampage | about 6 KB a second | 135 KB |
| Shadow Warrior | about 10 KB a second | 170 KB |
| Blood | about 5 KB a second; 40 to 50 in a co-op fight with many monsters | 95 to 200 KB |
| Powerslave | about 24 KB a second | 175 KB |
| Ion Fury | 48 KB a second (the limit): its match is sent about four times a second | 0.9 MB |

Measured with two players who walk and fire on the first level of each game.
More players and more monsters in a fight mean more.

A host sends that much to each player. If a match is larger than the line can
take, the host sends its match less often, not later: see
[Hosting a match](hosting.md#the-state-stream).

### Between two messages

Your computer does not wait for the host to show you the match. It runs every
step itself, from what the players pressed, and the host's match replaces the
result when it arrives. While all is well the two are the same, and you could
not tell that anything was replaced.

That is the difference from most online games that send the world from a
server. They show everything a tenth of a second late, so that they can blend
from one message to the next. NNBuild has no need to: it knows what happens
between two messages, because it runs the game.

A computer that **cannot keep up** (too slow for the match, or busy with
something else, or a browser tab in the background) no longer falls behind.
When its game is a quarter of a second behind the host's newest message, it
jumps to that message and goes on from there.

### What you aim at is what you hit

In an async match, a ready weapon can show its firing animation, recoil and
sound as you press fire. The host resolves the shot and the client matches
that result to the feedback it already played.

Your computer shows the other players where they were a moment ago: as long
ago as the news takes to reach you. And what you press takes as long again to
reach the host. On an ordinary connection that adds up to a fifth of a second,
in which a running player covers more than a body's width. So a shot aimed
exactly at a running player used to miss, every time, unless you aimed ahead
by a distance that depended on your connection.

Since 1.0.40 the match remembers where every player was during the last half
second. When you fire a weapon that hits at once (a bullet, or a blow from close by;
the list is below), your game
tells the host how old the picture was that you aimed at, and the shot is
tried against where the others were **then**. If the crosshair was on them on
your screen, you hit. This is called **lag compensation**.

- The host checks the age your game claims against your connection's real
  delay, so a changed program cannot reach further back than its player
  really saw.
- Rockets, grenades and everything else that flies fly through the match as it
  is now, and you lead them as you always did, unless the host turns on
  zero ping's projectiles (below).
- The price is the one every game with lag compensation pays: you can be hit a
  moment after you got behind a corner, by someone who still saw you in the
  open. The worse the shooter's connection, the longer that moment; it is
  never more than half a second.
- A host can turn it off with `--nolagcomp`.

Which weapons hit at once differs from game to game:

| Game | Tried against what you saw | Fly or burn in the present, as before |
| --- | --- | --- |
| Duke Nukem 3D | Pistol, shotgun, chaingun, Mighty Foot, Expander | RPG, pipe bombs, Shrinker, Devastator, Freezethrower, trip bombs |
| Ion Fury | Loverboy, Disperser shells, Penetrator, Chaingun, Electrifryer | Disperser grenades, Bowling Bombs, Ion Bow, Clusterpucks |
| Shadow Warrior | Uzi, riot gun, sword, fists | Shurikens, rail gun, grenades, rockets, sticky bombs, the guardian head, the ripper heart; the guns of vehicles and turrets |
| Blood | Pitchfork, sawed-off shotgun, tommy gun, voodoo doll, the beast's claws | Flare gun, napalm launcher, dynamite, spray can, Tesla cannon, life leech |
| Redneck Rampage | Pistol, scattergun, ranch rifle, crowbar, ripsaw; in Rides Again the motorcycle's gun and the sling blade | Dynamite, crossbow, alien arm gun, teat gun, powder keg, bowling ball |
| Powerslave | Machete, pistol, M-60 | Flamethrower, grenades, cobra staff, sacred manacle, Ring of Ra |

Mods of Duke Nukem 3D and the games built on it (NAM, World War II GI) get it
for every weapon their scripts define as a shot that hits at once or as a
blow from close by.

In Powerslave the pistol and the M-60 already found the enemy nearest the
middle of **your** screen before 1.0.40; lag compensation adds the shots that
have no such target, and the machete.

A thing that flies (a rocket, a grenade, a flame) is in the match at the
moment the host plays your shot, and it meets the others where they are when
it arrives. You still lead a running player with those, by the time the thing
needs to get there, as in every game.

### Zero ping: projectiles and what you do to the world

By default, hosts predict hitscan shots, projectiles and interactions with the
environment. Use `--zeroping=hitscan` on the host for the earlier default.
Projectile compensation works like the NewNet mod of Unreal Tournament.
The moment the host plays your shot, it moves your new rocket or grenade forward
by as far as it would have flown while your shot was on its way, up to 120
milliseconds; on the way, the others are where you saw them. So it is where
you saw it leave, and you lead a running player by the thing's own travel time
only, not by your connection's. On your screen it leaves the gun at once. The
other players see it start a little ahead of the gun and catch up, never jump.

With `environment` on, your computer runs the match a little ahead on its own to
see what your keys will do, and draws that until the host's answer arrives:
the door or the lift you opened moves at once, the item you picked up is gone,
the switch is pressed, the enemy you shot flinches or falls. Nothing of it is
sent anywhere; the host's match still decides. If it decided otherwise (another
player took the item first), the picture goes over to the host's within a
moment. The host's `environment` turns it on for everybody in its match;
a player can also turn it on just for themselves.

## How joining a running match works

A new player needs the entire game as it is at one exact moment. NNBuild gets
that moment by pausing. When the host notices a new connection, it stops
handing out input. Every computer runs out of steps at the same place and
waits there.

While everyone waits, the host and the newcomer compare files and the missing
ones are sent. Then the host saves the game as it stands, in the same way a
saved game is made, and sends that to the newcomer piece by piece. This is the
progress bar on the joining screen.

Finally the host tells every computer to add the new player. They all do it on
the same step and in the same way, so the newcomer's starting point is chosen
identically everywhere. All computers confirm that they are ready, and the
match continues. The pause lasts as long as the transfer takes.

The saved game is also the reason for one restriction. A saved game written by
a 64-bit build of NNBuild cannot be read by a 32-bit build, and the other way
round. A player can therefore join a running match only with the same kind of
build as the host's.

## How coming back works

Coming back uses the same path as joining. The only extra question is whose
score the returning player should get.

When the host removes a player, for example because the connection went
silent, it frees the slot and notes the score under that player's ID. The ID
was created by the player's own copy of NNBuild and is kept in its settings
file. A nickname is not used for this, because anybody can type any nickname.
A player who quits on purpose is not noted and starts from zero next time.

When a player joins, the host looks for a saved score with the same ID and, if
it finds exactly one, gives it back and tells everyone. If two saved scores
carry the same ID, the host uses the player's address to choose between them,
and if that does not settle it either, the player starts from zero. The saved
scores are thrown away when a new game starts, so a score never follows a
player into a different match.

## Why some changes must be host commands

Suppose a host could simply add a monster to its own copy of the game. The
monster would exist on the host and nowhere else, and every player's game
would differ from the host's at once and have to be sent the whole match. The
same goes for removing a player or clearing all monsters.

So changes like these go through commands that every computer carries out
together. The host picks a step a short time in the future, and tells every
computer "on that step, do this". The step is far enough ahead that the
message arrives everywhere first. Then all computers make the same change on
the same step and stay identical.

This is the reason for the console commands `spawn` and `monsters`, and why
kicking a player takes effect a moment after you type it. It is also why a
server script should change the world through such commands and not directly.
See [Administering a server](server-admin.md#change-the-match-while-it-runs).
