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
#include "build.h"

#include "keys.h"
#include "game.h"
#include "tags.h"
#include "names2.h"
#include "network.h"
#include "menus.h"
#include "latejoin.h"

SWBOOL SyncPrintMode = TRUE;
short NumSyncBytes = 1;
extern unsigned int MoveThingsCount;
char sync_first[MAXSYNCBYTES][60];
int sync_found = FALSE;

static int crctable[256];
#include "nnbsynccrc.h"
#include "nnbsynccheck.h"
#include "nnbpacket.h"
nnb_synccheck_t g_swSync;       // the check every game uses
#define updatecrc(dcrc,xz) NNB_SYNC_UPDATECRC(crctable, dcrc, xz)

void initsynccrc(void)
{
    NNB_SyncCrcInit(crctable);
}

#if SYNC_TEST
uint8_t
PlayerSync(void)
{
    short i;
    unsigned short crc = 0;
    PLAYERp pp;

    for (i = connecthead; i >= 0; i = connectpoint2[i])
    {
        pp = Player + i;
        updatecrc(crc, pp->posx & 255);
        updatecrc(crc, pp->posy & 255);
        updatecrc(crc, pp->posz & 255);
        updatecrc(crc, fix16_to_int(pp->q16ang) & 255);
    }

    return (uint8_t) crc & 255;
}

uint8_t
PlayerSync2(void)
{
    short i;
    unsigned short crc = 0;
    PLAYERp pp;

    for (i = connecthead; i >= 0; i = connectpoint2[i])
    {
        pp = Player + i;

        if (pp->PlayerSprite < 0)
            continue;

        updatecrc(crc, fix16_to_int(pp->q16horiz) & 255);
        updatecrc(crc, User[pp->PlayerSprite]->Health & 255);
        updatecrc(crc, pp->bcnt & 255);
    }

    return (uint8_t) crc & 255;
}

uint8_t
SOSync(void)
{
    unsigned short crc = 0;
    SECTOR_OBJECTp sop;

    for (sop = SectorObject; sop < &SectorObject[MAX_SECTOR_OBJECTS]; sop++)
    {
        updatecrc(crc, (sop->xmid) & 255);
        updatecrc(crc, (sop->ymid) & 255);
        updatecrc(crc, (sop->zmid) & 255);
        updatecrc(crc, (sop->vel) & 255);
        updatecrc(crc, (sop->ang) & 255);
        updatecrc(crc, (sop->ang_moving) & 255);
        updatecrc(crc, (sop->spin_ang) & 255);
    }

    return (uint8_t) crc & 255;
}


uint8_t
EnemySync(void)
{
    unsigned short crc = 0;
    short j, nextj;
    SPRITEp spr;

    TRAVERSE_SPRITE_STAT(headspritestat[STAT_ENEMY], j, nextj)
    {
        spr = &sprite[j];
        updatecrc(crc, (spr->x) & 255);
        updatecrc(crc, (spr->y) & 255);
        updatecrc(crc, (spr->z) & 255);
        updatecrc(crc, (spr->ang) & 255);
    }

#if 0
    extern char DemoTmpName[];
    //DSPRINTF(ds, "Demo Tmp Name %s", DemoTmpName);
    MONO_PRINT(ds);

    {
        if (Once < 1 && DemoTmpName[0] != '\0')
        {
            FILE *fout;

            Once++;
            fout = fopen(DemoTmpName, "wb");

            //DSPRINTF(ds, "Demo Tmp Name %s", DemoTmpName);
            MONO_PRINT(ds);

            TRAVERSE_SPRITE_STAT(headspritestat[STAT_ENEMY], j, nextj)
            {
                spr = &sprite[j];

                fprintf(fout, "num %d, spr->x %d, spr->y %d, spr->z %d, spr->ang %d, spr->picnum %d\n", j, spr->x, spr->y, spr->z, spr->ang, spr->picnum);
            }
            fclose(fout);
        }
    }
#endif

    return (uint8_t) crc & 255;
}

