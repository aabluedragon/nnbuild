# Playing online

This page is for players. It explains how to find and join a match, what you
see while you join, what is downloaded for you, and what happens when a
connection goes wrong.

Most of this page describes the Duke Nukem 3D family: Duke Nukem 3D, Duke
Nukem 3D: World Tour, NAM, NAPALM, World War II GI and Ion Fury. They share one
game runtime, and that runtime has the full set of online features. The table
in [Other games](#other-games) shows what Shadow Warrior, Blood, Redneck
Rampage and Exhumed support.

Some words used on this page:

- The **host** is the computer that runs the match. Every other player
  connects to it. A host that only runs the match and does not play is a
  **server**.
- A **slot** is a place for one player in a match.
- The **lobby server** keeps a list of matches that are open. The menus and
  logs call it the masterserver.
- A **GRP** is the data file of the original game, for example `DUKE3D.GRP`.
- A **mod pack** is one file that holds a mod: a GRP, ZIP, PK3, PK4 or SSI
  file.

## Before you join

- **You need your own copy of the game data.** The host never sends the base
  game. If the host uses an edition you also have installed, NNBuild selects
  it for you. If you do not have it, the join stops and the log says
  `The server uses different base game data`.
- **Use the same NNBuild version as the host.** If the versions differ, the
  game stops with `The server runs another version of NNBuild.`,
  `The server runs an older version of NNBuild.` or
  `You cannot play with different versions of NNBuild!`. Releases before
  1.0.7 use another network protocol than 1.0.7 and later, and cannot play
  with them at all; no two of 1.0.7 to 1.0.12 can play together either.
- **Use the 64-bit build unless your computer cannot run it.** 32-bit and
  64-bit builds play together. See
  [32-bit and 64-bit builds](#32-bit-and-64-bit-builds).
- **Tell NNBuild which lobby server to use**, if you want a server list. See
  the next section.

## Watch a live match

In **Multiplayer**, switch **Spectator** to **On**, then join by address
or select a server in the browser in games that offer one. On Build247,
choose **Watch** on the game's card. Use the same game, edition, NNBuild
version and mods as the server.

You can also open a match directly from the command line.

```sh
nnbuild --game duke --spectator 127.0.0.1:23513
nnbuild --game sw --spectator 127.0.0.1:23514
```

To run a second copy on the same Windows PC, add `-noinstancechecking`
to skip the startup question. Give each copy a separate working directory
and use `-usecwd` to keep its settings and logs separate.

From the main menu, open the console and enter `spectate host:port`.
Exit any current match first.

- **Left** and **Right** switch views. **Space** or **K** advances to
  the next player. On a touchscreen use **Prev** and **Next**.
- **Tab** hides or shows the live bar. **Esc** or **Leave** returns to the menu.
- A spectator can wait in an empty room. The view follows new levels and
  switches to an active player if the one being watched leaves.

Spectators have their own limit equal to the number of playable places.
They have no character, input, score or vote. A full player list still
allows spectators. Password-protected Redneck Rampage matches reject
spectators.

## Choose a lobby server

NNBuild asks one lobby server for the list of matches. Until you change it,
that is the public lobby, `nnb.ms.nukemnet.com`, so the list works without any
setup. The matches on it whose port is open are also shown among
[NukemNet's game rooms](https://nukemnet.com/rooms).

The address is the console setting `cl_masterserver`. To use another lobby,
for example one your community runs:

1. Open the in-game console.
2. Type the setting and the lobby's address:

   ```text
   cl_masterserver lobby.example.org
   ```

   Add a port if the lobby does not use the standard one, for example
   `lobby.example.org:23600`. The standard port is 23519.

The address is saved with your other settings. More about lobbies is on the
[lobby server](lobby-server.md) page.

## Join from the menu

1. Choose **MULTIPLAYER** in the main menu. The **NETWORK GAME** screen opens
   with **PLAYER SETUP**, **JOIN GAME** and **HOST GAME**.
2. Choose **JOIN GAME**. NNBuild asks the lobby server for its list and shows
   up to 9 matches. The bottom of the screen shows which lobby was asked, as
   `Masterserver:` followed by its address.
3. Move to a match and press Enter. **ROOM DETAILS** shows everything the
   match says about itself (below), with its ping and its addresses.
4. Choose **Join this game**, or **Back to the list**.

Each row shows the server's name, the player and slot numbers the server
reported, its ping, the map and the kind of match. The ping is the time the
host took to answer on its game port, the way the match will be played: `...`
while it is asked, `--` when it did not answer. In a browser it is measured
over the connection a browser player uses. Under the list, the match the cursor
is on is described in full:

| Line | Example |
| --- | --- |
| The game data and the program hosting it | `Duke Nukem 3D Shareware 1.3D - nnbuild 1.0.3` |
| The kind of match and its monsters | `Dukematch - monsters: Come Get Some`, or `no monsters` |
| The map: one of the game's levels, or a map file | `E1L2 Red Light District`, `MYMAP.MAP (user map)` |
| The mods in use, if any | `Mods: mymod.grp; extra.zip` |
| The address | `203.0.113.10:23513`; `+v6` after it means the match also has an IPv6 address, `v6` that it has only one |

A match hosted by a release before 1.0.4, or listed by a lobby that old, shows
only its name, players, map and address.

The list is fetched in the background. While NNBuild waits for the lobby, the
screen shows `Asking the masterserver...` and the menu keeps working.

The list holds matches of the game you are running. A lobby also lists other
games, for example Shadow Warrior or another edition of Duke Nukem 3D; those
are left out because you could not join them. The player numbers are the
players in the match and the slots it has, so `0/3` is an empty server with
three slots.

### The CONNECTING screen

After you pick a match, the **CONNECTING** screen opens. NNBuild first checks
that the server can be reached, and the game keeps running while it does:

- A server can have an IPv4 address, an IPv6 address, or both. NNBuild asks the
  server over **both at the same time**. Each address has its own line, which
  shows `no answer yet` or how long the answer took.
- **IPv6 is preferred.** If the server answers over IPv6, that address is
  used. If it answers over IPv4 first, the IPv6 attempt gets 2.5 more seconds;
  after that IPv4 is used. The screen counts those seconds down.
- When there is no answer after about a second, NNBuild also asks the lobby
  to help it through the host's router. See
  [hole punching](lobby-server.md#hole-punching).
- **CANCEL** stops the attempt and returns to the list. Press Enter, click, or
  press Esc.
- With no answer after 25 seconds, NNBuild returns to the list with a message.

As soon as an address is chosen, NNBuild restarts itself as a player in that
match. The window closes and opens again. This is normal.

Below the matches there are two more entries:

- **Enter address manually...** opens **JOIN BY ADDRESS**. Type the server's
  address, then press Enter. Press Esc to go back. Use this for a match on
  your local network, or for one that is not on the list.

  | What you type | Example | With another port |
  | --- | --- | --- |
  | An IPv4 address | `203.0.113.10` | `203.0.113.10:1337` |
  | An IPv6 address | `2001:db8::10` | `[2001:db8::10]:1337` |
  | A host name | `play.example.org` | `play.example.org:1337` |

  The port is optional: without one, 23513 is used. An IPv6 address needs
  square brackets when a port follows, because the address itself is written
  with colons.

  A typed IPv4 or IPv6 address goes through the **CONNECTING** screen too. A
  typed host name is joined directly, without that screen. Text that cannot
  be an address, such as a port above 65535, is refused on the spot with
  `That is not an address.`
- **Refresh list** asks the lobby again.

The screen can also show these messages:

| Message | Meaning |
| --- | --- |
| `Asking the masterserver...` | The list is being fetched. |
| `Could not reach the masterserver.` | The lobby's address could not be looked up. Check `cl_masterserver`. |
| `No servers advertised.` | The lobby's list is empty, or the lobby did not answer in time. |
| `No answer from <server>.` | You tried to join and the server did not answer within 25 seconds. It is offline, or it cannot be reached from your network. |
| `<server> is full.` | The server answered, and every player slot is taken. |
| `No answer from the server.` | The server answered at first, but the match could not be joined within about 30 seconds. A server that has banned your address behaves like this. NNBuild restarts for this and opens **JOIN GAME** again, without the intro. |
| `Could not find that address.` | The host name you typed is not known to any name server. Check the spelling. |
| `The server runs an older version of NNBuild.` | The server runs a release before 1.0.7, which uses another network protocol. Use the server's version, or ask its owner to update. |
| `The server runs another version of NNBuild.` | The server runs a release whose network protocol differs from yours. |

The host has to run the same NNBuild release as you. An older host does not
answer the question the **CONNECTING** screen asks.

## Join from the command line

Put the network options last. Everything after `--net` belongs to the
connection.

```sh
nnbuild --name DUKEFAN --net /n0 203.0.113.10:23513
```

- `--name` sets your nickname for this run.
- `/n0` followed by an address means "join the match hosted at this address".
- The address can be an IPv4 address, an IPv6 address in square brackets, or a
  host name. Add `:port` when the host does not use port 23513.

```sh
nnbuild --name DUKEFAN --net /n0 play.example.org:23600
nnbuild --name DUKEFAN --net /n0 '[2001:db8::10]:23513'
```

The quotes around the IPv6 address stop the shell from treating the square
brackets as a pattern.

If you run two copies of the game on one computer, give each copy its own
local port with `/p`. The number must be from 1025 to 65534.

```sh
nnbuild --name TESTER --net /p23514 /n0 127.0.0.1:23513
```

While the game waits for the server, the log shows a line every three seconds
(and the startup window, where there is one, shows it in its title):

```text
Waiting for the server - retrying (4)... Cancel to abort
```

A command-line join keeps trying until the server answers or you cancel. It is
safe to start your game before the server is up.

If you have data for more than one game installed, add `--game duke` (or the
name of the game you mean) before `--net`. Without it, NNBuild asks which game
to run when it is started from a terminal, and takes the first game it finds
when it is not. See [First launch](../getting-started/first-launch.md).

## Joining a match that is already running

A host can leave slots open so that players may join at any time. When you
join such a match you see a joining screen instead of the game:

- a status line,
- a progress bar and a percentage,
- two choices, **WAITING** and **CANCEL**.

The status line changes as the join moves forward:

| Status line | What is happening |
| --- | --- |
| `Connecting to game in progress` | The host knows you are there. |
| `Downloading <file> (2 of 3)` | A file you do not have is being sent. |
| `Receiving game state` | The host is sending the running match. |
| `Entering the level` | Everything has arrived. |

To give up, press Esc, or move down to **CANCEL** and press Enter. The game
then closes.

Mod packs are downloaded earlier, before the game window opens. During that
time the same `Downloading` text is written to the log and, where there is a
startup window, shown in its title.

While you receive the running match, the match is paused for everyone. When
you are in, the other players see a short message with your name followed by
`joined`. You appear at one of the map's start points with fresh weapons. Your
score starts at zero, unless you are coming back to a match you left (see
[Leaving and coming back](#leaving-and-coming-back)).

If nothing arrives from the host for 20 seconds, the join stops with
`Timed out joining the game in progress (no data from host).`

The host also gives up on a player whose game needs more than 25 seconds to
load after connecting, and that player then sees the same message. If it
happens to you, join again. The second attempt is usually faster, because your
computer has just read the same files.

If the host has not started the match yet, your game waits with it and enters
the level together with everyone else.

### 32-bit and 64-bit builds

NNBuild comes as a 64-bit build and as a 32-bit build. Since 1.0.16 they play
together in every game: a player of either kind can join a match of either
kind, also while it runs. The running match is sent to a new player in a form
that both kinds read the same way.

- **Use the 64-bit build unless your computer cannot run it.** The
  [Downloads](../downloads.md) page lists the builds.
- The operating system does not matter either. A Windows player can join a
  Linux server, for example.
- Up to 1.0.15, a player could join a running match only with a build of the
  same kind as the host's.

The 32-bit builds are the 32-bit Windows build and the ARMv7 Linux build.
Joining a running match between those two has not been tried.

The same holds whenever your game joins a running match by itself: when you
come back after a lost connection and after the server changed its mod pack.

## Automatic downloads

When you join, the host tells NNBuild which files the match uses. Each
player still needs the correct base game. NNBuild checks the size and
checksum of local files and previously downloaded copies.

For a missing map or mod, the progress display names the file and its source.

1. **Checking NukemNet** means the game is looking up the filename in
   NukemNet's public maps and mods database.
2. **NukemNet** means the game is downloading a candidate archive. NNBuild
   checks the requested file against the host's version before using it.
3. **Game server** means the host is supplying the file. This happens
   automatically if the database is unavailable, the transfer stalls or
   none of the versions match. The percentage restarts for the new source.

Downloads go into `netcache` under the game's working folder. On Linux and
macOS that is normally `~/.config/nnbuild` unless you use `-usecwd`. You can
keep your own map with the same name. The match uses the verified copy,
and your original stays in place. In a browser the cache lives in the game's
virtual filesystem.

Duke Nukem 3D and its related games can also find files in subfolders.
A map bundle can include a map hack (`.mhk`), music and art such as
`arena_00.art`. Hosts running other games can offer extra files with
`--netfile`.

## Leaving and coming back

To leave, quit the game in the usual way. The other players see your name
followed by `is history!`. You can join the same server again later. After a
normal quit you start again with a score of zero.

If you did not mean to leave, the host keeps your score for you. It saves
your frags, suicides and deaths when it removes you for one of these reasons:

- your connection went silent, for example after a crash or a network
  failure. The host frees the slot of a player it has not heard from for five
  seconds;
- you started the game again and connected before the host had noticed that
  you were gone. The host then drops the old connection and lets you in;
- you were removed by the lag countdown or vote;
- your game restarted itself because it could not be brought back in sync;
- you were kicked.

To come back, join the same server again. If the match is still running, your
score is restored a moment after you appear.

- The host recognises you by a player ID, not by your nickname. NNBuild
  creates the ID the first time it runs and keeps it in your settings file.
  Someone who copies your name does not get your score.
- Scores are kept for the current match only. When the host starts a new game
  or changes the level, saved scores are discarded.
- If you delete your settings file you get a new ID, and the host treats you
  as a new player.

Coming back needs a host that lets players join a running match. Matches
started from the **HOST GAME** menu allow it.

## When a player lags

Matches run in **async** mode unless the host chose otherwise: the host never
waits for a slow player, so the match does not stop. A lagging player's own
moves still show at once on its own screen, but reach the others late. See
[Async and lockstep](hosting.md#async-and-lockstep).

If you return from a minimized window or a background tab, your game
resumes at the latest available match state. On older servers, catching
up can take longer. A progress bar shows how much remains and estimates
the time once there is enough progress to measure it.

Some browsers freeze a hidden tab and close its connection. When that
happens during a match, NNBuild tries to rejoin the server when you return.
The usual admission rules apply, including available slots.

A host can run the match in **lockstep** instead (`--lockstep`): the game
moves forward only when it has every player's input for the next moment. If
one player's input stops arriving, everyone would wait. NNBuild limits that
wait.

After half a second without progress, every player sees:

```text
WAITING FOR PLAYERS
DUKEFAN is lagging
Continuing in 30...
```

The countdown starts at 30 seconds.

- If you are not the one lagging, you also see `Press F9 to vote to drop`.
  Press F9 to vote. The line changes to `Vote to drop cast`.
- If you are the one lagging, you see `Reconnect or you will be dropped`.

The lagging player is removed when the countdown reaches zero, or earlier when
enough players have voted. The host counts the players who are not lagging,
leaving itself out, and removes the lagging player once the votes reach half
of that number. In a match with only two players, only the countdown applies.

A player whose connection goes completely silent is removed after five
seconds, without a vote.

If the lagging player catches up, the message disappears and the match
continues. A removed player can join again, as described above.

In async mode there is no countdown, because the match never stops for a
slow player.

## When your game loses sync

Every copy of the game must stay the same as the host's. Since 1.0.40 the host
sends every player its match about ten times a second, and your game takes it
over while you play, whether anything was wrong or not. If your copy had
drifted away, it is the host's again a tenth of a second later. There is no
message and nothing for you to do; at most a thing jumps to a slightly
different place.

The same happens when your computer cannot keep up with the match: your game
jumps to the host's newest match instead of falling behind.

This works in every game, wherever the match has a host. In a
[peer-to-peer match](hosting.md#peer-to-peer-mode) there is no host whose game
could be taken over, and a game that loses sync there behaves as it did before
1.0.39. A host can also turn the stream off (`--staterate 0`): your game is
then sent the host's match only when it is found to differ, as in 1.0.39. You
may see one long frame when that happens.

### Shots and your connection

Weapons that hit at once are tried against where the other players were when
**you** saw them, so aim at what you see: you no longer have to aim ahead of a
running player by a distance that depends on your connection. Things that fly
(rockets, grenades) still have to be led. See
[What you aim at is what you hit](how-it-works.md#what-you-aim-at-is-what-you-hit).

In Duke Nukem 3D and Ion Fury there is one more step behind this. If the
host's match cannot be used three times in a row, you see:

```text
LOST SYNC WITH HOST (...)
The game desynchronized.
Reconnecting...
```

After about two seconds your game restarts itself with the same launch options
and joins the match again. Your score is restored in the same way as after
leaving and coming back. This needs a host that lets players join a running
match. If the restart fails, the game closes with
`Reconnect after desync failed; please rejoin.`

In the other games the `OUT OF SYNC` message of earlier versions shows in
that case, and goes away when a later copy of the host's match can be used.

[How multiplayer works](how-it-works.md#the-hosts-game-is-the-truth) explains
more.

## When the server changes its mod pack

A server can switch to another mod pack while players are connected. Every
game must then load the new pack from the start, so the match begins again
and your game follows by itself:

1. Your game stops for about two seconds.
2. It restarts itself with the same launch options and connects to the server
   again. The window closes and opens again.
3. If you do not have the new pack, it is downloaded and kept in your
   download cache.
4. You see the joining screen, and then you are in the new match.

You do not need to do anything. Scores start at zero for everyone, because
this is a new match.

The log shows `Reconnecting to load the server's selected pack` when this
happens. A server that rotates maps may do it several times in an evening,
each time the rotation moves to a level from another pack.

## Player options

Open **MULTIPLAYER**, then **PLAYER SETUP**. The screen has these entries:
**Name**, **Color**, **Team**, **Skin**, **Auto aim**, **Mouse aim**, **Switch
weapons on pickup**, **Switch weapons when empty** and **Multiplayer macros**.

You can also set the first four from the console or at launch:

| Option | Console | Launch option |
| --- | --- | --- |
| Name | `name DUKEFAN` | `--name DUKEFAN` |
| Colour | `color <palette number>` | `--color <colour>` |
| Team | `team <0-3>` | |
| Skin | `skin <name or number>` | `--skin <name or number>` |

- **Name.** A name is cut to 10 characters and is shown in capital letters.
- **Colour.** `--color` takes one of `brown`, `gray`, `purple`, `red`,
  `yellow`, `olive`, `green`, `blue`, or a value such as `#2050e0`, which
  picks the closest of those eight.
- **Team.** The teams are Blue (0), Red (1), Green (2) and Gray (3).
- **Skin.** See below.

### Skins

Open **Multiplayer → Player Setup → Skin**. In PowerSlave the **Skin**
row is directly in **Multiplayer**. Use the left and right arrows to
preview a choice. In Shadow Warrior, one step right from Lo Wang selects
Ninja. **Color** has its own slider. You can switch during a match.

The console command `listskins` shows names and numbers for the loaded
game data. An asterisk marks your selection. Use quotes for multiword
names, or replace spaces with hyphens. To restore your regular player
use `skin default`.

```text
listskins
skin Babe
skin "Girl Ninja"
skin default
```

You can also select a character at launch.

```sh
nnbuild --game sw --skin "Wash Babe"
nnbuild --game blood --skin "Axe Zombie"
nnbuild --game duke --skin pigcop --net /n0 203.0.113.10:23513
```

Each client uses its own game data. For example, Shadow Warrior
shareware has **Babe** and **Wash Babe**. The full game also has
**Girl Ninja**, **Guardian**, **Ripper**, **Car Babe**, **Mechanic** and
**Sailor**. Parental lock hides the civilian choices. A client missing
required frames shows the regular player. You can use these characters
on a server with custom skin files disabled.

| Game | Built-in enemies and characters, depending on edition |
| --- | --- |
| Duke Nukem 3D and World Tour | Assault Trooper, Assault Captain, Octabrain, Assault Commander, Enforcer, Pig Cop, Alien Beast |
| Ion Fury and Aftershock | Cultist, Shotgunner, Greater Cultist, Deacon, Wenteko, Mutant, GDF Mutant |
| NAM and NAPALM | Rifleman, Guerrilla |
| WWII GI | Rifleman, Officer, Captain, SS Trooper, SS Officer |
| Shadow Warrior | Ninja, Girl Ninja, Coolie, Coolie Ghost, Guardian, Ripper, Ripper 2, Hornet, Eel, Bunny, Babe, Wash Babe, Car Babe, Mechanic, Sailor |
| Blood | Cultist, Fanatic, Axe Zombie, Butcher, Gargoyle, Phantasm, Hell Hound, Hand, Brown Spider, Red Spider, Black Spider, Gill Beast, Bone Eel, Bat, Rat |
| Blood with Plasma Pak | Also Tesla Cultist, TNT Cultist, Beast, Beast Cultist and Tiny Caleb |
| Redneck Rampage | Billy Ray, Coot, Sheriff, Vixen, Dog, Minion, Pig. Rides Again also has Biker, Cheer and Rabbit. |
| PowerSlave / Exhumed | Anubis, Mummy, Lion, Roach, Lava Man, Spider, Wasp, Fish, Rat |

Skin numbers belong to a game. Duke retains the original numbers 1
through 7 in the order shown above. Lo Wang (8) and Shelly (9) are
crossplay profiles requiring the corresponding game's data.

A skin changes how others see your player. It keeps your collision
size and abilities. When an actor lacks a pose, NNBuild uses its closest
matching art. For example, Shadow Warrior's stationary women use their
own attack pictures and a falling animation made from the idle picture.

### Custom player skins

All games can use Shadow Warrior player ART packs with optional voices.
Players with the same pack installed see your character and hear its
recordings. Other players see and hear the usual character for the game.
The server sends only a pack identifier. It never uploads your recordings
or downloads files from another player. The host can disable custom skins
and voices together with `sv_allow_custom_skins 0`.

1. Open multiplayer player settings and choose **Import skin**.
   In PowerSlave, scroll down on **Multiplayer**.
2. Select your skin ZIP, player ART, or edited template BMP. You can also
   drag the file into a running game or choose **Player skins and settings
   → Import skin** below the web game.
3. The game installs and selects the pack without disconnecting. Use the
   **Skin** or **Custom Skin** row to switch back. In a browser, import
   once for each game and edition you play on that device.

Desktop players can also copy a ZIP or ART into the `skins` directory
before launching NNBuild. These commands show the available packs,
select an installed pack and return to the original player art.

```text
listskins
skin AKAGEPRE
skin default
```

Use `skin default` to restore the game's player art and sounds. To check
your appearance, use the game's third-person view where available.
Skins leave weapon sounds, hit detection, movement and the first-person
weapon unchanged.

Packs use the five-direction Shadow Warrior player layout with a standing
frame at tile 1094. A ZIP can contain the ART in a subfolder. If the
colors look wrong in another game, put your own Shadow Warrior `SW.GRP`
or `PALETTE.DAT` in `skins`. In a browser, choose **Import colors from
SW.GRP**. Only the 768 palette bytes are kept. A palette inside the pack
takes priority.

### Make a skin

Open **Multiplayer → Player Setup → New skin template**. In PowerSlave,
scroll down on **Multiplayer**. NNBuild selects the new pack immediately
and prints its location in the console. The button picks a fresh name
such as `MySkin2` if `MySkin` already exists. The browser also downloads
a ZIP. Extract the ZIP and open the sprite sheet in a pixel editor.

For a specific name, type `skintemplate Pilot` in the console or run
`nnbuild --skin-template Pilot` from the directory containing `skins/`.
The command-line tool works without any game data.

1. Edit `Sprites.bmp`. The included `README.txt` lists the poses and
   directions. Keep the 624 × 576 sheet, 48 × 64 cells, a maximum of
   255 colors, and pure magenta for transparency. Save as an uncompressed
   24-bit or 32-bit BMP.
2. Choose **Import skin** and select that BMP or the ZIP containing the
   updated `Sprites.bmp`. The game uses the edited sheet even if the
   archive also contains the original ART. It keeps existing packs intact.
3. Give your friends the same file to import. At a command line you can
   also pack `skins/Pilot/Sprites.bmp` with `nnbuild --skin-pack Pilot`.
   Move the previous `skins/Pilot.zip` aside before running the command.

Build ART editors can work directly with the supplied ART and
`PALETTE.DAT`. Include both files in the ZIP if you take that route.

### Give a skin a voice

To turn player quips and taunts on or off, use **One-liners** just below
**Skin** in Player Setup. In PowerSlave you can also get there from
**Multiplayer**. This changes what you hear from all players, including
those with the default skin. Pain, exertion and death sounds still play.
One-liners are on by default. A skin that disables them stays quiet.

1. Open a skin template. In a browser, unzip the downloaded template first.
2. Add recordings to `sounds/`. For example, use `pain.wav` for taking a hit
   and `oneliner.wav` for a spoken quip. To give an event several takes,
   add `pain2.wav`, `pain3.wav` and so on. NNBuild cycles through them.
3. In `voice.ini` beside the artwork, keep `OneLiners=on` for quips or set
   `OneLiners=off` to silence character one-liners and taunts. This works
   even with no recordings. Pain, exertion and death sounds still play.
4. ZIP the whole folder and choose **Import skin**. Importing the BMP or
   ART alone leaves the voice behind. On desktop you can also use
   `nnbuild --skin-pack Pilot` for a template in `skins/Pilot/`.
   Share the updated ZIP with other players, even if only the voice changed.

| Filename | When the game plays it |
| --- | --- |
| `pain.wav` | Injury |
| `death.wav` | Death |
| `grunt.wav` | Exertion or a short grunt |
| `jump.wav` | Jump, falling back to `grunt.wav` |
| `land.wav` | Landing |
| `fall.wav` | Falling scream, falling back to `death.wav` |
| `gasp.wav` | Breathing or surfacing |
| `yell.wav` | Battle cry |
| `oneliner.wav` | A quip or taunt when one-liners are enabled |

A skin replaces only sounds its game already plays. Missing recordings
use the usual game sounds. Game voice settings still apply. The switch
leaves announcers, map ambience, written chat and RTS soundboards alone.

Use uncompressed PCM WAV, 8 or 16 bits, mono or stereo at 8–48 kHz.
Stereo recordings mix down to mono so the sound follows the player.
Keep each recording within 10 seconds and 2 MiB. A pack can include
64 recordings and up to 8 MiB of voice files, within the 16 MiB ZIP
import limit. Single-block PCM VOC files and common Shadow Warrior
voice names such as `SWPAIN03.VOC` also work. In older ART packs the
recordings can sit next to the ART in its own folder or ZIP.

Use `listskins` in the console to check for `custom voice` or
`one-liners off` next to a skin.

### Bring your settings

Drop a `.cfg` or `.ini` into the game, or choose **Load config** in
Settings. Build247 also offers a **Settings** button by each game.
It can stage a profile and several skins in your browser and launch the
game at its settings screen. Config files are limited to 256 KB. NNBuild
reads supported player names, game-function bindings, mouse, controller,
aiming and movement preferences. It ignores unrelated fields, aliases
and console commands.

On an Android tablet, leave **Android touchpad** on **Auto** for ordinary
screen-relative input. If your keyboard cover sends rotated relative
movement only while the pointer is locked, try **Swap X and Y** or the
rotation for that device. The setting affects aiming with a mouse or
touchpad. Touch sticks keep their own orientation.

## Optional settings for your own game

- **Zero ping** enables all three types of prediction by default in every
  game. Starting without a flag gives the same settings as `--zeroping=all`.
  The host still decides the outcome of the match.

  - **Hitscan** shows your weapon firing and the impact of a pistol,
    shotgun or chaingun shot as soon as you press fire.
  - **Projectiles** such as rockets, grenades and fireballs leave your weapon
    immediately. The host compensates for the time your shot spent in transit.
    The host controls this setting for the match.
  - **Environment** predicts the result of pressing a switch, opening a
    door, using a lift, picking up an item or hitting an enemy. Your game
    reconciles those effects with the host's next update.

  To switch off zero ping on your computer, use `--zeroping=off` or `-zp=off`.

  ```sh
  nnbuild --zeroping=off --net /n0 203.0.113.10:23513
  ```

  Hosts can choose the previous default with `--zeroping=hitscan` or
  combine fields with `,` or `+`, as in `--zeroping=hitscan,projectiles`.
  Environment prediction applies when the host or the player enables it.
  A player's `off` always disables local zero ping, even on a host using `all`.

  Running ahead takes some of your computer's time (at most 15%), more in Ion
  Fury, whose scripts are slow to run.

- `cl_preferipv6` decides which address wins when a listed server answers
  over both IPv6 and IPv4. With `1`, the default, IPv6 wins and is given a
  moment to answer. With `0`, the first answer wins.

## The player list

Hold **Backslash** (`\`) during a match to see the list of players. Let go
of the key to hide it. It works the same way in every game NNBuild runs:
Duke Nukem 3D and its family, Shadow Warrior, Blood, Redneck Rampage and
Exhumed.

Each row shows the player's number in the list, the name in the player's
colour, the score, and the ping: the time a message takes from the host to
the player and back, in milliseconds. The host's row says `HOST` there.

| Kind of match | Columns between the name and the ping |
| --- | --- |
| Deathmatch (Dukematch, WangBang, Bloodbath, Redneckmatch) | Frags, deaths, and the nemesis: the player who has killed this one most often, `Themself!` if this player died by their own hand more often, or `Nobody` |
| Co-operative | Health and armor, and what the game keeps for each player: kills and deaths and the items carried (Duke Nukem 3D, Redneck Rampage), or the secrets found (Shadow Warrior). A line under the list shows the kills and secrets of the whole team where the game counts them for the team (Shadow Warrior, Blood). |
| Exhumed | Score and health. In Team Deathmatch, the letter beside each name shows the team. |

- A server that does not play (a dedicated server, or a host started with
  `--headless`) is not in the list.
- Free slots that nobody has taken yet are not in the list.
- Computer players show `BOT` in the ping column.
- A player who left keeps their row and last score, marked `LEFT` or `N/A`
  in the ping column.
- In single player the key does nothing.
- To use another key, change **Show Scoreboard** in the game's controls menu.
  Exhumed has no controls menu: type `bind <key> gamefunc_Show_Scoreboard` in
  its console instead.

The list only shows what your own game already knows. Looking at it changes
nothing in the match.

## Chat commands

Press **T** to chat. Long lines wrap as you type. Press **Shift+Enter**
to start another line in the same message, **Enter** to send the whole
message, or **Esc** to cancel. Use Up and Down to move between rows,
and Ctrl+Home or Ctrl+End to jump to the beginning or end of the draft.

The following editing shortcuts also work in the
[in-game console](../reference/console-commands.md#how-to-enter-commands).

| Keys | Action |
| --- | --- |
| Left and Right | Move the cursor one character |
| Ctrl+Left and Ctrl+Right | Move one word |
| Home and End | Jump to the start or end of the line |
| Shift with any of the moves above | Select or extend a selection |
| Ctrl+A | Select the whole message or command |
| Ctrl+C, Ctrl+X, Ctrl+V | Copy, cut and paste using your clipboard |

On macOS you can use Command for clipboard shortcuts. Chat preserves
line breaks when you paste. The console takes only the first line.
Both accept printable ASCII text up to the game's length limit.
Pasting never sends a message or runs a command.

Some servers run scripts that answer commands typed in the chat box. A message
that starts with `!` is such a command, for example `!rules`. Chat turns line
breaks in a command into spaces and sends it only to the server. Only you
see the answer. If the server has no such command, you get
`Unknown server command.`

## Other games

NNBuild can also run Shadow Warrior, Blood, Redneck Rampage and Exhumed
(PowerSlave). Each has its own runtime, and the online features differ. "No"
means the code of that runtime does not contain the feature.

| Feature | Duke Nukem 3D family | Shadow Warrior | Blood | Redneck Rampage | Exhumed |
| --- | --- | --- | --- | --- | --- |
| [Bots](bots.md) | Yes | Yes | Yes | Yes | Yes |
| Server list in the game | **JOIN GAME** | **Multiplayer → Browse Servers** | **Multiplayer → Browse Servers** | **Multiplayer → Join Game** | **Multiplayer** |
| Join by address at launch | `--net /n0 <address>` | `--net /n0 <address>` | `--client <host>`, with `--port <port>` if needed | `--connect <address>` | `--net /n0 <address>` |
| Join the first match on a lobby with `--joinlobby <lobby>` | No | Yes | Yes | Yes | Yes |
| Join a running match | Yes | Yes, if the host allows it with `--latejoin` or `--startnow` and has a free slot | Yes, if the host allows it with `--latejoin` or `--startnow` and has a free slot | Yes, on a host accepting new players | Yes, if the host allows it with `--latejoin` and has a free slot |
| Come back with your score | Yes, except after a normal quit | No. You can come back, as a new player. | No. You can come back, as a new player. | No | Yes, into the slot you left |
| Files sent to you | Mod packs and custom maps, checked against what you have | Files the host names with `--netfile`, and the custom map | Files the host names with `--netfile`, and the custom map | Files the host names with `--netfile`, and the custom map | Files the host names with `--netfile`, and the custom map |
| Lag countdown and F9 vote | Yes | No | No | No | No. A silent player is removed after 12 seconds. |
| Brought back in sync by the host, and to the present when far behind | Yes | Yes | Yes | Yes | Yes |
| [Built-in enemy skins](#skins) | Yes | Yes | Yes | Yes | Yes |
| [Custom player skins](#custom-player-skins) | Yes | Yes | Yes | Yes | Yes |
| Own shots shown at once (`--zeroping`) | Yes | Yes | Yes | Yes | Yes |
| Projectiles and what you do to the world shown at once (`--zeroping=all`) | Yes | Yes | Yes | Yes | Yes |
| [Player list](#the-player-list) on Backslash | Yes | Yes | Yes | Yes | Yes |
