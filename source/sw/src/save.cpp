//-------------------------------------------------------------------------
/*
Copyright (C) 1997, 2005 - 3D Realms Entertainment

This file is part of Shadow Warrior version 1.2

Shadow Warrior is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.

See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.

Original Source: 1997 - Frank Maddin and Jim Norwood
Prepared for public release: 03/28/2005 - Charlie Wiederhold, 3D Realms
*/
//-------------------------------------------------------------------------

#define MAIN
#define QUIET
#include "build.h"

#include "keys.h"
#include "names2.h"
#include "panel.h"
#include "game.h"
#include "tags.h"
#include "lists.h"
#include "interp.h"
#include "interpso.h"
#include "text.h"

#include "network.h"
//#include "save.h"
#include "savedef.h"
#include "jsector.h"
#include "parent.h"
#include "reserve.h"

//#define FILE_TYPE 1
#include "mfile.h"

#include "fx_man.h"
#include "music.h"

#include "weapon.h"
#include "cache.h"
#include "colormap.h"
#include "player.h"

#include "saveable.h"

//void TimerFunc(task * Task);

/*
//////////////////////////////////////////////////////////////////////////////
TO DO


//////////////////////////////////////////////////////////////////////////////
*/

extern int lastUpdate;
extern uint8_t RedBookSong[40];
extern char UserMapName[80];
extern char LevelSong[16];
extern char SaveGameDescr[10][80];
extern int PlayClock;
extern short TotalKillable;
extern short LevelSecrets;
extern short Bunny_Count;
extern SWBOOL NewGame;
extern char CacheLastLevel[];
extern short PlayingLevel;
extern int GodMode;
extern int FinishTimer;
extern SWBOOL FinishAnim;
extern int GameVersion;
//extern short Zombies;

extern SWBOOL serpwasseen;
extern SWBOOL sumowasseen;
extern SWBOOL zillawasseen;
extern short BossSpriteNum[3];

void ScreenTileLock(void);
void ScreenTileUnLock(void);

int ScreenSaveSetup(void);
void ScreenSave(MFILE_WRITE fout);

int ScreenLoadSaveSetup(void);
void ScreenLoad(MFILE_READ fin);

#define PANEL_SAVE 1
#define ANIM_SAVE 1

extern SW_PACKET loc;
extern char LevelName[20];
extern STATE s_NotRestored[];

OrgTileListP otlist[] = {&orgwalllist, &orgwalloverlist, &orgsectorceilinglist, &orgsectorfloorlist};

// ---------------------------------------------------------------------------
// The stream a saved game goes to (mfile.h).
// ---------------------------------------------------------------------------

MFILE *MF_OpenWrite(const char *name)
{
    buildvfs_FILE fp = Bfopen(name, "wb");
    if (!fp)
        return NULL;
    MFILE *f = (MFILE *)Xcalloc(1, sizeof(MFILE));
    f->wfp = fp;
    f->rfd = buildvfs_kfd_invalid;
    return f;
}

MFILE *MF_OpenRead(const char *name)
{
    buildvfs_kfd fd = kopen4load(name, 0);
    if (fd == buildvfs_kfd_invalid)
        return NULL;
    MFILE *f = (MFILE *)Xcalloc(1, sizeof(MFILE));
    f->rfd = fd;
    return f;
}

MFILE *MF_OpenMemWrite(void)
{
    MFILE *f = (MFILE *)Xcalloc(1, sizeof(MFILE));
    f->rfd = buildvfs_kfd_invalid;
    f->ismem = 1;
    f->cap = 1024 * 1024;
    f->mem = (uint8_t *)Xmalloc(f->cap);
    return f;
}

// ... into a block of <cap> bytes the caller had (MF_TakeMem gives it back,
// or a bigger one).
static MFILE *MF_OpenMemWriteInto(uint8_t *block, size_t cap)
{
    if (!block || cap < 1024)
        return MF_OpenMemWrite();
    MFILE *f = (MFILE *)Xcalloc(1, sizeof(MFILE));
    f->rfd = buildvfs_kfd_invalid;
    f->ismem = 1;
    f->cap = cap;
    f->mem = block;
    return f;
}

MFILE *MF_OpenMemRead(const uint8_t *data, size_t size)
{
    MFILE *f = (MFILE *)Xcalloc(1, sizeof(MFILE));
    f->rfd = buildvfs_kfd_invalid;
    f->ismem = 2;
    f->mem = const_cast<uint8_t *>(data);
    f->size = size;
    return f;
}

void MF_Write(const void *ptr, size_t size, size_t num, MFILE *f)
{
    if (!f->ismem)
    {
        dfwrite(ptr, (int)size, (int)num, f->wfp);
        return;
    }

    size_t const bytes = size * num;
    if (f->size + bytes > f->cap)
    {
        while (f->size + bytes > f->cap)
            f->cap *= 2;
        f->mem = (uint8_t *)Xrealloc(f->mem, f->cap);
    }
    Bmemcpy(f->mem + f->size, ptr, bytes);
    f->size += bytes;
}

void MF_Read(void *ptr, size_t size, size_t num, MFILE *f)
{
    if (!f->ismem)
    {
        kdfread(ptr, (int)size, (int)num, f->rfd);
        return;
    }

    size_t const bytes = size * num;
    if (f->pos + bytes > f->size)
    {
        // Past the end: hand back zeroes, and let the caller find out from err.
        f->err = 1;
        Bmemset(ptr, 0, bytes);
        return;
    }
    Bmemcpy(ptr, f->mem + f->pos, bytes);
    f->pos += bytes;
}

uint8_t *MF_TakeMem(MFILE *f, size_t *size)
{
    uint8_t *const mem = f->mem;
    *size = f->size;
    f->mem = NULL;
    f->size = f->cap = 0;
    return mem;
}

void MF_Close(MFILE *f)
{
    if (!f)
        return;
    if (f->wfp)
        Bfclose(f->wfp);
    if (f->rfd != buildvfs_kfd_invalid)
        kclose(f->rfd);
    if (f->ismem == 1)
        Xfree(f->mem);
    Xfree(f);
}

// ---------------------------------------------------------------------------
// The state a host sends to a player who joins a running match is a saved
// game, made in memory (SW_SaveNetSnapshot / SW_LoadNetSnapshot at the end of
// this file).  s_netSnap is set while one is written or read.  It differs from
// a saved game on disk in three ways:
//
//   - what belongs to one player's own computer stays out or is not read back:
//     the picture for the load menu, the settings (gs), the screen size, the
//     view, the map the player has seen, which player "I" am;
//   - the random seed, the frame-skip counters and the tick clock are kept as
//     read.  LoadGame() used to set them back to their level-start values after
//     reading them, which nobody sees alone and which would put a joiner out of
//     step with the others at once;
//   - a block of simulation variables that a saved game never held (NetExtras)
//     is added at the end.
// ---------------------------------------------------------------------------
static SWBOOL s_netSnap = FALSE;
// ... and it is read by a player of the match it is the state of, between two
// frames, in place of the state that player had (state sync, latejoin.cpp).
// Everything that belongs to this computer stays as it is then: the count of
// ticks and the input queues, the view, the music. The caller keeps what a
// saved game holds of those inside its structures (SW_NetResyncLoad).
static SWBOOL s_netRepair = FALSE;

// Reads over <bytes> of a saved game without keeping them.
static void MSkip(MFILE_READ fil, size_t bytes)
{
    char scratch[1024];
    while (bytes > 0)
    {
        size_t const n = min(bytes, sizeof(scratch));
        MREAD(scratch, n, 1, fil);
        bytes -= n;
    }
}
#define MREAD_LOCAL(ptr, size, num, handle) do { if (s_netSnap) MSkip((handle), (size_t)(size) * (num)); else MREAD((ptr), (size), (num), (handle)); } while (0)

// Structures that hold pointers have another layout in a 32-bit program than
// in a 64-bit one, and a snapshot must mean the same to both: a player of
// either kind can join a match the other hosts. In a snapshot they are written
// member by member (savesnap.h lists the members), each pointer as 8 bytes. A
// saved game is still written as it always was.
struct snap_field_t
{
    uint32_t offset, size;
    uint8_t pointer;
};
#define SNAP_FIELD(T, member, isPointer) { (uint32_t)offsetof(T, member), (uint32_t)sizeof(((T *)0)->member), isPointer }
#include "savesnap.h"

static void SnapWrite(MFILE_WRITE fil, void const *obj, snap_field_t const *fields, size_t count, size_t size)
{
    if (!s_netSnap)
    {
        MWRITE(obj, size, 1, fil);
        return;
    }
    auto const base = (uint8_t const *)obj;
    for (size_t i = 0; i < count; i++)
    {
        if (fields[i].pointer)
        {
            // A pointer, or an index the save keeps in one (PanelSpriteToNdx).
            int64_t const value = (intptr_t)*(void * const *)(base + fields[i].offset);
            MWRITE(&value, sizeof(value), 1, fil);
        }
        else
            MWRITE(base + fields[i].offset, fields[i].size, 1, fil);
    }
}

static void SnapRead(MFILE_READ fil, void *obj, snap_field_t const *fields, size_t count, size_t size)
{
    if (!s_netSnap)
    {
        MREAD(obj, size, 1, fil);
        return;
    }
    auto const base = (uint8_t *)obj;
    memset(base, 0, size);
    for (size_t i = 0; i < count; i++)
    {
        if (fields[i].pointer)
        {
            int64_t value = 0;
            MREAD(&value, sizeof(value), 1, fil);
            *(void **)(base + fields[i].offset) = (void *)(intptr_t)value;
        }
        else
            MREAD(base + fields[i].offset, fields[i].size, 1, fil);
    }
}

// The size a structure takes in a snapshot.
static uint32_t SnapSize(snap_field_t const *fields, size_t count)
{
    uint32_t total = 0;
    for (size_t i = 0; i < count; i++)
        total += fields[i].pointer ? 8 : fields[i].size;
    return total;
}

#define SNAP_WRITE(fil, obj, T) SnapWrite((fil), (obj), snap_##T, ARRAY_SIZE(snap_##T), sizeof(T))
#define SNAP_READ(fil, obj, T) SnapRead((fil), (obj), snap_##T, ARRAY_SIZE(snap_##T), sizeof(T))
#define SNAP_SIZE(T) SnapSize(snap_##T, ARRAY_SIZE(snap_##T))

