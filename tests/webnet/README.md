# Tests for players in a web browser

Run `node --test tests/webnet/{transport,lifecycle,http,skins}.mjs` to check the browser's
transport selection, including a connection that opens but drops game
datagrams, a late reply from a previous join, and forced transport choices.
The lifecycle tests cover reconnecting during a save, returning to the
menu after a disconnect, cancelling a transfer, preserving the reason a
game stopped and waiting for the first level view. Skin tests cover
browser storage, file selection and optional palette import. HTTP tests
check response limits, redirects and cancellation during a download.
See [netfile](../netfile/README.md) for a browser joining a real host.

A host takes players from web browsers over WebTransport and WebRTC on its
game port (`source/build/include/webnet.h`, `source/nnbuild/NETCODE.md` §7d).
These tests cover that at three levels. None of them runs as part of the
build.

| Folder | What it tests | Needs |
| --- | --- | --- |
| `game/` | The whole thing: a native host, the web build in a headless browser, optionally native players too. Join, play, reload, rejoin; counts desync lines. | a built `nnbuild`, a built `dist/web`, a `DUKE3D.GRP`, Node.js, a browser |
| `wt/` | The WebTransport transport alone, with a small echo host. | a C/C++ compiler, Node.js, a browser |
| `rtc/` | The WebRTC transport alone, with a small echo host, and its DTLS and SCTP code without a browser. | a C/C++ compiler, Python, OpenSSL's command-line tool; a browser for the browser tests |

`cdp.mjs` drives the browser for all three (headless Chrome over the DevTools
protocol, no npm packages).

## The game-level test

Build both sides, then run a match:

```sh
make nnbuild                       # the native host (and native players)
sh platform/build-web.sh           # the web build, into dist/web

export NNB_GRP=/path/to/DUKE3D.GRP # the shareware file will do

# Join a running match over WebTransport, with one native player in it too;
# walk, shoot, reload the page, rejoin.
tests/webnet/game/web_mp.sh try wt -startnow -v1 -l1 -- \
    s30 down:w s3 up:w down:Mouse0 s3 up:Mouse0 reload s20 down:w s3 up:w
```

`MP_NATIVE=1` adds a native player. The script prints a summary: the lines
that matter from the host, each native player and the page, and a count of
desync lines for each. **Every count must be 0**, and the host must show the
player joining, leaving (`closed the connection; dropping`) and joining again.

Replace `wt` by `rtc` for WebRTC, `auto` for the page's own choice, or
`menu-wt` to start at the game's menu and type the address:

```sh
MP_PORT=27310 tests/webnet/game/web_mp.sh menu menu-wt -startnow -v1 -l1 -- \
    s16 key:ArrowDown key:Enter s1 key:ArrowDown key:Enter s1 type:127.0.0.1:27310 key:Enter s25
```

`bridge` leaves the browser transports out: the page talks to
`ws_udp_bridge.mjs` over a WebSocket and that passes the datagrams on by UDP.
It tests the web build's own network code against any host.

### Browsers

- **WebTransport** works from Chrome to `127.0.0.1`.
- **WebRTC** does not connect to a loopback address: the browser's packets
  leave from its network address, and the host's answers then do not match.
  Give the page the computer's own network address: `MP_ADDR=192.168.1.20`.
  A Chrome under the policy `WebRtcIPHandling = disable_non_proxied_udp`
  gathers no ICE candidates and cannot be used at all; do not work around such
  a policy on a computer that is not yours to configure. `CDP_BROWSER=electron
  CDP_ELECTRON=/path/to/electron` uses a bare Electron window instead
  (`game/electron-shell`), which has the same WebRTC code as Chrome.
- **Host names**: `CDP_HOST_RULES="MAP play.test 192.168.1.20"` makes the test
  browser find a name at an address, to try joining by name. Names work over
  WebTransport only.
- A browser without 64-bit WebAssembly (before Chrome 133) runs the 32-bit web
  build and can only join a match that has not started: leave out `-startnow`.

## Shadow Warrior

