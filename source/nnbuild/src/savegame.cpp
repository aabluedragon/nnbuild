//-------------------------------------------------------------------------
/*
Copyright (C) 1996, 2003 - 3D Realms Entertainment
Copyright (C) 2000, 2003 - Matt Saettler (EDuke Enhancements)
Copyright (C) 2004, 2007 - EDuke32 developers

This file is part of EDuke32

EDuke32 is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License version 2
as published by the Free Software Foundation.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.

See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.
*/
//-------------------------------------------------------------------------

#include "duke3d.h"
#include <vector>
#include "gameexec.h"
#include "md4.h"

#define BITPTR_POINTER 1

void ReadSaveGameHeaders(void)
{
    int32_t dummy,j;
    int32_t i;
    char fn[13];
    int32_t fil;

    Bstrcpy(fn,"egam_.sav");

    for (i=0; i<10; i++)
    {
        fn[4] = i+'0';
        if ((fil = kopen4loadfrommod(fn,0)) == -1) continue;
        if (kdfread(&j,sizeof(j),1,fil) != 1)
        {
            kclose(fil);
            continue;
        }
        if (kdfread(g_szBuf,j,1,fil) != 1)
        {
            kclose(fil);
            continue;
        }
        if (kdfread(&dummy,sizeof(dummy),1,fil) != 1)
        {
            kclose(fil);
            continue;
        }
        if (dummy != BYTEVERSION)
        {
            kclose(fil);
            continue;
        }
        if (kdfread(&dummy,sizeof(dummy),1,fil) != 1)
        {
            kclose(fil);
            continue;
        }
        if (kdfread(&ud.savegame[i][0],19,1,fil) != 1)
        {
            ud.savegame[i][0] = 0;
        }
        kclose(fil);
    }
}

int32_t G_LoadSaveHeader(char spot,struct savehead *saveh)
{
    char fn[13];
    int32_t fil;
    int32_t bv;

    strcpy(fn, "egam0.sav");
    fn[4] = spot+'0';

    if ((fil = kopen4loadfrommod(fn,0)) == -1) return(-1);

    walock[TILE_LOADSHOT] = 255;

    if (kdfread(&bv,sizeof(bv),1,fil) != 1) goto corrupt;
    if (kdfread(g_szBuf,bv,1,fil) != 1) goto corrupt;
    g_szBuf[bv]=0;
    //    AddLog(g_szBuf);

    if (kdfread(&bv,sizeof(bv),1,fil) != 1) goto corrupt;

    if (kdfread(&saveh->numplr,sizeof(saveh->numplr),1,fil) != 1) goto corrupt;

    if (kdfread(saveh->name,sizeof(saveh->name),1,fil) != 1) goto corrupt;
    if (kdfread(&saveh->volnum,sizeof(saveh->volnum),1,fil) != 1) goto corrupt;
    if (kdfread(&saveh->levnum,sizeof(saveh->levnum),1,fil) != 1) goto corrupt;
    if (kdfread(&saveh->plrskl,sizeof(saveh->plrskl),1,fil) != 1) goto corrupt;
    if (kdfread(saveh->boardfn,sizeof(saveh->boardfn),1,fil) != 1) goto corrupt;

    if (waloff[TILE_LOADSHOT] == 0) g_cache.allocateBlock(&waloff[TILE_LOADSHOT],320*200,&walock[TILE_LOADSHOT]);
    tilesiz[TILE_LOADSHOT].x = 200;
    tilesiz[TILE_LOADSHOT].y = 320;
    if (kdfread((char *)waloff[TILE_LOADSHOT],320,200,fil) != 200) goto corrupt;
    tileInvalidate(TILE_LOADSHOT,0,255);

    kclose(fil);

    return(0);
corrupt:
    kclose(fil);
    return 1;
}

static int32_t sv_loadBoardMD4(char* const fn)
{
    buildvfs_kfd fil;
    if ((fil = kopen4load(fn, 0)) == buildvfs_kfd_invalid)
        return -1;

    klseek(fil, 0, SEEK_SET);
    int32_t boardsize = kfilelength(fil);
    uint8_t* fullboard = (uint8_t*)Xmalloc(boardsize);
    bool failed = kread_and_test(fil, fullboard, boardsize);
    kclose(fil);
    if (failed)
    {
        Xfree(fullboard);
        return -1;
    }

    md4once(fullboard, boardsize, g_loadedMapHack.md4);
    Xfree(fullboard);
    return 0;
}

static void sv_loadMhk(char* currentboardfilename)
{
    bool loadedMhk = false;
    if (sv_loadBoardMD4(currentboardfilename) == 0)
    {
        auto mhkInfo = (usermaphack_t*)bsearch(&g_loadedMapHack, usermaphacks, num_usermaphacks,
            sizeof(usermaphack_t), compare_usermaphacks);

        if (mhkInfo && (loadedMhk = (engineLoadMHK(mhkInfo->mhkfile) == 0)))
            LOG_F(INFO, "Loaded map hack file \"%s\"", mhkInfo->mhkfile);
    }

    if (!loadedMhk)
    {
        append_ext_UNSAFE(currentboardfilename, ".mhk");
        if (engineLoadMHK(currentboardfilename) == 0)
            LOG_F(INFO, "Loaded map hack file \"%s\"", currentboardfilename);
    }
}

// Projectile processing

static projectile_t *savegame_projectiledata;
static uint8_t       savegame_projectiles[bitmap_size(MAXTILES)];
static int32_t       savegame_projectilecnt = 0;

// Both passes of a speculative run execute on this game thread. The CON
// program and projectile allocations stay in place. Keep the mutable tile
// fields and projectile values in process until those passes finish.
static tiledata_t localCheckpointTiles[MAXTILES];
static ProjectileSettings localCheckpointProjectiles;

static void sv_preprojectilesave()
{
    savegame_projectilecnt = 0;
    Bmemset(savegame_projectiles, 0, sizeof(savegame_projectiles));

    for (auto & i : g_tile)
        if (i.proj)
            savegame_projectilecnt++;

    if (savegame_projectilecnt > 0)
        savegame_projectiledata = (projectile_t *) Xrealloc(savegame_projectiledata, sizeof(projectile_t) * savegame_projectilecnt);

    for (int i = 0, cnt = 0; i < MAXTILES; i++)
    {
        if (g_tile[i].proj)
        {
            savegame_projectiles[i>>3] |= 1<<(i&7);
            Bmemcpy(&savegame_projectiledata[cnt++], g_tile[i].proj, sizeof(projectile_t));
        }
    }
}

// NNBuild: a saved game holds the projectiles as they are (proj), not their
// defaults (defproj), which a new level copies back over them
// (Gv_ResetSystemDefaults). Loading used to leave the defaults as whatever the
// new allocation held: on a player who had joined a running match (the late
// join loads a snapshot), every projectile a script defines (Ion Fury's
// blood, sparks, ...) did nothing after the next level change, and the match
// went out of step. The defaults come from this program's own CON, the same
// on every computer; they are kept across the load. The old allocations are
// freed rather than lost under the file's stale pointers.
// Plain arrays, not std::vector: in the 64-bit web build (memory64) the
// vectors here came out of push_back with no storage and a wild size, and
// freeing their "pointers" crashed every browser player joining an Ion Fury
// match.
struct sv_keptProjectile { int tile; projectile_t def; };
static sv_keptProjectile *sv_keptProjectileDefaults;
static int sv_numKeptProjectileDefaults;
static projectile_t **sv_oldProjectileBlocks;
static int sv_numOldProjectileBlocks;

static void sv_keepProjectileDefaults(void)
{
    int numDefaults = 0, numBlocks = 0;
    for (auto const &tile : g_tile)
    {
        numDefaults += tile.defproj != NULL;
        numBlocks += tile.proj != NULL;
    }
    DO_FREE_AND_NULL(sv_keptProjectileDefaults);
    DO_FREE_AND_NULL(sv_oldProjectileBlocks);
    sv_numKeptProjectileDefaults = sv_numOldProjectileBlocks = 0;
    if (numDefaults)
        sv_keptProjectileDefaults = (sv_keptProjectile *)Xmalloc(numDefaults * sizeof(sv_keptProjectile));
    if (numBlocks)
        sv_oldProjectileBlocks = (projectile_t **)Xmalloc(numBlocks * sizeof(projectile_t *));
    for (int i = 0; i < MAXTILES; i++)
    {
        if (g_tile[i].defproj)
        {
            sv_keptProjectileDefaults[sv_numKeptProjectileDefaults].tile = i;
            sv_keptProjectileDefaults[sv_numKeptProjectileDefaults++].def = *g_tile[i].defproj;
        }
        if (g_tile[i].proj)
            sv_oldProjectileBlocks[sv_numOldProjectileBlocks++] = g_tile[i].proj;
    }
}