// ---------------------------------------------------------------------------
// Where the parts of a snapshot begin (state sync, see SnapSpread below).
//
// A snapshot is a stream: a sprite that is there takes its bytes and one that
// is not takes none, so every shot fired moves all that follows it. While a
// state for state sync is written, SaveGameTo notes where each part of
// varying length begins. Nothing goes to the stream for it: a snapshot is the
// same bytes with and without.
// ---------------------------------------------------------------------------
enum { SNAPMARK_PART = -1, SNAPMARK_SLOTS = -2 };
struct SnapMarkRec
{
    uint32_t pos;       // in the stream
    int32_t  what;      // SNAPMARK_PART, SNAPMARK_SLOTS, or the number of the sprite a record is of
    uint32_t unit;      // SNAPMARK_PART: the part gets room in multiples of this
};
static SnapMarkRec *s_marks;
static int s_markCount, s_markCap;
static SWBOOL s_marking = FALSE;

static void SnapMarkAdd(MFILE_WRITE fil, int32_t what, uint32_t unit)
{
    if (!s_marking)
        return;
    if (s_markCount == s_markCap)
    {
        s_markCap = s_markCap ? s_markCap * 2 : 4096;
        s_marks = (SnapMarkRec *)Xrealloc(s_marks, s_markCap * sizeof(*s_marks));
    }
    s_marks[s_markCount++] = { (uint32_t)fil->size, what, unit };
}

// A part begins here whose length may differ from one state to the next.
static void SnapPart(MFILE_WRITE fil, uint32_t unit) { SnapMarkAdd(fil, SNAPMARK_PART, unit); }
// Records of sprites begin here, in the order of their numbers...
static void SnapSlots(MFILE_WRITE fil) { SnapMarkAdd(fil, SNAPMARK_SLOTS, 0); }
// ...and here the record of sprite <index>.
static void SnapSlot(MFILE_WRITE fil, int32_t index) { SnapMarkAdd(fil, index, 0); }

extern SWBOOL GamePaused;
extern SWBOOL left_foot;
extern short wait_active_check_offset;
extern int ChopTics;
extern char PlayerGravity;
extern SWBOOL SpawnPositionUsed[MAX_SW_PLAYERS_REG+1];
extern short alreadythrew, alreadythrew2;
extern unsigned int MoveThingsCount;

// Simulation variables that are not part of a saved game.  Every one of them
// is read by code that runs in a game tick, so a joiner needs the host's value.
// A new one goes at the end of both lists.
static void NetExtrasWrite(MFILE_WRITE fil)
{
    int foot = (int)FootMode;
    MWRITE(&GamePaused, sizeof(GamePaused), 1, fil);
    MWRITE(&foot, sizeof(foot), 1, fil);
    MWRITE(&left_foot, sizeof(left_foot), 1, fil);
    MWRITE(&wait_active_check_offset, sizeof(wait_active_check_offset), 1, fil);
    MWRITE(&ChopTics, sizeof(ChopTics), 1, fil);
    MWRITE(&PlayerGravity, sizeof(PlayerGravity), 1, fil);
    MWRITE(SpawnPositionUsed, sizeof(SpawnPositionUsed), 1, fil);
    MWRITE(&alreadythrew, sizeof(alreadythrew), 1, fil);
    MWRITE(&MoveThingsCount, sizeof(MoveThingsCount), 1, fil);
    MWRITE(&alreadythrew2, sizeof(alreadythrew2), 1, fil);
    MWRITE(&g_swSimLoops, sizeof(g_swSimLoops), 1, fil);   // the loops the game logic has on (glue/nnbsimloops.h)
}

static void NetExtrasRead(MFILE_READ fil)
{
    int foot = 0;
    MREAD(&GamePaused, sizeof(GamePaused), 1, fil);
    MREAD(&foot, sizeof(foot), 1, fil);
    FootMode = (FOOT_TYPE)foot;
    MREAD(&left_foot, sizeof(left_foot), 1, fil);
    MREAD(&wait_active_check_offset, sizeof(wait_active_check_offset), 1, fil);
    MREAD(&ChopTics, sizeof(ChopTics), 1, fil);
    MREAD(&PlayerGravity, sizeof(PlayerGravity), 1, fil);
    MREAD(SpawnPositionUsed, sizeof(SpawnPositionUsed), 1, fil);
    MREAD(&alreadythrew, sizeof(alreadythrew), 1, fil);
    MREAD(&MoveThingsCount, sizeof(MoveThingsCount), 1, fil);
    MREAD(&alreadythrew2, sizeof(alreadythrew2), 1, fil);
    MREAD(&g_swSimLoops, sizeof(g_swSimLoops), 1, fil);
    if (g_swSimLoops.count < 0 || g_swSimLoops.count > NNB_SIMLOOPS_MAX)
        NNB_SimLoopsReset(&g_swSimLoops);
}

int
PanelSpriteToNdx(PLAYERp pp, PANEL_SPRITEp psprite)
{
    short ndx = 0;
    PANEL_SPRITEp psp=NULL, next=NULL;

    TRAVERSE(&pp->PanelSpriteList, psp, next)
    {
        if (psp == psprite)
            return ndx;

        ndx++;
    }

    // special case for pointing to the list head
    if ((LIST)psprite == (LIST)&pp->PanelSpriteList)
        return 9999;

    return -1;
}


PANEL_SPRITEp
PanelNdxToSprite(PLAYERp pp, int ndx)
{
    short count = 0;
    PANEL_SPRITEp psp, next;

    if (ndx == -1)
        return NULL;

    if (ndx == 9999)
        return (PANEL_SPRITEp)&pp->PanelSpriteList;

    TRAVERSE(&pp->PanelSpriteList, psp, next)
    {
        if (count == ndx)
            return psp;

        count++;
    }

    return NULL;
}

// What SaveGame was writing when a pointer had no name in the save tables
// (saveable.cpp); set by the SaveSym...Info macros below.
static const char *s_saveWhat = "";

int SaveSymDataInfo(MFILE_WRITE fil, void *ptr)
{
    saveddatasym sym;

    if (Saveable_FindDataSym(ptr, &sym))
    {
        FILE *fp;

        LOG_F(ERROR, "Saved game: the data %s points at (%p) is not in the save tables", s_saveWhat, ptr);

        fp = fopen("savegame symbols missing.txt", "a");
        if (fp)
        {
            fprintf(fp,"data %p\n",ptr);
            fclose(fp);
        }
        return 1;
    }

    if (s_netSnap)
    {
        // An element and the place in it rather than a byte offset: arrays of
        // structures with pointers in them (animation states, action sets)
        // have elements of another size in a program of the other kind.
        unsigned int const elemSize = Saveable_DataElemSize(&sym);
        uint32_t const portable[4] = { sym.module, sym.index, sym.offset / elemSize, sym.offset % elemSize };
        MWRITE(portable, sizeof(portable), 1, fil);
        return 0;
    }

    MWRITE(&sym, sizeof(sym), 1, fil);

    return 0;
}
static int SaveSymCodeInfo_raw(MFILE_WRITE fil, void *ptr)
{
    savedcodesym sym;

    if (Saveable_FindCodeSym(ptr, &sym))
    {
        FILE *fp;

        LOG_F(ERROR, "Saved game: the function %s points at (%p) is not in the save tables", s_saveWhat, ptr);

        fp = fopen("savegame symbols missing.txt", "a");
        if (fp)
        {
            fprintf(fp,"code %p\n",ptr);
            fclose(fp);
        }
        return 1;
    }

    MWRITE(&sym, sizeof(sym), 1, fil);

    return 0;
}
template <typename T>
static int SaveSymCodeInfo(MFILE_WRITE fil, T * ptr)
{
    return SaveSymCodeInfo_raw(fil, (void *)ptr);
}

// From here on the two take note of what they are asked to write, for the log.
#define SaveSymDataInfo(fil, ptr) (s_saveWhat = #ptr, SaveSymDataInfo((fil), (ptr)))
#define SaveSymCodeInfo(fil, ptr) (s_saveWhat = #ptr, SaveSymCodeInfo((fil), (ptr)))

int LoadSymDataInfo(MFILE_READ fil, void **ptr)
{
    saveddatasym sym;

    if (s_netSnap)
    {
        uint32_t portable[4] = {};
        MREAD(portable, sizeof(portable), 1, fil);
        sym.module = portable[0], sym.index = portable[1], sym.offset = 0;
        sym.offset = portable[2] * Saveable_DataElemSize(&sym) + portable[3];
    }
    else
        MREAD(&sym, sizeof(sym), 1, fil);

    return Saveable_RestoreDataSym(&sym, ptr);
}
int LoadSymCodeInfo(MFILE_READ fil, void **ptr)
{
    savedcodesym sym;

    MREAD(&sym, sizeof(sym), 1, fil);

    return Saveable_RestoreCodeSym(&sym, ptr);
}


static int SaveGameTo(MFILE_WRITE fil, short save_num);

int SaveGame(short save_num)
{
    MFILE_WRITE fil;
    char game_name[80];

    sprintf(game_name,"game%d.sav",save_num);
    if ((fil = MOPEN_WRITE(game_name)) == MOPEN_WRITE_ERR)
        return -1;

    int const saveisshot = SaveGameTo(fil, save_num);
    MCLOSE_WRITE(fil);

    ////DSPRINTF(ds, "done saving");
    //MONO_PRINT(ds);

    if (saveisshot)
        CON_Message("There was a problem saving. See \"Save Help\" section of release notes.");
    else
        PutStringInfo(&Player[myconnectindex], "Game Saved");

    LOG_F(INFO, "Saved game %s%s", game_name, saveisshot ? " could not be written in full" : " written");

    return saveisshot ? -1 : 0;
}

