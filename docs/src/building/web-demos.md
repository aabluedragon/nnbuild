# Demos on a web site

With the [web build](web.md), a site can show [demos and live
streams](../multiplayer/demos.md) in the page, like a video. This page is for
whoever runs such a site.

## In short

```html
<iframe src="/nnbuild/watch.html?dmo=https%3A%2F%2Ffiles.example.org%2Fa%2Ffinal.dmo"
        allow="autoplay; fullscreen" style="width: 960px; height: 600px; border: 0"></iframe>
```

`watch.html` reads the first bytes of the demo, finds out which game it is, and
opens that game's page, which plays it. There is no menu and no start-up scene.

| In the address | Meaning |
| --- | --- |
| `dmo=<address>` | The demo, URL-encoded. If the match is still being played, the page shows it live. |
| `#t=<seconds>` | Where to begin |

## What the site needs

1. **The web build of each game**, one folder per game, with `watch.html` one
   level above them. The list `pages` at the top of `watch.html` says which game
   is in which folder, and the name of its data file.
2. **The games' data files.** Publish only what may be given away: the shareware
   episodes of Duke Nukem 3D, Shadow Warrior and Blood. For the other games, and
   for a demo that was recorded with a full version, the page asks visitors for
   their own copy and keeps it in their browser.
3. **Permission to read the demos from another address.** The server that holds
   the demos has to answer with `Access-Control-Allow-Origin` (`*`, or your
   site). If it answers byte ranges too, as most do, viewers can jump to any
   moment of a long demo at once.

Maps and mods come from NukemNet's database by MD5, or out of the demo itself.

## Messages to your page

The frame tells the page around it how it goes:

```js
addEventListener('message', event => {
  if (event.source !== frame.contentWindow || !event.data.nnbDemo) return;
  const { nnbDemo, text } = event.data;
});
```

| `nnbDemo` | When |
| --- | --- |
| `loading` | Something is being downloaded; `text` says what |
| `playing` | The first picture is there |
| `ended` | The last moment was reached. The viewer can still go back. |
| `exit` | The viewer pressed EXIT |
| `error` | It cannot be played; `text` says why |

## Taking live streams

A match is streamed with `--stream-demo <address>`, and the address is that of
the demo, for example `https://files.example.org/live/room1.dmo`. (An address that
does not end in `.dmo` is taken as a folder, and the demo is called `live.dmo`.)
NNBuild writes the file with `PUT` requests, about one a second:

| Request | What the server does |
| --- | --- |
| `PUT` without `Content-Range` | The file begins again with these bytes. |
| `PUT` with `Content-Range: bytes <first>-<last>/*` | These bytes are added to the file. They may come twice, when an answer was lost: write them at `<first>`. |

The `Authorization` header is what the one who streams was given
(`NNB_STREAM_AUTH`). A status other than 2xx makes NNBuild try again; 401, 403,
405 and 501 end the stream. The next map's demo is the next file: `room1-02.dmo`,
`room1-03.dmo` and so on.

Apache's `mod_dav` does this as it is. nginx does not add to files; a few lines
of your own do: `do_PUT` in NNBuild's `tests/demo/server.py` is an example.

For viewers it is an ordinary file. The server should

- answer byte ranges (`Range`). Without them it works too, but each look at what
  is new then costs the whole file.
- send `Cache-Control: no-cache` for a file that is still growing, and not keep an
  old copy of it,
- allow reading from your site (`Access-Control-Allow-Origin`).

The file that was streamed is the finished demo. Nothing has to be put together
or converted.

### Sending a stream yourself

Instead, a server can send viewers one answer that does not end, without a
`Content-Length` (a plain `GET` with chunked transfer encoding, not a multipart
answer):

1. the demo from its beginning up to the first `INDX` chunk,
2. the last whole state, and everything from the last `INDX` chunk on,
3. whatever is added to the demo,
4. after its `DONE` chunk the next map's demo, from its beginning.

Each `TICK` chunk says where the two things in step 2 are. A server that does not
want to look into the file can leave step 2 out and send all of it. `do_stream`
in `tests/demo/server.py` is an example.

## Reading a demo's head

To show a demo's game, map and players in a list, read its beginning. All
numbers are little-endian.

- 12 bytes: `NNBDEMO`, the byte `1A`, the version (4 bytes).
- Then chunks: the type (4 letters), the size of the content (4 bytes), the tick
  (4 bytes), a CRC-32 (4 bytes), and the content.

| Chunk | Content |
| --- | --- |
| `HEAD` | Text, one `name=value` a line: `game`, `rate` (ticks a second), `recorded` (UTC), `match` (the same for all parts of a match), `part`, `program`, `mode`, and `live=1` if it was streamed |
| `FILE` | Flags (1 byte; 2 = the game's own data), size (4), MD5 (16), order (2), and the file's name |
| `MAPS` | The map's file name, a zero byte, its title |
| `TICK` | The inputs. It begins with: how many ticks (2 bytes), a size (4), how many bytes before this chunk the last `INDX` begins (4), how many the last one before a whole state begins (4), and how many bytes it is from there to the end of that state (4) |
| `DONE` | The last 24 bytes of a finished demo. Its tick divided by `rate` is the length in seconds. Content: 4 bytes for the reader, then the part the match goes on in (4), or 0 |

`FILE` gives the maps and mods, so a site can link to them by MD5.