static void sv_restoreProjectileDefaults(void)
{
    for (int i = 0; i < sv_numOldProjectileBlocks; i++)
        Xfree(sv_oldProjectileBlocks[i]);
    DO_FREE_AND_NULL(sv_oldProjectileBlocks);
    sv_numOldProjectileBlocks = 0;
    for (auto &tile : g_tile)   // the file's pointers mean nothing here
        if (!tile.proj)
            tile.defproj = NULL;
    for (int i = 0; i < sv_numKeptProjectileDefaults; i++)
    {
        auto const &kept = sv_keptProjectileDefaults[i];
        auto &tile = g_tile[kept.tile];
        if (!tile.proj)   // defined by the script but not in the file: as defined
        {
            C_AllocProjectile(kept.tile);
            *tile.proj = kept.def;
        }
        *tile.defproj = kept.def;
    }
    DO_FREE_AND_NULL(sv_keptProjectileDefaults);
    sv_numKeptProjectileDefaults = 0;
}

static void sv_postprojectilesave()
{
    DO_FREE_AND_NULL(savegame_projectiledata);
}

static void sv_preprojectileload()
{
    savegame_projectilecnt = 0;

    for (int i = 0; i < MAXTILES; i++)
    {
        if (bitmap_test(savegame_projectiles, i))
            savegame_projectilecnt++;
    }

    if (savegame_projectilecnt > 0)
        savegame_projectiledata = (projectile_t *) Xrealloc(savegame_projectiledata, sizeof(projectile_t) * savegame_projectilecnt);
}

static void sv_postprojectileload()
{
    for (int i = 0, cnt = 0; i < MAXTILES; i++)
    {
        if (bitmap_test(savegame_projectiles, i))
        {
            C_AllocProjectile(i);
            Bmemcpy(g_tile[i].proj, &savegame_projectiledata[cnt++], sizeof(projectile_t));
        }
    }

    DO_FREE_AND_NULL(savegame_projectiledata);
}

// hack
static int different_user_map;

// NNBuild: the late-join snapshot is the same for 32-bit and 64-bit programs
// (a web browser usually runs the 32-bit build, nearly every host is a 64-bit
// program). A saved game keeps writing what it always wrote; the snapshot
// writes the parts that depend on the size of a pointer in a fixed form:
// - g_tile[]: execPtr and loadPtr as indices into apScript (int32, -1 for
//   none), flags and cacherange; proj and defproj are not written (a loaded
//   game builds them again from the projectile data that follows);
// - apScript[]: every entry as 64 bits, the entries that point into the
//   script (bitptr) as indices, not as byte offsets, and the entries that hold
//   a distance in bytes (a switch's end, g_scriptByteOffsetSlots: their
//   positions go first) as a number of entries;
// - not at all: the actors' "script pointer" flags (T2, T5 and T6 hold
//   indices into the script, never addresses) and g_dynTileList (names and
//   pointers into the program, the same in every copy of it);
// - the gamevars: Gv_WriteSave / Gv_ReadSave.
// Everything else the snapshot holds has the same size in both builds.
#pragma pack(push, 1)
struct sv_portableTile { int32_t execIdx, loadIdx; uint32_t flags; int32_t cacherange; };
#pragma pack(pop)

static int32_t sv_scriptIndex(intptr_t const *ptr)
{
    return ptr ? (int32_t)(ptr - apScript) : -1;
}

static void sv_writePortableTiles(FILE *fil)
{
    auto *recs = (sv_portableTile *)Xmalloc(sizeof(sv_portableTile) * MAXTILES);
    for (int i = 0; i < MAXTILES; i++)
    {
        recs[i].execIdx = B_LITTLE32(sv_scriptIndex(g_tile[i].execPtr));
        recs[i].loadIdx = B_LITTLE32(sv_scriptIndex(g_tile[i].loadPtr));
        recs[i].flags = B_LITTLE32(g_tile[i].flags);
        recs[i].cacherange = B_LITTLE32(g_tile[i].cacherange);
    }
    dfwrite(recs, sizeof(sv_portableTile), MAXTILES, fil);
    Xfree(recs);
}

// Read before apScript exists: the indices are kept in execPtr and loadPtr
// (as numbers + 1, so none stays NULL) until sv_fixPortableTiles.
static int sv_readPortableTiles(int fil)
{
    auto *recs = (sv_portableTile *)Xmalloc(sizeof(sv_portableTile) * MAXTILES);
    int const ok = kdfread(recs, sizeof(sv_portableTile), MAXTILES, fil) == MAXTILES;
    if (ok)
        for (int i = 0; i < MAXTILES; i++)
        {
            int32_t const execIdx = B_LITTLE32(recs[i].execIdx), loadIdx = B_LITTLE32(recs[i].loadIdx);
            g_tile[i].execPtr = (intptr_t *)(intptr_t)(execIdx + 1);
            g_tile[i].loadPtr = (intptr_t *)(intptr_t)(loadIdx + 1);
            g_tile[i].flags = B_LITTLE32(recs[i].flags);
            g_tile[i].cacherange = B_LITTLE32(recs[i].cacherange);
            g_tile[i].proj = g_tile[i].defproj = NULL;
        }
    Xfree(recs);
    return ok ? 0 : 1;
}

static int sv_fixPortableTiles(void)
{
    for (auto &tile : g_tile)
    {
        intptr_t const execIdx = (intptr_t)tile.execPtr - 1, loadIdx = (intptr_t)tile.loadPtr - 1;
        if (execIdx < -1 || execIdx >= g_scriptSize || loadIdx < -1 || loadIdx >= g_scriptSize)
            return 1;
        tile.execPtr = execIdx >= 0 ? apScript + execIdx : NULL;
        tile.loadPtr = loadIdx >= 0 ? apScript + loadIdx : NULL;
    }
    return 0;
}

// A recorded switch end that still is one: a distance in bytes to a place in
// the script, not a pointer, and listed once.
static bool sv_isSwitchEnd(int32_t const slot, uint8_t *seen)
{
    if (slot < 0 || slot >= g_scriptSize || bitmap_test(seen, slot))
        return false;
    intptr_t const end = apScript[slot];
    if ((bitptr[slot >> 3] & (BITPTR_POINTER << (slot & 7))) ||
        end <= 0 || end % (intptr_t)sizeof(intptr_t) || end / (intptr_t)sizeof(intptr_t) > g_scriptSize)
        return false;
    bitmap_set(seen, slot);
    return true;
}

static void sv_writePortableScript(FILE *fil)
{
    auto *seen = (uint8_t *)Xcalloc(1, (g_scriptSize + 7) >> 3);
    auto *slots = (int32_t *)Xmalloc(sizeof(int32_t) * max(1, g_numScriptByteOffsetSlots));
    int32_t numSlots = 0;
    for (int i = 0; i < g_numScriptByteOffsetSlots; i++)
        if (sv_isSwitchEnd(g_scriptByteOffsetSlots[i], seen))
            slots[numSlots++] = g_scriptByteOffsetSlots[i];
    Xfree(seen);
    dfwrite(&numSlots, sizeof(numSlots), 1, fil);
    if (numSlots > 0)
        dfwrite(slots, sizeof(int32_t), numSlots, fil);

    auto *wide = (int64_t *)Xmalloc(sizeof(int64_t) * g_scriptSize);
    for (int i = 0; i < g_scriptSize; i++)
    {
        int64_t v = (int64_t)apScript[i];
        if (bitptr[i >> 3] & (BITPTR_POINTER << (i & 7)))
            v = (intptr_t *)apScript[i] - apScript;
        wide[i] = v;
    }
    for (int i = 0; i < numSlots; i++)
        wide[slots[i]] /= (int64_t)sizeof(intptr_t);
    Xfree(slots);
    for (int i = 0; i < g_scriptSize; i++)
        wide[i] = B_LITTLE64(wide[i]);
    dfwrite(wide, sizeof(int64_t), g_scriptSize, fil);
    Xfree(wide);
}

static int sv_readPortableScript(int fil)
{
    int32_t numSlots;
    if (kdfread(&numSlots, sizeof(numSlots), 1, fil) != 1 || numSlots < 0 || numSlots > g_scriptSize)
        return 1;
    int32_t *slots = numSlots > 0 ? (int32_t *)Xmalloc(sizeof(int32_t) * numSlots) : nullptr;
    if (numSlots > 0 && kdfread(slots, sizeof(int32_t), numSlots, fil) != numSlots)
    {
        Xfree(slots);
        return 1;
    }

    auto *wide = (int64_t *)Xmalloc(sizeof(int64_t) * g_scriptSize);
    int ok = kdfread(wide, sizeof(int64_t), g_scriptSize, fil) == g_scriptSize;
    for (int i = 0; ok && i < numSlots; i++)
    {
        if ((unsigned)slots[i] >= (unsigned)g_scriptSize)
            ok = 0;
        else
            wide[slots[i]] = B_LITTLE64((int64_t)B_LITTLE64(wide[slots[i]]) * (int64_t)sizeof(intptr_t));
    }
    Xfree(slots);
    for (int i = 0; ok && i < g_scriptSize; i++)
    {
        int64_t const v = (int64_t)B_LITTLE64(wide[i]);
        if (bitptr[i >> 3] & (BITPTR_POINTER << (i & 7)))
        {
            if (v < 0 || v > g_scriptSize)
                ok = 0;
            else
                apScript[i] = (intptr_t)(apScript + v);
        }
        else
            apScript[i] = (intptr_t)v;
    }
    Xfree(wide);
    return ok ? 0 : 1;
}