// Writes the game to <fil>.  Returns nonzero when something in it could not be
// written down (a pointer to something the save tables do not know).
static int SaveGameTo(MFILE_WRITE fil, short save_num)
{
    int i,j;
    short ndx;
    PLAYER tp;
    PLAYERp pp;
    SECT_USERp sectu;
    USER tu;
    USERp u;
    ANIM tanim;
    ANIMp a;
    PANEL_SPRITE tpanel_sprite;
    PANEL_SPRITEp psp,cur,next;
    SECTOR_OBJECTp sop;
    int saveisshot=0;
    OrgTileP otp, next_otp;

    Saveable_Init();

    MWRITE(&GameVersion,sizeof(GameVersion),1,fil);

    if (!s_netSnap)
        MWRITE(SaveGameDescr[save_num],sizeof(SaveGameDescr[save_num]),1,fil);

    MWRITE(&Level,sizeof(Level),1,fil);
    MWRITE(&Skill,sizeof(Skill),1,fil);

    if (!s_netSnap)
    {
        ScreenSaveSetup();

        ScreenSave(fil);

        ScreenTileUnLock();
    }

    MWRITE(&numplayers,sizeof(numplayers),1,fil);
    MWRITE(&myconnectindex,sizeof(myconnectindex),1,fil);
    MWRITE(&connecthead,sizeof(connecthead),1,fil);
    MWRITE(connectpoint2,MMULTI_SAVED_CONNECT_BYTES,1,fil);

    //save players info
    pp = &tp;
    for (i = 0; i < numplayers; i++)
    {
        memcpy(&tp, &Player[i], sizeof(PLAYER));

        // this does not point to global data - this is allocated link list based
        // save this inside the structure
#if PANEL_SAVE
        pp->CurWpn = (PANEL_SPRITEp)(intptr_t)PanelSpriteToNdx(&Player[i], pp->CurWpn);
        for (ndx = 0; ndx < MAX_WEAPONS; ndx++)
            pp->Wpn[ndx] = (PANEL_SPRITEp)(intptr_t)PanelSpriteToNdx(&Player[i], pp->Wpn[ndx]);
        pp->Chops = (PANEL_SPRITEp)(intptr_t)PanelSpriteToNdx(&Player[i], pp->Chops);
        for (ndx = 0; ndx < MAX_INVENTORY; ndx++)
            pp->InventorySprite[ndx] = (PANEL_SPRITEp)(intptr_t)PanelSpriteToNdx(&Player[i], pp->InventorySprite[ndx]);
        pp->InventorySelectionBox = (PANEL_SPRITEp)(intptr_t)PanelSpriteToNdx(&Player[i], pp->InventorySelectionBox);
        pp->MiniBarHealthBox = (PANEL_SPRITEp)(intptr_t)PanelSpriteToNdx(&Player[i], pp->MiniBarHealthBox);
        pp->MiniBarAmmo = (PANEL_SPRITEp)(intptr_t)PanelSpriteToNdx(&Player[i], pp->MiniBarAmmo);
        for (ndx = 0; ndx < (short)SIZ(pp->MiniBarHealthBoxDigit); ndx++)
            pp->MiniBarHealthBoxDigit[ndx] = (PANEL_SPRITEp)(intptr_t)PanelSpriteToNdx(&Player[i], pp->MiniBarHealthBoxDigit[ndx]);
        for (ndx = 0; ndx < (short)SIZ(pp->MiniBarAmmoDigit); ndx++)
            pp->MiniBarAmmoDigit[ndx] = (PANEL_SPRITEp)(intptr_t)PanelSpriteToNdx(&Player[i], pp->MiniBarAmmoDigit[ndx]);
#endif

        SNAP_WRITE(fil, &tp, PLAYER);

        //////

        saveisshot |= SaveSymDataInfo(fil, pp->remote_sprite);
        saveisshot |= SaveSymDataInfo(fil, pp->remote.sop_control);
        saveisshot |= SaveSymDataInfo(fil, pp->sop_remote);
        saveisshot |= SaveSymDataInfo(fil, pp->sop);
        saveisshot |= SaveSymDataInfo(fil, pp->hi_sectp);
        saveisshot |= SaveSymDataInfo(fil, pp->lo_sectp);
        saveisshot |= SaveSymDataInfo(fil, pp->hi_sp);
        saveisshot |= SaveSymDataInfo(fil, pp->lo_sp);

        saveisshot |= SaveSymDataInfo(fil, pp->last_camera_sp);
        saveisshot |= SaveSymDataInfo(fil, pp->SpriteP);
        saveisshot |= SaveSymDataInfo(fil, pp->UnderSpriteP);

        saveisshot |= SaveSymCodeInfo(fil, pp->DoPlayerAction);

        saveisshot |= SaveSymDataInfo(fil, pp->sop_control);
        saveisshot |= SaveSymDataInfo(fil, pp->sop_riding);
    }

#if PANEL_SAVE
    // local copy
    psp = &tpanel_sprite;
    for (i = 0; i < numplayers; i++)
    {
        unsigned j;
        pp = &Player[i];
        ndx = 0;
        SnapPart(fil, 16384);

        TRAVERSE(&pp->PanelSpriteList, cur, next)
        {
            // this is a HEADER
            MWRITE(&ndx, sizeof(ndx),1,fil);

            memcpy(psp, cur, sizeof(PANEL_SPRITE));

            // Panel Sprite - save in structure
            psp->sibling = (PANEL_SPRITEp)(intptr_t)PanelSpriteToNdx(pp, cur->sibling);
            SNAP_WRITE(fil, psp, PANEL_SPRITE);

            saveisshot |= SaveSymDataInfo(fil, psp->PlayerP);
            saveisshot |= SaveSymDataInfo(fil, psp->State);
            saveisshot |= SaveSymDataInfo(fil, psp->RetractState);
            saveisshot |= SaveSymDataInfo(fil, psp->PresentState);
            saveisshot |= SaveSymDataInfo(fil, psp->ActionState);
            saveisshot |= SaveSymDataInfo(fil, psp->RestState);
            saveisshot |= SaveSymCodeInfo(fil, psp->PanelSpriteFunc);

            for (j = 0; j < SIZ(psp->over); j++)
            {
                saveisshot |= SaveSymDataInfo(fil, psp->over[j].State);
            }

            ndx++;
        }

        // store -1 when done for player
        ndx = -1;
        MWRITE(&ndx, sizeof(ndx),1,fil);
    }
#endif

    SnapPart(fil, 4096);
    MWRITE(&numsectors,sizeof(numsectors),1,fil);
    MWRITE(sector,sizeof(SECTOR), numsectors, fil);

    //Sector User information
    for (i = 0; i < numsectors; i++)
    {
        sectu = SectUser[i];
        ndx = i;
        if (sectu)
        {
            // write header
            MWRITE(&ndx,sizeof(ndx),1,fil);

            MWRITE(sectu,sizeof(SECT_USER),1,fil);
        }
        else
        {
            // write trailer
            ndx = -1;
            MWRITE(&ndx,sizeof(ndx),1,fil);
        }
    }

    MWRITE(&numwalls,sizeof(numwalls),1,fil);
    MWRITE(wall,sizeof(WALL),numwalls,fil);

    MWRITE(&Numsprites,sizeof(Numsprites),1,fil);
    //Preserve sprite indices
    SnapSlots(fil);
    for (i = 0; i < MAXSPRITES; i++)
    {
        if (sprite[i].statnum != MAXSTATUS)
        {
            SnapSlot(fil, i);
            MWRITE(&i,sizeof(i),1,fil);

            MWRITE(&sprite[i],sizeof(SPRITE),1,fil);
        }
    }
    SnapPart(fil, 4096);
    i = -1;
    MWRITE(&i,sizeof(i),1,fil);

    MWRITE(headspritesect,sizeof(headspritesect),1,fil);
    MWRITE(prevspritesect,sizeof(prevspritesect),1,fil);
    MWRITE(nextspritesect,sizeof(nextspritesect),1,fil);
    MWRITE(headspritestat,sizeof(headspritestat),1,fil);
    MWRITE(prevspritestat,sizeof(prevspritestat),1,fil);
    MWRITE(nextspritestat,sizeof(nextspritestat),1,fil);
    MWRITE(&tailspritefree,sizeof(tailspritefree),1,fil);

    //User information
    SnapSlots(fil);
    for (i = 0; i < MAXSPRITES; i++)
    {
        ndx = i;
        if (User[i])
        {
            // write header
            SnapSlot(fil, i);
            MWRITE(&ndx,sizeof(ndx),1,fil);

            memcpy(&tu, User[i], sizeof(USER));
            u = &tu;

            SNAP_WRITE(fil, u, USER);

            if (u->WallShade)
            {
                MWRITE(u->WallShade,sizeof(*u->WallShade)*u->WallCount,1,fil);
            }

            if (u->rotator)
            {
                SNAP_WRITE(fil, u->rotator, ROTATOR);
                if (u->rotator->origx)
                    MWRITE(u->rotator->origx,sizeof(*u->rotator->origx)*u->rotator->num_walls,1,fil);
                if (u->rotator->origy)
                    MWRITE(u->rotator->origy,sizeof(*u->rotator->origy)*u->rotator->num_walls,1,fil);
            }

            saveisshot |= SaveSymDataInfo(fil, u->WallP);
            saveisshot |= SaveSymDataInfo(fil, u->State);
            saveisshot |= SaveSymDataInfo(fil, u->Rot);
            saveisshot |= SaveSymDataInfo(fil, u->StateStart);
            saveisshot |= SaveSymDataInfo(fil, u->StateEnd);
            saveisshot |= SaveSymDataInfo(fil, u->StateFallOverride);
            saveisshot |= SaveSymCodeInfo(fil, u->ActorActionFunc);
            saveisshot |= SaveSymDataInfo(fil, u->ActorActionSet);
            saveisshot |= SaveSymDataInfo(fil, u->Personality);
            saveisshot |= SaveSymDataInfo(fil, u->Attrib);
            saveisshot |= SaveSymDataInfo(fil, u->sop_parent);
            saveisshot |= SaveSymDataInfo(fil, u->hi_sectp);
            saveisshot |= SaveSymDataInfo(fil, u->lo_sectp);
            saveisshot |= SaveSymDataInfo(fil, u->hi_sp);
            saveisshot |= SaveSymDataInfo(fil, u->lo_sp);
            saveisshot |= SaveSymDataInfo(fil, u->SpriteP);
            saveisshot |= SaveSymDataInfo(fil, u->PlayerP);
            saveisshot |= SaveSymDataInfo(fil, u->tgt_sp);
        }
    }
    SnapPart(fil, 4096);
    ndx = -1;
    MWRITE(&ndx,sizeof(ndx),1,fil);

    //
    // Sector object
    //

    for (i = 0; i < (int)SIZ(SectorObject); i++)
        SNAP_WRITE(fil, &SectorObject[i], SECTOR_OBJECT);

    for (ndx = 0; ndx < (short)SIZ(SectorObject); ndx++)
    {
        sop = &SectorObject[ndx];

        saveisshot |= SaveSymCodeInfo(fil, sop->PreMoveAnimator);
        saveisshot |= SaveSymCodeInfo(fil, sop->PostMoveAnimator);
        saveisshot |= SaveSymCodeInfo(fil, sop->Animator);
        saveisshot |= SaveSymDataInfo(fil, sop->controller);
        saveisshot |= SaveSymDataInfo(fil, sop->sp_child);
    }


    MWRITE(SineWaveFloor, sizeof(SineWaveFloor),1,fil);
    MWRITE(SineWall, sizeof(SineWall),1,fil);
    MWRITE(SpringBoard, sizeof(SpringBoard),1,fil);
    //MWRITE(Rotate, sizeof(Rotate),1,fil);
    //MWRITE(DoorAutoClose, sizeof(DoorAutoClose),1,fil);
    MWRITE(&x_min_bound, sizeof(x_min_bound),1,fil);
    MWRITE(&y_min_bound, sizeof(y_min_bound),1,fil);
    MWRITE(&x_max_bound, sizeof(x_max_bound),1,fil);
    MWRITE(&y_max_bound, sizeof(y_max_bound),1,fil);


    for (i = 0; i < (int)SIZ(Track); i++)
        SNAP_WRITE(fil, &Track[i], TRACK);
    for (i = 0; i < MAX_TRACKS; i++)
    {
        // Another game's level (Duke's, with --game.levels) is set up without
        // SW's tracks, so none has a record: write the one empty record the
        // loader reads for a track without points. The late-join snapshot of
        // such a level crashed the host here.
        static TRACK_POINT const noTrackPoint = {};
        if (Track[i].TrackPoint == NULL)
            MWRITE(&noTrackPoint, sizeof(TRACK_POINT),1,fil);
        else if (Track[i].NumPoints == 0)
            MWRITE(Track[i].TrackPoint, sizeof(TRACK_POINT),1,fil);
        else
            MWRITE(Track[i].TrackPoint, Track[i].NumPoints * sizeof(TRACK_POINT),1,fil);
    }

    MWRITE(&loc,sizeof(loc),1,fil);
    //MWRITE(&oloc,sizeof(oloc),1,fil);
    //MWRITE(&fsync,sizeof(fsync),1,fil);

    MWRITE(LevelName,sizeof(LevelName),1,fil);
    MWRITE(&screenpeek,sizeof(screenpeek),1,fil);
    MWRITE(&totalsynctics,sizeof(totalsynctics),1,fil);

    // do all sector manipulation structures

#if ANIM_SAVE
#if 1
    SnapPart(fil, 4096);
    MWRITE(&AnimCnt,sizeof(AnimCnt),1,fil);

    for (i = 0, a = &tanim; i < AnimCnt; i++)
    {
        intptr_t offset;
        memcpy(a,&Anim[i],sizeof(ANIM));

        // maintain compatibility with sinking boat which points to user data
        for (j=0; j<MAXSPRITES; j++)
        {
            if (User[j])
            {
                uint8_t* bp = (uint8_t*)User[j];

                if ((uint8_t*)a->ptr >= bp && (uint8_t*)a->ptr < bp + sizeof(USER))
                {
                    offset = (intptr_t)((uint8_t*)a->ptr - bp); // offset from user data
                    a->ptr = (int *)-2;
                    break;
                }
            }
        }

        if ((intptr_t)a->ptr != -2)
        {
            for (j=0; j<numsectors; j++)
            {
                if (SectUser[j])
                {
                    uint8_t* bp = (uint8_t*)SectUser[j];

                    if ((uint8_t*)a->ptr >= bp && (uint8_t*)a->ptr < bp + sizeof(SECT_USER))
                    {
                        offset = (intptr_t)((uint8_t*)a->ptr - bp); // offset from user data
                        a->ptr = (int *)-3;
                        break;
                    }
                }
            }
        }
        SNAP_WRITE(fil, a, ANIM);

        if ((intptr_t)a->ptr == -2 || (intptr_t)a->ptr == -3)
        {
            MWRITE(&j, sizeof(j),1,fil);
            MWRITE(&offset, sizeof(offset),1,fil);
        }
        else
        {
            saveisshot |= SaveSymDataInfo(fil, a->ptr);
        }

        saveisshot |= SaveSymCodeInfo(fil, a->callback);
        saveisshot |= SaveSymDataInfo(fil, a->callbackdata);
    }

#else
    ndx = 0;
    for (i = AnimCnt - 1, a = &tanim; i >= 0; i--)
    {
        // write header
        MWRITE(&ndx,sizeof(ndx),1,fil);

        memcpy(a,&Anim[i],sizeof(ANIM));
        SNAP_WRITE(fil, a, ANIM);

        saveisshot |= SaveSymDataInfo(fil, a->ptr);
        saveisshot |= SaveSymCodeInfo(fil, a->callback);
        saveisshot |= SaveSymDataInfo(fil, a->callbackdata);

        ndx++;
    }

    // write trailer
    ndx = -1;
    MWRITE(&ndx,sizeof(ndx),1,fil);
#endif
#endif

    SnapPart(fil, 4096);
    MWRITE(&totalclock,sizeof(totalclock),1,fil);
    MWRITE(&numframes,sizeof(numframes),1,fil);
    MWRITE(&randomseed,sizeof(randomseed),1,fil);
    MWRITE(&numshades,sizeof(numshades),1,fil);

    MWRITE(&NormalVisibility,sizeof(NormalVisibility),1,fil);
    MWRITE(&g_visibility,sizeof(g_visibility),1,fil);
    MWRITE(&parallaxtype,sizeof(parallaxtype),1,fil);
    MWRITE(&parallaxyoffs_override,sizeof(parallaxyoffs_override),1,fil);
    MWRITE(&parallaxyscale_override,sizeof(parallaxyscale_override),1,fil);
    MWRITE(&pskybits_override,sizeof(pskybits_override),1,fil);

    MWRITE(&BorderInfo,sizeof(BorderInfo),1,fil);
    MWRITE(&MoveSkip2,sizeof(MoveSkip2),1,fil);
    MWRITE(&MoveSkip4,sizeof(MoveSkip4),1,fil);
    MWRITE(&MoveSkip8,sizeof(MoveSkip8),1,fil);

    // long interpolations
    SnapPart(fil, 4096);
    MWRITE(&numinterpolations,sizeof(numinterpolations),1,fil);
    MWRITE(oldipos,sizeof(oldipos),1,fil);
    MWRITE(bakipos,sizeof(bakipos),1,fil);
    for (i = numinterpolations - 1; i >= 0; i--)
        saveisshot |= SaveSymDataInfo(fil, curipos[i]);

    // short interpolations
    SnapPart(fil, 4096);
    MWRITE(&short_numinterpolations,sizeof(short_numinterpolations),1,fil);
    MWRITE(short_oldipos,sizeof(short_oldipos),1,fil);
    MWRITE(short_bakipos,sizeof(short_bakipos),1,fil);
    for (i = short_numinterpolations - 1; i >= 0; i--)
        saveisshot |= SaveSymDataInfo(fil, short_curipos[i]);

    // SO interpolations
    SnapPart(fil, 4096);
    saveisshot |= so_writeinterpolations(fil);

    // parental lock
    SnapPart(fil, 4096);
    for (i = 0; i < (int)SIZ(otlist); i++)
    {
        ndx = 0;
        TRAVERSE(otlist[i], otp, next_otp)
        {
            MWRITE(&ndx,sizeof(ndx),1,fil);
            // (This wrote from &otp: the bytes of the pointer variable and
            // whatever followed it in memory, not the entry.)
            SNAP_WRITE(fil, otp, ORG_TILE);
            ndx++;
        }
        ndx = -1;
        MWRITE(&ndx, sizeof(ndx),1,fil);
    }

    // mirror
    SnapPart(fil, 4096);
    MWRITE(mirror,sizeof(mirror),1,fil);
    MWRITE(&mirrorcnt,sizeof(mirrorcnt),1,fil);
    MWRITE(&mirrorinview,sizeof(mirrorinview),1,fil);

    // queue
    MWRITE(&StarQueueHead,sizeof(StarQueueHead),1,fil);
    MWRITE(StarQueue,sizeof(StarQueue),1,fil);
    MWRITE(&HoleQueueHead,sizeof(HoleQueueHead),1,fil);
    MWRITE(HoleQueue,sizeof(HoleQueue),1,fil);
    MWRITE(&WallBloodQueueHead,sizeof(WallBloodQueueHead),1,fil);
    MWRITE(WallBloodQueue,sizeof(WallBloodQueue),1,fil);
    MWRITE(&FloorBloodQueueHead,sizeof(FloorBloodQueueHead),1,fil);
    MWRITE(FloorBloodQueue,sizeof(FloorBloodQueue),1,fil);
    MWRITE(&GenericQueueHead,sizeof(GenericQueueHead),1,fil);
    MWRITE(GenericQueue,sizeof(GenericQueue),1,fil);
    MWRITE(&LoWangsQueueHead,sizeof(LoWangsQueueHead),1,fil);
    MWRITE(LoWangsQueue,sizeof(LoWangsQueue),1,fil);

    MWRITE(&PlayClock,sizeof(PlayClock),1,fil);
    MWRITE(&TotalKillable,sizeof(TotalKillable),1,fil);

    // game settings
    MWRITE(&gNet,sizeof(gNet),1,fil);

    MWRITE(LevelSong,sizeof(LevelSong),1,fil);
    int8_t levelTrack = s_netSnap ? SW_LevelTrack() : SongTrack;
    MWRITE(&levelTrack,sizeof(levelTrack),1,fil);

    MWRITE(palette,sizeof(palette),1,fil);
    MWRITE(palette_data,sizeof(palette_data),1,fil);
    MWRITE(&gs,sizeof(gs),1,fil);
    MWRITE(picanm,sizeof(picanm),1,fil);

    MWRITE(&LevelSecrets,sizeof(LevelSecrets),1,fil);

    MWRITE(show2dwall,sizeof(show2dwall),1,fil);
    MWRITE(show2dsprite,sizeof(show2dsprite),1,fil);
    MWRITE(show2dsector,sizeof(show2dsector),1,fil);

    MWRITE(&Bunny_Count,sizeof(Bunny_Count),1,fil);

    MWRITE(UserMapName,sizeof(UserMapName),1,fil);
    MWRITE(&GodMode,sizeof(GodMode),1,fil);

    MWRITE(&FinishTimer,sizeof(FinishTimer),1,fil);
    MWRITE(&FinishAnim,sizeof(FinishAnim),1,fil);

    MWRITE(&serpwasseen, sizeof(serpwasseen), 1, fil);
    MWRITE(&sumowasseen, sizeof(sumowasseen), 1, fil);
    MWRITE(&zillawasseen, sizeof(zillawasseen), 1, fil);
    MWRITE(BossSpriteNum, sizeof(BossSpriteNum), 1, fil);
    //MWRITE(&Zombies, sizeof(Zombies), 1, fil);

    SnapPart(fil, 4096);
    if (s_netSnap)
        NetExtrasWrite(fil);

    // Another game's level (Duke's): the state of its effects and actors.
    extern int32_t SW_CrossplayDukeLevelsActive(void);
    extern void SW_CrossplayStateWrite(void (*write)(void const *, size_t, void *), void *ctx);
    SnapPart(fil, 4096);
    if (s_netSnap && SW_CrossplayDukeLevelsActive())
        SW_CrossplayStateWrite([](void const *p, size_t n, void *f) { MWRITE(p, n, 1, (MFILE_WRITE)f); }, fil);

    return saveisshot;
}