uint8_t
MissileSync(void)
{
    unsigned short crc = 0;
    short j, nextj;
    SPRITEp spr;

    TRAVERSE_SPRITE_STAT(headspritestat[STAT_MISSILE], j, nextj)
    {
        spr = &sprite[j];
        updatecrc(crc, (spr->x) & 255);
        updatecrc(crc, (spr->y) & 255);
        updatecrc(crc, (spr->z) & 255);
        updatecrc(crc, (spr->ang) & 255);
    }

    return (uint8_t) crc & 255;
}

uint8_t
MissileSkip4Sync(void)
{
    unsigned short crc = 0;
    short j, nextj;
    SPRITEp spr;

    TRAVERSE_SPRITE_STAT(headspritestat[STAT_MISSILE_SKIP4], j, nextj)
    {
        spr = &sprite[j];
        updatecrc(crc, (spr->x) & 255);
        updatecrc(crc, (spr->y) & 255);
        updatecrc(crc, (spr->z) & 255);
        updatecrc(crc, (spr->ang) & 255);
    }

    return (uint8_t) crc & 255;
}

uint8_t
ShrapSync(void)
{
    unsigned short crc = 0;
    short j, nextj;
    SPRITEp spr;

    TRAVERSE_SPRITE_STAT(headspritestat[STAT_SHRAP], j, nextj)
    {
        spr = &sprite[j];
        updatecrc(crc, (spr->x) & 255);
        updatecrc(crc, (spr->y) & 255);
        updatecrc(crc, (spr->z) & 255);
        updatecrc(crc, (spr->ang) & 255);
    }

    return (uint8_t) crc & 255;
}

uint8_t
MiscSync(void)
{
    unsigned short crc = 0;
    short j, nextj;
    SPRITEp spr;

    TRAVERSE_SPRITE_STAT(headspritestat[STAT_MISC], j, nextj)
    {
        spr = &sprite[j];
        updatecrc(crc, (spr->x) & 255);
        updatecrc(crc, (spr->y) & 255);
        updatecrc(crc, (spr->z) & 255);
        updatecrc(crc, (spr->ang) & 255);
    }

    return (uint8_t) crc & 255;
}

uint8_t
RandomSync(void)
{
    unsigned short crc = 0;

    updatecrc(crc, randomseed & 255);
    updatecrc(crc, (randomseed >> 8) & 255);

    if (NumSyncBytes == 1)
    {
        updatecrc(crc,PlayerSync() & 255);
        updatecrc(crc,PlayerSync2() & 255);
        updatecrc(crc,MissileSync() & 255);
    }

    return (uint8_t) crc & 255;
}

/*
#define STAT_SKIP2_START    2
#define STAT_ENEMY          2
#define STAT_DEAD_ACTOR     3 //misc actor stuff - dead guys etc
#define STAT_MISSILE        4
#define STAT_SKIP2_END      4

#define STAT_SKIP4_START    5
#define STAT_ITEM           5
#define STAT_SKIP4          6
#define STAT_MISSILE_SKIP4  7
#define STAT_ENEMY_SKIP4    8
#define STAT_SKIP4_END      8
*/

const char *SyncNames[] =
{
    "RandomSync",
    "PlayerSync",
    "PlayerSync2",
    "SOSync",
    "EnemySync",
    "MissileSync",
    "ShrapSync",
    "MiscSync",
    "MissileSkip4Sync",
    NULL
};

static uint8_t(*SyncFunc[MAXSYNCBYTES + 1]) (void) =
{
    RandomSync,
    PlayerSync,
    PlayerSync2,
    SOSync,
    EnemySync,
    MissileSync,
    ShrapSync,
    MiscSync,
    MissileSkip4Sync,
    NULL
};

