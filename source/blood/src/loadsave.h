//-------------------------------------------------------------------------
/*
Copyright (C) 2010-2019 EDuke32 developers and contributors
Copyright (C) 2019 Nuke.YKT

This file is part of NBlood.

NBlood is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License version 2
as published by the Free Software Foundation.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.

See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.
*/
//-------------------------------------------------------------------------
#pragma once
#include <stdio.h>
#include "levels.h"

// load save slot ids
enum
{
    kLoadSaveNull         = -1,
    kLoadSaveSlot0        = 0,
    kLoadSaveSlot1        = 1,
    kLoadSaveSlot2        = 2,
    kLoadSaveSlot3        = 3,
    kLoadSaveSlot4        = 4,
    kLoadSaveSlot5        = 5,
    kLoadSaveSlot6        = 6,
    kLoadSaveSlot7        = 7,
    kLoadSaveSlot8        = 8,
    kLoadSaveSlot9        = 9,

    kLoadSaveSlot10       = 10,
    kLoadSaveSlotQuick    = kLoadSaveSlot10,

    kLoadSaveSlotAutosave = 11,
    kLoadSaveSlotSpawn    = kLoadSaveSlotAutosave,
    kLoadSaveSlotKey      = 12,
    kMaxLoadSaveSlot      = 13,
};

class LoadSave {
public:
    static LoadSave head;
    static FILE *hSFile;
    static int hLFile;
    LoadSave *prev;
    LoadSave *next;
    LoadSave() {
        prev = head.prev;
        prev->next = this;
        next = &head;
        next->prev = this;
    }
    LoadSave(int dummy)
    {
        UNREFERENCED_PARAMETER(dummy);
        next = prev = this;
    }
    //~LoadSave() { }
    virtual void Save(void);
    virtual void Load(void);
    void Read(void *, int);
    void Write(void const *, int);
    static void LoadGame(char *);
    static void SaveGame(char *);

    // NNBuild: the state of a running network match, kept in memory instead of
    // a file (joining a match that is already running, see network.cpp).
    static bool bNetSnapshot;           // set while such a state is written or read
    static char *SaveNetSnapshot(int *pnSize);  // the caller frees the result with Xfree()
    static void LoadNetSnapshot(const char *pData, int nSize);
    // NNBuild: state sync (glue/nnbresync.h, network.cpp). The state of the
    // match that one player takes in place, while the host and the others
    // play on: it has to be exactly what the host holds, so it also has
    // what loading otherwise makes again (the dudes' AI states as numbers,
    // actInit() and aiInit() are left out), its tables have a fixed place
    // (the difference between two states is what goes to the player) and
    // its blocks are not packed. Loading it keeps what is this computer's
    // own. bNetSnapshot is set with it.
    static bool bNetRepair;
    // Xfree(); NULL: it could not be written. The state lies <nHead> bytes
    // into the block, for what the caller puts in front of it without
    // copying it (the block has room for *pnCap bytes in all).
    static char *SaveNetRepair(int *pnSize, int nHead = 0, int *pnCap = NULL);
    // A block of such a state (*pnCap bytes) for the next one: no longer the caller's.
    static void GiveNetRepairMemory(void *pBlock, int nCap);
    // <bNewLevel>: it is of a level this game is not in (a demo, netDemoLoad):
    // there is nothing of this computer's own to keep.
    static void LoadNetRepair(const char *pData, int nSize, bool bNewLevel = false);
    static bool bNetRepairFailed;       // writing: something has no place in such a state
    // A 32-bit and a 64-bit program read each other's state of a network
    // match: of structures that hold pointers (PLAYER, XSPRITE, SEQINST) it
    // has only the bytes from <nFrom> on, <nBytes> of each of the <nCount>
    // structures <nStride> bytes apart. The pointers are made again on loading.
    void WriteParts(void const *pArray, int nCount, int nStride, int nFrom, int nBytes);
    void ReadParts(void *pArray, int nCount, int nStride, int nFrom, int nBytes);
    // The size of the part of a PLAYER and of an XSPRITE that state holds,
    // which a joining player's program must share with the host's (network.cpp).
    static int NetPlayerSize(void);
    static int NetXSpriteSize(void);
private:
    static char *pMemSave;              // output buffer while writing to memory
    static int nMemSaveSize, nMemSaveCap;
    static const char *pMemLoad;        // input buffer while reading from memory
    static int nMemLoadSize, nMemLoadPos;
    static void RawRead(void *, int);
    static void RawWrite(void const *, int);
};

extern unsigned int gSavedOffset;
extern GAMEOPTIONS gSaveGameOptions[kMaxLoadSaveSlot];
extern int gSaveGameProfileSkill[kMaxLoadSaveSlot];
extern char *gSaveGamePic[kMaxLoadSaveSlot];
bool LoadSavedInCurrentSession(int nSlot);
void LoadUpdateSaveGame(int nSlot, int nSkill);
void LoadSavedInfo(void);
void LoadAutosavedInfo(void);
void LoadSaveSetup(void);