int LoadGameFullHeader(short save_num, char *descr, short *level, short *skill)
{
    MFILE_READ fil;
    char game_name[80];
    short tile;
    int ver;

    sprintf(game_name,"game%d.sav",save_num);
    if ((fil = MOPEN_READ(game_name)) == MOPEN_READ_ERR)
        return -1;

    MREAD(&ver,sizeof(ver),1,fil);
    if (ver != GameVersion)
    {
        MCLOSE_READ(fil);
        return -1;
    }

    MREAD(descr, sizeof(SaveGameDescr[0]), 1,fil);

    MREAD(level,sizeof(*level),1,fil);
    MREAD(skill,sizeof(*skill),1,fil);

    tile = ScreenLoadSaveSetup();
    ScreenLoad(fil);

    MCLOSE_READ(fil);

    return tile;
}

void LoadGameDescr(short save_num, char *descr)
{
    MFILE_READ fil;
    char game_name[80];
    int ver;

    sprintf(game_name,"game%d.sav",save_num);
    if ((fil = MOPEN_READ(game_name)) == MOPEN_READ_ERR)
        return;

    MREAD(&ver,sizeof(ver),1,fil);
    if (ver != GameVersion)
    {
        MCLOSE_READ(fil);
        return;
    }

    MREAD(descr, sizeof(SaveGameDescr[0]),1,fil);

    MCLOSE_READ(fil);
}