// Written to the log where the difference is found: a game without a screen
// never draws the message.
static void SyncReport(nnb_synccheck_t *sc, int check, int player, int32_t tick, uint32_t, uint32_t)
{
    LOG_F(ERROR, "Game out of sync with the other players (%s), at move %u, check %d, player %d",
          sc->names[check], MoveThingsCount, tick, player);
}

void
getsyncstat(void)
{
    if (!CommEnabled)
        return;

    if (numplayers < 2)
        return;

    // Tagged with the move the values belong to, which every computer agrees on.
    uint32_t values[NNB_SYNC_MAXCHECKS];
    for (int i = 0; i < NumSyncBytes && SyncFunc[i]; i++)
        values[i] = (*SyncFunc[i])();
    NNB_SyncRecord(&g_swSync, (int32_t)movefifoplc, values, SyncReport);
}

// Every check forgotten: a new match, level or late join (InitNetVars).
void SyncReset(void)
{
    int count = 0;
    while (count < NumSyncBytes && SyncFunc[count])
        count++;
    // One byte a check, at most four a packet, every move: player.cpp checks
    // every 64th move only "#ifndef DEBUG", and game.h defines DEBUG (as 0).
    NNB_SyncSetup(&g_swSync, count, 1, 4, 1, SyncNames);
    memset(sync_first, 0, sizeof(sync_first));
    sync_found = FALSE;
}

unsigned int SyncChecksDone(void)
{
    return g_swSync.compared;
}

// What SyncStatMessage has to show is forgotten: this computer took the
// host's state and is in sync again (state sync, latejoin.cpp).
void SyncMessageForget(void)
{
    memset(sync_first, 0, sizeof(sync_first));
    sync_found = FALSE;
}

////////////////////////////////////////////////////////////////////////
//
// Sync Message print
//
////////////////////////////////////////////////////////////////////////


void
SyncStatMessage(void)
{
    int i, j;
    static unsigned int MoveCount = 0;
    extern unsigned int MoveThingsCount;

    if (!CommEnabled)
        return;

    if (!SyncPrintMode)
        return;

    if (numplayers <= 1)
        return;

    // In a match with a host, a player whose state differs is sent the host's
    // and takes it in place (state sync, latejoin.cpp): the difference is in
    // the log (SyncReport) and nothing is lost, so nothing is shown. Only
    // when that player could not use the states it was sent is it told, as
    // before, for as long as that lasts. A peer-to-peer match has no host to
    // put it right.
    if (SW_NetResyncRepairs() && !SW_NetResyncGaveUp())
    {
        SyncMessageForget();
        return;
    }

    for (i = 0; i < NumSyncBytes; i++)
    {
        // syncstat is NON 0 - out of sync
        if (g_swSync.differs[i])
        {
            if (NumSyncBytes > 1)
            {
                sprintf(ds, "GAME OUT OF SYNC - %s", SyncNames[i]);
                printext256(68L, 68L + (i * 8), 1, 31, ds, 0);
            }

            if (!sync_found && sync_first[i][0] == '\0')
            {
                // sync_found one so test all of them and then never test again
                sync_found = TRUE;

                // save off loop count
                MoveCount = MoveThingsCount;

                for (j = 0; j < NumSyncBytes; j++)
                {
                    if (g_swSync.differs[j] && sync_first[j][0] == '\0')
                    {
                        sprintf(ds, "OUT OF SYNC - %s", SyncNames[j]);
                        strcpy(sync_first[j], ds);
                    }
                }
            }
        }
    }

    // print out the sync_first message you got
    for (i = 0; i < NumSyncBytes; i++)
    {
        if (sync_first[i][0] != '\0')
        {
            if (NumSyncBytes > 1)
            {
                sprintf(ds, "FIRST %s", sync_first[i]);
                printext256(50L, 0L, 1, 31, ds, 0);
                sprintf(ds, "MoveCount %u",MoveCount);
                printext256(50L, 10L, 1, 31, ds, 0);
            }
            else
            {
                short w,h;
                // production out of sync error

                sprintf(ds,"GAME OUT OF SYNC!");
                MNU_MeasureString(ds, &w, &h);
                MNU_DrawString(TEXT_TEST_COL(w), 20, ds, 0, 19);

                sprintf(ds,"Restart the game.");
                MNU_MeasureString(ds, &w, &h);
                MNU_DrawString(TEXT_TEST_COL(w), 30, ds, 0, 19);
            }
        }
    }

    if (syncstate != 0)
        printext256(68L, 92L, 1, 31, "Missed Network packet!", 0);
}


