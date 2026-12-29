# Exhumed / PowerSlave

The DOS game known as PowerSlave in North America and Exhumed in Europe has
its own runtime inside NNBuild. NNBuild's name for this runtime is
**Kexhumed**, and that is the name you see in the game picker and the window
title.

The runtime plays the classic game, has multiplayer, and has a
[KEX mode](#kex-mode) that uses the data of the *PowerSlave Exhumed* remaster.
The map editor and the host console commands of the Duke Nukem 3D
runtime are not available here. Script mods run with the part of the script interface that
does not depend on Duke Nukem 3D, including
[server scripts](../modding/server-scripts.md#in-the-other-games).

| | |
| --- | --- |
| `--game` name | `exhumed` (also `kexhumed`, `powerslave`, `power-slave`, `pcexhumed`) |
| Main data file | `STUFF.DAT` |
| Folder NNBuild looks in first | `exhumed` |
| Settings and log | `kexhumed.cfg`, `kexhumed_cvars.cfg`, `kexhumed.log` |

## Settings

Select **Settings** on the title screen or press **Escape** during a match.
The remaster menu has the same controls under **Options → NNBuild Settings**.
The match keeps running while you make changes, including while you wait for
a key press. A level change cancels an unfinished key assignment.

- **Game and HUD** controls the crosshair, classic auto aim, running, field
  of view, screen size, frame counter and precaching. Turn off **Auto aim**
  to aim classic weapons manually. The Ring of Ra still needs a target.
- **Keyboard → Key bindings** lists every game action. Switch slots with
  **Tab** or an arrow, press **Enter** and then press the new key. Press
  **Delete** to clear that slot. **Escape** cancels a change. If another
  action uses the key, confirm the replacement before it takes effect.
  You can also restore the modern or classic keyboard layout.
- **Mouse** and **Controller** assign actions to buttons and set the input
  sensitivity. Mouse look, inversion, smoothing, controller axes, dead zones
  and saturation can be adjusted independently. Use **Page Up**, **Page Down**
  or the mouse wheel to browse long lists.
- **Video mode** selects a renderer, resolution and frame limit. Software
  rendering also has a pixel scale. On desktop you can set window mode and
  vertical sync here. Select **Apply changes** to activate your choices.
  **Display** adjusts brightness, contrast, saturation, aspect ratio and
  GPU texture filtering.
- **Sound** has separate switches and levels for effects and music.
  Changes to the sample rate and number of voices take effect at next launch.
- **Player setup** opens the multiplayer menu for name and skin changes.
  From the title screen, **Multiplayer** also shows the server list and
  lets you join an address directly.

## Data files

You need `STUFF.DAT` from your own copy of the game. Leave it in the game's
folder, next to the files it was installed with. NNBuild recognises these
releases by size and checksum:

| Release | Kind |
| --- | --- |
| PowerSlave | Full game |
| Exhumed | Full game |
| PowerSlave Demo | Demo |
| Exhumed Demo | Demo |

How the data is found:

1. At start, NNBuild looks for `STUFF.DAT` (or `stuff.dat`) in the folder you
   started it from and in its `exhumed` subfolder.
2. A data file that you pass on the command line selects this game, by its
   checksum or by the name `STUFF.DAT`.

## Starting the game

Start with `--skip-menu`. The game then goes straight to its own title
screens.

```sh
# Data in the exhumed subfolder
nnbuild --game exhumed --skip-menu

# Data somewhere else
nnbuild --game exhumed --grp ~/games/powerslave/STUFF.DAT --skip-menu

# Jump straight to level 3, without the intro
nnbuild --game exhumed --skip-menu -quick -3

# A map file of your own
nnbuild --game exhumed --skip-menu -map ~/maps/tomb.map
```

Useful options of this runtime:

| Option | Meaning |
| --- | --- |
| `-<n>` | Jump to level `n`, for example `-3`. |
| `-map <file>` | Load a map file. |
| `-quick` | Skip the intro screens and movie. `--skip-cinema` also skips them. |
| `-nocreatures` | No enemies. |
| `-nosound`, `-nomusic` | No sound effects, no music. |
| `--record`, `--playback <file>` | Record or play a [demo](../multiplayer/demos.md). |
| `-name <name>` | Your player name in a network game. |
| `-color <0-7>` | Your player colour in a network game. |
| `-cfg <file>` | Use another settings file. |
| `-g <file>`, `-j <folder>` | Load an extra data file, or search an extra folder. |
| `-cmd <command>` | Run a console command once the settings are read, for example `-cmd "snd_fxvolume 100"`. Can be given up to 16 times. |

This runtime does not understand `--level`, `--volume`, `--monsters` or the
video options. Use the options in the table, and set the video mode in the
game's own menu.

## Multiplayer

The multiplayer of this runtime is new code written for NNBuild. It uses the
same `-net` syntax as Duke Nukem 3D and holds up to 8 players.

Use `--match dm` for Deathmatch (the default), `--match tdm` for Team
Deathmatch, or `--match coop` for Cooperative. Team Deathmatch assigns
alternating slots to teams A and B. Teammates are protected from friendly
fire. In Cooperative, picking up a key gives it to the whole party.

For a local game with two [bots](../multiplayer/bots.md) on your side, run
`nnbuild --game exhumed --match coop --bots 2`. When hosting, put both
options before `-net`.

```sh
# Host a 2-player game on UDP port 23513
nnbuild --game exhumed --skip-menu -name Host -net /p23513 /n0:2

# Join it
nnbuild --game exhumed --skip-menu -name Guest -net /n0 192.0.2.10:23513
```

`-net` and everything after it must come last on the command line. The parts
of the `-net` block are explained in
[Launch options](../reference/command-line.md#the--net-block).

Options written before `-net`:

| Option | Short form | Meaning |
| --- | --- | --- |
| `--advertise <address>` | `-ad` | Host: list this game on the lobby server at `address`. |
| `--lobbylist <address>` | `-ll` | Write the games listed on that lobby server to the log, then continue starting. |
| `--joinlobby <address>` | `-jl` | Join the first game listed on that lobby server. No `-net` block is needed. |
| `--netfile <file>` | `-nf` | Offer this file to joining players before the level loads. See [Automatic downloads](../multiplayer/playing-online.md#automatic-downloads). |
| `--dedicated` or `--headless` | `-dd`, `-hl` | Run a server without a window and type console commands in its terminal. |
| `--nplayers <n>` | `-np` | Start once `n` players are connected. The default is 2. |
| `--startnow` | `-sn` | Start with the players who are present. The other slots stay reserved. |
| `--latejoin` | `-lj` | Host: let players enter a reserved slot while the level is running. Use it together with `--startnow`. |
| `--wait` | `-w` | Server without a window: do not start automatically. |

A server without a window starts the match by itself unless `--wait` is given.

```sh
# Four players and four spectators can join this dedicated server.
# Players can keep joining while the level runs.
nnbuild --game exhumed --skip-menu -name Server \
    --dedicated --startnow --nplayers 2 --latejoin -net /p23513 /n0:5

# The same server, listed on a lobby server and sharing a mod file
nnbuild --game exhumed --skip-menu -name Server \
    --dedicated --startnow --nplayers 2 --latejoin --advertise lobby.example.org --netfile mymod.grp -net /n0:5

# Join whatever that lobby server lists first
nnbuild --game exhumed --skip-menu -name Guest --joinlobby lobby.example.org
```

**Chat.** The console command `say <text>` sends a chat message to the other
players. You can type it in a dedicated server's terminal.

```text
say The next level starts in one minute
```

**Player list.** Hold **Backslash** during a network game to see the
players: name with the player's colour, score, health (100 is full) and
ping. A host without a window is left out. The score is the number shown at
the top of the screen. The killer gains a point for defeating another
player. Players lose a point for a suicide or a death caused by the level. To
use another key, type
`bind <key> gamefunc_Show_Scoreboard` in the console. See [Playing online](../multiplayer/playing-online.md#the-player-list).

## KEX mode

*PowerSlave Exhumed*, the 2022 remaster by Nightdive Studios, is a different
program with its own data. KEX mode lets this runtime use that data.

```sh
nnbuild --game exhumed --skip-menu \
    -j ~/games/powerslave -kex "/home/you/games/PowerSlave Exhumed"
```

- `-kex <folder>` names the folder of your own PowerSlave Exhumed install.
  NNBuild loads the file `PowerslaveEX.kpf` from it and also searches that
  folder for other files.
- The remaster's levels are not Build maps. They have to be converted to
  `.map` files first, with the converter script that is part of NNBuild's
  source code (`source/exhumed/tools/kexmap.py`). Put the converted files in a
  folder NNBuild searches, for example with `-j`.
- You still need `STUFF.DAT` from the DOS game.
- In KEX mode, **New Game** starts the remaster's campaign. The level comes
  from the remaster's level-select screen, or from the map named in the file
  `kexstart.txt` that the converter writes.
- KEX mode has its own default key bindings.

To start one converted level directly, add `-map`:

```sh
nnbuild --game exhumed --skip-menu \
    -j ~/games/powerslave -kex "/home/you/games/PowerSlave Exhumed" -map THOTH.MAP
```

## In a web browser

PowerSlave also runs in a web browser, with the demo's or your own
`STUFF.DAT`, as a program of its own (`kexhumed`). Choose `Track02.ogg` to
`Track19.ogg` and `BOOK.MOV` together with it for the music and the opening
film. A player in the browser can join a match that a desktop build hosts,
also one that is already running, over WebTransport or WebRTC on the host's
usual port; the host needs nothing extra. KEX mode is not available there.
See [Web build](../building/web.md) and
[Players in a web browser](../multiplayer/web-players.md).

## Known limits

- The video mode is not set from the command line.
- File names given without an option are ignored. Use `-g`, `-map` and `-j`.
- Players can join a running match only when the host used `--latejoin` and a
  slot is free.
- KEX mode needs the converter step described above.
- Exhumed does not take part in
  [playing one game's levels in another](overview.md#playing-one-games-levels-in-another).
