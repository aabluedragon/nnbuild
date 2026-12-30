# Script host checks

From the repository root, run the storage and permission tests without
game data. These compile the same C++ code as the launcher and JS host.
Use `SANITIZE=1` to enable the address and undefined behavior sanitizers.

```sh
tests/scripts/sandbox-files.sh
```

Build the unified native `nnbuild` first for the remaining native checks.
Set `NNB_BIN` to an absolute executable path to use a different binary.

```sh
python3 tests/scripts/sandbox_project.py
export NNB_DATA="$HOME/dev/build247/data"
python3 tests/scripts/sandbox.py duke sw blood rr exhumed
```

The project check uses a temporary copy of Ashline Relay, a local operator
entry, and project ZIPs. It checks component lifetimes, shared state,
isolated storage across launches, and opt-in and cache rules. The native
host check runs independent mods with and without grants, a private
administration script and a local HTTP server. It covers imports, private
files, network and console denials, socket callbacks, errors, timers, and
Duke shutdown with an outstanding request. No public game server is needed.

For the other games use the data paths from [the bot tests](../bots/run.py)
and run `python3 tests/scripts/sandbox.py atomic ionfury aftershock nam ww2gi`.
See [the transfer tests](../netfile/README.md) for a host sending a ZIP
with a script and [the round tests](../rounds/live.py) for real joins and
map changes using `--server-js`.

For the browser check use a Duke build with scripting support and
[the web test tools](../webnet/README.md). The test adds a local mod to
a temporary page, reloads it to verify persistent private storage, and
starts a second page that must reject a permission grant in the URL.

```sh
NNB_GRP="$NNB_DATA/duke3d-shareware/DUKE3D.GRP" tests/scripts/sandbox-web.sh
```

Set `WEB_DIR` to choose a build other than `dist/web`. Set `WORK` to an
absolute directory to keep the browser logs.