void
GetSyncInfoFromPacket(nnb_reader_t *r, int otherconnectindex)
{
    int i;
    SWBOOL found = FALSE;

    // Only from a player in the list of players (one who has just quit may
    // still have a packet on its way), and only while playing.
    TRAVERSE_CONNECT(i)
    {
        if (otherconnectindex == i)
            found = TRUE;
    }
    // The rest of the message, read in place; then the bytes it used.
    int left;
    nnb_reader_t const at = *r;
    const uint8_t *const rest = NNB_GetRest(r, &left);
    *r = at;
    int const n = NNB_SyncUnpack(&g_swSync, otherconnectindex, rest, left,
                                 ready2send && found, SyncReport);
    if (n > 0)
        NNB_GetBytes(r, NULL, n);
}

// This computer's values not sent yet, at <out>; returns the bytes written.
int
SyncPack(uint8_t *out)
{
    return NNB_SyncPack(&g_swSync, out);
}

// The most bytes SyncPack writes.
int
SyncPackMax(void)
{
    return NNB_SyncPackMax(&g_swSync);
}

////////////////////////////////////////////////////////////////////////
//
// A look at the match for tests (NNB_SW_NETTRACE=<moves>): every so many
// moves, one log line with sums over the state of the game.  The lines of two
// computers in the same match are the same line for the same move, so a
// difference shows which part of the state went apart and when.  This looks
// at far more than the one byte the game compares.
//
////////////////////////////////////////////////////////////////////////

// For tests (NNB_SW_DESYNC_AT=<n>): after this computer's n-th move of a
// network game its random numbers differ from everybody else's.  A test of the
// sync check that cannot fail proves nothing; this makes it fail.
//
// NNB_DESYNC_EVERY=<n>: a player (not the host) does so again every n moves:
// a game that keeps going its own way, which the host's state has to put
// right every time (state sync, latejoin.cpp). Not in a move that is run
// again from such a state.
void SyncTestFault(void)
{
    static int at = -1, every;
    static unsigned int moves, next;
    if (at < 0)
    {
        at = NNB_SyncTestFaultTick("NNB_SW_DESYNC_AT");
        every = NNB_SyncTestFaultEvery();
        next = every > 0 ? (unsigned int)every : 0;
    }
    if (!CommEnabled)
        return;
    ++moves;
    if (at > 0 && moves == (unsigned int)at)
    {
        randomseed += 12345;
        LOG_F(WARNING, "Test: the random seed was changed on this computer at its move %u (NNB_SW_DESYNC_AT)", moves);
    }
    if (every > 0 && moves >= next && !SW_NetResyncQuiet() && SW_NetResyncRepairs() && myconnectindex != connecthead)
    {
        next = moves + (unsigned int)every;
        randomseed += 12345;
        LOG_F(WARNING, "Test: the random seed was changed on this computer at its move %u (NNB_DESYNC_EVERY)", moves);
    }
}

static uint32_t TraceSum(uint32_t h, const void *data, size_t size)
{
    const uint8_t *p = (const uint8_t *)data;
    while (size--)
        h = (h ^ *p++) * 16777619u;
    return h;
}
#define TRACE_ADD(h, v) do { auto const v_ = (v); h = TraceSum(h, &v_, sizeof(v_)); } while (0)

