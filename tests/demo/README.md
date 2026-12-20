# Demo tests

A demo (`.dmo`, `source/glue/nnbdemo.h`, `source/nnbuild/NETCODE.md` §4e) holds
the inputs of a match and its state every few seconds. `run.sh` checks in every
game that what the player makes of it is the match that was recorded, tick by
tick, with the native program started on this computer, two at a time at most,
with no display.

```
NNB_DATA=/folder/with/the/games tests/demo/run.sh [game...] [mode...]
```

`NNB_DATA` and the games are those of [`tests/statestream`](../statestream/README.md).

| Mode | What happens | Passes when |
| --- | --- | --- |
| `play` | A match is recorded, with a change of level, and played at its own speed. | **Not one tick started in another world than the recorded one.** |
| `jumps` | The same demo, with jumps forward and back, pauses and other speeds. | The same. |
| `live` | A match is streamed to `server.py` (`--stream-demo`) while somebody watches it from there, who comes when a third of it is over and goes along to the next map. | The same. |
| `endless` | The same, from a server that sends it as one answer without an end. | The same. |
| `file` | The file that is being recorded is watched. | The same. |
| `late` | The stream is played from its first map on when the match is over. | The same. |

`SECS=240` makes the matches long enough that a viewer who comes late leaves most
of the file out, and `SERVER="--rate 300"` gives them a slow line.

A demo is played at its own speed for a reason: a picture is drawn after every
tick then. What the drawing writes to the game (Ion Fury's scripts move a dead
player's eye while drawing) shows only in that mode.

`NNB_DEMOVERIFY=1` makes the player compare its whole world with every state in
the demo and write what differs to `verify.txt` and `verify-<part>-<tick>-was.bin`
and `-now.bin`. Values that only the picture uses differ there as a matter of
course; they are no fault.

`server.py` is a small web server for demos: it adds to a file (`PUT` with
`Content-Range`), answers ranges, sends one as an answer without an end
(`/stream/<file>`) and the CORS header, and can be slow (`--rate`, `--delay`) or
know no ranges (`--noranges`).

`NNB_DEMOTEST` gives the player its steps:
`wait:<ms>`, `seek:<seconds>`, `speed:<eighths>` (8 is the demo's own speed, 128
sixteen times it), `pause`, `pov`, `map:<1 or -1>`, `save`, `hide`, `shot` (a
picture), `click:<button>`, `end` (waits for the end), `exit`, `quit`, with
commas between them.