// Older compilers could drop an entire else block when its last operand
// looked like a brace (e.g. a Duke64 state address). A full join installs
// the host's script, but the event entry points come from our compiler.
// Recognize the missing block by its exact jump span and check every event
// against the host's opcode and source line before moving any entry point.
static void sv_fixLegacyEventOffsets(intptr_t const *local, int localSize)
{
    int const missing = localSize - g_scriptSize;
    if (!local || missing < 4)
        return;

    int start = 0;
    while (start < g_scriptSize && (bitmap_test(bitptr, start) || local[start] == apScript[start]))
        ++start;
    int const end = start + missing;
    if (start == g_scriptSize || VM_DECODE_INST(local[start]) != CON_ELSE ||
        local[start + 1] != (intptr_t)(local + end) || VM_DECODE_INST(local[start + 2]) != CON_LEFTBRACE ||
        VM_DECODE_INST(local[end - 1]) != CON_RIGHTBRACE || local[end] != apScript[start])
        return;

    for (auto entry : apScriptEvents)
    {
        if (!entry)
            continue;
        if (entry < 0 || entry >= localSize || (entry >= start && entry < end))
            return;
        auto const index = entry < start ? entry : entry - missing;
        if (bitmap_test(bitptr, index) || local[entry] != apScript[index])
            return;
    }

    for (auto &entry : apScriptEvents)
        if (entry >= end)
            entry -= missing;
    // Future portable saves also use compiler indices to find switch ends.
    for (int i = 0; i < g_numScriptByteOffsetSlots; ++i)
    {
        int32_t &slot = g_scriptByteOffsetSlots[i];
        if (slot >= start)
            slot = slot < end ? -1 : slot - missing;
    }
    LOG_F(INFO, "Matched CON event offsets to the older host's script.");
}

void G_ResetWorldInterpolations(void)
{
    g_interpolationCnt = 0;
    startofdynamicinterpolations = 0;

    for (int k = headspritestat[STAT_EFFECTOR]; k >= 0; k = nextspritestat[k])
    {
        switch (sprite[k].lotag)
        {
        case SE_31_FLOOR_RISE_FALL:
            G_SetInterpolation(&sector[sprite[k].sectnum].floorz);
            break;
        case SE_32_CEILING_RISE_FALL:
            G_SetInterpolation(&sector[sprite[k].sectnum].ceilingz);
            break;
        case SE_25_PISTON:
        case SE_17_WARP_ELEVATOR:
            G_SetInterpolation(&sector[sprite[k].sectnum].floorz);
            G_SetInterpolation(&sector[sprite[k].sectnum].ceilingz);
            break;
        case SE_0_ROTATING_SECTOR:
        case SE_5:
        case SE_6_SUBWAY:
        case SE_11_SWINGING_DOOR:
        case SE_14_SUBWAY_CAR:
        case SE_15_SLIDING_DOOR:
        case SE_16_REACTOR:
        case SE_26:
        case SE_30_TWO_WAY_TRAIN:
            Sect_SetInterpolation(SECT(k), true);
            break;
        }
    }

    G_BackupInterpolations();
    for (int i = g_animateCount - 1; i >= 0; i--)
        G_SetInterpolation(G_GetAnimationPointer(i));
}