The Shadow Warrior web build (`dist/web-sw`, see `docs/src/building/web.md`)
has two scripts of its own. Both take the shareware `SW.GRP`:

```sh
export NNB_GRP=/path/to/SW.GRP

# Alone: menu, new game, walk, fire, sound, a setting and a saved game that
# survive a reload, the page's Full screen button, quitting. Every line of the
# summary must say "ok".
tests/webnet/game/web_sw.sh

# A native host that waits for two players, and the page joins: walk, fire.
# Both are given the same match settings (-autonet), as a launcher does.
tests/webnet/game/web_mp_sw.sh try wt -- "wait:logLines.some(l=>l.includes('Loading level'))" \
    s5 hold:w:2 hold:Mouse0:2 s20 shot:end
```

`web_mp_sw.sh` takes the same kinds as `web_mp.sh` (`wt`, `rtc`, `auto`,
`bridge`). `MP_NATIVE=1` adds a native player. `MP_WEB_AUTONET=<numbers>`
gives the page other match settings: the players then play different
matches, and both sides must log `Game out of sync`, which shows that the
count can fail. `MP_WEB_AUTONET=none` gives the page none, as a bare `?join=`
link does. The summary counts `out of sync` lines on every side; they must be
0.

`web_run.sh` runs either game: `WEB_GAME=sw` serves the page from
`dist/web-sw` with the data file as `SW.GRP`. The page's frame rate is the
number of `putImageData` calls a second: wrap
`CanvasRenderingContext2D.prototype.putImageData` from an `eval:` step and
count, with `CDP_CHROME_FLAGS="--disable-frame-rate-limit --disable-gpu-vsync"`
so that the headless browser does not hold the animation frames at 60.

Use the `wait:match` step to require the game's confirmation that play
has started. For architecture-specific runs, set `WEB_EXPECT_BITS=32` or
`WEB_EXPECT_BITS=64` alongside `WEB_QUERY`. The runner checks both the last
module served and the last game banner. A browser can compile memory64
modules yet fail when Emscripten grows memory to load the game's artwork.
The loader checks both operations and falls back to 32 bits if either fails.
The default for both solo games and joins is 32 bits. The JSPI variant uses
the same memory width and requires both the browser API and a build marked
with `data-jspi`. Use `WEB_QUERY=jspi=0` for Asyncify, or `WEB_QUERY=bits=64`
to request the experimental Memory64 client.
Run `node tests/webnet/memory.mjs` to check the selector with simulated growth
failures, stack switching support and the local runtime. Append `32` to
assert the width of the automatic join.

### Automap zoom during a match

Run `NNB_GRP=/path/to/DUKE3D.GRP bash tests/webnet/game/web_map.sh`
with Duke Atomic. The script starts a private host on a generated square
map, zooms out on the overlay and then zooms in on the textured map.
It measures the visible floor on consecutive frames at each scale to
catch flicker as snapshots arrive. Use `MP_QUERY=bits=64` to exercise
the 64-bit client.

### Aiming during a match

Start a local host on a flat, unobstructed map. Point the browser test at it
with the same game and data as the host. For example, with a Duke host
listening on port 23513, run

```sh
NNB_GRP=/path/to/DUKE3D.GRP WEB_QUERY='join=127.0.0.1:23513&bits=32' \
  WEB_EXPECT_BITS=32 python3 tests/webnet/game/web_look.py
```

The test waits for the match and pointer lock, runs any extra CDP steps
you pass on the command line, then sends two opposite sweeps through the
page's touch-look function. It compares each movement with the camera
angles the game rendered, checks for drift after release and applies the
native held-turn test to the right arrow. Keep the player alive and clear
of forced turns. If the headless driver cannot grab the pointer, run the
test under Xvfb with `CDP_BROWSER=electron`, `CDP_ELECTRON` pointing to
the application, `CDP_ELECTRON_X11=1` and `CDP_ELECTRON_SHOW=1`. Use
`--replay /path/to/out/console.txt` to recheck the recording without
a live server or browser.

