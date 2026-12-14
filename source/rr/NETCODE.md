# Redneck Rampage: the state stream

The rest of Redneck Rampage's netcode is described in
`source/nnbuild/NETCODE.md` (state sync: "State sync in Redneck Rampage").
This section belongs behind that one.

### The state stream in Redneck Rampage (`source/rr/src/net.cpp`, `savegame.cpp`, `sounds.cpp`)

The host sends the state of the match to every player all the time
(`source/glue/nnbstream.h`): ten times a second, `--staterate <n>` for
another rate, `--staterate 0` for the match of 1.0.39 (state sync only).

- **The state and the load are state sync's**: `Net_WriteMatchState(true)`,
  6.0 MB not packed, and `Net_ResyncLoad` in place. About 3 ms to write a
  state and make its difference on the host, about 1 ms to load it.
- **Two ways to a player.** Keys go as the pieces of a state sync message
  (`PACKET_RESYNC_STATE`, answered with `PACKET_RESYNC_DONE`, which
  `NNB_StreamHostAck` reads first). Snapshots go on an enet channel of their
  own, `CHAN_STREAM`: unsequenced packets of at most 1040 bytes, host to
  player only, so a lost one is not sent again and holds nothing up. The
  channel is counted in `CHAN_MAX`, which every enet host and connection is
  made with. Network version 9.
- **Where it runs.** Host: `Net_ResyncService` runs `NNB_StreamHostPump` in
  place of `NNB_ResyncHostRun`; `Net_StreamAfterTick`, right behind every
  tick in `G_MoveLoop`, writes the state when one is due and flushes enet.
  Player: packets of `CHAN_STREAM` go to `NNB_StreamPlayerDatagram` as they
  are read; `Net_StreamTick`, before every tick in `G_MoveLoop`, takes the
  state of that tick, and the loop looks again whether the tick can be run.
- **A host hands out a tick's inputs before it runs that tick** (its jitter
  buffer), so the state of a tick leaves a few milliseconds behind that
  tick's inputs. A player that has run the tick by then goes back to the
  state and runs that one tick again, silent.
- **No "out of sync" while a player is fed**: `g_rrSync.streamMask` (host:
  every player; player: the host, while it holds a key). The values are
  still compared and counted.
- **The view.** A state of the stream leaves the prediction alone: the copy
  the view is drawn from (`mypos`, `omypos`...), the records of the predicted
  ticks and their count. `Net_CorrectPrediction` after the next tick starts
  the copy again only if the state put the player somewhere else. (State
  sync's load starts it again every time.)
- **Kept as this computer's own across a state**, besides what state sync
  keeps: of a player `visibility`, `orotscrnang`, `fta`, `ftq`, `pals` and
  the `drug_*` fields; of a sprite `dispicnum`, the clock of its model's
  animation (`mdanimcur`, `mdanimtims`) and its Polymer light, when the
  sprite is the same one still (`G_NetSnapshotKeepOwn`,
  `G_NetSnapshotOwnBack`). A load in place does not make Polymer build its
  copy of the level again, and a host does not put its lights out when it
  writes its state for a player. `level_end_timer`, which each computer
  counts in its own player, is taken from the host's.
- **Sounds.** A sound whose sprite was gone before the state plays to its
  end. After a state of a tick gone by, the sounds are looked at once the
  ticks since have been run again (`S_ResyncSettleVoices`): one is stopped
  only when its sprite is not the same one any more. A tick that is run
  again does not stop all sounds a second time (diving, the end of a level).
- **A place that changes hands** is not "there" for the stream until the
  host's next round (`s_streamLeft`), so the one who had it is forgotten
  first.
- **Tests:** `tests/statestream/run.sh rr`, and `RR_STATECHECK=2` with it or
  with `tests/rr/latejoin.sh` (`RUN_ENV`): what differs between a player's
  own state and the host's at every state taken, by block.