int32_t G_LoadPlayer(int32_t spot, bool keepInterpolation)
{
    bool const lateJoinSnapshot = (spot == LATEJOIN_SAVE_SPOT);
    char fn[13];
    char mpfn[13];
    char *fnptr, *scriptptrs;
    int32_t fil, bv, i, x;
    intptr_t j;
    int32_t nump;

    strcpy(fn, "egam0.sav");
    strcpy(mpfn, "egamA_00.sav");

    if (spot < 0)
    {
        multiflag = 1;
        multiwhat = 0;
        multipos = -spot-1;
        return -1;
    }

    if (spot == LATEJOIN_SAVE_SPOT)
    {
        strcpy(fn, "egamlj.sav");
        fnptr = fn;
    }
    else if (multiflag == 2 && multiwho != myconnectindex)
    {
        fnptr = mpfn;
        mpfn[4] = spot + 'A';

        if (ud.multimode > 9)
        {
            mpfn[6] = (multiwho/10) + '0';
            mpfn[7] = (multiwho%10) + '0';
        }
        else mpfn[7] = multiwho + '0';
    }
    else
    {
        fnptr = fn;
        fn[4] = spot + '0';
    }

    // (A state taken in place is read where it lies in memory, not from a file.)
    if (g_netLoadMem && spot == LATEJOIN_SAVE_SPOT)
        fil = kopenmem(g_netLoadMem, g_netLoadMemSize);
    else
        fil = kopen4loadfrommod(fnptr,0);
    if (fil == -1) return(-1);

    ready2send = 0;

    if (kdfread(&bv,sizeof(bv),1,fil) != 1) goto corrupt;
    if (kdfread(g_szBuf,bv,1,fil) != 1) goto corrupt;
    g_szBuf[bv]=0;
    //    AddLog(g_szBuf);
    if (kdfread(&bv,sizeof(bv),1,fil) != 1) goto corrupt;
    if (bv != BYTEVERSION)
    {
        P_DoQuote(QUOTE_SAVE_BAD_VERSION,g_player[myconnectindex].ps);
        kclose(fil);
        ototalclock = (int32_t)totalclock;
        ready2send = 1;
        return 1;
    }

    if (kdfread(&nump,sizeof(nump),1,fil) != 1) goto corrupt;
    if (nump != ud.multimode)
    {
        kclose(fil);
        ototalclock = (int32_t)totalclock;
        ready2send = 1;
        P_DoQuote(QUOTE_SAVE_BAD_PLAYERS,g_player[myconnectindex].ps);
        return 1;
    }
    else ud.multimode = nump;

    // (A state taken in place, glue/nnbresync.h, is in between two frames.)
    if (numplayers > 1 && !g_netResyncLoading)
    {
        pub = NUMPAGES;
        pus = NUMPAGES;
        G_UpdateScreenArea();
        G_DrawBackground();
        menutext(160,100,0,0,"LOADING...");
        videoNextPage();
    }

    // A late joiner meets the others at the barrier at the END of the load
    // (after clearfifo); they are not waiting for this early one.
    if (spot != LATEJOIN_SAVE_SPOT)
        Net_WaitForPlayers();

    // (A state taken in place: what this computer hears goes on.)
    if (!g_netResyncLoading)
        FX_StopAllSounds();

    if (numplayers > 1 || lateJoinSnapshot)
    {
        if (kdfread(&buf,19,1,fil) != 1) goto corrupt;
    }
    else
    {
        if (kdfread(&ud.savegame[spot][0],19,1,fil) != 1) goto corrupt;
    }


    if (kdfread(&ud.volume_number,sizeof(ud.volume_number),1,fil) != 1) goto corrupt;
    if (kdfread(&ud.level_number,sizeof(ud.level_number),1,fil) != 1) goto corrupt;
    if (kdfread(&ud.player_skill,sizeof(ud.player_skill),1,fil) != 1) goto corrupt;

    if (!lateJoinSnapshot)
    {
        Gv_SetVar(sysVarIDs.RETURN, ud.volume_number, g_player[myconnectindex].ps->i, myconnectindex);
        ud.returnvar[0] = ud.level_number;
        ud.volume_number = X_OnEventWithReturn(EVENT_VALIDATESTART, g_player[myconnectindex].ps->i, myconnectindex, ud.volume_number);
        ud.level_number = ud.returnvar[0];
    }

    ud.m_level_number = ud.level_number;
    ud.m_volume_number = ud.volume_number;
    ud.m_player_skill = ud.player_skill;

    if (!lateJoinSnapshot)
        X_OnEvent(EVENT_PRELOADGAME, g_player[screenpeek].ps->i, screenpeek, -1);

    char boardName[BMAX_PATH];
    if (kdfread(&boardName[0], BMAX_PATH, 1, fil) != 1) goto corrupt;
    different_user_map = Bstrncmp(boardfilename, boardName, sizeof(boardName));
    Bmemcpy(&boardfilename[0], &boardName[0], BMAX_PATH);

    // NNBuild: a level of the game named with --game.levels (a Shadow Warrior
    // level in Duke's runtime) has its art prepared from the level as it is on
    // disk, as G_EnterLevel does: load it, prepare the art, then read the saved
    // world over it. Without this a player joining a running match (or a saved
    // game) drew the level with Duke's tiles.
    if ((!g_netResyncLoading || different_user_map) && boardfilename[0] && G_CrossplayLevel(boardfilename))
    {
        vec3_t pos;
        int16_t ang, sect;
        if (engineLoadBoard(boardfilename, 0, &pos, &ang, &sect) >= 0)
        {
            artCrossplayCaptureMapSprites();
            artCrossplayPrepareForeignMapArt(boardfilename);
            artCrossplayApplyMapTileRemap();
        }
    }

    {
        int const mapIdx = ud.volume_number * MAXLEVELS + ud.level_number;

        if (boardfilename[0])
            Bstrcpy(currentboardfilename, boardfilename);
        else if (g_mapInfo[mapIdx].filename)
            Bstrcpy(currentboardfilename, g_mapInfo[mapIdx].filename);

        if (currentboardfilename[0])
        {
            // only setup art if map differs from previous
            if (different_user_map)
            {
                artSetupMapArt(currentboardfilename);
            }

            if (!g_netResyncLoading || different_user_map)
                sv_loadMhk(currentboardfilename);
        }

        Bmemcpy(currentboardfilename, boardfilename, BMAX_PATH);
    }


    //Fake read because lseek won't work with compression
    walock[TILE_LOADSHOT] = 1;
    if (waloff[TILE_LOADSHOT] == 0) g_cache.allocateBlock(&waloff[TILE_LOADSHOT],320*200,&walock[TILE_LOADSHOT]);
    tilesiz[TILE_LOADSHOT].x = 200;
    tilesiz[TILE_LOADSHOT].y = 320;
    if (kdfread((char *)waloff[TILE_LOADSHOT],320,200,fil) != 200) goto corrupt;
    tileInvalidate(TILE_LOADSHOT,0,255);

    if (kdfread(&ud.music_episode, sizeof(ud.music_episode), 1, fil) != 1) goto corrupt;
    if (kdfread(&ud.music_level, sizeof(ud.music_level), 1, fil) != 1) goto corrupt;

    if (kdfread(&ud.monsters_killed,sizeof(ud.monsters_killed),1,fil) != 1) goto corrupt;
    if (kdfread(&ud.total_monsters,sizeof(ud.total_monsters),1,fil) != 1) goto corrupt;
    if (kdfread(&ud.playerbest,sizeof(ud.playerbest),1,fil) != 1) goto corrupt;

    if (kdfread(&numwalls,sizeof(numwalls),1,fil) != 1) goto corrupt;
    if (kdfread(&wall[0],sizeof(walltype),MAXWALLS,fil) != MAXWALLS) goto corrupt;
    if (kdfread(&numsectors,sizeof(numsectors),1,fil) != 1) goto corrupt;
    if (kdfread(&sector[0],sizeof(sectortype),MAXSECTORS,fil) != MAXSECTORS) goto corrupt;
    if (kdfread(&sprite[0],sizeof(spritetype),MAXSPRITES,fil) != MAXSPRITES) goto corrupt;
    if (kdfread(&spriteext[0],sizeof(spriteext_t),MAXSPRITES,fil) != MAXSPRITES) goto corrupt;

#ifdef YAX_ENABLE
    if (kdfread(&numyaxbunches,sizeof(numyaxbunches),1,fil) != 1) goto corrupt;
# if !defined NEW_MAP_FORMAT
    if (kdfread(yax_bunchnum,sizeof(yax_bunchnum[0]),numsectors,fil) != numsectors) goto corrupt;
    if (kdfread(yax_nextwall,sizeof(yax_nextwall[0]),numwalls,fil) != numwalls) goto corrupt;
# endif
    yax_update(numyaxbunches > 0 ? 2 : 1);
#endif

#if 0 // Polymer
    if (kdfread(&lightcount,sizeof(lightcount),1,fil) != 1) goto corrupt;
    if (kdfread(&prlights[0],sizeof(_prlight),lightcount,fil) != lightcount) goto corrupt;
#else
    if (kdfread(&i,sizeof(i),1,fil) != 1) goto corrupt;
#endif // POLYMER

#if defined(USE_OPENGL)
    // A speculative checkpoint stays on this renderer's clock. Its spriteext
    // block already contains the exact animation frame and timestamp.
    if (!g_localPredictionCheckpoint)
        for (i = 0; i < MAXSPRITES; i++)
            if (spriteext[i].mdanimtims)
                spriteext[i].mdanimtims += mdtims;
#endif
    if (kdfread(&Numsprites,sizeof(Numsprites),1,fil) != 1) goto corrupt;
    if (kdfread(&tailspritefree,sizeof(tailspritefree),1,fil) != 1) goto corrupt;
    if (kdfread(&headspritesect[0],sizeof(headspritesect[0]),MAXSECTORS+1,fil) != MAXSECTORS+1) goto corrupt;
    if (kdfread(&prevspritesect[0],sizeof(prevspritesect[0]),MAXSPRITES,fil) != MAXSPRITES) goto corrupt;
    if (kdfread(&nextspritesect[0],sizeof(nextspritesect[0]),MAXSPRITES,fil) != MAXSPRITES) goto corrupt;
    if (kdfread(&headspritestat[STAT_DEFAULT],sizeof(headspritestat[STAT_DEFAULT]),MAXSTATUS+1,fil) != MAXSTATUS+1) goto corrupt;
    if (kdfread(&prevspritestat[STAT_DEFAULT],sizeof(prevspritestat[STAT_DEFAULT]),MAXSPRITES,fil) != MAXSPRITES) goto corrupt;
    if (kdfread(&nextspritestat[STAT_DEFAULT],sizeof(nextspritestat[STAT_DEFAULT]),MAXSPRITES,fil) != MAXSPRITES) goto corrupt;
    if (kdfread(&g_numCyclers,sizeof(g_numCyclers),1,fil) != 1) goto corrupt;
    if (kdfread(&cyclers[0][0],sizeof(cyclers),1,fil) != 1) goto corrupt;
    for (i=0; i<nump; i++)
    {
        G_MaybeAllocPlayer(i);
        if (kdfread(g_player[i].ps,sizeof(DukePlayer_t),1,fil) != 1) goto corrupt;
    }
    if (kdfread(&g_playerSpawnPoints,sizeof(g_playerSpawnPoints),1,fil) != 1) goto corrupt;
    if (kdfread(&g_numAnimWalls,sizeof(g_numAnimWalls),1,fil) != 1) goto corrupt;
    if (kdfread(&animwall,sizeof(animwall),1,fil) != 1) goto corrupt;
    if (kdfread(&g_origins[0], sizeof(vec2_t), sizeof(g_origins) / sizeof(vec2_t), fil) != sizeof(g_origins) / sizeof(vec2_t)) goto corrupt;
    if (kdfread(&g_spriteDeleteQueuePos,sizeof(g_spriteDeleteQueuePos),1,fil) != 1) goto corrupt;
    if (kdfread(&g_spriteDeleteQueueSize,sizeof(g_spriteDeleteQueueSize),1,fil) != 1) goto corrupt;
    if (kdfread(&SpriteDeletionQueue[0],sizeof(*SpriteDeletionQueue),g_spriteDeleteQueueSize,fil) != g_spriteDeleteQueueSize) goto corrupt;
    if (kdfread(&g_mirrorCount,sizeof(g_mirrorCount),1,fil) != 1) goto corrupt;
    if (kdfread(&g_mirrorWall[0],sizeof(g_mirrorWall),1,fil) != 1) goto corrupt;
    if (kdfread(&g_mirrorSector[0],sizeof(g_mirrorSector),1,fil) != 1) goto corrupt;
    if (kdfread(&show2dsector[0],sizeof(show2dsector),1,fil) != 1) goto corrupt;

    if (kdfread(&g_numClouds,sizeof(g_numClouds),1,fil) != 1) goto corrupt;
    if (kdfread(&g_cloudSect[0],sizeof(g_cloudSect),1,fil) != 1) goto corrupt;
    if (kdfread(&g_cloudX,sizeof(g_cloudX),1,fil) != 1) goto corrupt;
    if (kdfread(&g_cloudY,sizeof(g_cloudY),1,fil) != 1) goto corrupt;

    if (g_localPredictionCheckpoint)
    {
        Bmemcpy(g_tile, localCheckpointTiles, sizeof(g_tile));
        Proj_RestoreSettings(localCheckpointProjectiles);
    }
    else
    {
        sv_keepProjectileDefaults();
        if (lateJoinSnapshot)
        {
            if (sv_readPortableTiles(fil)) goto corrupt;
        }
        else if (kdfread(&g_tile[0], sizeof(tiledata_t), MAXTILES, fil) != MAXTILES) goto corrupt;
    }
    if (lateJoinSnapshot && g_dfStore && !g_netStateWhole)
    {
        // A state taken in place holds no scripts (see G_SavePlayer): this
        // program's own stay, and the tiles point into them again.
        if (!g_localPredictionCheckpoint && sv_fixPortableTiles()) goto corrupt;
        if (kdfread(&actor[0],sizeof(ActorData_t),MAXSPRITES,fil) != MAXSPRITES) goto corrupt;
    }
    else
    {
    int const localSize = g_scriptSize;
    if (kdfread(&g_scriptSize,sizeof(g_scriptSize),1,fil) != 1) goto corrupt;
    if (g_scriptSize <= 0) goto corrupt;
    scriptptrs = (char*)Xcalloc(1,g_scriptSize * sizeof(scriptptrs));
    Xfree(bitptr);
    bitptr = (uint8_t*)Xcalloc(1,(((g_scriptSize+7)>>3)+1) * sizeof(uint8_t));
    if (kdfread(&bitptr[0],sizeof(uint8_t),(g_scriptSize+7)>>3,fil) != ((g_scriptSize+7)>>3)) goto corrupt;
    auto *const localScript = lateJoinSnapshot && localSize > g_scriptSize ? apScript : nullptr;
    if (!localScript)
        Xfree(apScript);
    apScript = (intptr_t*)Xcalloc(1,g_scriptSize * sizeof(intptr_t));
    if (lateJoinSnapshot)
    {
        bool const badScript = sv_readPortableScript(fil) || sv_fixPortableTiles();
        if (!badScript && localScript)
            sv_fixLegacyEventOffsets(localScript, localSize);
        Xfree(localScript);
        if (badScript) goto corrupt;
    }
    else
    {
    if (kdfread(&apScript[0],sizeof(apScript),g_scriptSize,fil) != g_scriptSize) goto corrupt;
    for (i=0; i<g_scriptSize; i++)
        if (bitptr[i>>3]&(BITPTR_POINTER<<(i&7)))
        {
            j = (intptr_t)apScript[i]+(intptr_t)&apScript[0];
            apScript[i] = j;
        }

    for (i=0; i<MAXTILES; i++)
        if (g_tile[i].execPtr)
        {
            j = (intptr_t)g_tile[i].execPtr+(intptr_t)&apScript[0];
            g_tile[i].execPtr = (intptr_t *)j;
        }

    for (i=0; i<MAXTILES; i++)
        if (g_tile[i].loadPtr)
        {
            j = (intptr_t)g_tile[i].loadPtr+(intptr_t)&apScript[0];
            g_tile[i].loadPtr = (intptr_t *)j;
        }

    }

    scriptptrs = (char*)Xrealloc(scriptptrs, MAXSPRITES * sizeof(scriptptrs));

    if (lateJoinSnapshot)
    {
        if (kdfread(&actor[0],sizeof(ActorData_t),MAXSPRITES,fil) != MAXSPRITES) goto corrupt;
    }
    else
    {
    if (kdfread(&scriptptrs[0],sizeof(scriptptrs),MAXSPRITES,fil) != MAXSPRITES) goto corrupt;
    if (kdfread(&actor[0],sizeof(ActorData_t),MAXSPRITES,fil) != MAXSPRITES) goto corrupt;

    for (i=0; i<MAXSPRITES; i++)
    {
        j = (intptr_t)(&apScript[0]);
        if (scriptptrs[i]&1) T2(i) += j;
        if (scriptptrs[i]&2) T5(i) += j;
        if (scriptptrs[i]&4) T6(i) += j;
    }
    }
    Xfree(scriptptrs);
    }

    // Projectiles
    if (!g_localPredictionCheckpoint)
    {
        if (kdfread(&savegame_projectiles[0],sizeof(savegame_projectiles),1,fil) != 1) goto corrupt;
        sv_preprojectileload();
        if (savegame_projectilecnt > 0)
        {
            if (kdfread(&savegame_projectiledata[0],sizeof(savegame_projectiledata[0]),savegame_projectilecnt,fil) != savegame_projectilecnt) goto corrupt;
        }
        // FIXME: g_tile as a whole is loaded from file, including stale
        // proj pointers. EDuke32 itself does not store the g_tile array.
        // More generally, EDuke32 does not support loading saved games
        // with differing CON code.
        for (auto & i : g_tile)
            if (i.proj)
                i.proj = 0;
        sv_postprojectileload();
        sv_restoreProjectileDefaults();   // NNBuild: see above
    }

    if (kdfread(&lockclock,sizeof(lockclock),1,fil) != 1) goto corrupt;
    if (kdfread(&g_pskyidx,sizeof(g_pskyidx),1,fil) != 1) goto corrupt;

    if (kdfread(&g_animateCount,sizeof(g_animateCount),1,fil) != 1) goto corrupt;
    if (kdfread(&sectorAnims[0], sizeof(sectorAnims[0]), MAXANIMATES, fil) != MAXANIMATES) goto corrupt;

    if (kdfread(&g_earthquakeTime,sizeof(g_earthquakeTime),1,fil) != 1) goto corrupt;
    if (kdfread(&ud.from_bonus,sizeof(ud.from_bonus),1,fil) != 1) goto corrupt;
    if (kdfread(&ud.secretlevel,sizeof(ud.secretlevel),1,fil) != 1) goto corrupt;
    if (kdfread(&ud.max_secret_rooms,sizeof(ud.max_secret_rooms),1,fil) != 1) goto corrupt;
    if (kdfread(&ud.secret_rooms,sizeof(ud.secret_rooms),1,fil) != 1) goto corrupt;
    if (kdfread(&ud.dmflags,sizeof(ud.dmflags),1,fil) != 1) goto corrupt;
    ud.m_dmflags = ud.dmflags;

    if (kdfread(&ud.god,sizeof(ud.god),1,fil) != 1) goto corrupt;
    if (kdfread(&ud.auto_run,sizeof(ud.auto_run),1,fil) != 1) goto corrupt;
    if (kdfread(&ud.crosshair,sizeof(ud.crosshair),1,fil) != 1) goto corrupt;
    if (kdfread(&ud.last_level,sizeof(ud.last_level),1,fil) != 1) goto corrupt;
    if (kdfread(&ud.eog,sizeof(ud.eog),1,fil) != 1) goto corrupt;

    if (kdfread(&ud.coop,sizeof(ud.coop),1,fil) != 1) goto corrupt;
    ud.m_coop = ud.coop;

    // The match flags and the game type are both known now. A level start
    // would have told the game type table whether weapons stay; a loaded game
    // (and the state a late joiner loads is one) has to do the same.
    G_UpdateWeaponStay();

    if (kdfread(&g_curViewscreen,sizeof(g_curViewscreen),1,fil) != 1) goto corrupt;
    if (kdfread(&connecthead,sizeof(connecthead),1,fil) != 1) goto corrupt;
    if (kdfread(connectpoint2,MMULTI_SAVED_CONNECT_BYTES,1,fil) != 1) goto corrupt;
    if (spot == LATEJOIN_SAVE_SPOT && g_netLateJoiner == 1)
        Net_RebuildConnectList(); // The snapshot predates the joining slot; use the live roster.
    if (kdfread(&g_numPlayerSprites,sizeof(g_numPlayerSprites),1,fil) != 1) goto corrupt;
    for (i=0; i<MAXPLAYERS; i++)
        if (kdfread((int16_t *)&g_player[i].frags[0],sizeof(g_player[i].frags),1,fil) != 1) goto corrupt;

    if (kdfread(&ud.got_access, sizeof(ud.got_access), 1, fil) != 1) goto corrupt;

    if (kdfread(&randomseed,sizeof(randomseed),1,fil) != 1) goto corrupt;
    if (kdfread(&g_globalRandom,sizeof(g_globalRandom),1,fil) != 1) goto corrupt;
    //if (kdfread(&parallaxyscale,sizeof(parallaxyscale),1,fil) != 1) goto corrupt;

    if (kdfread(&i,sizeof(i),1,fil) != 1) goto corrupt;

    while (i != MAXQUOTES)
    {
        // (A state taken in place, many times a second: the text goes into
        // the block there is.)
        if (!(g_netResyncLoading && apStrings[i] != NULL))
        {
        if (apStrings[i] != NULL)
            Xfree(apStrings[i]);

        apStrings[i] = (char*)Xcalloc(MAXQUOTELEN,sizeof(uint8_t));
        }

        if (kdfread((char *)apStrings[i],MAXQUOTELEN,1,fil) != 1) goto corrupt;
        if (kdfread(&i,sizeof(i),1,fil) != 1) goto corrupt;
    }

    if (kdfread(&g_numXStrings,sizeof(g_numXStrings),1,fil) != 1) goto corrupt;

    for (i=0; i<g_numXStrings; i++)
    {
        if (!(g_netResyncLoading && apXStrings[i] != NULL))
        {
        if (apXStrings[i] != NULL)
            Xfree(apXStrings[i]);

        apXStrings[i] = (char*)Xcalloc(MAXQUOTELEN,sizeof(uint8_t));
        }

        if (kdfread((char *)apXStrings[i],MAXQUOTELEN,1,fil) != 1) goto corrupt;
    }

    if (!lateJoinSnapshot && kdfread(&g_dynTileList[0],sizeof(g_dynTileList[0]),g_dynTileListSize,fil) != g_dynTileListSize) goto corrupt;

    if (Gv_ReadSave(fil, lateJoinSnapshot)) goto corrupt;
    if (lateJoinSnapshot && S_SimSoundRead(fil)) goto corrupt;   // NNBuild: the game logic's sounds

    kclose(fil);

    // (A state taken in place: the view from behind is this computer's, as
    // far back as its camera has gone; oldnet.cpp keeps it. Started again
    // here, ten times a second and at every run ahead, it stayed at the head.)
    if (g_player[myconnectindex].ps->over_shoulder_on != 0 && !g_netResyncLoading)
    {
        g_cameraDistance = 0;
        g_cameraClock = 0;
        g_player[myconnectindex].ps->over_shoulder_on = 1;
    }

    // A state taken in place is of the level being played, by the player
    // whose view this is: its art is loaded and its view stays.
    if (!g_netResyncLoading)
    {
    screenpeek = myconnectindex;

    clearbufbyte(gotpic,sizeof(gotpic),0L);
    G_CacheMapData();
    }

    {
        // (A state taken in place: the music, the sounds and the echo of the
        // room are this computer's and go on as they are.)
        if (!g_netResyncLoading)
        {
        int32_t musicIdx = (ud.music_episode * MAXLEVELS) + ud.music_level;

        if (G_HaveUserMap() && ud.music_level == USERMAPMUSICFAKELEVEL && ud.music_episode == USERMAPMUSICFAKEVOLUME)
        {
            char levname[BMAX_PATH];
            G_SetupFilenameBasedMusic(levname, boardfilename);
        }

        // Also when no music is playing at all (g_musicSize 0): a player who
        // joins a running match straight from the start has played nothing,
        // and its music number is still 0, which is E1L1's: the level's music
        // looked as if it were playing already, and the player heard none.
        if (g_mapInfo[musicIdx].musicfn != NULL && (musicIdx != g_musicIndex || different_user_map || g_musicSize == 0))
        {
            ud.music_episode = g_musicIndex / MAXLEVELS;
            ud.music_level = g_musicIndex % MAXLEVELS;
            S_PlayLevelMusicOrNothing(musicIdx);
        }
        else
            S_ContinueLevelMusic();

        if (ud.config.MusicToggle)
            S_PauseMusic(false);
        }

        if (!g_netResyncLoading)   // (its caller keeps the menu as it is)
            ud.gm = MODE_GAME;
        ud.recstat = 0;

        if (g_player[myconnectindex].ps->jetpack_on && !g_netResyncLoading)
            A_PlaySound(DUKE_JETPACK_IDLE, g_player[myconnectindex].ps->i);

        P_UpdateScreenPal(g_player[myconnectindex].ps);
        if (!g_netResyncLoading)
            G_UpdateScreenArea();

        if (!g_netResyncLoading)
            S_ResetAmbience();

        if (ud.lockout == 0)
        {
            for (x = 0; x < g_numAnimWalls; x++)
                if (wall[animwall[x].wallnum].extra >= 0)
                    wall[animwall[x].wallnum].picnum = wall[animwall[x].wallnum].extra;
        }
        else
        {
            for (x = 0; x < g_numAnimWalls; x++)
                switch (tileGetMapping(wall[animwall[x].wallnum].picnum))
                {
                case FEMPIC1__:
                    wall[animwall[x].wallnum].picnum = BLANKSCREEN;
                    break;
                case FEMPIC2__:
                case FEMPIC3__:
                    wall[animwall[x].wallnum].picnum = SCREENBREAK6;
                    break;
                }
        }

        if (!keepInterpolation)
            G_ResetWorldInterpolations();
        else if (!g_localPredictionCheckpoint)
        {
            // A same-tick correction may have started a new door or lift.
            // Existing bindings keep their previous sample until the next tick.
            for (i = g_animateCount - 1; i >= 0; i--)
                G_SetInterpolation(G_GetAnimationPointer(i));
        }

        g_showShareware = 0;
        everyothertime = 0;

        //    clearbufbyte(connected,MAXPLAYERS,0x01010101);

        ready2send = 1;

        // A joiner catching up keeps the state's tick count and meets the
        // others at the GO (Net_LateJoinCatchUp), not here.
        // (So does a player taking the host's state in place.)
        if (!(lateJoinSnapshot && (g_netLateJoiner == 3 || g_netResyncLoading)))
        {
            clearfifo();
            Net_WaitForPlayers();
        }

        // A joiner catching up plays on from the host's game clock: the game
        // logic reads it (totalclock in scripts, the end of each sound in the
        // logic's record of sounds). Reset to 0, Ion Fury's player script found
        // sounds still playing that had ended on the host. Everyone resets it
        // together at the GO.
        // A player taking the host's state in place keeps its own clock, and
        // takes the game's (lockclock) from the state.
        ClockTicks const savedLockclock = lockclock;
        if (!g_netResyncLoading)
            G_ResetTimers();
        if (lateJoinSnapshot && g_netLateJoiner == 3)
            totalclock = ototalclock = lockclock = savedLockclock;
        calc_sector_reachability();
    }

    if (!lateJoinSnapshot)
        X_OnEvent(EVENT_LOADGAME, g_player[screenpeek].ps->i, screenpeek, -1);

    return(0);
corrupt:
    kclose(fil);
    if (g_nnbDemoMode == NNB_DEMOMODE_PLAY)   // (the demo player says it)
        return -1;
    Bsprintf(tempbuf,"Save game file \"%s\" is corrupt or of the wrong version.",fnptr);
    G_GameExit(tempbuf);
    return -1;
}

