# Tests for the game's menus

Runs the native game with no display (`SDL_VIDEODRIVER=dummy`), types into its
menus and reads back its output and the screenshots it takes with F12. Linux
only. Nothing here runs as part of the build.

| File | What it does |
| --- | --- |
| `sdlkeys.c` | A small library, loaded into the game with `LD_PRELOAD`, that hands SDL the key presses of a script. |
| `run.sh` | Builds that library, starts the game with a script of keys and prints the folder with the results. |
| `join_forms.sh` | Types addresses into **JOIN BY ADDRESS** against a host it starts, and says whether the player got into the match. |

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