For slow turns while strafing, start the Duke host on a large empty map
created with `python3 tests/lagcomp/room.py turn.map --contact --circle`.
Use the default browser frame limit. Pass `--strafe` to `web_look.py` to
hold D and aim left, then A and aim right. This sends 28 counts per second
through the locked canvas's mousemove handler. It checks for pauses,
reversals and uneven turn speed between reports. Use `--circle` for the
faster touch-look sweep with W held as well. Use `--sweep` to run the same
movement with a pointer-locked mouse delivering 1350 counts per second
in 125 Hz batches. Its position check uses the mean turn rate to account
for the curvature of a steady circle. The 90th percentile must be within
two map units of that path. The original, slower tests retain their
straight-line checks. All three compare camera positions and angles with
display refresh timestamps and verify that the sweeps cancel.

## Blood, Redneck Rampage and PowerSlave

They play over enet; their web builds are `dist/web-blood`, `dist/web-rr` and
`dist/web-exhumed` (`docs/src/building/web.md`). `web_run.sh` serves each (`WEB_GAME=blood`
with `NNB_GRP` naming `BLOOD.RFF`: the Blood files beside it are served too;
`WEB_GAME=rr` with `REDNECK.GRP`; `WEB_GAME=exhumed` with `STUFF.DAT`).

```sh
# Alone: menu, new game, a saved game, walking, firing, sound, the settings
# and the saved game after a reload, full screen. Every line must say "ok".
WEB_GAME=blood NNB_GRP=/path/to/BLOOD.RFF tests/webnet/game/web_solo.sh
WEB_GAME=rr NNB_GRP=/path/to/REDNECK.GRP tests/webnet/game/web_solo.sh
WEB_GAME=exhumed NNB_GRP=/path/to/STUFF.DAT tests/webnet/game/web_solo.sh

# A native host without a window starts the match alone (--headless
# --startnow); a native player joins; the page joins while the match runs,
# plays, reloads (leaves) and joins again. For Blood, "syncdump" compares the
# page's whole-state checksums with the host's and the native player's.
J="wait:logLines.some(l=>/You joined the game/.test(l)):120"
MP_NATIVE=1 WEB_GAME=blood NNB_GRP=/path/to/BLOOD.RFF tests/webnet/game/web_mp_enet.sh try wt -- \
    "$J" hold:w:2 hold:Mouse0:1 s20 syncdump reload "$J" hold:w:2 s12 syncdump

# Leave as soon as the server admits the first player, before the next
# input tick. Fail if the server doesn't release slot 1 and return to 0.
MP_ABORT_JOIN=1 WEB_GAME=blood NNB_GRP=/path/to/BLOOD.RFF tests/webnet/game/web_mp_enet.sh first-close wt --

# Repeat while another player is still catching up. Both the server and
# the native player must remove the departing guest on the same tick.
MP_ABORT_JOIN=1 MP_NATIVE=1 WEB_GAME=blood NNB_GRP=/path/to/BLOOD.RFF tests/webnet/game/web_mp_enet.sh peer-close wt --

# Change maps during a scheduled admission. The host must settle the
# old spawn before resetting the tick count, release the departing slot
# and keep the remaining player in sync on E1M2.
MP_CHANGE_JOIN=1 MP_ABORT_JOIN=1 MP_NATIVE=1 WEB_GAME=blood NNB_GRP=/path/to/BLOOD.RFF tests/webnet/game/web_mp_enet.sh map-close wt --

# Keep the tab open this time and compare both players against the host.
MP_CHANGE_JOIN=1 MP_NATIVE=1 WEB_GAME=blood NNB_GRP=/path/to/BLOOD.RFF tests/webnet/game/web_mp_enet.sh map-join wt --

# Delay WebTransport beyond Blood's five-second game timeout. A player
# should still join because the timeout starts after the host answers.
WEB_GAME=blood NNB_GRP=/path/to/BLOOD.RFF tests/webnet/game/web_mp_enet.sh try wt -- \
    'init:window.WebTransport=class extends WebTransport {get ready(){return super.ready.then(()=>new Promise(r=>setTimeout(r,6400)))}}' \
    "$J" hold:w:2 s5
```

