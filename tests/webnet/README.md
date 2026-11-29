# Tests for players in a web browser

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
    s30 down:w s3 up:w down:ControlLeft s3 up:ControlLeft reload s20 down:w s3 up:w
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
    s5 hold:w:2 hold:ControlLeft:2 s20 shot:end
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