static int LoadGameFrom(MFILE_READ fil, short save_num);

int LoadGame(short save_num)
{
    MFILE_READ fil;
    char game_name[80];

    sprintf(game_name,"game%d.sav",save_num);
    if ((fil = MOPEN_READ(game_name)) == MOPEN_READ_ERR)
        return -1;

    int const failed = LoadGameFrom(fil, save_num);
    LOG_F(INFO, "Saved game %s %s", game_name, failed ? "could not be loaded" : "loaded");
    return failed;
}

// Reads the game from <fil> and closes it.
static int LoadGameFrom(MFILE_READ fil, short save_num)
{
    int i,j,saveisshot=0;
    short ndx,SpriteNum,sectnum;
    PLAYERp pp = NULL;
    USERp u;
    SECTOR_OBJECTp sop;
    SECT_USERp sectu;
    ANIMp a;
    PANEL_SPRITEp psp,next;
    OrgTileP otp;

    extern SWBOOL InMenuLevel;

    Saveable_Init();

    MREAD(&i,sizeof(i),1,fil);
    if (i != GameVersion)
    {
        MCLOSE_READ(fil);
        return -1;
    }

    // Don't terminate until you've made sure conditions are valid for loading.
    if (InMenuLevel)
        StopSong();
    else
        TerminateLevel();
    Terminate3DSounds();

    Terminate3DSounds();

    if (!s_netSnap)
        MREAD(SaveGameDescr[save_num], sizeof(SaveGameDescr[save_num]),1,fil);

    MREAD(&Level,sizeof(Level),1,fil);
    MREAD(&Skill,sizeof(Skill),1,fil);

    if (!s_netSnap)
    {
        ScreenLoadSaveSetup();
        ScreenLoad(fil);
        ScreenTileUnLock();
    }

    MREAD(&numplayers, sizeof(numplayers),1,fil);
    MREAD_LOCAL(&myconnectindex,sizeof(myconnectindex),1,fil);
    MREAD(&connecthead,sizeof(connecthead),1,fil);
    MREAD(connectpoint2,MMULTI_SAVED_CONNECT_BYTES,1,fil);

    //save players
    //MREAD(Player,sizeof(PLAYER), numplayers,fil);

    //save players info
    for (i = 0; i < numplayers; i++)
    {
        pp = &Player[i];

        SNAP_READ(fil, pp, PLAYER);

        saveisshot |= LoadSymDataInfo(fil, (void **)&pp->remote_sprite);
        saveisshot |= LoadSymDataInfo(fil, (void **)&pp->remote.sop_control);
        saveisshot |= LoadSymDataInfo(fil, (void **)&pp->sop_remote);
        saveisshot |= LoadSymDataInfo(fil, (void **)&pp->sop);

        saveisshot |= LoadSymDataInfo(fil, (void **)&pp->hi_sectp);
        saveisshot |= LoadSymDataInfo(fil, (void **)&pp->lo_sectp);

        saveisshot |= LoadSymDataInfo(fil, (void **)&pp->hi_sp);
        saveisshot |= LoadSymDataInfo(fil, (void **)&pp->lo_sp);

        saveisshot |= LoadSymDataInfo(fil, (void **)&pp->last_camera_sp);
        saveisshot |= LoadSymDataInfo(fil, (void **)&pp->SpriteP);
        saveisshot |= LoadSymDataInfo(fil, (void **)&pp->UnderSpriteP);
        saveisshot |= LoadSymCodeInfo(fil, (void **)&pp->DoPlayerAction);
        saveisshot |= LoadSymDataInfo(fil, (void **)&pp->sop_control);
        saveisshot |= LoadSymDataInfo(fil, (void **)&pp->sop_riding);
        if (saveisshot) { MCLOSE_READ(fil); return -1; }
    }


#if PANEL_SAVE
    for (i = 0; i < numplayers; i++)
    {
        int j;
        pp = &Player[i];

        INITLIST(&pp->PanelSpriteList);

        while (TRUE)
        {
            MREAD(&ndx, sizeof(ndx),1,fil);

            if (ndx == -1)
                break;

            psp = (PANEL_SPRITEp)CallocMem(sizeof(PANEL_SPRITE), 1);
            ASSERT(psp);

            SNAP_READ(fil, psp, PANEL_SPRITE);
            INSERT_TAIL(&pp->PanelSpriteList,psp);

            saveisshot |= LoadSymDataInfo(fil, (void **)&psp->PlayerP);
            saveisshot |= LoadSymDataInfo(fil, (void **)&psp->State);
            saveisshot |= LoadSymDataInfo(fil, (void **)&psp->RetractState);
            saveisshot |= LoadSymDataInfo(fil, (void **)&psp->PresentState);
            saveisshot |= LoadSymDataInfo(fil, (void **)&psp->ActionState);
            saveisshot |= LoadSymDataInfo(fil, (void **)&psp->RestState);
            saveisshot |= LoadSymCodeInfo(fil, (void **)&psp->PanelSpriteFunc);
            if (saveisshot) { MCLOSE_READ(fil); return -1; }

            for (j = 0; j < (int)SIZ(psp->over); j++)
            {
                saveisshot |= LoadSymDataInfo(fil, (void **)&psp->over[j].State);
                if (saveisshot) { MCLOSE_READ(fil); return -1; }
            }

        }
    }
#endif

    MREAD(&numsectors,sizeof(numsectors),1,fil);
    MREAD(sector,sizeof(SECTOR),numsectors,fil);

    //Sector User information
    for (i = 0; i < numsectors; i++)
    {
        MREAD(&sectnum,sizeof(sectnum),1,fil);
        if (sectnum != -1)
        {
            SectUser[sectnum] = sectu = (SECT_USERp)CallocMem(sizeof(SECT_USER), 1);
            MREAD(sectu,sizeof(SECT_USER),1,fil);
        }
    }

    MREAD(&numwalls,sizeof(numwalls),1,fil);
    MREAD(wall,sizeof(WALL),numwalls,fil);

    MREAD(&Numsprites,sizeof(Numsprites),1,fil);
    //Preserve sprite indices
    MREAD(&i, sizeof(i),1,fil);
    while (i != -1)
    {
        MREAD(&sprite[i], sizeof(SPRITE),1,fil);
        MREAD(&i, sizeof(i),1,fil);
    }

    MREAD(headspritesect,sizeof(headspritesect),1,fil);
    MREAD(prevspritesect,sizeof(prevspritesect),1,fil);
    MREAD(nextspritesect,sizeof(nextspritesect),1,fil);
    MREAD(headspritestat,sizeof(headspritestat),1,fil);
    MREAD(prevspritestat,sizeof(prevspritestat),1,fil);
    MREAD(nextspritestat,sizeof(nextspritestat),1,fil);
    MREAD(&tailspritefree,sizeof(tailspritefree),1,fil);

    //User information
    memset(User, 0, sizeof(User));

    MREAD(&SpriteNum, sizeof(SpriteNum),1,fil);
    while (SpriteNum != -1)
    {
        User[SpriteNum] = u = (USERp)CallocMem(sizeof(USER), 1);
        SNAP_READ(fil, u, USER);

        if (u->WallShade)
        {
            u->WallShade = (int8_t*)CallocMem(u->WallCount * sizeof(*u->WallShade), 1);
            MREAD(u->WallShade,sizeof(*u->WallShade)*u->WallCount,1,fil);
        }

        if (u->rotator)
        {
            u->rotator = (ROTATORp)CallocMem(sizeof(*u->rotator), 1);
            SNAP_READ(fil, u->rotator, ROTATOR);

            if (u->rotator->origx)
            {
                u->rotator->origx = (int*)CallocMem(u->rotator->num_walls * sizeof(*u->rotator->origx), 1);
                MREAD(u->rotator->origx,sizeof(*u->rotator->origx)*u->rotator->num_walls,1,fil);
            }
            if (u->rotator->origy)
            {
                u->rotator->origy = (int*)CallocMem(u->rotator->num_walls * sizeof(*u->rotator->origy), 1);
                MREAD(u->rotator->origy,sizeof(*u->rotator->origy)*u->rotator->num_walls,1,fil);
            }
        }

        saveisshot |= LoadSymDataInfo(fil, (void **)&u->WallP);
        saveisshot |= LoadSymDataInfo(fil, (void **)&u->State);
        saveisshot |= LoadSymDataInfo(fil, (void **)&u->Rot);
        saveisshot |= LoadSymDataInfo(fil, (void **)&u->StateStart);
        saveisshot |= LoadSymDataInfo(fil, (void **)&u->StateEnd);
        saveisshot |= LoadSymDataInfo(fil, (void **)&u->StateFallOverride);
        saveisshot |= LoadSymCodeInfo(fil, (void **)&u->ActorActionFunc);
        saveisshot |= LoadSymDataInfo(fil, (void **)&u->ActorActionSet);
        saveisshot |= LoadSymDataInfo(fil, (void **)&u->Personality);
        saveisshot |= LoadSymDataInfo(fil, (void **)&u->Attrib);
        saveisshot |= LoadSymDataInfo(fil, (void **)&u->sop_parent);
        saveisshot |= LoadSymDataInfo(fil, (void **)&u->hi_sectp);
        saveisshot |= LoadSymDataInfo(fil, (void **)&u->lo_sectp);
        saveisshot |= LoadSymDataInfo(fil, (void **)&u->hi_sp);
        saveisshot |= LoadSymDataInfo(fil, (void **)&u->lo_sp);
        saveisshot |= LoadSymDataInfo(fil, (void **)&u->SpriteP);
        saveisshot |= LoadSymDataInfo(fil, (void **)&u->PlayerP);
        saveisshot |= LoadSymDataInfo(fil, (void **)&u->tgt_sp);
        if (saveisshot) { MCLOSE_READ(fil); return -1; }

        MREAD(&SpriteNum,sizeof(SpriteNum),1,fil);
    }

    for (i = 0; i < (int)SIZ(SectorObject); i++)
        SNAP_READ(fil, &SectorObject[i], SECTOR_OBJECT);

    for (ndx = 0; ndx < (short)SIZ(SectorObject); ndx++)
    {
        sop = &SectorObject[ndx];

        saveisshot |= LoadSymCodeInfo(fil, (void **)&sop->PreMoveAnimator);
        saveisshot |= LoadSymCodeInfo(fil, (void **)&sop->PostMoveAnimator);
        saveisshot |= LoadSymCodeInfo(fil, (void **)&sop->Animator);
        saveisshot |= LoadSymDataInfo(fil, (void **)&sop->controller);
        saveisshot |= LoadSymDataInfo(fil, (void **)&sop->sp_child);
        if (saveisshot) { MCLOSE_READ(fil); return -1; }
    }

    MREAD(SineWaveFloor, sizeof(SineWaveFloor),1,fil);
    MREAD(SineWall, sizeof(SineWall),1,fil);
    MREAD(SpringBoard, sizeof(SpringBoard),1,fil);
    //MREAD(Rotate, sizeof(Rotate),1,fil);
    //MREAD(DoorAutoClose, sizeof(DoorAutoClose),1,fil);
    MREAD(&x_min_bound, sizeof(x_min_bound),1,fil);
    MREAD(&y_min_bound, sizeof(y_min_bound),1,fil);
    MREAD(&x_max_bound, sizeof(x_max_bound),1,fil);
    MREAD(&y_max_bound, sizeof(y_max_bound),1,fil);

    for (i = 0; i < (int)SIZ(Track); i++)
        SNAP_READ(fil, &Track[i], TRACK);
    for (i = 0; i < MAX_TRACKS; i++)
    {
        if (Track[i].NumPoints == 0)
        {
            Track[i].TrackPoint = (TRACK_POINTp)CallocMem(sizeof(TRACK_POINT), 1);
            MREAD(Track[i].TrackPoint, sizeof(TRACK_POINT),1,fil);
        }
        else
        {
            Track[i].TrackPoint = (TRACK_POINTp)CallocMem(Track[i].NumPoints * sizeof(TRACK_POINT), 1);
            MREAD(Track[i].TrackPoint, Track[i].NumPoints * sizeof(TRACK_POINT),1,fil);
        }
    }

    MREAD_LOCAL(&loc,sizeof(loc),1,fil);

    MREAD(LevelName,sizeof(LevelName),1,fil);
    MREAD_LOCAL(&screenpeek,sizeof(screenpeek),1,fil);
    MREAD(&totalsynctics,sizeof(totalsynctics),1,fil);  // same as kens lockclock

    // do all sector manipulation structures

#if ANIM_SAVE
#if 1
    MREAD(&AnimCnt,sizeof(AnimCnt),1,fil);

    for (i = 0; i < AnimCnt; i++)
    {
        a = &Anim[i];
        SNAP_READ(fil, a, ANIM);

        if ((intptr_t)a->ptr == -2)
        {
            // maintain compatibility with sinking boat which points to user data
            // (It is written as an intptr_t. This read an int: in a 64-bit
            // program four bytes of eight, and nothing after it was where
            // the load looked for it: a level with a boat going down could
            // not be loaded, from a file or as a state of a match.)
            intptr_t offset;
            MREAD(&j, sizeof(j),1,fil);
            MREAD(&offset, sizeof(offset),1,fil);
            a->ptr = (int *)(((char *)User[j]) + offset);
        }
        else if ((intptr_t)a->ptr == -3)
        {
            // maintain compatibility with sinking boat which points to user data
            intptr_t offset;
            MREAD(&j, sizeof(j),1,fil);
            MREAD(&offset, sizeof(offset),1,fil);
            a->ptr = (int *)(((char *)SectUser[j]) + offset);
        }
        else
        {
            saveisshot |= LoadSymDataInfo(fil, (void **)&a->ptr);
        }

        saveisshot |= LoadSymCodeInfo(fil, (void **)&a->callback);
        saveisshot |= LoadSymDataInfo(fil, (void **)&a->callbackdata);
        if (saveisshot) { MCLOSE_READ(fil); return -1; }
    }
#else
    AnimCnt = 0;
    for (i = MAXANIM - 1; i >= 0; i--)
    {
        a = &Anim[i];

        MREAD(&ndx,sizeof(ndx),1,fil);

        if (ndx == -1)
            break;

        AnimCnt++;

        SNAP_READ(fil, a, ANIM);

        saveisshot |= LoadSymDataInfo(fil, (void **)&a->ptr);
        saveisshot |= LoadSymCodeInfo(fil, (void **)&a->callback);
        saveisshot |= LoadSymDataInfo(fil, (void **)&a->callbackdata);
        if (saveisshot) { MCLOSE_READ(fil); return -1; }
    }
#endif
#endif

    MREAD_LOCAL(&totalclock,sizeof(totalclock),1,fil);
    MREAD_LOCAL(&numframes,sizeof(numframes),1,fil);
    MREAD(&randomseed,sizeof(randomseed),1,fil);
    MREAD(&numshades,sizeof(numshades),1,fil);

    MREAD(&NormalVisibility,sizeof(NormalVisibility),1,fil);
    MREAD(&g_visibility,sizeof(g_visibility),1,fil);
    MREAD(&parallaxtype,sizeof(parallaxtype),1,fil);
    MREAD(&parallaxyoffs_override,sizeof(parallaxyoffs_override),1,fil);
    MREAD(&parallaxyscale_override,sizeof(parallaxyscale_override),1,fil);
    MREAD(&pskybits_override,sizeof(pskybits_override),1,fil);

    MREAD_LOCAL(&BorderInfo,sizeof(BorderInfo),1,fil);
    MREAD(&MoveSkip2,sizeof(MoveSkip2),1,fil);
    MREAD(&MoveSkip4,sizeof(MoveSkip4),1,fil);
    MREAD(&MoveSkip8,sizeof(MoveSkip8),1,fil);

    // long interpolations
    MREAD(&numinterpolations,sizeof(numinterpolations),1,fil);
    MREAD(oldipos,sizeof(oldipos),1,fil);
    MREAD(bakipos,sizeof(bakipos),1,fil);
    for (i = numinterpolations - 1; i >= 0; i--)
        saveisshot |= LoadSymDataInfo(fil, (void **)&curipos[i]);
    if (saveisshot) { MCLOSE_READ(fil); return -1; }

    // short interpolations
    MREAD(&short_numinterpolations,sizeof(short_numinterpolations),1,fil);
    MREAD(short_oldipos,sizeof(short_oldipos),1,fil);
    MREAD(short_bakipos,sizeof(short_bakipos),1,fil);
    for (i = short_numinterpolations - 1; i >= 0; i--)
        saveisshot |= LoadSymDataInfo(fil, (void **)&short_curipos[i]);
    if (saveisshot) { MCLOSE_READ(fil); return -1; }

    // SO interpolations
    saveisshot |= so_readinterpolations(fil);
    if (saveisshot) { MCLOSE_READ(fil); return -1; }

    // parental lock
    for (i = 0; i < (int)SIZ(otlist); i++)
    {
        INITLIST(otlist[i]);

        while (TRUE)
        {
            MREAD(&ndx, sizeof(ndx),1,fil);

            if (ndx == -1)
                break;

            otp = (OrgTileP)CallocMem(sizeof(*otp), 1);
            ASSERT(otp);

            SNAP_READ(fil, otp, ORG_TILE);
            INSERT_TAIL(otlist[i],otp);
        }
    }

    // mirror
    MREAD(mirror,sizeof(mirror),1,fil);
    MREAD(&mirrorcnt,sizeof(mirrorcnt),1,fil);
    MREAD(&mirrorinview,sizeof(mirrorinview),1,fil);

    // queue
    MREAD(&StarQueueHead,sizeof(StarQueueHead),1,fil);
    MREAD(StarQueue,sizeof(StarQueue),1,fil);
    MREAD(&HoleQueueHead,sizeof(HoleQueueHead),1,fil);
    MREAD(HoleQueue,sizeof(HoleQueue),1,fil);
    MREAD(&WallBloodQueueHead,sizeof(WallBloodQueueHead),1,fil);
    MREAD(WallBloodQueue,sizeof(WallBloodQueue),1,fil);
    MREAD(&FloorBloodQueueHead,sizeof(FloorBloodQueueHead),1,fil);
    MREAD(FloorBloodQueue,sizeof(FloorBloodQueue),1,fil);
    MREAD(&GenericQueueHead,sizeof(GenericQueueHead),1,fil);
    MREAD(GenericQueue,sizeof(GenericQueue),1,fil);
    MREAD(&LoWangsQueueHead,sizeof(LoWangsQueueHead),1,fil);
    MREAD(LoWangsQueue,sizeof(LoWangsQueue),1,fil);

    // init timing vars before PlayClock is read
    MREAD(&PlayClock,sizeof(PlayClock),1,fil);
    MREAD(&TotalKillable,sizeof(TotalKillable),1,fil);

    // game settings
    MREAD(&gNet,sizeof(gNet),1,fil);

    MREAD(LevelSong,sizeof(LevelSong),1,fil);
    decltype(SongTrack) SavedSongTrack;
    MREAD(&SavedSongTrack,sizeof(SongTrack),1,fil);

    MREAD_LOCAL(palette,sizeof(palette),1,fil);
    MREAD_LOCAL(palette_data,sizeof(palette_data),1,fil);

    if (s_netSnap)
        MSkip(fil, sizeof(gs));   // the host's own settings
    else
    {
        SWBOOL AmbBak = gs.Ambient;
        SWBOOL MusicBak = gs.MusicOn;
        SWBOOL FxBak = gs.FxOn;
        short SndVolBak = gs.SoundVolume;
        short MusVolBak = gs.MusicVolume;
        MREAD(&gs,sizeof(gs),1,fil);
        gs.MusicOn = MusicBak;
        gs.FxOn = FxBak;
        gs.Ambient = AmbBak;
        gs.SoundVolume = SndVolBak;
        gs.MusicVolume = MusVolBak;
    }


    //COVERsetbrightness(gs.Brightness,(char *)palette_data);

    MREAD(picanm,sizeof(picanm),1,fil);

    MREAD(&LevelSecrets,sizeof(LevelSecrets),1,fil);

    MREAD_LOCAL(show2dwall,sizeof(show2dwall),1,fil);
    MREAD_LOCAL(show2dsprite,sizeof(show2dsprite),1,fil);
    MREAD_LOCAL(show2dsector,sizeof(show2dsector),1,fil);

    MREAD(&Bunny_Count,sizeof(Bunny_Count),1,fil);

    // (A joiner keeps the name it found the host's user map under.)
    MREAD_LOCAL(UserMapName,sizeof(UserMapName),1,fil);
    MREAD(&GodMode,sizeof(GodMode),1,fil);

    MREAD(&FinishTimer,sizeof(FinishTimer),1,fil);
    MREAD(&FinishAnim,sizeof(FinishAnim),1,fil);

    MREAD(&serpwasseen, sizeof(serpwasseen), 1, fil);
    MREAD(&sumowasseen, sizeof(sumowasseen), 1, fil);
    MREAD(&zillawasseen, sizeof(zillawasseen), 1, fil);
    MREAD(BossSpriteNum, sizeof(BossSpriteNum), 1, fil);
    //MREAD(&Zombies, sizeof(Zombies), 1, fil);

    if (s_netSnap)
        NetExtrasRead(fil);

    extern int32_t SW_CrossplayDukeLevelsActive(void);
    extern int SW_CrossplayStateRead(int (*read)(void *, size_t, void *), void *ctx);
    if (s_netSnap && SW_CrossplayDukeLevelsActive() &&
        SW_CrossplayStateRead([](void *p, size_t n, void *f) {
            MFILE_READ const mf = (MFILE_READ)f;
            MREAD(p, n, 1, mf);
            return mf->err ? -1 : 0;
        }, fil))
        fil->err = 1;

    int const ranShort = fil->err;
    MCLOSE_READ(fil);
    if (ranShort)
        return -1;


    //!!IMPORTANT - this POST stuff will not work here now becaus it does actual reads


    //
    // POST processing of info MREAD in
    //

#if PANEL_SAVE
    for (i = 0; i < numplayers; i++)
    {
        pp = &Player[i];
        TRAVERSE(&pp->PanelSpriteList, psp, next)
        {
            // dont need to set Next and Prev this was done
            // when sprites were inserted

            // sibling is the only PanelSprite (malloced ptr) in the PanelSprite struct
            psp->sibling = PanelNdxToSprite(pp, (int)(intptr_t)psp->sibling);
        }
    }
#endif

    if (Bstrcasecmp(CacheLastLevel, LevelName) != 0)
    {
        SetupPreCache();
        DoTheCache();
    }

    calc_sector_reachability();

    // what is this for? don't remember
    if (!s_netSnap)
    {
        totalclock = totalsynctics;
        ototalclock = totalsynctics;
    }

    // this is ok - just duplicating sector list with pointers
    for (sop = SectorObject; sop < &SectorObject[SIZ(SectorObject)]; sop++)
    {
        for (i = 0; i < sop->num_sectors; i++)
            sop->sectp[i] = &sector[sop->sector[i]];
    }

    //!!Again this will not work here
    //restore players info
    for (i = 0; i < numplayers; i++)
    {
        // (pp was left at whatever the loop above ended on, so with more than
        // one player only the last one got its weapon pointers back, once per
        // player.  Nobody saw it: games were only saved with one player.)
        pp = &Player[i];
#if PANEL_SAVE
        pp->CurWpn = PanelNdxToSprite(pp, (int)(intptr_t)pp->CurWpn);

        for (ndx = 0; ndx < MAX_WEAPONS; ndx++)
            pp->Wpn[ndx] = PanelNdxToSprite(pp, (int)(intptr_t)pp->Wpn[ndx]);

        for (ndx = 0; ndx < MAX_INVENTORY; ndx++)
            pp->InventorySprite[ndx] = PanelNdxToSprite(pp, (int)(intptr_t)pp->InventorySprite[ndx]);

        pp->Chops = PanelNdxToSprite(pp, (int)(intptr_t)pp->Chops);
        pp->InventorySelectionBox = PanelNdxToSprite(pp, (int)(intptr_t)pp->InventorySelectionBox);
        pp->MiniBarHealthBox = PanelNdxToSprite(pp, (int)(intptr_t)pp->MiniBarHealthBox);
        pp->MiniBarAmmo = PanelNdxToSprite(pp, (int)(intptr_t)pp->MiniBarAmmo);

        for (ndx = 0; ndx < (short)SIZ(pp->MiniBarHealthBoxDigit); ndx++)
            pp->MiniBarHealthBoxDigit[ndx] = PanelNdxToSprite(pp, (int)(intptr_t)pp->MiniBarHealthBoxDigit[ndx]);

        for (ndx = 0; ndx < (short)SIZ(pp->MiniBarAmmoDigit); ndx++)
            pp->MiniBarAmmoDigit[ndx] = PanelNdxToSprite(pp, (int)(intptr_t)pp->MiniBarAmmoDigit[ndx]);

#endif
    }

    if (!s_netSnap)
    {
        int SavePlayClock = PlayClock;
        InitTimingVars();
        PlayClock = SavePlayClock;
    }
    else if (!s_netRepair)
        ototalclock = (int32_t) totalclock;

    if (s_netRepair)
    {
        // The match goes on from here with the clock, the count of ticks, the
        // view, the palette, the music and the sounds this computer has (the
        // caller keeps the sounds: Sounds3DKeepBegin).
        PlayingLevel = Level;
    }
    else
    {
    InitNetVars();

    SetupAspectRatio();
    SetRedrawScreen(Player + myconnectindex);

    COVERsetbrightness(gs.Brightness,&palette_data[0][0]);

    screenpeek = myconnectindex;
    PlayingLevel = Level;

    if (s_netSnap)
        SW_ResumeLevelSong(SavedSongTrack);
    else
        PlaySong(LevelSong, SavedSongTrack, TRUE, FALSE);
    if (gs.Ambient)
        StartAmbientSound();
    FX_SetVolume(gs.SoundVolume);
    SetSongVolume(gs.MusicVolume);
    }

    TRAVERSE_CONNECT(i)
    {
        Player[i].PlayerTalking = FALSE;
        Player[i].TalkVocnum = -1;
        Player[i].TalkVocHandle = -1;
        Player[i].StartColor = 0;
    }

    // this is not a new game
    NewGame = FALSE;

    // (A joiner's own player does not exist yet: it is put into the level
    // after this, by the same code on every computer.)
    if (!s_netSnap)
    {
        DoPlayerDivePalette(Player+myconnectindex);
        DoPlayerNightVisionPalette(Player+myconnectindex);
    }

    return 0;
}