For Redneck Rampage wait for `Joined the match on` instead, and leave out
`syncdump` (its own per-tick check compares players, actors, weapons, the map
and the random numbers). `rtc` with `MP_ADDR=<network address>` and
`CDP_BROWSER=electron` joins over WebRTC; `MP_QUERY=bits=32` starts the page
as the 32-bit build; `MP_QUERY=env=BLOOD_DESYNC_AT=<level time>` makes the
page spoil its random numbers, which the host and the page must report.

In Chrome, add `away:140 hold:w:1 shot:back` after the step that waits
for a match. The driver opens another tab, verifies the game is hidden,
and returns after 140 seconds. Give both processes enough time with
`WEB_SECS=210 MP_HOST_SECS=230`. With `NNB_ASYNCLOG=1` on the server
and `MP_QUERY=env=NNB_ASYNCLOG=1` on the client, look for a matching
pair of `resumed from` and `accepted resume from` lines. Use `freeze:5`
to also freeze the tab. When the browser closes the connection, the
page should attempt to rejoin once. `chord:ControlLeft+ShiftLeft+ArrowLeft`
selects a word while editing a message. Testing the browser clipboard
requires actual desktop shortcuts in a focused browser window.

### Blood chat after movement

Run the browser against a private dedicated host with the native binary,
the Blood data folder and the directory containing the web build.

```sh
NNB_BIN="$PWD/nnbuild" NNB_BLOOD=/path/to/blood \
    python3 tests/webnet/game/blood_chat.py --dist dist/web-blood
```

The test presses 74 movement keys, opens chat with T without opening the
console, types two lines with Shift+Enter, edits the first line with Up,
sends once and cancels another draft. It checks the complete text on the
host. Add `--jspi` for the JSPI build or `--bits 64` for memory64.
`--touch` also simulates a keyboard that pans and shrinks the visible
viewport. It checks that the picture and editing keys stay visible and
that closing and reopening the keyboard preserves the draft. It sends
phone keyboard deletion events with and without a keydown, including
Android keyboards that send an input event after a canceled beforeinput.
It checks that each press erases exactly once in the message received
by the host and that the same key goes back in the game menu.
`--work /path/to/new-directory` keeps the screenshots and logs.

## What has been run

On Linux x86-64, against a 64-bit native host:

| Case | Browser | Result |
| --- | --- | --- |
| Join a running match, play, reload, rejoin, native player in the match | Chrome 158, WebTransport | 0 desyncs on host, native player and page |
| The same | Chromium 156 (Electron 45), WebRTC | 0 desyncs on host, native player and page |
| The page's own choice | Chrome 158 / Chromium 156 | WebTransport; WebRTC from a page that is not a secure context |
| Join from the game's menu by typing the address: IPv4, IPv6 with and without brackets, a host name, each with and without a port | Chrome 158, WebTransport | joins every time; a port above 65535 is refused on the screen |
| Join by host name | Chrome 158 and Chromium 156, WebTransport | joins |
| Join by host name where only WebRTC is to be had (a plain `http` page) | Chromium 156 | refused at once: "This page needs the server's IP address." |
| Host started with `--noweb` | Chrome 158 | no connection; the page returns to its menu and says so |
| Browser killed without closing | Chrome 158 | the host drops the player after 5 s of silence |
| Match that starts together | Chrome 158 (64-bit web build), Chromium 130 (32-bit web build) | plays, 0 desyncs |
| Running match, browser without 64-bit WebAssembly | Chromium 130 | the page gives up before taking a slot and says why |

The transports' own suites, each against its echo host:

| Suite | Browser | Result |
| --- | --- | --- |
| `wt/run.sh` | Chrome 158 | all checks pass: 1000 of 1000 datagrams of 1 to 1100 bytes echoed, a burst of 400 x 1000 bytes arrives whole, 90 s idle, four browsers at once, reload, malformed traffic under sanitizers |
| `rtc/run.sh` | Chromium 156 (Electron 45) | all checks pass: connects in about 18 ms, 1000 of 1000 echoed, bursts of 400 x 1000 bytes arrive whole, 90 s idle, two pages at once with one killed, reload, malformed traffic under sanitizers |