void SyncTraceMove(void)
{
    static int every = -1;
    if (every < 0)
    {
        char const *const e = Bgetenv("NNB_SW_NETTRACE");
        every = e ? atoi(e) : 0;
    }
    if (every <= 0 || !CommEnabled || (MoveThingsCount % every) != 0)
        return;

    uint32_t players = 2166136261u, sprites = 2166136261u, users = 2166136261u, world = 2166136261u;
    int nsprites = 0, i;
    char flags[MAX_SW_PLAYERS_REG * 12 + 1] = "";

    TRAVERSE_CONNECT(i)
    {
        PLAYERp const pp = Player + i;
        TRACE_ADD(players, i);
        TRACE_ADD(players, pp->posx); TRACE_ADD(players, pp->posy); TRACE_ADD(players, pp->posz);
        TRACE_ADD(players, pp->q16ang); TRACE_ADD(players, pp->q16horiz);
        // Three flags are kept by each player's own computer only, as it
        // reads its keys and mouse (mouse aiming, and the two that go with
        // looking up and down: the others just take the view from the input).
        int const flagsHere = pp->Flags & ~(PF_MOUSE_AIMING_ON | PF_LOOKING | PF_LOCK_HORIZ);
        TRACE_ADD(players, pp->cursectnum); TRACE_ADD(players, flagsHere);
        TRACE_ADD(players, pp->xvect); TRACE_ADD(players, pp->yvect);
        TRACE_ADD(players, pp->WpnFlags); TRACE_ADD(players, pp->Armor); TRACE_ADD(players, pp->Kills);
        players = TraceSum(players, pp->WpnAmmo, sizeof(pp->WpnAmmo));
        players = TraceSum(players, pp->InventoryAmount, sizeof(pp->InventoryAmount));
        TRACE_ADD(players, pp->PlayerSprite);
        Bsnprintf(flags + Bstrlen(flags), sizeof(flags) - Bstrlen(flags), " %x", (unsigned)flagsHere);
        if (pp->PlayerSprite >= 0 && User[pp->PlayerSprite])
        {
            TRACE_ADD(players, User[pp->PlayerSprite]->Health);
            TRACE_ADD(players, User[pp->PlayerSprite]->WeaponNum);
        }
    }

    for (i = 0; i < MAXSPRITES; i++)
    {
        SPRITEp const sp = &sprite[i];
        if (sp->statnum >= MAXSTATUS)
            continue;
        nsprites++;
        TRACE_ADD(sprites, i);
        TRACE_ADD(sprites, sp->x); TRACE_ADD(sprites, sp->y); TRACE_ADD(sprites, sp->z);
        TRACE_ADD(sprites, sp->cstat); TRACE_ADD(sprites, sp->picnum); TRACE_ADD(sprites, sp->sectnum);
        TRACE_ADD(sprites, sp->statnum); TRACE_ADD(sprites, sp->ang); TRACE_ADD(sprites, sp->owner);
        TRACE_ADD(sprites, sp->xvel); TRACE_ADD(sprites, sp->yvel); TRACE_ADD(sprites, sp->zvel);
        TRACE_ADD(sprites, sp->lotag); TRACE_ADD(sprites, sp->hitag); TRACE_ADD(sprites, sp->extra);
        TRACE_ADD(sprites, sp->xrepeat); TRACE_ADD(sprites, sp->yrepeat); TRACE_ADD(sprites, sp->pal);

        USERp const u = User[i];
        if (!u)
            continue;
        TRACE_ADD(users, i);
        TRACE_ADD(users, u->Health); TRACE_ADD(users, u->Flags); TRACE_ADD(users, u->Flags2);
        TRACE_ADD(users, u->Tics); TRACE_ADD(users, u->WaitTics); TRACE_ADD(users, u->ID);
        TRACE_ADD(users, u->Counter); TRACE_ADD(users, u->Counter2); TRACE_ADD(users, u->Counter3);
        TRACE_ADD(users, u->xchange); TRACE_ADD(users, u->ychange); TRACE_ADD(users, u->zchange);
        TRACE_ADD(users, u->sx); TRACE_ADD(users, u->sy); TRACE_ADD(users, u->sz);
        TRACE_ADD(users, u->loz); TRACE_ADD(users, u->hiz);
        TRACE_ADD(users, u->wait_active_check); TRACE_ADD(users, u->Dist);
        TRACE_ADD(users, (int)(u->tgt_sp ? u->tgt_sp - sprite : -1));
        TRACE_ADD(users, (int)(u->State ? 1 : 0));
    }

    for (i = 0; i < numsectors; i++)
    {
        TRACE_ADD(world, sector[i].floorz); TRACE_ADD(world, sector[i].ceilingz);
        TRACE_ADD(world, sector[i].floorpicnum); TRACE_ADD(world, sector[i].ceilingpicnum);
        TRACE_ADD(world, sector[i].lotag); TRACE_ADD(world, sector[i].hitag); TRACE_ADD(world, sector[i].extra);
        TRACE_ADD(world, sector[i].floorshade); TRACE_ADD(world, sector[i].ceilingshade);
        TRACE_ADD(world, sector[i].floorstat); TRACE_ADD(world, sector[i].ceilingstat);
    }
    for (i = 0; i < numwalls; i++)
    {
        TRACE_ADD(world, wall[i].x); TRACE_ADD(world, wall[i].y);
        TRACE_ADD(world, wall[i].picnum); TRACE_ADD(world, wall[i].overpicnum);
        TRACE_ADD(world, wall[i].cstat); TRACE_ADD(world, wall[i].lotag); TRACE_ADD(world, wall[i].hitag);
    }

    extern short Level;
    LOG_F(INFO, "net trace: level %d move %u seed %08x players %08x sprites %d:%08x users %08x world %08x anims %d list %x flags%s checks %u",
          (int)Level, MoveThingsCount, (unsigned)randomseed, players, nsprites, sprites, users, world, (int)AnimCnt,
          [] { int j; unsigned m = 0; TRAVERSE_CONNECT(j) m |= 1u << j; return m; } (), flags, SyncChecksDone());
}


