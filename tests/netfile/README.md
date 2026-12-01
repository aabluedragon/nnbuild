# Sending a file to a player who joins late

`run.sh`: a host offers a file with `--netfile` and starts its match; a player
who does not have the file joins while it runs. The test passes when the
player has a byte-for-byte copy and got into the match with no loss of sync.
For Shadow Warrior, Blood, Redneck Rampage and Exhumed, which push their files with the
shared transfer (`source/glue/nnbxfer.h` through `netshared.h`).

```sh
NNB_DATA=$HOME/dev/build247/data tests/netfile/run.sh            # all four
NNB_DATA=$HOME/dev/build247/data tests/netfile/run.sh sw blood   # some of them
```

`NNB_DATA` holds the free versions: `sw-shareware/SW.GRP`, `blood-shareware/`
`rr-demo/` and `exhumed-demo/` (the 1996 PowerSlave demo's STUFF.DAT and the
other data files of its `pwrslave.zip`). Duke Nukem 3D sends its files with the same transfer, asking
the player first; its user maps are tested with
`DUKE_LEVEL="-map /path/to/file.map" tests/duke/rejoin.sh` (a full version of
the game: the shareware one takes no user maps).

Two things to know when changing the command lines: in Shadow Warrior
everything after `-net` is the transport's, so `--netfile` goes before it, and
Blood does not take `-masteraddr`.
