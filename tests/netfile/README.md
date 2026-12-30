# Joining a match with custom content

Run the catalogue tests without a network connection or game data.

```sh
tests/netfile/catalogue.sh
```

The test substitutes HTTP responses and uses the real JSON and ZIP readers.
It covers stored and deflated entries, whole mods, wrong revisions, truncated
responses, bad archive paths, cancellation and timeouts.

## Native joins

`run.sh` runs one hidden host and one client at a time. Both have a file named
`nftest.dat` with different bytes. The client must receive the server's copy
in `netcache`, keep its own file and get into the match. The host also
offers a private TypeScript file and a data ZIP containing scripts. Only
the ZIP may transfer. Its scripts must stay inside the package and never run.
Set
`NF_CATALOGUE_FILE` to an exact copy of a published file to also check that
the client gets it from NukemNet and the host sends no chunks for it.
Redneck Rampage and Blood also join generated maps with a different local
revision of the same size. The Redneck host uses a subfolder. Blood checks
the map data separately from its checksum footer.

```sh
export NNB_DATA="$HOME/dev/build247/data"
tests/netfile/run.sh
NF_CATALOGUE_FILE="$HOME/dev/build247/vienna/duke/maps/iod2.map" tests/netfile/run.sh rr sw
```

The data directory contains the free versions in `sw-shareware`,
`blood-shareware`, `rr-demo` and `exhumed-demo`. Set `NNB_BIN` to test a
different native executable. For Duke use
`DUKE_LEVEL="-map /path/to/file.map" tests/duke/rejoin.sh`.

The Redneck Rampage lobby tests use a host map in a subfolder. One client
has the verified file under its basename and an unrelated copy under the
host's path. The other needs a download and must keep its own same-name map.
Run each case with one host and one client.

```sh
export NNB_RR_DATA="$NNB_DATA/rr-demo" NNB_RR_USER_MAP=/path/to/level.map
tests/rr/latejoin.sh usermap-local
tests/rr/latejoin.sh usermap-download
```

## Browser join

With the same native binary and data, a built `dist/web-rr` and the browser
setup from [webnet](../webnet/README.md), run the WebTransport test.

```sh
tests/netfile/web.sh
WEB_QUERY=jspi=0 tests/netfile/web.sh
```

The browser receives an exact mod and a wrong map revision from a simulated
catalogue. The test checks the displayed sources, the mounted mod, the map
bytes delivered by the server, and the original local map. It also checks
that the host never sent the mod. Use `WEB_DIR` to select a different web build.