// ---------------------------------------------------------------------------
// The running match as a block of memory, for a player who joins it.
// ---------------------------------------------------------------------------

// What must be the same on the two computers for the block to mean the same
// thing. The structures with pointers in them count by their size in a
// snapshot, which is the same for 32-bit and 64-bit programs (SnapWrite).
uint32_t SW_NetSnapshotFormat(void)
{
    uint32_t h = 2166136261u;
    uint32_t const parts[] =
    {
        (uint32_t)GameVersion,
        SNAP_SIZE(PLAYER), SNAP_SIZE(USER), (uint32_t)sizeof(SECT_USER),
        SNAP_SIZE(SECTOR_OBJECT), SNAP_SIZE(PANEL_SPRITE), SNAP_SIZE(ANIM),
        SNAP_SIZE(ROTATOR), SNAP_SIZE(TRACK), SNAP_SIZE(ORG_TILE),
        (uint32_t)sizeof(SPRITE), (uint32_t)sizeof(SECTOR), (uint32_t)sizeof(WALL),
        (uint32_t)sizeof(gs), (uint32_t)sizeof(gNet),
        (uint32_t)MAXSPRITES, (uint32_t)MAXSECTORS, (uint32_t)MAXWALLS, (uint32_t)MAXTILES,
        6u,   // raise when the layout of a snapshot changes (6: gNET.Async)
    };
    for (uint32_t const part : parts)
        for (int b = 0; b < 4; b++)
            h = (h ^ ((part >> (b * 8)) & 255)) * 16777619u;
    return h;
}