// NNBuild: the state for a player in the match (state sync and the state
// stream, oldnet.cpp) is written to memory, not to a file: the file cost a
// write and a read of the whole state, megabytes of it, ten times a second.
// Everything such a state holds is written with dfwrite, which hands its
// bytes to G_SaveMemSink while it is being written (g_dfSink, vfs.cpp): no
// file is opened. (It used to be a FILE that writes to a function, which only
// glibc has: a host on Windows or macOS went through the file.) A newcomer's
// state, written once, goes through the file as before.
static struct
{
    uint8_t *data;
    size_t   size, cap, last;
    bool     failed;
} saveMem;

static uint8_t *G_AppendSaveMemory(size_t n)
{
    if (saveMem.failed)
        return nullptr;
    if (saveMem.size + n > saveMem.cap)
    {
        size_t cap = saveMem.cap ? saveMem.cap : ((size_t)1 << 20);
        while (cap < saveMem.size + n)
            cap += cap / 2;
        uint8_t *const grown = (uint8_t *)realloc(saveMem.data, cap);
        if (!grown)
        {
            saveMem.failed = true;
            return nullptr;
        }
        saveMem.data = grown;
        saveMem.cap = cap;
    }
    uint8_t *const start = saveMem.data + saveMem.size;
    saveMem.size += n;
    return start;
}