////////////////////////////////////////////////////////////////////////
//
// Demo Sync recording and testing
//
////////////////////////////////////////////////////////////////////////

extern FILE *DemoSyncFile;

void
demosync_record(void)
{
    int i;
    uint8_t sync_val;

    for (i = 0; SyncFunc[i]; i++)
    {
        sync_val = (*SyncFunc[i])();
        fwrite(&sync_val, sizeof(sync_val), 1, DemoSyncFile);
    }
}

void
demosync_test(int cnt)
{
    int i;
    uint8_t sync_val;

    for (i = 0; SyncFunc[i]; i++)
    {
        fread(&sync_val, sizeof(sync_val), 1, DemoSyncFile);

        if (sync_val != (*SyncFunc[i])())
        {
            TerminateLevel();
            TerminateWithMsg(0, "Demo out of sync - Sync Byte Number %d - Iteration %d.", i, cnt);
        }
    }
}



/*
getsyncbyte()
    {
    int i, j;
    char ch;
    SPRITEp spr;
    PLAYERp pp;
    USERp u;

    ch = (char) (randomseed & 255);

    for (i = connecthead; i >= 0; i = connectpoint2[i])
        {
        pp = Player + i;
        u = User[pp->SpriteP - sprite];
        ch ^= (pp->posx ^ pp->posy ^ pp->posz ^ fix16_to_int(pp->q16ang) ^ fix16_to_int(pp->q16horiz) ^ u->Health);
        }

    for (j = headspritestat[STAT_ENEMY]; j >= 0; j = nextspritestat[j])
        {
        spr = &sprite[j];
        ch ^= spr->x ^ spr->y ^ spr->z ^ spr->ang;
        }

    return (ch);
    }
*/
#endif
