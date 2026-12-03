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
int  SW_NetLateJoinClient(void);    // fetch the match and enter it; 0 when that failed
int  SW_NetEnteredLate(void);       // nonzero once, right after entering that way

// --- hooks in network.cpp --------------------------------------------------
// A packet of type PACKET_TYPE_LATEJOIN.  Nonzero: read no more packets now.
int  SW_NetLateJoinPacket(int from, const uint8_t *pkt, int len);
int  SW_NetSlotDead(int pnum);      // host: write a "quit" for this player
uint32_t SW_NetHostSilentMs(void);  // a player: how long the host's input has been missing, in ms (0 when not stalled)
void SW_NetHeardInput(int pnum);    // host: input came from this player
void SW_NetInputEpochStarted(void); // the count of ticks starts at 0 again
void SW_NetPlayerLeft(int pnum);    // a player's "quit" has been run
void SW_NetDroppedByHost(void);     // the host wrote a "quit" for this player
// Host, waiting at a barrier since <waitStart> for <pnum>: stop waiting?
int  SW_NetBarrierGiveUp(int pnum, uint32_t waitStart);
// Keep the stream of packets to a player inside what the transport holds.
int  SW_NetDrainWindow(void);

// --- save.cpp: the match as a block of memory ------------------------------
uint32_t SW_NetSnapshotFormat(void);
uint8_t *SW_SaveNetSnapshot(size_t *size);
int      SW_LoadNetSnapshot(const uint8_t *data, size_t size);

#endif