static void G_SaveMemSink(const void *buf, size_t n)
{
    if (uint8_t *const out = G_AppendSaveMemory(n))
        memcpy(out, buf, n);
}

// dfwrite and kdfread put a little-endian length before every stored block.
// For large blocks in a live snapshot, work directly in the backing memory.
// A file or a different block length still goes through the normal reader.
uint8_t *G_ReserveSaveBlock(int32_t bytes)
{
    if (g_dfSink != G_SaveMemSink || !g_dfStore || bytes <= 0)
        return nullptr;
    uint8_t *const out = G_AppendSaveMemory(sizeof(int32_t) + (size_t)bytes);
    if (!out)
        return nullptr;
    int32_t const len = B_LITTLE32(bytes);
    memcpy(out, &len, sizeof(len));
    return out + sizeof(len);
}

uint8_t const *G_ReadSaveBlock(int fil, int32_t bytes)
{
    if (!g_netLoadMem || !g_dfStore || bytes <= 0)
        return nullptr;
    int32_t const pos = ktell(fil);
    if (pos < 0 || pos > g_netLoadMemSize || (size_t)(g_netLoadMemSize-pos) < sizeof(int32_t) + (size_t)bytes)
        return nullptr;
    int32_t len;
    memcpy(&len, g_netLoadMem + pos, sizeof(len));
    if (B_LITTLE32(len) != bytes || klseek(fil, bytes + (int32_t)sizeof(len), BSEEK_CUR) < 0)
        return nullptr;
    return g_netLoadMem + pos + sizeof(len);
}

// A block given back for the next state (G_GiveSaveMemory).
static struct
{
    uint8_t *data;
    size_t   cap;
} saveSpare;

static bool G_OpenSaveMemory(size_t head)
{
    free(saveMem.data);
    saveMem.data = nullptr;
    saveMem.failed = false;
    // As big as the last one and a little more, so that it is not grown
    // (growing copies it: the first Ion Fury state took 130 ms, not 35). The
    // first time, more than any game's state: what is not written to is not
    // taken from the system.
    saveMem.cap = head + (saveMem.last ? saveMem.last + saveMem.last / 16 : ((size_t)128 << 20)) + 65536;
    saveMem.size = head;
    if (saveSpare.data && saveSpare.cap >= saveMem.cap)
    {
        // Written to before: no page of it is new to the system (a new block
        // each time cost Ion Fury's match run ahead a third of a state's time).
        saveMem.data = saveSpare.data;
        saveMem.cap = saveSpare.cap;
        saveSpare.data = nullptr;
        return true;
    }
    saveMem.data = (uint8_t *)malloc(saveMem.cap);
    return saveMem.data != nullptr;
}

void G_GiveSaveMemory(uint8_t *block, int32_t cap)
{
    if (!block)
        return;
    if (saveSpare.data && saveSpare.cap >= (size_t)cap)
    {
        free(block);
        return;
    }
    free(saveSpare.data);
    saveSpare.data = block;
    saveSpare.cap = (size_t)cap;
}