// Returns the state (free it with Xfree) and its size, or NULL.
uint8_t *SW_SaveNetSnapshot(size_t *size)
{
    MFILE_WRITE fil = MF_OpenMemWrite();

    s_netSnap = TRUE;
    int const saveisshot = SaveGameTo(fil, 0);
    s_netSnap = FALSE;

    uint8_t *mem = NULL;
    if (!saveisshot)
        mem = MF_TakeMem(fil, size);
    MF_Close(fil);
    return mem;
}

// The match run ahead (glue/nnbahead.h, latejoin.cpp): the same stream, into
// the block <*block> of <*cap> bytes the last one was written to (it may
// become another, bigger one; Xfree it). False if it could not be written.
SWBOOL SW_SaveNetAhead(uint8_t **block, size_t *cap, size_t *size)
{
    MFILE_WRITE fil = MF_OpenMemWriteInto(*block, *cap);
    *block = NULL;
    s_netSnap = TRUE;
    int const saveisshot = SaveGameTo(fil, 0);
    s_netSnap = FALSE;
    *cap = fil->cap;
    *block = MF_TakeMem(fil, size);
    MF_Close(fil);
    return !saveisshot && *block;
}

// Replaces the level in memory by the state in <data>.  The level the state
// was taken on must be loaded.  Returns 0 when it worked.
int SW_LoadNetSnapshot(const uint8_t *data, size_t size)
{
    MFILE_READ fil = MF_OpenMemRead(data, size);

    s_netSnap = TRUE;
    int const failed = LoadGameFrom(fil, 0);
    s_netSnap = FALSE;

    return failed;
}

