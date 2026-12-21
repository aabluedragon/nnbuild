//-------------------------------------------------------------------------
/*
Copyright (C) 2010-2019 EDuke32 developers and contributors
Copyright (C) 2019 sirlemonhead, Nuke.YKT

This file is part of PCExhumed.

PCExhumed is free software; you can redistribute it and/or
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

#ifndef __save_h__
#define __save_h__

#include "engine.h"
#include <stdio.h>

class LoadSave
{
public:
    static LoadSave head;
    static buildvfs_fd hSFile;
    static buildvfs_fd hLFile;
    LoadSave* prev;
    LoadSave* next;
    LoadSave()
    {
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
    virtual void Save();
    virtual void Load();
    void Read(void*, int);
    void Write(void*, int);
    // A value that is this computer's own (its clocks, its view, its status
    // bar, its map as far as seen): read like any other, except while the
    // host's state is taken in place (LoadNetworkSnapshotInPlace), when it is
    // stepped over and stays as it is.
    void ReadMine(void*, int);
    // The path is exact, allowing independent campaign, test and network-state files.
    // A null or empty path retains the legacy save3.gam fallback.
    static void LoadGame(const char* path);
    static void SaveGame(const char* path);
    // EXSN is an all-player world image used only by the multiplayer late-join
    // protocol, apart from ordinary EXSV saves, whose one-local-player layout
    // remains compatible. It has no header of its own: it travels in the state
    // container (glue/nnbstate.h), whose format is NetworkSnapshotFormat().
    static void LoadNetworkSnapshot(const char* path);
    static void SaveNetworkSnapshot(const char* path);
    static int IsNetworkSnapshot();
    static uint32_t NetworkSnapshotFormat();
    // State sync (nnbnet.cpp, glue/nnbresync.h): the same image written to
    // memory, between two ticks of a running match, and taken in place by a
    // player in the match: the world becomes the host's, and what is this
    // computer's own stays (ReadMine). The first returns a malloc()ed block
    // of *pCap bytes with the image's *pSize bytes behind nHead free ones
    // (room for what the caller puts in front, so that the image is not
    // copied again). The second returns NULL, or why the image could not be
    // used. bStream: a state of the state stream, of which several come a
    // second. bSoundsLater: the caller runs ticks again first and then calls
    // SoundResyncStopStray itself (a state of the state stream that lies
    // before the tick the game had run to).
    static uint8_t* SaveNetworkSnapshotMemory(int32_t nHead, int32_t* pSize, int32_t* pCap);
    // A demo's state (matchdemo.cpp) of another level than the one loaded.
    static const char* LoadDemoSnapshot(const uint8_t* pImage, int32_t nSize);
    static void GiveNetworkSnapshotMemory(uint8_t* pBlock, int32_t nCap);   // NNBuild: a block of SaveNetworkSnapshotMemory to use again
    static const char* LoadNetworkSnapshotInPlace(const uint8_t* pImage, int32_t nSize, int bStream = 0, int bSoundsLater = 0, int bAhead = 0);
    static int IsInPlace();
    // Testing aid (NNB_EXNET_STATESUMS, nnbnet.cpp): a line for every value
    // the image holds, with its checksum, to compare two computers' states of
    // one tick: "<tick> <module>.<value> <bytes> <checksum>".
    static void WriteStateSums(FILE* fp, uint32_t nTick);
};

void LoadSaveSetup();

int savegame(int nSlot);
int loadgame(int nSlot);

#endif