uint8_t *G_TakeSaveMemory(int32_t *size, int32_t *cap)
{
    uint8_t *const data = saveMem.data;
    *size = (int32_t)saveMem.size;
    *cap = (int32_t)saveMem.cap;
    saveMem.data = nullptr;
    if (data && (saveMem.failed || saveMem.cap > 0x7fffffffu))
    {
        free(data);
        return nullptr;
    }
    if (data)
        saveMem.last = saveMem.size;
    return data;
}

int32_t G_SavePlayer(int32_t spot)
{
    bool const lateJoinSnapshot = (spot == LATEJOIN_SAVE_SPOT);
    int32_t i;
    intptr_t j;
    char fn[13];
    char mpfn[13];
    char *fnptr, *scriptptrs;
    FILE *fil;
    int32_t bv = BYTEVERSION;

    strcpy(fn, "egam0.sav");
    strcpy(mpfn, "egamA_00.sav");

    if (spot < 0)
    {
        multiflag = 1;
        multiwhat = 1;
        multipos = -spot-1;
        return -1;
    }

    // The late-join snapshot is written while the other machines are frozen
    // waiting for it; they are not in the ready barrier.
    if (spot != LATEJOIN_SAVE_SPOT)
        Net_WaitForPlayers();

    if (spot == LATEJOIN_SAVE_SPOT)
    {
        strcpy(fn, "egamlj.sav");
        fnptr = fn;
    }
    else if (multiflag == 2 && multiwho != myconnectindex)
    {
        fnptr = mpfn;
        mpfn[4] = spot + 'A';

        if (ud.multimode > 9)
        {
            mpfn[6] = (multiwho/10) + '0';
            mpfn[7] = multiwho + '0';
        }
        else mpfn[7] = multiwho + '0';
    }
    else
    {
        fnptr = fn;
        fn[4] = spot + '0';
    }

    {
        char temp[BMAX_PATH];
        if (g_modDir[0] != '/')
            Bsnprintf(temp, sizeof(temp), "%s/%s", g_modDir,fnptr);
        else Bsnprintf(temp, sizeof(temp), "%s",fnptr);
        if (lateJoinSnapshot && g_netSaveMemHead > 0 && g_dfStore)
        {
            // To memory (see G_SaveMemSink): there is no file.
            if (!G_OpenSaveMemory(g_netSaveMemHead)) return(-1);
            fil = nullptr;
            g_dfSink = G_SaveMemSink;
        }
        else if ((fil = fopen(temp,"wb")) == 0) return(-1);
    }

    ready2send = 0;

    if (!lateJoinSnapshot)
        X_OnEvent(EVENT_SAVEGAME, g_player[myconnectindex].ps->i, myconnectindex, -1);

    Bsprintf(g_szBuf,"EDuke32");
    i=strlen(g_szBuf);
    dfwrite(&i,sizeof(i),1,fil);
    dfwrite(g_szBuf,i,1,fil);

    dfwrite(&bv,sizeof(bv),1,fil);
    dfwrite(&ud.multimode,sizeof(ud.multimode),1,fil);

    if (lateJoinSnapshot)
    {
        char name[19] = {};
        dfwrite(name,19,1,fil);
    }
    else
        dfwrite(&ud.savegame[spot][0],19,1,fil);
    dfwrite(&ud.volume_number,sizeof(ud.volume_number),1,fil);
    dfwrite(&ud.level_number,sizeof(ud.level_number),1,fil);
    dfwrite(&ud.player_skill,sizeof(ud.player_skill),1,fil);

    dfwrite(&currentboardfilename[0],BMAX_PATH,1,fil);
    if (!waloff[TILE_SAVESHOT])
    {
        walock[TILE_SAVESHOT] = 254;
        g_cache.allocateBlock(&waloff[TILE_SAVESHOT],200*320,&walock[TILE_SAVESHOT]);
        clearbuf((void*)waloff[TILE_SAVESHOT],(200*320)/4,0);
        walock[TILE_SAVESHOT] = 1;
    }
    dfwrite((char *)waloff[TILE_SAVESHOT],320,200,fil);

    dfwrite(&ud.music_episode, sizeof(ud.music_episode), 1, fil);
    dfwrite(&ud.music_level, sizeof(ud.music_level), 1, fil);

    dfwrite(&ud.monsters_killed,sizeof(ud.monsters_killed),1,fil);
    dfwrite(&ud.total_monsters,sizeof(ud.total_monsters),1,fil);
    dfwrite(&ud.playerbest,sizeof(ud.playerbest),1,fil);

    dfwrite(&numwalls,sizeof(numwalls),1,fil);
    dfwrite(&wall[0],sizeof(walltype),MAXWALLS,fil);
    dfwrite(&numsectors,sizeof(numsectors),1,fil);
    dfwrite(&sector[0],sizeof(sectortype),MAXSECTORS,fil);
    dfwrite(&sprite[0],sizeof(spritetype),MAXSPRITES,fil);
#if defined(USE_OPENGL)
    if (!g_localPredictionCheckpoint)
        for (i = 0; i < MAXSPRITES; i++)
            if (spriteext[i].mdanimtims)
            {
                spriteext[i].mdanimtims -= mdtims;
                if (!spriteext[i].mdanimtims)
                    spriteext[i].mdanimtims++;
            }
#endif
    dfwrite(&spriteext[0],sizeof(spriteext_t),MAXSPRITES,fil);

#ifdef YAX_ENABLE
    dfwrite(&numyaxbunches,sizeof(numyaxbunches),1,fil);
# if !defined NEW_MAP_FORMAT
    dfwrite(yax_bunchnum,sizeof(yax_bunchnum[0]),numsectors,fil);
    dfwrite(yax_nextwall,sizeof(yax_nextwall[0]),numwalls,fil);
# endif
#endif

#if 0 //POLYMER
    dfwrite(&lightcount,sizeof(lightcount),1,fil);
    dfwrite(&prlights[0],sizeof(_prlight),lightcount,fil);
#else
    i = 0;
    dfwrite(&i,sizeof(i),1,fil);
#endif // POLYMER

#if defined(USE_OPENGL)
    if (!g_localPredictionCheckpoint)
        for (i = 0; i < MAXSPRITES; i++)
            if (spriteext[i].mdanimtims)
                spriteext[i].mdanimtims += mdtims;
#endif
    dfwrite(&Numsprites,sizeof(Numsprites),1,fil);
    dfwrite(&tailspritefree,sizeof(tailspritefree),1,fil);
    dfwrite(&headspritesect[0],sizeof(headspritesect[0]),MAXSECTORS+1,fil);
    dfwrite(&prevspritesect[0],sizeof(prevspritesect[0]),MAXSPRITES,fil);
    dfwrite(&nextspritesect[0],sizeof(nextspritesect[0]),MAXSPRITES,fil);
    dfwrite(&headspritestat[STAT_DEFAULT],sizeof(headspritestat[0]),MAXSTATUS+1,fil);
    dfwrite(&prevspritestat[STAT_DEFAULT],sizeof(prevspritestat[0]),MAXSPRITES,fil);
    dfwrite(&nextspritestat[STAT_DEFAULT],sizeof(nextspritestat[0]),MAXSPRITES,fil);
    dfwrite(&g_numCyclers,sizeof(g_numCyclers),1,fil);
    dfwrite(&cyclers[0][0],sizeof(cyclers),1,fil);
    for (i=0; i<ud.multimode; i++)
        dfwrite(g_player[i].ps,sizeof(DukePlayer_t),1,fil);
    dfwrite(&g_playerSpawnPoints,sizeof(g_playerSpawnPoints),1,fil);
    dfwrite(&g_numAnimWalls,sizeof(g_numAnimWalls),1,fil);
    dfwrite(&animwall,sizeof(animwall),1,fil);
    dfwrite(&g_origins[0], sizeof(vec2_t), sizeof(g_origins) / sizeof(vec2_t), fil);
    dfwrite(&g_spriteDeleteQueuePos,sizeof(g_spriteDeleteQueuePos),1,fil);
    dfwrite(&g_spriteDeleteQueueSize,sizeof(g_spriteDeleteQueueSize),1,fil);
    dfwrite(&SpriteDeletionQueue[0],sizeof(*SpriteDeletionQueue),g_spriteDeleteQueueSize,fil);
    dfwrite(&g_mirrorCount,sizeof(g_mirrorCount),1,fil);
    dfwrite(&g_mirrorWall[0],sizeof(g_mirrorWall),1,fil);
    dfwrite(&g_mirrorSector[0],sizeof(g_mirrorSector),1,fil);
    dfwrite(&show2dsector[0],sizeof(show2dsector),1,fil);

    dfwrite(&g_numClouds,sizeof(g_numClouds),1,fil);
    dfwrite(&g_cloudSect[0],sizeof(g_cloudSect),1,fil);
    dfwrite(&g_cloudX,sizeof(g_cloudX),1,fil);
    dfwrite(&g_cloudY,sizeof(g_cloudY),1,fil);

    if (lateJoinSnapshot)
    {
        if (g_localPredictionCheckpoint)
        {
            Bmemcpy(localCheckpointTiles, g_tile, sizeof(g_tile));
            Proj_SaveSettings(localCheckpointProjectiles);
        }
        else
            sv_writePortableTiles(fil);
        // A state for players in the match (g_dfStore: state sync, the state
        // stream) goes without the scripts: they run the same ones, and
        // reading megabytes of script again for every state took most of
        // the time of taking one. (A newcomer's has them: g_netStateWhole.)
        if (!g_dfStore || g_netStateWhole)
        {
            dfwrite(&g_scriptSize,sizeof(g_scriptSize),1,fil);
            dfwrite(&bitptr[0],sizeof(bitptr[0]),(g_scriptSize+7)>>3,fil);
            sv_writePortableScript(fil);
        }
        dfwrite(&actor[0],sizeof(ActorData_t),MAXSPRITES,fil);
    }
    else
    {
    for (i=0; i<MAXTILES; i++)
        if (g_tile[i].execPtr)
        {
            j = (intptr_t)g_tile[i].execPtr-(intptr_t)&apScript[0];
            g_tile[i].execPtr = (intptr_t *)j;
        }

    for (i=0; i<MAXTILES; i++)
        if (g_tile[i].loadPtr)
        {
            j = (intptr_t)g_tile[i].loadPtr-(intptr_t)&apScript[0];
            g_tile[i].loadPtr = (intptr_t *)j;
        }


    dfwrite(&g_tile[0], sizeof(tiledata_t), MAXTILES, fil);
    dfwrite(&g_scriptSize,sizeof(g_scriptSize),1,fil);
    scriptptrs = (char*)Xcalloc(1, g_scriptSize * sizeof(scriptptrs));
    for (i=0; i<g_scriptSize; i++)
    {
        if (bitptr[i>>3]&(BITPTR_POINTER<<(i&7)))
        {
//            scriptptrs[i] = 1;
            j = (intptr_t)apScript[i] - (intptr_t)&apScript[0];
            apScript[i] = j;
        }
        //      else scriptptrs[i] = 0;
    }

//    dfwrite(&scriptptrs[0],sizeof(scriptptrs),g_scriptSize,fil);
    dfwrite(&bitptr[0],sizeof(bitptr[0]),(g_scriptSize+7)>>3,fil);
    dfwrite(&apScript[0],sizeof(apScript[0]),g_scriptSize,fil);

    for (i=0; i<g_scriptSize; i++)
        if (bitptr[i>>3]&(BITPTR_POINTER<<(i&7)))
        {
            j = apScript[i]+(intptr_t)&apScript[0];
            apScript[i] = j;
        }

    for (i=0; i<MAXTILES; i++)
        if (g_tile[i].execPtr)
        {
            j = (intptr_t)g_tile[i].execPtr+(intptr_t)&apScript[0];
            g_tile[i].execPtr = (intptr_t *)j;
        }

    for (i=0; i<MAXTILES; i++)
        if (g_tile[i].loadPtr)
        {
            j = (intptr_t)g_tile[i].loadPtr+(intptr_t)&apScript[0];
            g_tile[i].loadPtr = (intptr_t *)j;
        }

    Xfree(scriptptrs);
    scriptptrs = (char*)Xcalloc(1, MAXSPRITES * sizeof(scriptptrs));

    for (i=0; i<MAXSPRITES; i++)
    {
        scriptptrs[i] = 0;

        if (g_tile[PN(i)].execPtr == 0) continue;

        j = (intptr_t)&apScript[0];

        if (T2(i) >= j && T2(i) < (intptr_t)(&apScript[g_scriptSize]))
        {
            scriptptrs[i] |= 1;
            T2(i) -= j;
        }
        if (T5(i) >= j && T5(i) < (intptr_t)(&apScript[g_scriptSize]))
        {
            scriptptrs[i] |= 2;
            T5(i) -= j;
        }
        if (T6(i) >= j && T6(i) < (intptr_t)(&apScript[g_scriptSize]))
        {
            scriptptrs[i] |= 4;
            T6(i) -= j;
        }
    }

    dfwrite(&scriptptrs[0],sizeof(scriptptrs),MAXSPRITES,fil);
    dfwrite(&actor[0],sizeof(ActorData_t),MAXSPRITES,fil);

    for (i=0; i<MAXSPRITES; i++)
    {
        if (g_tile[PN(i)].execPtr == 0) continue;
        j = (intptr_t)&apScript[0];

        if (scriptptrs[i]&1)
            T2(i) += j;
        if (scriptptrs[i]&2)
            T5(i) += j;
        if (scriptptrs[i]&4)
            T6(i) += j;
    }
    Xfree(scriptptrs);
    }

    // Projectiles
    if (!g_localPredictionCheckpoint)
    {
        sv_preprojectilesave();
        dfwrite(&savegame_projectiles[0],sizeof(savegame_projectiles),1,fil);
        if (savegame_projectilecnt > 0)
            dfwrite(&savegame_projectiledata[0],sizeof(savegame_projectiledata[0]),savegame_projectilecnt,fil);
        sv_postprojectilesave();
    }

    dfwrite(&lockclock,sizeof(lockclock),1,fil);
    dfwrite(&g_pskyidx,sizeof(g_pskyidx),1,fil);
    dfwrite(&g_animateCount,sizeof(g_animateCount),1,fil);
    dfwrite(&sectorAnims[0],sizeof(sectorAnims[0]),MAXANIMATES,fil);

    dfwrite(&g_earthquakeTime,sizeof(g_earthquakeTime),1,fil);
    dfwrite(&ud.from_bonus,sizeof(ud.from_bonus),1,fil);
    dfwrite(&ud.secretlevel,sizeof(ud.secretlevel),1,fil);
    dfwrite(&ud.max_secret_rooms,sizeof(ud.max_secret_rooms),1,fil);
    dfwrite(&ud.secret_rooms,sizeof(ud.secret_rooms),1,fil);
    dfwrite(&ud.dmflags,sizeof(ud.dmflags),1,fil);
    dfwrite(&ud.god,sizeof(ud.god),1,fil);
    dfwrite(&ud.auto_run,sizeof(ud.auto_run),1,fil);
    dfwrite(&ud.crosshair,sizeof(ud.crosshair),1,fil);
    dfwrite(&ud.last_level,sizeof(ud.last_level),1,fil);
    dfwrite(&ud.eog,sizeof(ud.eog),1,fil);
    dfwrite(&ud.coop,sizeof(ud.coop),1,fil);
    dfwrite(&g_curViewscreen,sizeof(g_curViewscreen),1,fil);
    dfwrite(&connecthead,sizeof(connecthead),1,fil);
    dfwrite(connectpoint2,MMULTI_SAVED_CONNECT_BYTES,1,fil);
    dfwrite(&g_numPlayerSprites,sizeof(g_numPlayerSprites),1,fil);
    for (i=0; i<MAXPLAYERS; i++)
        dfwrite((int16_t *)&g_player[i].frags[0],sizeof(g_player[i].frags),1,fil);

    dfwrite(&ud.got_access, sizeof(ud.got_access), 1, fil);

    dfwrite(&randomseed,sizeof(randomseed),1,fil);
    dfwrite(&g_globalRandom,sizeof(g_globalRandom),1,fil);
    //dfwrite(&parallaxyscale,sizeof(parallaxyscale),1,fil);

    for (i=0; i<MAXQUOTES; i++)
    {
        if (apStrings[i] != NULL)
        {
            dfwrite(&i,sizeof(i),1,fil);
            dfwrite(apStrings[i],MAXQUOTELEN, 1, fil);
        }
    }
    dfwrite(&i,sizeof(i),1,fil);

    dfwrite(&g_numXStrings,sizeof(g_numXStrings),1,fil);
    for (i=0; i<g_numXStrings; i++)
    {
        if (apXStrings[i] != NULL)
            dfwrite(apXStrings[i],MAXQUOTELEN, 1, fil);
    }

    if (!lateJoinSnapshot)
        dfwrite(&g_dynTileList[0],sizeof(g_dynTileList[0]),g_dynTileListSize,fil);

    Gv_WriteSave(fil, lateJoinSnapshot);
    if (lateJoinSnapshot)
        S_SimSoundWrite(fil);   // NNBuild: the game logic's sounds

    if (g_dfSink)
        g_dfSink = nullptr;
    else
        fclose(fil);

    if (ud.multimode < 2 && !lateJoinSnapshot)   // (not a demo's state: the player saved nothing)
    {
        strcpy(apStrings[QUOTE_RESERVED4],"GAME SAVED");
        P_DoQuote(QUOTE_RESERVED4,g_player[myconnectindex].ps);
    }

    ready2send = 1;

    if (spot != LATEJOIN_SAVE_SPOT)
        Net_WaitForPlayers();

    // A state written to memory (state sync, the state stream, a demo's
    // states, the match run ahead) took no time worth leaving out: the time
    // this computer has gathered towards its next input stays. Thrown away,
    // a player that wrote one every frame made fewer inputs than ticks, and
    // its inputs came later and later to the host.
    if (!(lateJoinSnapshot && g_dfStore))
        ototalclock = (int32_t)totalclock;

    return(0);
}