Shadow Warrior, shareware 1.2, headless Chrome 158 (Electron 45 for WebRTC),
against the 64-bit native `nnbuild` of the same tree:

| Case | Result |
| --- | --- |
| `web_sw.sh` | all 10 checks ok: a level loads, sound comes out (peak 1.06), `game0.sav` and the settings are there after a reload and the game loads, full screen, quitting ends the program |
| Join a match whose host waits for two players, play 30 s (walk, fire; the host walks and fires too), WebTransport | 0 out of sync lines on host and page |
| The same over WebRTC (Electron) | 0 out of sync lines on host and page |
| The same with a native player too (`MP_NATIVE=1`), the page started as the 32-bit build (`MP_QUERY=bits=32`) | the page changed to the 64-bit build by itself to match the host, joined again as player 2; 0 out of sync lines anywhere |
| Host starts the match from its Network Game menu, page joined with a bare `?join=` | the match starts on both, the page's player walks |
| Host started with `-autonet`, page joined with a bare `?join=` (`MP_WEB_AUTONET=none`) | the page loads the level but the match never starts: a joiner needs the host's `-autonet` (`?args=-autonet ...`), as on the desktop |
| Different settings on the page (`MP_WEB_AUTONET=0,1,0,1,0,0,2,3,0,1`) | `Game out of sync` logged on host and page, as it must |
| Join a port where no host listens | the page loads again at the menu and says "Could not join the match: Could not connect to the server." |
| Frame rate (`putImageData` a second), Chrome without its frame rate limit | 239 at the menu and in a level by default; 60 with `?cmd=r_maxfps 60`; 860 to 1,200 with `?cmd=r_maxfps 0`; the logo and the intro (loops without the frame limiter) one picture per animation frame. With the usual 60 Hz: 59 to 60. Duke's build: 238 to 240 |

Blood (shareware 1.11) and Redneck Rampage (demo), headless Chrome 158 and
Electron 45.2.1 (Chromium) for WebRTC, against the 64-bit native `nnbuild` of
the same tree, Linux x86-64. Every match: a `--headless --startnow` host with
enemies (Blood `-mp_dudes 1`, Redneck Rampage `--coop 1 --skill 2`), a native
player, the page joining after the match had run for 12 s or more, about 45 s
of play (walk, turn, look up and down, fire, "use"), a reload, a second join,
about 25 s more.

| Case | Result |
| --- | --- |
| Blood, WebTransport | 3 joins on the host (native, page, page again); 0 out of sync lines on host, native player and page; the page's whole-state checksums equal the host's and the native player's for all 1,487 and 766 ticks of its two visits |
| Blood, WebRTC (Electron) | the same: 3 joins, 0 out of sync lines; 1,519 + 778 ticks equal (one earlier run lost its second visit when the test driver lost the page during the reload; `cdp.mjs` now carries on) |
| Redneck Rampage, WebTransport | 3 joins; 0 out of sync lines on host, native player and page |
| Redneck Rampage, WebRTC (Electron) | 3 joins; 0 out of sync lines everywhere |
| Page started as the 32-bit build, host 64-bit (`MP_QUERY=bits=32`), both games | the page loaded the 64-bit build by itself and joined; 0 out of sync lines (Blood: 774 ticks equal) |
| Blood, the page spoils its random numbers (`BLOOD_DESYNC_AT`) | `Game out of sync` on the host and on the page, once each; the checksums differ from level time 1700 on, the tick it was spoiled at |
| `web_solo.sh`, both games | all 10 checks ok |
| `web_solo.sh`, PowerSlave (the demo), 32- and 64-bit | all 10 checks ok |
| PowerSlave, WebTransport (steps by hand) | the page joins a match as it starts and one that is running; 0 out of sync lines on the host |
| `tests/blood/latejoin.sh all`, `tests/rr/latejoin.sh all` (native only) | all pass |

Every reload of a 64-bit page logs `Cannot mix BigInt and other types` from
Emscripten's own page-closing handler (also for Duke Nukem 3D); it does no
harm: the host sees the connection close at once.

