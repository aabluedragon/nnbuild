# Web build

NNBuild can be built as a web page: the program becomes WebAssembly and runs
Duke Nukem 3D, Ion Fury, Shadow Warrior, Blood, Redneck Rampage or PowerSlave
(Exhumed) in a browser, with nothing to install. This build is
experimental. It is not part of the releases; you build and host it yourself.

## What works

- **Duke Nukem 3D** with your own `DUKE3D.GRP`. The file of the shareware
  episode works, and so do the full versions.
- **Ion Fury** with your own `fury.grp`, on Duke's page and program. The game
  comes as two different `fury.grp` files, and the page has an entry for each:
  `?game=ionfury` (or a folder named `ionfury`) for Ion Fury: Aftershock, and
  `?game=ionfury-base` (or a folder named `ionfury-base`) for Ion Fury without
  the expansion (1.0.33 or later). Each tells a player who gives it the other
  one's file where it plays. A new
  game, walking, fighting, sound, and joining a running match have been
  tried (1.0.13 or later: earlier web builds crashed on the first Ogg Vorbis
  sound and loading a running match's state).
- **Shadow Warrior** with your own `SW.GRP`, as a program of its own on a page
  of its own (see [One page for each game](#one-page-for-each-game)). The
  shareware file (1.2) has been tried: menus, a new game, walking, fighting,
  sound, settings, saved games, full screen and joining a match all work.
  The full version has not been tried.
- **Blood** with your own Blood files (`BLOOD.RFF` and the files beside it:
  see [Hosting it](#hosting-it)), and **Redneck Rampage** with your own
  `REDNECK.GRP`, each as a program of its own. The shareware version of Blood
  (1.11) and the demo of Redneck Rampage have been tried: menus, a new game,
  walking, fighting, sound, settings, saved games, full screen, and joining a
  match, also one that is already running. The full versions have not been
  tried.
- **PowerSlave (Exhumed)** with your own `STUFF.DAT`, as a program of its own.
  The music (`Track02.ogg` to `Track19.ogg`) and the opening film (`BOOK.MOV`)
  are files beside it: choose them together with `STUFF.DAT`, or play
  without. The North American demo has been tried: the logos and the film,
  menus, a new game, the training level, walking, sound, music, settings,
  saved games, and joining a match, also one that is already running. The
  full version has not been tried. Tap menu rows directly or use the on-screen arrows.
- **Joining a multiplayer match** that a desktop build hosts. In Blood and
  Shadow Warrior, choose **Browse Servers** or **Join by Address** from the
  **Multiplayer** menu. Links using `?join=<address>` can open a match
  directly, including in Redneck Rampage and PowerSlave. See
  [Players in a web browser](../multiplayer/web-players.md).
- **Video rendering.** The 32-bit and 64-bit web builds start in Software.
  Polymost uses WebGL 2 when selected. The browser falls back to Software
  if WebGL 2 cannot start.
  The **Renderer** setting offers **GPU (Polymost)** and **Software**. In
  Ion Fury and Duke Nukem 3D, it is under **Options → Video Setup**. In
  Shadow Warrior it is under **Options → Screen Menu**. Blood and Redneck
  Rampage list it under **Video Mode**. The browser saves your choice.
- **Sound and music.**
- **Saved games and settings.** They are kept in the browser (IndexedDB) and
  are there again on the next visit. The games write their settings when
  they quit, and a browser tab is closed, never quit, so in the browser they
  write them as you change them: as you leave each menu screen, a moment
  after each key, click or touch while a menu is up, and when the page is
  hidden. Since 1.0.37 this covers every game, with Duke Nukem 3D's and Ion
  Fury's keys, mouse and sound settings.
- **Keyboard and mouse**, and full screen: from the page's **Full screen**
  button, or with **FULLSCREEN** in the game's VIDEO SETUP, which does the
  same. In Chrome and Edge, <kbd>Esc</kbd> still opens the game's menu while
  the page is full screen; hold it down to leave full screen.
- **Smooth frames.** The game draws one picture each time the browser is
  about to show one, so as many as the screen shows, up to 240 a second by
  default. **FRAME RATE** in VIDEO SETUP sets another limit: SCREEN (one for
  each refresh of the screen, however fast), 30 to 360, or NONE (as many as the
  computer can draw; the browser still shows only what the screen can, and it
  is given a moment every 12 ms to show them and to read the keys). On a
  laptop with a 240 Hz screen (Core i7-13700H, Chrome 158) the game draws 240
  frames a second by default and about 1,000 with NONE; before release 1.0.4
  it drew 60. Shadow Warrior has no FRAME RATE entry; it keeps the same
  limit in the console setting `r_maxfps` (for example `?cmd=r_maxfps 0`).
  In headless Chrome without a frame rate limit it draws 239 frames a second
  by default, 60 with `r_maxfps 60` and about 860 to 1,200 with `r_maxfps 0`.
- **Other picture sizes.** The game draws 640×480 unless you pick another
  **RESOLUTION** in VIDEO SETUP; the page scales whatever it draws to fit.

## What is left out

| Left out | Why |
| --- | --- |
| Hosting a match | A web page cannot listen for connections. The web build joins a match from the lobby's list or by address. |
| Polymer | Its desktop OpenGL features are unavailable in WebGL 2. |
| The built-in map editor | The web build is packaged for playing games. |
| Duke Nukem 3D levels and script mods in the Shadow Warrior web build | These features use the Duke Nukem 3D runtime. |
| Browse Servers in Redneck Rampage and PowerSlave | These web builds join by address using `?join=<address>`. |
| The *PowerSlave Exhumed* remaster ([KEX mode](../games/exhumed-powerslave.md#kex-mode)) | It needs levels converted with a script, and the page takes the DOS game's files only. |
| `fetch()` in script mods | The web build has no HTTP client of its own. The call reports an error to the script. |
| FLAC sound and VP8 video | Their libraries are not built for the web yet. The original games do not need them; Ogg Vorbis and module music (Ion Fury's) are included. |

NAM and WWII GI use the same runtime as Duke Nukem 3D: `?game=nam` and
`?game=ww2gi` on Duke's page (its program files) play them, from the
player's own files (they have no shareware data). NAM asks for `NAM.GRP` and
`GAME.CON` together, as its main script is not in the GRP; WWII GI asks for
`WW2GI.GRP`.

The build has been tried in Chrome on Linux, and its touch controls in Chrome's
emulation of phones and tablets; real phones have not been tried yet. The touch
controls are on by default on touch screens, and the button under the picture
turns them on and off. Their stick is a gamepad's left stick (the page adds a
gamepad to the browser's list), so the game's controller settings apply to it.
It stays in its place (a thumb that lands a little outside its rim takes it
too), the speed grows in step with the push, and it is full at nine tenths of
the way to the rim; a push towards one side is full on that side, also a
little off the line. A tap anywhere else, on the picture or the black around
it, fires in gameplay. In menus you can tap entries on the picture or use
the four arrows, **Enter** and **Back** that replace the gameplay controls.
Tap **Chat** in multiplayer or the keyboard icon in a text field to type.
The game and editing controls fit above the phone keyboard. Tap the keyboard
icon again to close it without sending or losing your draft. Tap it to resume.
**Back** changes to **Backspace** while typing. Tap it to erase once or
hold it to keep deleting. In chat, **Enter** sends and **Esc** cancels.
On Android, the touchpad selector below the game can override the automatic
rotation for attached keyboards. A touch on a button or the
stick, or just beside one, is never a tap. The controls fill the black bands
beside the picture and are sized to the height the window shows, so they fit
with the browser's address bar and without it (in an installed web app). Held
sideways, the stick and Fire get the room first, the top rows what is left.
No two groups of buttons ever overlap. Joining a match has been tried over
WebTransport in Chrome 158 and over WebRTC in Chromium 156 (in Electron).

## Building

Install the [Emscripten SDK](https://emscripten.org/docs/getting_started/downloads.html)
and put `emcc` on your `PATH`, or set `EMSDK` to the SDK's folder. Then:

```sh
sh platform/build-web.sh
```

The result is one folder for each game. Duke Nukem 3D is in `dist/web/`:

| File | Size | What it is |
| --- | --- | --- |
| `index.html` | 25 KB | The page |
| `nnbuild.js` | 0.2 MB | The loader that Emscripten writes |
| `nnbuild.wasm` | 6 MB (2 MB when the web server compresses it) | The program, 32-bit |
| `nnbuild64.js`, `nnbuild64.wasm` | the same again | The program, 64-bit |

Shadow Warrior is in `dist/web-sw/`:

| File | Size | What it is |
| --- | --- | --- |
| `index.html` | 25 KB | The same page |
| `voidsw.js` | 0.2 MB | The loader |
| `voidsw.wasm` | 3.9 MB (1.3 MB when compressed) | The program, 32-bit |
| `voidsw64.js`, `voidsw64.wasm` | 0.2 MB, 4 MB (1.4 MB) | The program, 64-bit |

Blood is in `dist/web-blood/`, Redneck Rampage in `dist/web-rr/` and PowerSlave
in `dist/web-exhumed/`:

| File | Size | What it is |
| --- | --- | --- |
| `index.html` | 31 KB | The same page |
| `nblood.js`, `rednukem.js`, `kexhumed.js` | 0.3 MB | The loader |
| `nblood.wasm`, `rednukem.wasm`, `kexhumed.wasm` | 4.4 MB, 4.6 MB, 4.2 MB (1.5 MB, 1.6 MB, 1.5 MB when compressed) | The program, 32-bit |
| `nblood64.js` + `nblood64.wasm`, `rednukem64.js` + `rednukem64.wasm`, `kexhumed64.js` + `kexhumed64.wasm` | the same again | The program, 64-bit |

`WEB_GAMES=duke` (or `sw`, `blood`, `rr`, `exhumed`, or several: `WEB_GAMES="blood rr"`)
builds only those games, `WEB_64=duke` leaves out the other games' 64-bit
builds, `WEB_OBJ=<folder>` puts the object files elsewhere and
`WEB_JOBS=<n>` sets how many compilers run at once. One game alone is also
`make voidsw.js PLATFORM=EMSCRIPTEN` (Shadow Warrior), `make nblood.js
PLATFORM=EMSCRIPTEN` (Blood), `make rednukem.js PLATFORM=EMSCRIPTEN`
(Redneck Rampage) or `make kexhumed.js PLATFORM=EMSCRIPTEN` (PowerSlave); add
`WEB64=1` for the 64-bit build.

The page defaults to 32-bit WebAssembly, including for multiplayer. Either
word size can join a running match on a host of either kind. Use `?bits=64`
to test the optional 64-bit build on a browser that supports Memory64.
Use Emscripten 7.0.1 for this build. The script skips Memory64 on Emscripten
3.x because the bundled SDL audio callbacks truncate 64-bit pointers.
Use a fresh `WEB_OBJ` folder when changing compiler versions.

The script also links the 32-bit objects with JavaScript Promise Integration
(JSPI). Browsers with stack switching load the extra `-jspi.js` and
`-jspi.wasm` pair. Other browsers load the regular Asyncify pair. Publish
the HTML and all its program files together. Set `WEB_JSPI=none` to omit
these additional files, or use `?jspi=0` to test the fallback. The renderer
is a separate choice. Software remains the default with both runtimes.

The script passes its arguments on to `make`. For readable error messages and
stack traces while debugging, add
`WEB_LDFLAGS="-sASSERTIONS=1 --profiling-funcs"`.

## Trying it

Any web server that serves files will do, and no special headers are needed.
To try the build on your own computer:

```sh
python3 -m http.server --directory dist/web 8080
```

Then open <http://localhost:8080> (`dist/web-sw` for Shadow Warrior,
`dist/web-blood` for Blood, `dist/web-rr` for Redneck Rampage,
`dist/web-exhumed` for PowerSlave). The
page asks for your `DUKE3D.GRP`, `SW.GRP`, `REDNECK.GRP` or `STUFF.DAT`; for Blood, choose
all of its files at once (see below). It
keeps the files in the browser, so it asks only once; **Use a different game
file** under the game makes it ask again.

Opening `index.html` straight from the disk does not work: a browser does not
let such a page load the program.

## One page for each game

Every game folder holds the same page, `platform/web/index.html`. All that
differs between the games is a small description near the top of the page's
script (`games`): the game's name, its program, its data file, the folder it
keeps its files in, and the launch options that start it, join a host and run
a console command. The page serves the game that

1. `?game=<name>` names (`duke`, `ionfury`, `ionfury-base`, `nam`, `ww2gi`,
   `sw`, `swinduke`, `blood`, `rr`, `exhumed`), or else
2. a folder in its address is named after (`/duke/`, `/sw/`, `/blood/`,
   `/rr/`, `/exhumed/`), or else
3. the build script marked the copy with (`<html data-game="sw">`).

So a site can serve Duke Nukem 3D at `/duke/` and Shadow Warrior at `/sw/`,
each folder with its own files. Another game is added with a line in that
description and a case in `platform/build-web.sh`.

## Demos

With `?dmo=<address>` a game's page plays a demo or a live stream instead of
starting the game, and `watch.html`, which lies beside the game folders, finds
the right page by itself. See [Demos on a web site](web-demos.md).

## Hosting it

Copy a game folder's five files to a folder of a web site. Serve the page over `https`
if players are to join matches from it: browsers only offer WebTransport to
such pages (a plain `http` page can still join over WebRTC).

- **With the game data on the server:** put a `DUKE3D.GRP` (or `SW.GRP`,
  `REDNECK.GRP`, `STUFF.DAT`) next to the page and the game starts without asking. Blood
  needs more than one file: put `BLOOD.RFF` there with `BLOOD.INI`,
  `GUI.RFF`, `SOUNDS.RFF`, `SURFACE.DAT`, `TABLES.DAT`, `VOXEL.DAT` and the
  art: `SHARE000.ART` for the shareware version, or `TILES000.ART` to
  `TILES017.ART` for the full one (with `CPART07.AR_` and `CPART15.AR_` for
  Cryptic Passage). The page fetches those that are there. The files are
  named in the page's description of the game (`files`). Only do this with data you are allowed
  to give out. The shareware episode comes with its own terms (`LICENSE.DOC`
  in its package), and so does Shadow Warrior's; the full versions may not
  be given out at all.
- **With the player's own files, though the server has data:** `?own=1`
  makes the page ask for the player's files and not load those next to it,
  for a full version or another copy the player owns. It keeps them, the
  settings and the saved games in a browser folder of their own, apart from
  those of the data the site comes with. build247.nukemnet.com's "Your own
  game files" links to its games this way.
- **With the data somewhere else:** `?grp=<address>` names another address
  for the data file (for Blood, the address of `BLOOD.RFF`; the other files
  are fetched from the same folder). The browser's usual rules for loading from another site
  apply.
- **Extra launch options:** `?args=<options>` adds
  [launch options](../reference/command-line.md), separated by spaces. For
  example `?args=--skip-cinema` skips the logos.
- **Console commands:** `?cmd=<command>` runs a console command once the game
  is going; repeat it for more. A command can contain spaces, which an
  `args` word cannot: `?cmd=r_maxfps 0`. (The launch option for this is
  `-cmd` in Shadow Warrior, Blood, Redneck Rampage and PowerSlave.)
- **Environment variables:** `?env=<NAME>=<value>` sets one for the program,
  for tests and debugging; repeat it for more. For example
  `?env=BLOOD_SYNCDUMP=1` makes Blood write the checksums of its state
  (`tests/blood/README.md`).
- **Straight into a match:** `?join=<address>` joins the host at that
  address, for example `?join=203.0.113.10:23513`.
  [Players in a web browser](../multiplayer/web-players.md) has the details.
- **A link back to your site:** the page's header holds the comment
  `<!--site-nav-->`. Replace it with a link of the class `home`, for example
  `<br><a class="home" href="/">All games</a>`, when the page is one of
  several on a site.

## Playing

Click the game to give it the keyboard and the mouse. <kbd>Esc</kbd> opens
the game's menu and gives the mouse back to the browser; click the game again
to go on. The keys are the game's usual ones, and can be changed in its
Options menu.

Some keys belong to the browser and never reach the game, for example
<kbd>Ctrl</kbd>+<kbd>W</kbd> (close the tab) and <kbd>F11</kbd>. Full screen
keeps more of them for the game. Since 1.0.33 no game uses either Ctrl key by
default, so that a player crouching with Ctrl while walking with W does not
close the tab: <kbd>C</kbd> crouches and the left mouse button fires. Keys a
browser kept from an earlier visit move the same way once, unless the player
had changed them (`source/glue/nnbwebkeys.h`).

When joining, the page shows the current transport, queue position,
file download progress and match synchronization until the first view of
the level. **Cancel** or **Leave queue** takes you back to the menu.

Use **Player skins** below the canvas to add or remove a
[custom player pack](../multiplayer/playing-online.md#custom-player-skins).
The browser checks the ART using the same reader as the native game and
keeps it in that game's IndexedDB storage. The controls require persistent
storage. Each game accepts up to 64 local packs, up to 16 MiB per file.
A restart applies your changes and leaves any current match.

## How it differs inside

- **Giving the browser its turn.** The engine runs ordinary loops that draw a
  frame, wait and read the keys. A browser only updates the page, delivers
  keys and plays sound between two turns of the page's code. The build uses
  Emscripten's Asyncify to pause such a loop and let the browser run: after
  every frame, while waiting for the next frame, and whenever a loop reads
  the keys without having drawn for a few milliseconds
  (`source/build/src/sdlayer.cpp`, `engineFPSLimit` in `baselayer.cpp`).
  A picture is shown at most once in each of the browser's animation frames:
  a loop that draws without asking the frame limiter first (a game's logos,
  films and "press a key" screens) waits for the next animation frame when
  it has already shown one in the current one (`videoShowFrame`).
- **No threads.** The page runs on one thread, so it needs no cross-origin
  isolation headers from the server. Everything that would start a helper
  thread (the lobby list, the script debugger) is out of reach in this build.
- **The network.** The program has no socket. Its one connection, to the host
  of the match, is made by the page as a WebTransport session or a WebRTC data
  channel (`platform/web/webnet-*.js`), and the network layer sends and reads
  its packets through it. A host answers both on its game port
  (`source/build/include/webnet.h`). Every game plays over enet (Duke Nukem
  3D, Shadow Warrior and Exhumed through `source/build/src/mmulti.cpp`): in the
  web build enet's socket is that connection, and on a desktop host enet's
  socket also answers browsers (`source/build/src/enet.cpp`).
- **Starting again.** A desktop build starts itself anew to join a host or to
  return to its menu. The web build has the page load again with the new
  options in its address (`nnbRestart` in `index.html`).
- **Files.** The program works in the folder `/nnbuild` (Shadow Warrior:
  `/nnbuild-sw`, Blood: `/nnbuild-blood`, Redneck Rampage: `/nnbuild-rr`,
  PowerSlave: `/nnbuild-powerslave`) of
  Emscripten's file system, which the page copies to and from the browser's storage. A data
  file from the server is put outside that folder and is not kept.
- **Settings.** A desktop game writes its settings when it is quit; a web
  page is closed instead. Duke Nukem 3D writes them as they change; Shadow
  Warrior and Blood write them each time the player leaves a menu screen,
  Redneck Rampage each time the menu goes to another screen or closes,
  PowerSlave as the player leaves the volume screen. The page has every game
  write them as it is hidden or closed.
- **The programs of the other games.** The desktop program holds every game,
  and a game selector starts the one chosen. The web build of Shadow Warrior
  is the makefile's stand-alone `voidsw` program instead:
  `source/sw/src/standalone.cpp` takes the selector's place and answers for
  the parts of the Duke Nukem 3D runtime that Shadow Warrior calls into.
  Blood's is `nblood`, Redneck Rampage's `rednukem` and PowerSlave's `kexhumed`, each with a
  `standalone.cpp` of its own (they need nothing from the Duke Nukem 3D
  runtime). The same programs also link for the desktop (`make nblood`,
  `make rednukem`, `make kexhumed`); nothing ships them, and they have not been played.
- **Esc.** While the game holds the mouse, the browser uses Esc to give the
  mouse back and does not pass the key on. The page passes one on itself, so
  the game's menu opens.
