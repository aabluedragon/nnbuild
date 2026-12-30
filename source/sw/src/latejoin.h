//-------------------------------------------------------------------------
/*
This file is part of NNBuild's Shadow Warrior.

Shadow Warrior is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.

See the GNU General Public License for more details.
*/
//-------------------------------------------------------------------------

// Joining a match that is already running, leaving it, and coming back
// (master/slave mode).  How it works is described at the top of latejoin.cpp.

#ifndef latejoin_h_
#define latejoin_h_

#include "compat.h"

// --- options ---------------------------------------------------------------
void SW_NetSetLateJoin(int on);     // --latejoin: start with one other player; more may join later
void SW_NetSetStartNow(int on);     // --startnow: start alone, at once; includes --latejoin
int  SW_NetLateJoinEnabled(void);   // the match takes players while it runs (every player knows)
int  SW_NetStartNow(void);

// --- start-up (game.cpp) ---------------------------------------------------
void SW_NetBeforeConnect(void);     // after the -net options are read, before players are waited for
void SW_NetAfterConnect(void);      // when the wait for players is over
void SW_NetLevelStarted(void);      // a level is about to run on this computer

// --- the game loop ---------------------------------------------------------
void SW_NetService(void);           // once every pass of the loop that runs a level
int  SW_NetFrozen(void);            // the host has stopped the match: take no input
// A screen between two levels that waits for a key, shown since <startMs>:
// go on without the key?  (In a match that takes players as it runs.)
int  SW_NetScreenTimeUp(uint32_t startMs);

// --- a player entering a running match -------------------------------------
int  SW_NetIsLateJoiner(void);      // the host said so, and this player is not in yet
void SW_NetBeforeTick(void);        // right before every tick: a newcomer the match takes in without stopping
// network.cpp: a newcomer's inputs in the host's tick inputs from a tick on (no-stop late join)
void SW_NetStartSlotInputs(int slot, uint32_t tick);
void SW_NetInputsAt(uint32_t tick);
void SW_NetReadHeldTicks(void);
void SW_NetForgetHeldTicks(void);
void SW_SyncResetAt(int32_t start);   // sync.cpp
bool Net_Async(void);                 // network.cpp: async netplay (master/slave, not --lockstep)
void *Net_RewindKept(size_t *size);   // network.cpp: the lag compensation record (size 0: none kept)
int  SW_NetLateJoinClient(void);    // fetch the match and enter it; 0 when that failed
int  SW_NetEnteredLate(void);       // nonzero once, right after entering that way

// --- hooks in network.cpp --------------------------------------------------
// A packet of type PACKET_TYPE_LATEJOIN.  Nonzero: read no more packets now.
int  SW_NetLateJoinPacket(int from, const uint8_t *pkt, int len);
int  SW_NetSlotDead(int pnum);      // host: write a "quit" for this player
void SW_StreamHeard(int slot, int newcomer);   // host: a newcomer named (1), or an input of <slot> came (0): glue/nnbstream.h
int SW_StreamResumeEpoch(void);
uint32_t SW_NetHostSilentMs(void);  // a player: how long the host's input has been missing, in ms (0 when not stalled)
void SW_NetHeardInput(int pnum);    // host: input came from this player
void SW_NetInputEpochStarted(void); // the count of ticks starts at 0 again
void SW_NetPlayerLeft(int pnum);    // a player's "quit" has been run
void SW_NetDroppedByHost(void);     // the host wrote a "quit" for this player
// Has the host waited long enough for this player at a level barrier?
int  SW_NetBarrierGiveUp(int pnum, uint32_t waited, bool endOfRound);
// Keep the stream of packets to a player inside what the transport holds.
int  SW_NetDrainWindow(void);

// --- state sync: the host's state repairs a player's, in place -------------
// (glue/nnbresync.h; how Shadow Warrior does it is described in latejoin.cpp.)
void SW_NetResyncService(void);     // once a frame, between two ticks of a running match (MoveLoop)
// A packet of type PACKET_TYPE_RESYNC_ASK, _PIECE or _DONE.
void SW_NetResyncPacket(int from, const uint8_t *pkt, int len);
void SW_NetResyncNewCount(void);    // the count of ticks starts again (InitNetVars)
// Around each tick the game loop runs. Begin: nonzero when the tick was run
// before and is run again from the host's state (then End is called after it).
int  SW_NetResyncTickBegin(int32_t tick);
void SW_NetResyncTickEnd(void);
void SW_NetResyncTestSlowTick(void);        // a test: this computer is too slow for the match (NNB_SLOW_TICK)
int  SW_NetResyncRerun(void);       // inside such a tick: no sound, no message twice
bool SW_NetAheadSave(void);         // the match run ahead (net_ahead.cpp): the state kept
bool SW_NetAheadRestore(void);      // ... and taken back after a run
int  SW_NetResyncQuiet(void);       // a player: such ticks are still to run
int  SW_NetResyncGaveUp(void);      // a player: the host's state could not be used; the game is out of sync
int  SW_NetResyncRepairs(void);     // the match has a host whose state repairs a player's
// The state stream (glue/nnbstream.h): the host's state goes to every player
// all the time. Around each tick the game loop runs:
int  SW_NetStreamTick(void);        // a player, before it: takes the host's state of that tick; nonzero if it took one
void SW_NetStreamAfterTick(void);   // the host, after it: the state goes out when one is due

// --- save.cpp: the match as a block of memory ------------------------------
uint32_t SW_NetSnapshotFormat(void);
uint8_t *SW_SaveNetSnapshot(size_t *size);
int      SW_LoadNetSnapshot(const uint8_t *data, size_t size);
// The same for state sync: laid out so that two states of one match differ
// only where the match does. Taken in place of the state of a running match;
// 0, 1 (it does not fit, nothing changed) or -1 (it could not be read to its
// end; the level is gone).
uint8_t *SW_SaveNetState(size_t *size, size_t head, size_t tail);
int      SW_LoadNetStateInPlace(const uint8_t *data, size_t size, bool fresh = false);
int      SW_LoadNetStreamInPlace(const uint8_t *stream, size_t size, bool fresh = false);
SWBOOL   SW_SaveNetAhead(uint8_t **block, size_t *cap, size_t *size);   // the match run ahead's

#endif
