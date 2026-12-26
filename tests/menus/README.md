# Tests for the game's menus

Run `NNB_DATA=/path/to/data NNB_BIN=/path/to/nnbuild python3 tests/menus/exhumed.py`
to check the classic PowerSlave settings menu. It uses `exhumed-demo/STUFF.DAT`,
the SDL dummy drivers and a temporary home. It changes keyboard, mouse,
controller, game, sound and video settings, restarts the game and fills the
empty primary key slot to check that the alternate stays assigned.

Runs the native game with no display (`SDL_VIDEODRIVER=dummy`), types into its
menus and reads back its output and the screenshots it takes with F12. Linux
only. Nothing here runs as part of the build.

| File | What it does |
| --- | --- |
| `sdlkeys.c` | A small library, loaded into the game with `LD_PRELOAD`, that hands SDL the key presses of a script. |
| `run.sh` | Builds that library, starts the game with a script of keys and prints the folder with the results. |
| `join_forms.sh` | Types addresses into **JOIN BY ADDRESS** against a host it starts, and says whether the player got into the match. |
| `shots.sh` | Photographs menu screens with OpenGL in a window on a private X server (Xvfb, openbox), one picture a screen, opened directly with `NNB_MENU=<menu number>`. For Duke Nukem 3D and Ion Fury (`MENU_GAME=ionfury`). |

```sh
make nnbuild
export NNB_GRP=/path/to/DUKE3D.GRP   # the shareware file will do

# Every form of address the join screen takes:
tests/menus/join_forms.sh "127.0.0.1=23513" "127.0.0.1:27444=27444" "[::1]:27444=27444" \
    "[::1]=23513" "::1=23513" "localhost=23513" "localhost:27444=27444"

# Text it must refuse, and a name nobody knows:
tests/menus/join_forms.sh "1.2.3.4:99999=27444" ":1337=27444" "nosuch.invalid=27444"
```

`run.sh` has an example that sets the port in **HOST GAME** and hosts on it.
The lobby is pointed at an address nothing answers on, so these tests never
talk to a real lobby server.

To look over screens the way players see them (fonts, alignment, sliders):

```sh
MENU_GAME=ionfury NNB_GRP="$HOME/.local/share/Steam/steamapps/common/Ion Fury/fury.grp" \
    tests/menus/shots.sh /tmp/fury-menus 0 202 205 212 230 600 604 700 20001 20003 20010 20020
```

`NNB_MENU=<number>` also works on its own: the game opens that screen the first
time its menu is shown.

## Music during network play

`music.sh` starts a listen server with effects muted, plays a level and
uses the actual console bindings to mute, unmute and mute music again.
The dummy SDL mixer reports peak levels to `peaks.txt`. The test checks
the two audible intervals against the quiet ones. It saves no audio.

```sh
NNB_DATA="$HOME/dev/build247/data" tests/menus/music.sh
NNB_DATA="$HOME/dev/build247/data" NNB_FURY="/path/to/Ion Fury" tests/menus/music.sh ionfury
```

By default the script runs Duke, Shadow Warrior, Blood, Redneck Rampage
and PowerSlave. Pass one or more game names to narrow the run. The two
custom map cases use the local `vienna/rr` and `vienna/powerslave`
directories beside `data`. Set `NNB_VIENNA` if these are elsewhere.
`NNB_BIN` selects a native executable and `PORT_BASE` selects the local
server port. The PowerSlave test also uses the next port for a second player.