// ---------------------------------------------------------------------------
// The state for state sync: a snapshot, spread out.
//
// The host sends a player the second state it needs as its difference from
// the first (nnbresync.h compares the two byte by byte), which is small only
// where the same thing is at the same place in both. In the stream it is not:
// see SnapMarkRec above. So the stream is cut at the marks and its parts are
// laid out again:
//
//   [magic 4][size of the stream 4][of the directory 4][of the data 4]
//   [directory][data]
//
// The directory names the parts in the order of the stream:
//   a part:               [0][its length][its unit]: in the data it gets room
//                         of its length rounded up to the unit, so that what
//                         follows stays where it is while it grows a little;
//   records of sprites:   [1][slot][count] and count lengths (0: no record).
//                         Record n is at n * slot from the first, or after
//                         the one before it when that one is longer than a
//                         slot; the room is that of the highest sprite number
//                         there is, rounded up to SPREAD_SPRITES sprites.
// The room nothing is written to is zero. SnapGather makes the stream again.
// Only state sync uses this; a player who joins is sent the stream itself.
// ---------------------------------------------------------------------------
enum { SPREAD_MAGIC = 0x50535753 /* "SWSP" */, SPREAD_HEAD = 16, SPREAD_SPRITES = 512, SPREAD_MOST = 128 << 20 };

static uint32_t Spread32(const uint8_t *p)
{
    uint32_t v;
    memcpy(&v, p, sizeof(v));
    return v;
}

// Goes through a directory and calls piece(place in the stream, place in the
// data, length) for each part and each record. Returns the size of the data,
// or -1 when the directory is not one.
template <typename F> static int64_t SpreadWalk(const uint8_t *dir, size_t dirSize, F &&piece)
{
    size_t d = 0;
    uint64_t stream = 0, cur = 0;
    while (d < dirSize)
    {
        if (dirSize - d < 12)
            return -1;
        uint32_t const kind = Spread32(dir + d), a = Spread32(dir + d + 4), b = Spread32(dir + d + 8);
        d += 12;
        if (kind == 0)
        {
            if (!b || b > 65536)
                return -1;
            piece(stream, cur, a);
            stream += a;
            cur += ((uint64_t)a + b - 1) / b * b;
        }
        else if (kind == 1)
        {
            if (!a || a > 65536 || b > (uint32_t)MAXSPRITES || dirSize - d < (size_t)b * 4)
                return -1;
            uint64_t const base = cur;
            uint32_t most = 0;
            for (uint32_t i = 0; i < b; i++)
            {
                uint32_t const len = Spread32(dir + d + (size_t)i * 4);
                if (!len)
                    continue;
                uint64_t const at = base + (uint64_t)i * a;
                if (cur < at)
                    cur = at;
                piece(stream, cur, len);
                stream += len;
                cur += len;
                most = i + 1;
                if (cur > SPREAD_MOST)
                    return -1;
            }
            d += (size_t)b * 4;
            uint64_t const room = base + (uint64_t)((most + SPREAD_SPRITES - 1) / SPREAD_SPRITES * SPREAD_SPRITES) * a;
            if (cur < room)
                cur = room;
        }
        else
            return -1;
        if (cur > SPREAD_MOST || stream > SPREAD_MOST)
            return -1;
    }
    return (int64_t)cur;
}

// Reserve space on both sides so adding the container header and lag
// compensation history never reallocates the entire saved world.
static uint8_t *SnapSpread(const uint8_t *stream, size_t size, size_t head, size_t tail, size_t *outSize)
{
    int groups = 0;
    for (int k = 0; k < s_markCount; k++)
        groups += s_marks[k].what == SNAPMARK_SLOTS;
    size_t const dirMost = (size_t)s_markCount * 12 + (size_t)groups * MAXSPRITES * 4;
    uint8_t *const dir = (uint8_t *)Xcalloc(1, dirMost + 1);
    size_t dirSize = 0;
    auto put = [&](uint32_t v) { memcpy(dir + dirSize, &v, 4); dirSize += 4; };
    auto endOf = [&](int k) { return k + 1 < s_markCount ? (size_t)s_marks[k + 1].pos : size; };

    SWBOOL bad = s_markCount == 0 || s_marks[0].pos != 0 || s_marks[0].what != SNAPMARK_PART;
    for (int k = 0; k < s_markCount && !bad; )
    {
        SnapMarkRec const &m = s_marks[k];
        if (m.what == SNAPMARK_PART)
        {
            put(0); put((uint32_t)(endOf(k) - m.pos)); put(m.unit);
            k++;
        }
        else if (m.what == SNAPMARK_SLOTS)
        {
            // The records follow it at once, in the order of their sprites.
            bad = endOf(k) != m.pos;
            int j = k + 1, last = -1;
            uint32_t least = 0;
            for (; j < s_markCount && s_marks[j].what >= 0 && !bad; j++)
            {
                uint32_t const len = (uint32_t)(endOf(j) - s_marks[j].pos);
                if (s_marks[j].what <= last || s_marks[j].what >= MAXSPRITES || !len)
                    bad = TRUE;
                last = s_marks[j].what;
                if (!least || len < least)
                    least = len;
            }
            // A slot is the size of the shortest record, which is that of all
            // but a few (a sprite that has more to keep is longer).
            put(1); put(least ? (least + 7) & ~7u : 8); put(MAXSPRITES);
            for (int r = k + 1; r < j && !bad; r++)
            {
                uint32_t const len = (uint32_t)(endOf(r) - s_marks[r].pos);
                memcpy(dir + dirSize + (size_t)s_marks[r].what * 4, &len, 4);
            }
            dirSize += (size_t)MAXSPRITES * 4;
            k = j;
        }
        else
            bad = TRUE;     // a record outside of a run of records
    }

    int64_t const dataSize = bad ? -1 : SpreadWalk(dir, dirSize, [](uint64_t, uint64_t, uint32_t) {});
    if (dataSize < 0)
    {
        Xfree(dir);
        return NULL;
    }

    size_t const total = SPREAD_HEAD + dirSize + (size_t)dataSize;
    uint8_t *const block = (uint8_t *)calloc(1, head + total + tail);
    if (!block)
    {
        Xfree(dir);
        return NULL;
    }
    uint8_t *const out = block + head;
    uint32_t const first[4] = { SPREAD_MAGIC, (uint32_t)size, (uint32_t)dirSize, (uint32_t)dataSize };
    memcpy(out, first, SPREAD_HEAD);
    memcpy(out + SPREAD_HEAD, dir, dirSize);
    uint8_t *const data = out + SPREAD_HEAD + dirSize;
    SpreadWalk(dir, dirSize, [&](uint64_t from, uint64_t to, uint32_t len) { memcpy(data + to, stream + from, len); });
    Xfree(dir);
    *outSize = total;
    return block;
}

// The stream a spread state was made of (Xfree it), or NULL if <data> is not
// one.
static uint8_t *SnapGather(const uint8_t *data, size_t size, size_t *streamSize)
{
    if (size < SPREAD_HEAD || Spread32(data) != (uint32_t)SPREAD_MAGIC)
        return NULL;
    uint64_t const want = Spread32(data + 4), dirSize = Spread32(data + 8), dataSize = Spread32(data + 12);
    if (want > SPREAD_MOST || SPREAD_HEAD + dirSize + dataSize != size)
        return NULL;
    const uint8_t *const dir = data + SPREAD_HEAD, *const from = dir + dirSize;
    uint8_t *const stream = (uint8_t *)Xmalloc(want ? (size_t)want : 1);
    uint64_t got = 0;
    SWBOOL bad = FALSE;
    int64_t const walked = SpreadWalk(dir, (size_t)dirSize, [&](uint64_t to, uint64_t at, uint32_t len)
    {
        if (bad || to != got || to + len > want || at + len > dataSize)
        {
            bad = TRUE;
            return;
        }
        memcpy(stream + to, from + at, len);
        got += len;
    });
    if (bad || walked < 0 || (uint64_t)walked != dataSize || got != want)
    {
        Xfree(stream);
        return NULL;
    }
    *streamSize = (size_t)want;
    return stream;
}

// The running match for a player of it whose state is to be put right: a
// snapshot, spread out, <size> bytes between the caller's <head> and <tail>.
// The caller owns the block. NULL if the state could not be written.
uint8_t *SW_SaveNetState(size_t *size, size_t head, size_t tail)
{
    MFILE_WRITE fil = MF_OpenMemWrite();

    s_markCount = 0;
    s_netSnap = s_marking = TRUE;
    SnapPart(fil, 256);
    int const saveisshot = SaveGameTo(fil, 0);
    s_netSnap = s_marking = FALSE;

    uint8_t *out = NULL;
    if (!saveisshot)
        out = SnapSpread(fil->mem, fil->size, head, tail, size);
    MF_Close(fil);
    return out;
}

// Takes such a state: it takes the place of the one this computer has, and
// the match goes on. What is this computer's own stays (s_netRepair).
// Returns 0 when it worked, 1 when the state does not fit this program
// (nothing was changed), -1 when it could not be read to its end: the level
// this computer had is gone then.
int SW_LoadNetStreamInPlace(const uint8_t *stream, size_t streamSize, bool fresh);

int SW_LoadNetStateInPlace(const uint8_t *data, size_t size, bool fresh)
{
    size_t streamSize = 0;
    uint8_t *const stream = SnapGather(data, size, &streamSize);
    if (!stream)
        return 1;
    int const failed = SW_LoadNetStreamInPlace(stream, streamSize, fresh);
    Xfree(stream);
    return failed;
}

// ... from the stream it is spread out from (SW_SaveNetAhead's).
int SW_LoadNetStreamInPlace(const uint8_t *stream, size_t streamSize, bool fresh)
{
    int version = 0;
    if (streamSize >= sizeof(version))
        memcpy(&version, stream, sizeof(version));
    if (streamSize < sizeof(version) || version != GameVersion)
        return 1;

    MFILE_READ fil = MF_OpenMemRead(stream, streamSize);

    s_netSnap = TRUE;
    s_netRepair = !fresh;       // (fresh: as a newcomer reads it, and spread out all the same)
    int const failed = LoadGameFrom(fil, 0);   // (which closes <fil>)
    s_netSnap = s_netRepair = FALSE;
    return failed ? -1 : 0;
}

void
ScreenSave(MFILE_WRITE fout)
{
    // int num;
    MWRITE((void *)waloff[SAVE_SCREEN_TILE], SAVE_SCREEN_XSIZE * SAVE_SCREEN_YSIZE, 1, fout);
    // ASSERT(num == 1);
}

void
ScreenLoad(MFILE_READ fin)
{
    renderSetTarget(SAVE_SCREEN_TILE, SAVE_SCREEN_YSIZE, SAVE_SCREEN_XSIZE);

    MREAD((void *)waloff[SAVE_SCREEN_TILE], SAVE_SCREEN_XSIZE * SAVE_SCREEN_YSIZE, 1, fin);

    renderRestoreTarget();
}
