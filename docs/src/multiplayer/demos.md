# Demos and live streaming

A **demo** is a recording of a match in a small `.dmo` file. It is not a video:
the game plays the match again, at your own resolution, and you can look at it
through the eyes of every player. The same player works in all games: Duke
Nukem 3D, Ion Fury, NAM, WWII GI, Shadow Warrior, Blood, Redneck Rampage and
PowerSlave.

A match can also be **streamed while it is played**: viewers open an address, in
NNBuild or in a web browser, and watch a few seconds behind.

## Record a demo

```sh
nnbuild --game duke --record
nnbuild --game sw --record final.dmo
```

`--record` records every match from then on, alone or online, as a player or as
a server. In a running game, type `record` in the console, and `stoprecord` to
end it.

The files go to the folder the game runs in: `demo0001.dmo`, `demo0002.dmo` and
on, or the name you gave. An existing demo is never replaced: the next one is
called `final_2.dmo`.

**Every map is a demo of its own.** When the map changes, the recording goes on
in `demo0001-02.dmo`, `demo0001-03.dmo` and on. When a server changes its mod
pack, a new demo begins as well. Keep the parts of one match beside each other:
the player shows them as one timeline.

**Stopping the program ends the demo properly**, also when a server is stopped
with Ctrl+C or by a service manager (PM2, systemd: SIGINT or SIGTERM). The
program then closes the demo and quits within a moment. Only a crash or a forced
kill (SIGKILL) leaves a demo without its end; it still plays up to where it
stops.

### What is in the file

- The inputs of all players, and the state of the match every four seconds.
  Going to any moment is therefore quick.
- **The maps and mods that were used**: the name, the size and the MD5 of each
  file. Small ones (up to 4 MB each, 8 MB together) are in the demo itself.
- A check value for every step of the game. If what is played ever differs from
  what was recorded, the player puts it right from the next state.

The game's own data is named too, but never put into a demo.

How large a demo is depends on the game and the map. One minute takes about
0.3 to 1 MB in most games, and about 2 MB in Ion Fury.

## Watch a demo

```sh
nnbuild demo0001.dmo
nnbuild --playback demo0001
nnbuild https://example.org/demos/final.dmo
```

The demo knows its game, so you do not have to name it. In a running game use
the console: `demos` lists the demos in the folder and `playdemo 3` plays the
third one. `playdemo` also takes a file name or an address. A demo with other
mods than yours, or of another game, restarts NNBuild with the right ones.

### Maps and mods you do not have

NNBuild gets them by itself, before it starts playing. It looks

1. in the folders of your game,
2. in the demo itself,
3. in NukemNet's database of maps and mods, by MD5.

A file that was downloaded is checked against the demo's MD5 and size and kept
in the folder `demofiles`, apart from your own files. If a file is nowhere to be
found, NNBuild says which one it is.

The game's own data has to be yours already, in the same version. If a demo was
recorded with another version of it (a shareware episode, say), NNBuild says so
at the start, and what you see may jump every few seconds.

### The player

Move the mouse to show the panel at the bottom.

| On the panel | Key | What it does |
| --- | --- | --- |
| The timeline | Home, End | Click or drag it to go to any moment, forwards or backwards. The marks are map changes. |
| `\|<` `>\|` | Page Up, Page Down | The map before, the next map |
| `-10S` `+10S` | Left, Right | Ten seconds back or on |
| `PAUSE` / `PLAY` | Space | Stops and goes on |
| `< 1X >` | Down, Up | Slower or faster: 1/8 to 16 times |
| `< POV >` | K, Shift+K | The next player's view, the one before |
| `SAVE MAP` | M | Saves the map you are watching in the game's folder |
| `EXIT` | Escape | Ends the demo |
| | Tab | Hides the panel and shows it again |
| | `,` `.` | While paused: one step back or on |

A match on a web site is one file for each map. When those files lie side by
side (a live stream and its recording do), the player asks for the last bytes
of each, which say how long it is. It then shows the whole match on one timeline,
with a mark at every map change; going to a moment in another map loads that
map. `|<` and `>|` go from one map to the other there too, and after the end of a
map the next one starts by itself. A demo whose maps are not beside each other
(on NukemNet's demo page, every upload is a file of its own) shows its one map.

In a narrow picture, like the player in a web page, the panel uses shorter words:
`SAVE` for `SAVE MAP`, and a shorter line of keys.

If a file was damaged on its way, the player says so in the console and goes on
at the next whole moment, a few seconds later.

Add `#t=90` to a demo's address to begin 90 seconds into it.

## Stream a match live

```sh
nnbuild --game duke --record --stream-demo https://example.org/live/room1.dmo \
    -dedicated --startnow --net /n0:8
```

`--stream-demo` puts the demo on a web server while the match is being played.
There it is one `.dmo` file that keeps growing, the same file as the recording.
Any player or server can stream. It takes

- an address that accepts `PUT` requests
  ([what the web server has to do](../building/web-demos.md#taking-live-streams)), or
- a file or folder, for a web server on the same computer.

Viewers open the file with NNBuild, like any other demo:

```sh
nnbuild https://example.org/live/room1.dmo
```

They see the match less than ten seconds after it was played. Whoever comes late
does not wait for what was played before: NNBuild reads the end of the file and
begins there. Viewers can go back to any moment since the map began, and **End**
or `>|` brings them to the present again.

When the map or the mods change, the stream goes on in another file beside the
first one: `room1-02.dmo`, `room1-03.dmo` and so on. Viewers go along by
themselves, and the first address leads to the match for as long as it lasts.
After that it plays the first map from its beginning.

| Setting | What it does |
| --- | --- |
| `--stream-delay <seconds>` | Sends everything that much later (up to 3600), so that nobody can use the stream to see where the others are. |
| `NNB_STREAM_AUTH` (environment) | The `Authorization` header for the web server, for example `Bearer abc`. |
| `NNB_STREAM_AUTH_FILE` (environment) | A file that holds it. It is read again for every request. |

Expect 5 to 20 KB a second in most games and about 30 KB a second in Ion Fury,
whatever the number of viewers, because viewers read from the web server and not
from the game.

### Other ways to watch live

- **One connection without an end.** If a server sends a demo as an answer that
  does not stop, NNBuild plays it as it comes, also from one map to the next:
  `nnbuild --playback https://example.org/live/room1`.
- **A recording on your own computer.** Open the `.dmo` file that another NNBuild
  is recording at this moment, and you watch that match live.

## Watch in a web browser

The [web build](../building/web.md) plays demos and live streams too, and starts
right at the first picture. [Demos on a web site](../building/web-demos.md)
explains how to put them on a page.

## Old demos

Demos recorded by earlier releases, and those of the original games, do not play
in the new player. Blood still plays its own `.DEM` files with `demo` in the
console.
