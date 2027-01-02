# Hosting a match

This page explains how to host a match that you also play in. To run a server
that only hosts, read [Running a dedicated server](dedicated-server.md)
afterwards. For local games or hosting with computer players, see
[Playing with bots](bots.md).

The page describes the Duke Nukem 3D family (Duke Nukem 3D, Duke Nukem 3D:
World Tour, NAM, NAPALM, World War II GI and Ion Fury). The last section,
[Other games](#other-games), lists what differs for Shadow Warrior, Blood,
Redneck Rampage and Exhumed.

Some words used on this page:

- The **host** is the computer that runs the match. Other players connect to
  it.
- A **slot** is a network position. The host uses the first one. A
  dedicated host has no player body. Spectators use a separate pool.
- A **GRP** is the data file of the original game, for example `DUKE3D.GRP`.
- A **mod pack** is one file that holds a mod: a GRP, ZIP, PK3, PK4 or SSI
  file.
- The **lobby server** keeps a list of open matches. Menus and logs call it
  the masterserver. See [The lobby server](lobby-server.md).
- **NAT** is what a home router does when several devices share one internet
  address. A router with NAT blocks connections that come in from outside
  unless you tell it otherwise.

## Host from the menu

1. Choose **MULTIPLAYER** in the main menu.
2. Choose **HOST GAME**.
3. To host on another port than 23513, choose **PORT**, type the number and
   press Enter. See [The port](#the-port) below.
4. Choose one of:
   - **HOST INTERNET GAME** to host and put the match on the lobby server's
     list.
   - **HOST LAN GAME** to host without putting it on any list.

Both choices do the same thing apart from the list. NNBuild restarts itself as
a host with these settings:

- 4 slots,
- the UDP port shown on the **PORT** line, 23513 unless you changed it,
- the match starts at once, without waiting for anyone,
- players can join at any time.

### The port

The **PORT** line of **HOST GAME** shows the UDP port the match will use.

- Choose **PORT** to open **HOST PORT**. Delete the number with Backspace,
  type another from 1025 to 65534 and press Enter. Esc goes back without
  changing anything.
- An empty field means the standard port: delete the number, press Enter, and
  the port is 23513 again.
- **DEFAULT PORT** sets it back to 23513 in one step.

The port is kept for next time, in the console setting
[`sv_hostport`](../reference/console-commands.md#sv_hostport). Players who
join by address add it to yours when it is not 23513, for example
`203.0.113.10:1337`; players who pick the match from the lobby's list need
not know it.

The menu text names E1L1 as the starting level. To move to another level, open
the console and use the `map` command, for example `map E1L3`. See
[Administering a server](server-admin.md#change-the-level).

**HOST INTERNET GAME** puts the match on the lobby in the console setting
`cl_masterserver`. Until you change that setting it is the public lobby,
`nnb.ms.nukemnet.com`, so everyone who opens **JOIN GAME** sees your match.
It also appears among [NukemNet's game rooms](https://nukemnet.com/rooms) once
your game port can be reached from the internet. The console says whether it
can: see [The public lobby](lobby-server.md#the-public-lobby).
[Playing online](playing-online.md#choose-a-lobby-server) shows how to use
another lobby.

Players on your local network join a **HOST LAN GAME** match by address: they
choose **JOIN GAME**, then **Enter address manually...**, and type your
computer's local address, for example `192.168.1.20`, or `192.168.1.20:1337`
when you host on port 1337.

## Host from the command line

The command line gives you every setting. The network part starts with `--net`
and must come last: everything after `--net` belongs to the connection, and
every other option must come before it.

```text
nnbuild [options] --net [/p<port>] /n0:<slots>
```

- `/n0:<slots>` hosts a match with that many slots. The host counts as one.
  `/n0` alone means 2 slots.
- `/p<port>` chooses the UDP port to listen on. The number must be from 1025
  to 65534. Without `/p`, port 23513 is used.

The tokens after `--net` may also be written with a dash, as `-n0:4` and
`-p23513`.

If you have data for more than one game installed, add `--game duke` (or the
name of the game you mean) before `--net`. Without it, NNBuild asks which game
to run when it is started from a terminal, and takes the first game it finds
when it is not. See [First launch](../getting-started/first-launch.md).

### Worked examples

**A match for two.** The host waits for the second player, then the match
starts on episode 1, level 1.

```sh
nnbuild --name HOST --coop 1 --volume 1 --level 1 --net /n0
```

The other player joins with:

```sh
nnbuild --name GUEST --net /n0 203.0.113.10:23513
```

**An open deathmatch with 8 slots.** The match starts at once, and players
come and go as they like.

```sh
nnbuild --name ARENA --startnow --coop 1 --volume 1 --level 1 --net /n0:8
```

**A co-op game for four that starts when the first friend arrives.** The other
two can join later.

```sh
nnbuild --name HOST --latejoin --coop 2 --volume 1 --level 1 --net /n0:4
```

**A different port.** Players then add `:23600` to your address.

```sh
nnbuild --name ARENA --startnow --coop 1 --volume 1 --level 1 --net /p23600 /n0:8
```

**A mod pack and a custom map.** Players who join get both files
automatically.

```sh
nnbuild --name ARENA --startnow --coop 1 --grp arena.pk3 --map "User Arena.map" --net /n0:8
```

**A match on the lobby list.** Add `--advertise` and the lobby's address.

```sh
nnbuild --name ARENA --startnow --coop 1 --volume 1 --level 1 --advertise lobby.example.org --net /n0:8
```

## Match limits and results

For a ten-minute Dukematch that ends early if someone scores 20 frags, run

```sh
nnbuild --startnow --match dm --timelimit 10 --fraglimit 20 --volume 1 --level 1 --net /n0:8
```

Use `--match tdm` to score by team. All games accept the same
[limit options](../reference/command-line.md#match-limits) on a dedicated
server or a host who plays. `--timelimit 10` and `--timelimit 10m` both
mean ten minutes. For a short test, try `--timelimit 30s`.
Use zero to disable either limit. Co-op keeps its usual level objectives.

The clock starts with the first competitor and resets when the server
empties. Bots count as competitors. Spectators and the dedicated server
stay out of the standings. The first limit reached ends the round.
Players and spectators see the clock on a translucent panel just above
the names and scores at the top right. It turns amber for the last minute
and red for the last ten seconds.

The host records the final standings when the round ends. Players and
spectators see the winner or draw, the top scores and an eight-second
countdown. Tied leaders share first place, including when everyone has zero
frags. Joining or leaving during the countdown cannot change the result.
Older clients can follow the map change but need an update to show the result.

Duke and Ion Fury follow the host's [map cycle](server-admin.md#turn-rotation-on)
when enabled. Other games read the host's `maplist.txt` in order, wrapping
back to the first playable entry. Use one level code per line, such as
`E1L2`. Blood and Redneck Rampage can also use paths such as `maps/arena.map`.
Without a list the server advances through the available built-in levels.
Duke, Ion Fury, Blood and Redneck Rampage replay a standalone user map
when no rotation is configured.

## Number of slots

For Duke, `/n0:` counts the host and accepts 2 to 16 slots. A player
hosting a game occupies one of those places. A dedicated host uses
position zero to run the match and stays off the player list.

| Desired players | Player hosting | Dedicated host | Additional spectators |
| --- | --- | --- | --- |
| 4 | `/n0:4` | `/n0:5` | 4 |
| 8 | `/n0:8` | `/n0:9` | 8 |
| 15 | `/n0:15` | `/n0:16` | 15 |

The [dedicated server guide](dedicated-server.md) has a complete example.
Other games have their own limits and options.

In releases up to 1.0.1 nobody could join a match with 16 slots: the joining
player kept waiting for the server. Use 15 slots with those releases.

## Game mode and starting level

| Option | Meaning |
| --- | --- |
| `--coop 1` | Dukematch |
| `--coop 2` | Cooperative |
| `--coop 3` | Team Dukematch |
| `--coop 4` | Survival |
| `--volume <n>` | Episode to start in |
| `--level <n>` | Level to start on, within that episode |
| `--map <file>` | Start on a custom map instead |
| `--monsters 0` | No monsters |
| `--monsters <n>` | Monsters on, at skill level `n` (1 or higher) |
| `-y<n>` | Frag limit, for example `-y20` |

The older short forms still work: `-c1`, `-c2` and `-c3` for the game mode,
`-v1` for the episode and `-l1` for the level. Write the number directly after
the letter. `-c` followed by a space means something else: it gives a
[startup command](dedicated-server.md#startup-commands).

`--map` also accepts the name of a built-in level, such as `--map E2L1`.

### The setup screen inside the game

A host who starts without a level and without `--startnow` arrives at the
title menu once the players have connected. Choosing **NEW GAME** there opens
a setup screen with **GAME TYPE**, **EPISODE**, **LEVEL**, **MONSTERS**,
**GAME FLAGS**, **USER MAP** and **START GAME**.

The same screen is available during a match: press Esc and choose **NEW
GAME**. When the host chooses **START GAME**, the new game starts for everyone.
When another player does, a vote starts and the others are asked to press F1
to accept or F2 to decline.

## Open slots and joining in progress

How the match starts depends on one option:

| Option | When the match starts | Joining later |
| --- | --- | --- |
| none | When every slot is filled | Not possible |
| `--latejoin` (short `-lj`) | When one other player has connected | Possible while slots are free |
| `--startnow` (short `-sn`) | At once, even if the host is alone | Possible while slots are free |

`--startnow` includes `--latejoin`. The older spelling `-nowait` means the
same as `--startnow`.

Without either option, a player who connects after the match has started is
turned away with a message saying so. This includes a player who dropped and
started the game again.

With one of these options a player can also leave and come back. See
[Playing online](playing-online.md#leaving-and-coming-back).

When a player joins a running match, the match pauses for everyone while the
host sends the newcomer the current state of the game. The pause lasts as long
as that transfer.

Without either option, ask players to connect close together. A player's game
that has connected and then hears nothing from the host for 20 seconds stops
waiting and closes.

### 32-bit and 64-bit builds

NNBuild comes as a 64-bit build and as a 32-bit build. Since 1.0.16 they play
together in every game, also when a player joins a running match: the host
sends the running match in a form both kinds read the same way. Host with the
64-bit build unless the machine cannot run it. See
[32-bit and 64-bit builds](playing-online.md#32-bit-and-64-bit-builds).

## Async and lockstep

NNBuild runs the same steps on every computer, and the host's game is the one
that counts: the host sends every player its match about ten times a second,
and each player's game takes it over while it plays
([The state stream](#the-state-stream)). There are two ways to pace the
steps. In the normal one each player feels only their
own connection's delay; in the other, which the host has to ask for, everyone
feels the same delay.

**Async** is the normal mode in every game since 1.0.38. The host never
waits. Each player's computer sends its input to the host, and the host makes
each step at its own pace, with the input of every player that has arrived in
time. If a player's input is late, the host keeps that player doing what it
was doing (walking, holding fire) for that step. The late input still counts:
its turning and its key presses happen in the next step. The match keeps its
pace for everyone else.

Your own game shows your own moves at once. Turning, looking up and down and
walking start the moment you press; the game works out ahead where they take
you, and corrects itself if the host's step came out differently. Each
player's computer also keeps its input arriving at the host a step or two
before the host needs it, and no earlier, so nobody waits longer than their
own connection makes them.

The trade-off: on a slow connection, your actions reach the others later, and
you see the others later. In lockstep the slowest connection's delay is shared
by all. There is no lag countdown in async mode, because the match never stops
for a slow player. A player whose connection goes completely silent is still
removed after a few seconds.

**Lockstep** makes the delay equal for all players. It is off unless the
host turns it on with `--lockstep` (short `-lck`).

```sh
nnbuild --name ARENA --startnow --lockstep --coop 1 --volume 1 --level 1 --net /n0:8
```

The match moves forward only when the host has every player's input for the
next step. Everyone sees the same thing at the same moment, and nobody has
the advantage of a faster connection. The cost is that one slow connection
slows everybody. NNBuild limits the damage with a
countdown and a vote, described in
[Playing online](playing-online.md#when-a-player-lags).

Players do not need to set anything. The host tells each game which mode is in
use. `--async` (short `-as`) asks for async mode, which is already the default.
A match always runs in lockstep in [peer-to-peer mode](#peer-to-peer-mode), in
Blood's `-broadcast` mode, and in Shadow Warrior when the host sends several
steps in one packet (`-f2`, `-f4`, `-f8`).

Every player needs the host's version, 1.0.40 or later: an older one is
refused when it connects.

## The state stream

Since 1.0.40 a host sends every player the match as it stands, about ten times
a second, and each player's game takes it over while it plays. Nothing has to
be turned on, and players set nothing. What it does and why is in
[How multiplayer works](how-it-works.md#the-hosts-game-is-the-truth). For a
host it means three things.

**It uses your upload.** For each player in the match the host sends about:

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

Multiply by the number of players the host sends to. Seven other players in
Duke Nukem 3D are about 70 KB a second of upload (0.6 Mbit/s), and up to
three times that in a large fight; in Ion Fury seven players are 340 KB a
second (2.7 Mbit/s).

**It never sends more than you allow.** `--statekb <n>` is the most the host
sends of its match to one player, in KB a second. The default is 48. When a
match is larger than that (Ion Fury, or a very busy level with many players),
the host sends its match less often, not later: Ion Fury with the default
comes to two or three times a second. If your line has room, raise it:

```sh
nnbuild --game fury --name ARENA --startnow --statekb 200 --net /n0:8
```

On a small line, lower it. With `--statekb 16` and eight players the host
sends 128 KB a second at most.

**You can change how often, or turn it off.** `--staterate <n>` sets how many
times a second the host writes its match down (default 10, at most 60).
`--staterate 0` turns the stream off. The host then sends its match to a
player only when that player's game is found to differ from it, or has fallen
far behind, as 1.0.39 did; a match with nothing wrong then costs no upload
beyond the players' inputs.

```sh
nnbuild --name ARENA --startnow --staterate 20 --net /n0:8
nnbuild --name ARENA --startnow --staterate 0 --net /n0:8
```

The host's computer also does the work of writing the match down: 1 to 3
milliseconds each time in most games, 11 to 13 in Ion Fury. It never spends
more than a sixth of its time on it; a slow host sends its match less often.

### Lag compensation

A shot that hits at once is tried against where the other players were when
the shooter saw them, so that aiming at a running player hits
([What you aim at is what you hit](how-it-works.md#what-you-aim-at-is-what-you-hit)).
It is on in async matches. `--nolagcomp` turns it off for the whole match:
every shot is then tried against where the others are at the moment the host
plays it, and players have to aim ahead by their own delay, as before 1.0.40.

```sh
nnbuild --name ARENA --startnow --nolagcomp --net /n0:8
```

## Peer-to-peer mode

The older `/n1` form is another way to start a match. There is no host that
players join by address. Instead, every player gives the addresses of all
players at launch.

List every player's address, your own included. The order does not matter:

```sh
nnbuild --net /n1 192.168.1.2 192.168.1.100 192.168.1.4
```

Every player runs the same command. NNBuild sorts the addresses the same way
on each computer and finds its own entry by comparing the list with the
computer's network addresses. This works on Linux and macOS.

On Windows, use the original form instead. Each player lists only the other
players, and the position of `/n1` marks that player's own place in the order:

| Player | Address | Command ends with |
| --- | --- | --- |
| First | 192.168.1.2 | `--net /n1 192.168.1.100 192.168.1.4` |
| Second | 192.168.1.100 | `--net 192.168.1.2 /n1 192.168.1.4` |
| Third | 192.168.1.4 | `--net 192.168.1.2 192.168.1.100 /n1` |

The game mode, level and other match settings are taken from the player who
comes first in the order.

The map cycle (`mapcycle`, `nextmap` and map rotation) and chat commands that
start with `!` work only in the host-based `/n0` mode. The rest of this
section of the manual describes `/n0`.

## Ports and routers

- The host must be reachable on its UDP port: 23513, or the port given with
  `/p`.
- If the host is behind a home router, forward that UDP port to the host's
  computer in the router's settings. If the host's computer has a firewall,
  allow the port there too.
- Players who only join do not need to open anything.

**Hole punching** can make the port forward unnecessary. It is a way for two
computers behind routers to reach each other with the help of a third computer
that both can reach, here the lobby server. It applies when:

- the host is on a lobby's list (started with `--advertise`, or with **HOST
  INTERNET GAME**), and
- the player joins through the same lobby, by picking the match in **JOIN
  GAME**.

It does not work with every router. If players cannot connect, forward the
port. [The lobby server](lobby-server.md#hole-punching) explains the steps and
the limits.

**Players in a web browser** connect to the same UDP port and need it
forwarded: hole punching does not work for them. Nothing else has to be set
up. See [Players in a web browser](web-players.md).

## IPv4 and IPv6

The game listens on IPv4 and IPv6 at the same time when the system allows it,
and on IPv4 only when it does not. At startup it prints which:

```text
mmulti: bound UDP port 23513 (enet, IPv4+IPv6)
```

or `(enet, IPv4 only)`. A computer listening on IPv4 only cannot be joined at
an IPv6 address, and cannot join one.

An address can be written in these ways, here and in the join screens:

| Form | Example |
| --- | --- |
| IPv4 with port | `203.0.113.10:23513` |
| IPv6 with port | `[2001:db8::10]:23513` |
| Host name with port | `play.example.org:23513` |
| Any of them without a port | Port 23513 is used |

When a host name has both an IPv4 and an IPv6 address, the IPv6 address is
used.

## Put the match on a lobby list

Add `--advertise` (short `-ad`) and the lobby's address before `--net`:

```sh
nnbuild --name ARENA --startnow --coop 1 --volume 1 --level 1 --advertise lobby.example.org --net /n0:8
```

- The address can be a host name, an IPv4 address or an IPv6 address in square
  brackets. Add `:port` if the lobby does not use port 23519.
- The match appears on the list once it is running, and the entry is renewed
  every five seconds.
- The list shows your `--name` as the server's name. A name is cut to 10
  characters and shown in capital letters.
- When the host quits, it tells the lobby, and the entry is removed.
- With the public lobby, `--advertise nnb.ms.nukemnet.com`, the match is also
  listed on [NukemNet](https://nukemnet.com/rooms) while its port answers from
  the internet. Look for the lines that start with `advertise:` in the console.

## Mods and custom maps

Start the host with the mod pack and it is shared with everyone who joins:

```sh
nnbuild --name ARENA --startnow --coop 1 --grp arena.pk3 --volume 1 --level 1 --net /n0:8
```

- `--grp <file>` (short `-g <file>`) loads a mod pack. A pack can be a GRP,
  ZIP, PK3, PK4 or SSI file. You can give `--grp` several times. Up to 8 packs
  are offered to players.
- Each player's game checks every pack by name, size and checksum, downloads
  the ones it lacks, and loads the same packs before it reads the game's
  scripts and art.
- A custom map selected by `--map` or `--mapcycle-start` includes the
  associated music, map hack and art banks. Put `arena.mid` or `arena.ogg`,
  `arena.mhk` and `arena_00.art` next to `arena.map`. A single `arena.art`
  is offered as `arena_00.art`. Additional banks start with `arena_01.art`.
- The base game data is never sent. Every player needs their own copy of the
  same edition.
- Put other files the mod needs in a pack. Unrelated loose files in the
  server directory stay on the host.

The base game can be given with `--grp` as well, for example
`--grp ~/games/duke3d/DUKE3D.GRP`. NNBuild recognises it as game data and does
not treat it as a mod pack.

A running host can change to another mod pack, or go back to the plain game,
without being stopped. The `mod` command does this, and a map rotation can do
it by itself. The players' games reconnect and download the new pack
automatically. See
[Switch mod packs on a live server](server-admin.md#switch-mod-packs-on-a-live-server).

## Other games

"No" means the code of that runtime does not contain the feature.

| | Duke Nukem 3D family | Shadow Warrior | Blood | Redneck Rampage | Exhumed |
| --- | --- | --- | --- | --- | --- |
| Start a host | `--net /n0:<slots>` | `--net /n0:<slots>` | `--server <players>` | `--server` | `--net /n0:<slots>` |
| Choose the port | `/p<port>` after `--net` | `/p<port>` after `--net` | `--port <port>` | `--port <port>` | `/p<port>` after `--net` |
| A player's own port | `--clientport <port>` or `/p<port>` | `--clientport <port>` or `/p<port>` | `--clientport <port>` | `--clientport <port>` | `--clientport <port>` or `/p<port>` |
| Standard port | 23513 | 23513 | 23513 | 23513 | 23513 |
| Start without waiting for every player | `--latejoin`, `--startnow` | `--latejoin`, `--startnow` | `--latejoin`, `--startnow` | `--startnow` with `--nplayers <n>`, or with `--latejoin` | `--startnow` with `--nplayers <n>` |
| Join a running match | With `--latejoin` or `--startnow` | With `--latejoin` or `--startnow`, see [Shadow Warrior](../games/shadow-warrior.md#joining-a-running-match) | With `--latejoin` or `--startnow` | With `--latejoin` | With `--latejoin` |
| Put the match on a lobby list | `--advertise <lobby>` | `--advertise <lobby>` | `--advertise <lobby>` | `--advertise <lobby>` | `--advertise <lobby>` |
| Send files to players | Automatic for mod packs and the custom map | `--netfile <file>` and the custom map | `--netfile <file>` and the custom map | `--netfile <file>` and the custom map | `--netfile <file>` and the custom map |

Notes:

- You can give `--netfile` up to 8 times. Joining players check their own
  files and NukemNet's database before requesting a copy from your server.
  See [Automatic downloads](playing-online.md#automatic-downloads).
- `--nplayers <n>` sets how many players must be connected before the match
  starts. The smallest value is 2.
- In Blood, `--startnow` starts the match with the host alone and
  `--latejoin` waits for one other player. See
  [Blood](../games/blood.md#joining-a-running-match) for what a join does to
  the running match.
- In Redneck Rampage, a server with `--latejoin` that starts the match by
  itself (`--headless`, or `--startnow`) starts it alone, unless `--nplayers`
  asks for more. See
  [Redneck Rampage](../games/redneck-rampage.md#joining-a-running-match).
