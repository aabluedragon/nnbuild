# Players in a web browser

The [web build](../building/web.md) of NNBuild can join a match that a desktop
build hosts. The host needs nothing extra: it takes browser players on the same
UDP port as everyone else. This page covers joining from a browser, what the
host has to provide, and the limits.

- [Joining from the browser](#joining-from-the-browser)
- [What the host needs](#what-the-host-needs)
- [How the connection is made](#how-the-connection-is-made)
- [Limits](#limits)
- [When it does not connect](#when-it-does-not-connect)

## Joining from the browser

1. Open the page of the web build and let it load your game data.
2. In the game's menu choose **MULTIPLAYER**.
3. Choose **JOIN GAME** for the list of matches on the lobby server, move to
   one and press <kbd>Enter</kbd>, then **Join this game**. The list works as in the desktop build
   ([Join from the menu](playing-online.md#join-from-the-menu)); the page gets
   it from the lobby over the web
   ([The list for web pages](lobby-server.md#the-list-for-web-pages)).
4. Or choose **JOIN BY ADDRESS** and type the host's address, for example
   `203.0.113.10`, and press <kbd>Enter</kbd>. Add the port when the host does
   not use 23513: `203.0.113.10:1337`.

The page shows the server and connection method while it joins. Choose
**Cancel** to return to the menu. If the attempts fail, the menu shows why.

On an updated server running Duke Nukem 3D, Ion Fury, Aftershock, NAM,
World War II GI, Shadow Warrior or PowerSlave, you can wait for a place
in a full match. The page shows your position and joins automatically
when a slot opens. Choose **Leave queue** to go back to the menu.

A link can do the same. Add `?join=<address>` to the address of the page:

```text
https://example.org/nnbuild/?join=203.0.113.10:23513
```

| What you type | Example | With another port |
| --- | --- | --- |
| An IPv4 address | `203.0.113.10` | `203.0.113.10:1337` |
| An IPv6 address | `2001:db8::10` | `[2001:db8::10]:1337` |
| A host name | `play.example.org` | `play.example.org:1337` |

The port is optional: without one, 23513 is used. These are the same forms
the desktop build takes ([Playing online](playing-online.md#join-from-the-menu)).

**PLAYER SETUP** in the same menu sets your name and colour, as in the desktop
build.

**Shadow Warrior** and **Blood** offer **Multiplayer → Browse Servers** and
**Multiplayer → Join by Address**. A `?join=<address>` link opens a match
directly. In Shadow Warrior, **Multiplayer → Player Setup** lets you change
your name during a match.

**Redneck Rampage** joins using `?join=<address>`. For all three games, a
browser player can join a running match when the host allows late joins.
See the hosting options for
[Shadow Warrior](../games/shadow-warrior.md#multiplayer),
[Blood](../games/blood.md#multiplayer), and
[Redneck Rampage](../games/redneck-rampage.md#multiplayer).

The web build can only join; it cannot host a match. A match from the list
can be joined when its host's game port can be reached directly (see below):
the list also shows matches that a desktop build would reach by hole
punching, and those do not connect from a browser.

## What the host needs

- **A desktop build** for Linux, Windows or macOS, hosting in the usual way
  ([Hosting a match](hosting.md), [Dedicated server](dedicated-server.md)).
  When it starts hosting, its log says:

  ```text
  mmulti: players can also join from a web browser (WebRTC and WebTransport)
  ```

  A Blood or Redneck Rampage host says instead:

  ```text
  Players in web browsers can join on this port (WebTransport and WebRTC).
  ```

- **A UDP port that the browser can reach directly.** This is the game port:
  23513, or the one given with `/p`. Behind a home router, forward that UDP
  port to the host's computer. [Hole punching](lobby-server.md#hole-punching)
  does not help a browser player, because a web page cannot talk to the lobby
  server.
- **The same game data** as for any other player
  ([Before you join](playing-online.md#before-you-join)).

Browser players and desktop players can be in the same match. To the game a
browser player is a player like any other: the same slots, the same admin
commands, the same rules for joining a match that is already running.

To host without taking browser players, start the host with `--noweb` (any
game).

## How the connection is made

A web page cannot send UDP packets, which is what a match is played over. It
can open two other kinds of connection that carry the same sort of small,
unordered packets, and a host answers both on its game port:

| Kind | What it is |
| --- | --- |
| **WebTransport** | Datagrams over QUIC. Tried first. |
| **WebRTC** | A data channel, unordered and without retransmission. Available when you join by IP address. |

With automatic selection, the browser tries WebRTC if WebTransport fails
or the server hasn't replied within 1.2 seconds. It keeps the first connection
that returns a game datagram. Only that connection can join the match.

Either way the browser connects straight to the host. There is no relay, no
signalling server and nothing to install on either side.

- **Certificates.** Both kinds are encrypted, and a browser wants to know
  whose certificate it is shown. A game host has no certificate from an
  authority. Every host shows the same certificates, which are built into the
  program, and the page tells the browser their fingerprints. This lets the
  connection open; it does not prove who the host is, any more than a plain
  UDP match does.
- **32-bit and 64-bit.** The web build comes as both, and either joins a host
  of either kind, also a running match
  ([32-bit and 64-bit builds](playing-online.md#32-bit-and-64-bit-builds)).
- **Leaving.** Closing the tab ends the connection, and the host lets the
  player go at once.

To force one kind for testing, add `?net=wt` or `?net=rtc` to the page's
address.

## Only watch

A browser can also play demos and show a match that is streamed, without
joining it: see [Demos and live streaming](demos.md).

## Limits

| Limit | Why |
| --- | --- |
| The web build cannot host | A browser cannot listen for connections. |
| The list needs a lobby that answers web pages | The lobby is asked over HTTP ([The list for web pages](lobby-server.md#the-list-for-web-pages)). The public lobby does; a lobby before release 1.0.4, or one without a web server in front, gives a page on `https` no list. |
| A host **name** works only over WebTransport | WebRTC is told where to connect by number, and a page cannot look a name up itself. On a page without WebTransport the game says "This page needs the server's IP address." |
| WebTransport needs a page served over `https` (or from `localhost`) | Browsers only offer it there. From a plain `http` page the web build uses WebRTC. |
| WebRTC cannot reach a host at `127.0.0.1` | The browser sends from its network address and the answers do not match. For a host on the same computer use WebTransport, or the computer's network address. |
| WebTransport needs the two clocks to agree within some days | The certificate a host shows for it is only valid around a ten-day window. WebRTC has no such limit. |
| Some port numbers are refused by browsers | Chrome will not connect to ports it considers unsafe, such as 6000 and 6665 to 6669. The standard port 23513 is fine. |
| A page from the internet joining a host on your own network | Chrome asks for permission to reach the local network first. |
| Joining a running match on a 64-bit host needs a browser with 64-bit WebAssembly | Chrome 133 and Firefox 134 or later have it. A browser without it is told "This browser cannot join a running match." and can join before the match starts. |
| Redneck Rampage and PowerSlave have no server list in the browser | Their pages join by address, with `?join=<address>`. |

## When it does not connect

- **"Could not connect to the server."** The browser reached nothing at that
  address. Check the address and port, and that the UDP port is forwarded to
  the host. Try the host's IP address instead of a name.
- **It connects from a desktop build but not from the browser.** The desktop
  build may have got through by hole punching, which a browser cannot use.
  Forward the port.
- **It worked on `localhost` but not from your web site.** Serve the page over
  `https`, or expect WebRTC to be used.
- **The page's log.** **Show the game's log** under the game lists what was
  tried and why each attempt failed.
