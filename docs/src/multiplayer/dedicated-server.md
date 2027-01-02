# Running a dedicated server

A dedicated server hosts a match and does not play in it. It can run on a
rented machine or a spare computer and stay up while players come and go.

Read [Hosting a match](hosting.md) first. Everything there about slots, ports,
game modes, mods and the lobby list also applies to a dedicated server. This
page adds what is special about a server that runs on its own.

The page describes the Duke Nukem 3D family (Duke Nukem 3D, Duke Nukem 3D:
World Tour, NAM, NAPALM, World War II GI and Ion Fury). See
[Other games](#other-games) at the end for the rest.

## What a dedicated server is

From a folder containing Duke Nukem 3D game data, run

```sh
nnbuild --dedicated
```

The server starts on E1L1 (Hollywood Holocaust) and accepts commands even
when empty. If you specify a starting level, map or map-cycle entry, it
uses your choice.
Once you see `Server console ready`, type `levels` to see the installed
levels and their names. Type `map E1L2` and press Enter to start Red Light
District. The first player will join that map. You can also use
`changelevel 1 2` or load a file with `map maps/arena.map`.

If you have more than one game installed, select one explicitly with
`nnbuild --game duke --dedicated`. Use `help changelevel` to see the
level syntax for the selected game.

With no network arguments, `--dedicated` (short `-dd`) hosts on the default
UDP port 23513. Duke, Shadow Warrior, Blood and PowerSlave use four playable
places. Redneck Rampage uses its normal lobby. A local bot match stays
offline unless you provide network arguments.

With an explicit network configuration, the Duke Nukem 3D family accepts
both `--dedicated` and `--headless` (short `-hl`).

- **The server is headless.** Headless means it has no game window, no graphics and
  no sound, and it does not look for game controllers. It skips the intro. It needs only a
  terminal, so it runs on a machine without a screen and over SSH.
- **The server reads commands from its terminal.** Whatever you type on its
  standard input is run as a console command. This is the admin console.
- **The server does not play.** The host keeps index zero to coordinate the
  match and has no player body. Its index is excluded from the lobby count.
  Use `/n0:9` for eight playable places.
- **Spectators have a separate limit.** A server with eight places can
  accept eight players and eight [spectators](playing-online.md#watch-a-live-match).
  Spectators never hold up a level change or a ready check.

To customize the server and start immediately, give it

- `--startnow`, so that the match starts by itself and players can join at any
  time,
- a game mode and a starting level.

```sh
nnbuild --headless --startnow --name ARENA --coop 1 --volume 1 --level 1 --net /p23513 /n0:9
```

Add `--timelimit 10 --fraglimit 20` before `--net` to finish each
deathmatch at ten minutes or twenty frags, whichever comes first.
The host logs the start of the clock when the first competitor joins.
Players and spectators see the time remaining at the top of the screen.
The [round result](hosting.md#match-limits-and-results) appears on native
and web clients before the next map loads.

As on the hosting page, `--net` and what follows it must come last.

## The admin console

On a Windows desktop, launching a dedicated server from a shortcut or
batch file opens a terminal. On Linux and macOS, launch NNBuild from a
terminal and use that terminal. You do not need to press the in-game
console key. Wait for `Server console ready`. Player chat, join and leave
messages, and command results appear in the terminal.

In a lobby that waits for players you can already run `echo`, `help`
or `quit`. In PowerSlave you can set the first level with `changelevel 2`
while waiting. In Redneck Rampage, choosing a level in an empty lobby keeps
it open for the first player. Messaging commands become available once the
match starts. The server does not queue private messages for future players.

If a launcher supplies a pipe for standard input, send one command per
line through that pipe. Read standard output for live events and replies.
Warnings and errors go to standard error. A Windows service runs outside
the signed-in desktop. For unattended hosts, see
[Control through MCP](#control-through-mcp).

Type a command in the server's terminal and press Enter. The answer is printed
in the same terminal and written to the log.

```text
listplayers
Players:
  1: DUKEFAN  203.0.113.77:23530
```

The dedicated server has no player entry. Before anyone joins, you will
see just the `Players:` heading. The example omits the usual log prefix.

### Send a message

Every dedicated game accepts these commands without a server script.

```text
listplayers
say Next map in one minute
tell 1 Please check your microphone
tell "Player Two" Welcome back
```

`say` sends the message to everyone. `tell` (also called `sayto`) sends it
to one connected player. Use the slot from a fresh `listplayers` result or
the full player name. Capitalization does not matter. Put quotes around
names with spaces. Use the slot for a numeric name or if two names match.
The host cannot be a recipient. An unknown or ambiguous name sends nothing.

Messages can be up to 160 bytes. The server logs commands, including private
messages, so keep secrets out of chat.

A command line can be up to 4096 bytes long. The commands are described
in [Administering a server](server-admin.md).

### Play on your own server

Type `play` in the dedicated terminal to join as a player. You can be the
first player. For example, after starting a Duke server, type these commands
one at a time.

```text
levels
map E1L2
play
```

NNBuild opens a separate game window and connects to the server's own port
with the same game and mods. You take a normal player slot. You can still
type commands in the terminal while playing. Close the game window to leave
the match and keep the server running. The player log is `nnbuild-player.log`.

Both `play` and `spectate` work in all games. They need a desktop on the
server computer. Close the local window before switching roles. If you run
the server over SSH, use the multiplayer menu on your own computer to join.

### Watch the match from the server

Type `spectate` with no arguments in the dedicated terminal. NNBuild starts
a separate window on this computer and connects to the server's own port
as a spectator. The terminal stays interactive.
Use the arrow keys to change players and Esc to close the viewer. You can
also close its window and run `spectate` again. The server keeps running.
The viewer writes its own `nnbuild-spectator.log`.

The viewer needs a desktop, a free spectator slot and a server that accepts
spectators. If the server has no display, run `nnbuild --game duke --spectator host:port`
on your desktop, substituting the game and server address.

### Choose the first map

In the Duke family, put `maplist.txt` in the server's working directory.
For example, to start on a custom map and play Red Light District next,
use this file.

```text
"maps/User Arena.map"
E1L2
E1L3
```

```sh
nnbuild -usecwd --game duke --dedicated --startnow --name ARENA --mapcycle-start 1 --net /p23513 /n0:9
```

`--mapcycle-start 1` loads the first entry and enables sequential rotation.
Entries are numbered from 1, ignoring comments and blank lines. Use
`--mapcycle-start 2` to begin on the second entry. On a running server,
type `mapcycle list`, then `mapcycle start 2` to move there immediately.
`nextmap` advances from the chosen entry.

For a single starting map you can use `-map "maps/User Arena.map"` in
place of `--mapcycle-start 1`. Use one of these options per launch.
Put the accompanying files alongside the map, for example
`maps/User Arena.mid` and `maps/User Arena_00.art`. NNBuild also accepts
`User Arena.art` for one art bank. The host offers these files to joining
players automatically. See [Mods and custom maps](hosting.md#mods-and-custom-maps).

## Custom player skins

All games allow [locally installed player skins](playing-online.md#custom-player-skins)
by default. Type `sv_allow_custom_skins 0` in the server console to turn them
off for everyone in a running match. Use `sv_allow_custom_skins 1` to restore
the players' choices. Allow a few seconds for the change to reach everyone.

The switch applies to imported packs and their voices. Players can
still choose [built-in characters](playing-online.md#skins) from their
game data. Blood's Caleb-only match rule still applies.

To start with custom skins disabled, add `--cmd "sv_allow_custom_skins 0"` for
the Duke family or `-cmd "sv_allow_custom_skins 0"` for Shadow Warrior,
Blood, Redneck Rampage and PowerSlave. Put the option before the network
arguments. The server relays a short identifier for each player's choice.
The policy covers both player artwork and voices. The server needs no skin
files. Players share the ZIP directly with one another outside the game.

## Updating an empty server

Add `--server-auto-update` to a headless server's launch command. For example,
this Duke server checks for a release whenever it starts empty.

```sh
nnbuild --game duke --dedicated --server-auto-update --startnow -name Arena -net /p23513 /n0:9
```

The option works across all games. Leave it out to control updates yourself.
The server skips checks while anyone is connecting, downloading a level,
waiting for a slot or playing. If someone joins during an update download,
the server admits them and retries when empty. An up-to-date server waits
an hour before checking again.

The log shows the new version, a progress bar, percentage, transfer speed
and estimated time remaining. NNBuild verifies the download, replaces the
files and restarts in the original working directory with the original
launch arguments. Save any settings you want to keep in your configuration
or startup commands. A restart starts a new match.

The server needs write access to its installation folder. Servers sharing a
folder take turns installing updates. Each process waits for its own players
to leave before restarting.

## Startup commands

You can give the server console commands to run when it starts. They run in
the order they appear on the command line, as soon as the server is up.

| Option | Meaning |
| --- | --- |
| `--cmd <text>` (short `-c <text>`) | Run this console command. The text may hold several commands, one per line. |
| `--cmd-file <path>` (short `-cf <path>`) | Run the commands in this text file, one per line. |

Both options can be given more than once.

```sh
nnbuild --headless --startnow --name ARENA --coop 1 --volume 1 --level 1 \
  --cmd-file startup.txt --cmd "echo Server ready" \
  --net /p23513 /n0:9
```

In a command file:

- each line is one command,
- empty lines are skipped,
- a line that starts with `#` is a comment,
- spaces and tabs at the start of a line are ignored.

```text
# startup.txt
sv_maprotation 1
fraglimit 20
mapcycle list
```

If the file cannot be read, the server does not start and the log says
`Could not read startup command file`. A command file can be up to 1 MB.

`-c` followed by a space is a startup command. `-c1`, `-c2` and `-c3`, with
the number attached, are the older way to set the game mode. Use `--cmd` and
`--coop` to keep the two apart.

## Server scripts

A server can run a script written in JavaScript or TypeScript, for example to
make timed announcements or to answer chat commands such as `!rules`. Keep the
script outside `autojs` and shared content. Use `--server-js` to allow
command registration and replies on the host.

```sh
nnbuild --headless --startnow --name ARENA --coop 1 --volume 1 --level 1 \
  --server-js admin/server.ts --net /p23513 /n0:9
```

Grant additional access only to trusted scripts. For instance, a map vote
script that reads the host’s map list and executes console commands needs
`--server-js admin/server.ts --js-allow fs-read,console`. See
[Script permissions](../modding/permissions.md) and
[Server scripts](../modding/server-scripts.md).
Scripts run on the servers of the other games too; the command lines are in
[In the other games](../modding/server-scripts.md#in-the-other-games).

## Record and stream the matches

Add `--record` to keep every match as a demo, or `--stream-demo <address>` to let
people watch it live in NNBuild or in a browser. A server records while somebody
plays. See [Demos and live streaming](demos.md).

## Control through MCP

MCP is an open standard that lets an AI assistant operate a program. A server
can offer its console that way.

| Option | Meaning |
| --- | --- |
| `--mcp-http <port>` | Listen for MCP requests at `http://127.0.0.1:<port>/mcp`. Only programs on the same machine can connect. |
| `--mcp-stdio` | Speak MCP on standard input and output. The typed admin console is then not available. |

The tools that matter for a server are `server_status` (role, port, slots and
the list of connected players), `console_execute` (run a console command) and
`console_output` (read recent console messages).

If the environment variable `NNBUILD_MCP_TOKEN` is set, each HTTP request
must carry that value as a bearer token.

[AI assistants and MCP](../editor/ai-and-mcp.md) describes MCP in NNBuild in
full.

## Logs

- The server writes its log to `nnbuild.log` in the folder it runs from.
  The file is started afresh each time the server starts. When the server
  restarts itself for a change of mod pack, it continues the same file.
- The same lines are printed to the terminal, on standard error.
- The answers to console commands appear in both places.

## Run under a process supervisor

A process supervisor starts the server when the machine boots and starts it
again if it stops. This is a sample unit for systemd. It assumes a server
directory prepared as in the [worked example](#worked-example) below, placed
at `/srv/nnbuild`, and a user named `nnbuild` that owns it.

```ini
[Unit]
Description=NNBuild dedicated server
After=network-online.target
Wants=network-online.target

[Service]
User=nnbuild
WorkingDirectory=/srv/nnbuild
ExecStart=/srv/nnbuild/nnbuild -usecwd --game duke --headless --startnow --name "ARENA ONE" --coop 1 --volume 1 --level 1 --cmd-file startup.txt --net /p23513 /n0:9
Restart=on-failure

[Install]
WantedBy=multi-user.target
```

Save it as `/etc/systemd/system/nnbuild.service`, then:

```sh
sudo systemctl daemon-reload
sudo systemctl enable --now nnbuild
journalctl -u nnbuild -f
```

Things to know:

- **There is no keyboard.** A service has no terminal on standard input, so
  you cannot type admin commands. Put the commands the server needs in the
  startup file, use a server script, or add `--mcp-http` and send commands
  through it. If you want to type commands by hand, run the same command line
  inside a terminal multiplexer such as `tmux` or `screen` instead of as a
  service.
- **Name the game.** `--game duke` makes NNBuild run Duke Nukem 3D whatever
  other game data it finds. A server without a terminal is never asked which
  game to run. Without `--game` it runs the first game it finds data for.
- **A change of mod pack restarts the server in place.** On Linux and macOS
  the server replaces itself within the same process, so the supervisor
  notices nothing. On Windows the server starts a new process and the old one
  ends. See
  [Switch mod packs on a live server](server-admin.md#switch-mod-packs-on-a-live-server).
- **Keep the files together.** `-usecwd` keeps the settings file, the ban list
  and the download cache in the working directory instead of the user's
  profile folder.
- **The log goes to the journal.** systemd collects what the server prints.
  The file `nnbuild.log` in the working directory is written as well.

## Worked example

This example goes from an empty directory to a public server for Duke Nukem
3D with 8 player slots, a three-map rotation and an entry on a lobby list.

1. Make a directory for the server and go into it.

   ```sh
   mkdir ~/nnbuild-server
   cd ~/nnbuild-server
   ```

2. Unpack NNBuild into the directory, so that `nnbuild` and the files that
   came with it are there.

3. Copy your game data into the directory.

   ```sh
   cp ~/games/duke3d/DUKE3D.GRP .
   ```

4. Create `maplist.txt` with the levels to rotate through, one per line.

   ```text
   # maplist.txt
   E1L1
   E1L2
   E1L3
   ```

5. Create `startup.txt` with the commands to run at startup.

   ```text
   # startup.txt
   sv_maprotation 1
   fraglimit 20
   mapcycle list
   ```

   `sv_maprotation 1` turns on rotation in order. `fraglimit 20` ends a level
   when someone reaches 20 frags. `mapcycle list` prints the rotation so that
   you can check it in the log.

6. Start the server.

   ```sh
   ./nnbuild -usecwd --game duke --headless --startnow \
     --name "ARENA ONE" --coop 1 --mapcycle-start 1 \
     --advertise lobby.example.org \
     --cmd-file startup.txt \
     --net /p23513 /n0:9
   ```

   | Part | Meaning |
   | --- | --- |
   | `-usecwd` | Keep the settings file, the ban list and downloads in this directory. |
   | `--game duke` | Run Duke Nukem 3D without asking. |
   | `--headless` | Read commands from the terminal. The server runs without a game window or sound. |
   | `--startnow` | Start the match at once and let players join at any time. |
   | `--name "ARENA ONE"` | The server's name, as players see it. At most 10 characters. |
   | `--coop 1` | Dukematch. |
   | `--mapcycle-start 1` | Start on the first entry of `maplist.txt`. |
   | `--advertise lobby.example.org` | Put the server on this lobby's list. Use `nnb.ms.nukemnet.com` for the public one, which also lists it on [NukemNet](https://nukemnet.com/rooms). Leave it out for a server that players reach by address only. |
   | `--cmd-file startup.txt` | Run the startup commands. |
   | `--net /p23513 /n0:9` | Listen on UDP port 23513 with room for eight players and eight spectators. |

7. Check the output. Among the lines you should find:

   ```text
   Headless dedicated server: no video, no sound (terminal only).
   Start-now enabled: match begins immediately, players may join anytime.
   mmulti: bound UDP port 23513 (enet, IPv4+IPv6)
   Map cycle (3, sequential)
   ```

8. Open UDP port 23513 for incoming traffic: in the machine's firewall, and in
   the router if the machine is behind one.

9. Join from another computer, by picking the server in **JOIN GAME** or with:

   ```sh
   nnbuild --name DUKEFAN --net /n0 203.0.113.10:23513
   ```

   Then type `listplayers` in the server's terminal to see the new player.

With the public lobby, the output also says whether players can reach the port:
`advertise: listed.` or what is missing. See
[The public lobby](lobby-server.md#the-public-lobby).

To use your own lobby instead of someone else's, see
[The lobby server](lobby-server.md).

## Stop the server

Type `quit` (or `exit`) in the admin console. The server tells the lobby that
it is going away and then ends. It can take several seconds.

The players are not told that a dedicated server has stopped. Their games
stop moving forward, and each player has to leave by hand. A host that also
plays is different: when it quits, the other players' games close with
`Host has terminated the game.`

If the server is ended in another way, for example by a supervisor, its lobby
entry may stay on the list until it expires, 30 seconds after the last update.

## Other games

- **Exhumed.** `--headless` or `--dedicated` starts a server without a game window.
  It reads console commands from its terminal. It starts
  the match by itself once enough players are connected. `--nplayers <n>` sets
  that number (2 if you do not say), and `--wait` turns the automatic start
  off. The console command `say <text>` sends a chat message to the players,
  and `changelevel <level>` takes every player to that level. Its own player
  only watches: it cannot be seen, hit or touched, it sets nothing off,
  monsters never go after it, and the score bar leaves it out.
- **Redneck Rampage.** `--headless` or `--dedicated` starts a server that
  waits in the pre-game lobby. It starts the match by itself once
  enough players are connected. `--nplayers <n>` sets that number (2 if you do
  not say), and `--wait` turns the automatic start off. Its own player only
  watches: it cannot be seen, hit or touched, aiming at it shows no name,
  monsters never go after it, and the map and the frag bar leave it out.
- **Blood.** `--headless` or `--dedicated` opens no game window, draws nothing and
  plays no sound. Together with `-server <players> --startnow` it is a server
  that starts a match alone and takes players at any time. The server
  has no player body. It accepts console commands from its terminal. See
  [Blood](../games/blood.md#joining-a-running-match).
- **Shadow Warrior.** It accepts `--headless` and `--dedicated` and then opens
  no game window. With `--startnow` it starts the match alone and takes players at
  any time. Use `/n0:5` for four shareware players and a headless host.
  The console command `changelevel <level>` takes every player to
  that level.

Every one of these servers can run a [server script](../modding/server-scripts.md#in-the-other-games).

The admin commands in [Administering a server](server-admin.md) belong to the
Duke Nukem 3D family.
