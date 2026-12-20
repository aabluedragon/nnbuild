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
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.

Original Source: 1997 - Frank Maddin and Jim Norwood
Prepared for public release: 03/28/2005 - Charlie Wiederhold, 3D Realms
*/
//-------------------------------------------------------------------------

#include "duke3d.h"

// Debug files name themselves after the process (NETDUKE_SYNCDUMP, NNB_TICKTRACE...).
#ifdef _WIN32
# include <process.h>
# define nnb_debug_getpid _getpid
#else
# include <unistd.h>
# define nnb_debug_getpid getpid
#endif

// The check itself is the one every game uses (glue/nnbsynccheck.h); what is
// checked is Duke's own (the Sync_* functions below).
nnb_synccheck_t g_syncCheck;

static int crctable[256];
#include "nnbsynccrc.h"
#define updatecrc(dcrc,xz) NNB_SYNC_UPDATECRC(crctable, dcrc, xz)

void initsynccrc(void)
{
    NNB_SyncCrcInit(crctable);
}

static char Sync_PlayerPos(void)
{
    unsigned short crc = 0;

    for (int32_t PLAYING_PLAYERS(i))
    {
        auto pp = g_player[i].ps;
        updatecrc(crc, pp->pos.x);
        updatecrc(crc, pp->pos.y);
        updatecrc(crc, pp->pos.z);
        updatecrc(crc, pp->q16ang);
        updatecrc(crc, pp->q16horiz);
        updatecrc(crc, sprite[pp->i].x);
        updatecrc(crc, sprite[pp->i].y);
        updatecrc(crc, sprite[pp->i].z);
        updatecrc(crc, sprite[pp->i].ang);
    }

    return ((char) crc & 255);
}

static char Sync_PlayerData(void)
{
    unsigned short crc = 0;

    for(int32_t PLAYING_PLAYERS(i))
    {
        auto pp = g_player[i].ps;
        updatecrc(crc, pp->curr_weapon);
        updatecrc(crc, pp->kickback_pic);
        updatecrc(crc, pp->bobcounter);
        updatecrc(crc, pp->jetpack_on);
        updatecrc(crc, sprite[pp->i].extra);
    }

    return ((char) crc & 255);
}

static char Sync_Actors(void)
{
    unsigned short crc = 0;
    int j;

    for (SPRITES_OF(STAT_ACTOR, j))
    {
        spritetype* spr = &sprite[j];
        updatecrc(crc, spr->x);
        updatecrc(crc, spr->y);
        updatecrc(crc, spr->z);
        updatecrc(crc, spr->lotag);
        updatecrc(crc, spr->hitag);
        updatecrc(crc, spr->ang);
        updatecrc(crc, spr->owner);
    }

    for (SPRITES_OF(STAT_ZOMBIEACTOR, j))
    {
        spritetype* spr = &sprite[j];
        updatecrc(crc, spr->x);
        updatecrc(crc, spr->y);
        updatecrc(crc, spr->z);
        updatecrc(crc, spr->lotag);
        updatecrc(crc, spr->hitag);
        updatecrc(crc, spr->ang);
    }

    return ((char) crc & 255);
}

static char Sync_Projectiles(void)
{
    unsigned short crc = 0;
    int j;
    spritetype *spr;

    for (SPRITES_OF(STAT_PROJECTILE, j))
    {
        spr = &sprite[j];
        updatecrc(crc, spr->x);
        updatecrc(crc, spr->y);
        updatecrc(crc, spr->z);
        updatecrc(crc, spr->ang);
    }

    return ((char) crc & 255);
}

static char Sync_Map(void)
{
    unsigned short crc = 0;
    int j;

    for (SPRITES_OF(STAT_EFFECTOR, j))
    {
        spritetype* spr = &sprite[j];
        updatecrc(crc, spr->x);
        updatecrc(crc, spr->y);
        updatecrc(crc, spr->z);
        updatecrc(crc, spr->ang);
        updatecrc(crc, spr->lotag);
        updatecrc(crc, spr->hitag);
        updatecrc(crc, spr->owner);
        updatecrc(crc, spr->sectnum);
    }

    for (j = 0; j < numwalls; j++)
    {
        walltype* wal = &wall[j];
        updatecrc(crc, wal->x);
        updatecrc(crc, wal->y);
    }

    for (j = 0; j < numsectors; j++)
    {
        sectortype* sect = &sector[j];
        updatecrc(crc, sect->floorz);
        updatecrc(crc, sect->ceilingz);
    }

    return ((char) crc & 255);
}

static char Sync_Random(void)
{
    unsigned short crc = 0;

    updatecrc(crc, randomseed);
    updatecrc(crc, (randomseed >> 8));

    updatecrc(crc, g_globalRandom);
    updatecrc(crc, (g_globalRandom >> 8));

    updatecrc(crc, g_random.global);
    updatecrc(crc, (g_random.global >> 8));

    updatecrc(crc, g_random.playerweapon);
    updatecrc(crc, (g_random.playerweapon >> 8));

    return ((char) crc & 255);
}

static char Sync_Engine(void)
{
    unsigned short crc = 0;

    updatecrc(crc, Numsprites);
    updatecrc(crc, (Numsprites >> 8));

    updatecrc(crc, tailspritefree);
    updatecrc(crc, (tailspritefree >> 8));

    updatecrc(crc, numwalls);
    updatecrc(crc, (numwalls >> 8));

    updatecrc(crc, numsectors);
    updatecrc(crc, (numsectors >> 8));

    return ((char)crc & 255);
}

#if 0
static char Sync_GameSettings(void)
{
    unsigned short crc = 0;

    updatecrc(crc, ud.dmflags);
    updatecrc(crc, (ud.dmflags >> 8));
    updatecrc(crc, ud.limit_hit);

    return ((char)crc & 255);
}
#endif

#if BOT_DEBUG == 1
static char Sync_Bots(void)
{
    unsigned short crc = 0;

    for (int32_t ALL_PLAYERS(i))
    {
        updatecrc(crc, botAI[i].cycleCount);
        updatecrc(crc, botAI[i].moveCount);
        updatecrc(crc, botAI[i].goalPos.x);
        updatecrc(crc, botAI[i].goalPos.y);
        updatecrc(crc, botAI[i].goalPos.z);
        updatecrc(crc, botAI[i].goalSprite);
        updatecrc(crc, botAI[i].goalWall);
        updatecrc(crc, botAI[i].rand);
    }

    return ((char)crc & 255);
}
#endif

// This must not exceed MAX_SYNC_TYPES
static SyncType_t syncType[] = {
    DEFINE_SYNCFUNC(Sync_Engine),
    DEFINE_SYNCFUNC(Sync_Random),
    DEFINE_SYNCFUNC(Sync_PlayerPos),
    DEFINE_SYNCFUNC(Sync_PlayerData),
    DEFINE_SYNCFUNC(Sync_Projectiles),
    DEFINE_SYNCFUNC(Sync_Actors),
    DEFINE_SYNCFUNC(Sync_Map),
#if 0
    DEFINE_SYNCFUNC(Sync_GameSettings),
#endif
#if BOT_DEBUG == 1
    DEFINE_SYNCFUNC(Sync_Bots),
#endif
};
#define NUM_SYNC_TYPES (int32_t)(sizeof(syncType) / sizeof(syncType[0]))

static const char *syncNames[NUM_SYNC_TYPES];

// Forgets every check; ticks before <start> are not compared (packets with the
// tick numbering from before a restart can still be on their way).
void Net_SyncReset(int32_t start)
{
    if (!g_syncCheck.count)
    {
        for (int32_t i = 0; i < NUM_SYNC_TYPES; i++)
            syncNames[i] = syncType[i].name;
        // One byte a check, the most ticks a packet carries: four.
        NNB_SyncSetup(&g_syncCheck, NUM_SYNC_TYPES, 1, 4, 1, syncNames);
    }
    NNB_SyncReset(&g_syncCheck, start);
}

// All the checks of the world as it is now in one value (demos, demo.cpp).
uint32_t Net_SyncCheckNow(void)
{
    uint32_t h = 2166136261u;
    for (int32_t i = 0; i < NUM_SYNC_TYPES; i++)
        h = (h ^ (uint8_t)syncType[i].func()) * 16777619u;
    return h;
}

// Debug: NNB_SYNCLOG=1 logs every sync value this machine computes (W) and
// every one it checks from another (R), to synclog-<pid>.txt.
static FILE *Net_SyncLog(void)
{
    static FILE *f;
    static bool checked;
    if (!checked)
    {
        checked = true;
        if (getenv("NNB_SYNCLOG")) { char fn[40]; snprintf(fn, sizeof(fn), "synclog-%d.txt", (int)nnb_debug_getpid()); f = fopen(fn, "a"); }
    }
    return f;
}

// The first difference in a check: in the log, and a player who differs from
// the host can not go on simulating a valid world: it remembers why and asks to
// reconnect; the main loop tells the player and relaunches it
// (Net_ClientReconnect), which leaves cleanly and joins again in sync. The host
// stays put; only the player that went its own way rebuilds itself.
static void Net_SyncReport(nnb_synccheck_t *sc, int check, int player, int32_t tick, uint32_t mine, uint32_t theirs)
{
    OSD_Printf("Desynchronized! Player: %d, Type: %s, Head CRC: %d, Player CRC: %d, TickNum: %d, MoveFifoPlc: %d\n",
               player, sc->names[check], (int)(int8_t)mine, (int)(int8_t)theirs, tick, movefifoplc);
    if (FILE *const sl = Net_SyncLog())
        fprintf(sl, "R from=%d tick=%d plc=%d type=%d mine=%u theirs=%u\n", player, tick, movefifoplc, check, mine, theirs);
    extern void G_TickTraceRingDump(void);
    G_TickTraceRingDump();   // debug: NNB_TICKRING
    // With a host, its state repairs this player's in place (state sync,
    // Net_ResyncService). Without one (peer-to-peer) the player leaves and
    // joins again, as every player did up to 1.0.38.
    if (!g_netReconnectPending && myconnectindex != connecthead && player == connecthead && !Net_ResyncApplies())
    {
        Bstrncpyz(g_netDesyncReason, sc->names[check], sizeof(g_netDesyncReason));
        g_netReconnectPending = 1;
    }
}

void Net_GetSyncStat(void)
{
    if (numplayers < 2)
        return;

    if (!g_syncCheck.count)
        Net_SyncReset(0);

    // Tagged with the number of ticks run, which every machine agrees on.
    uint32_t values[NNB_SYNC_MAXCHECKS];
    for (int32_t i = 0; i < NUM_SYNC_TYPES; i++)
        values[i] = (uint8_t)syncType[i].func();
    NNB_SyncRecord(&g_syncCheck, movefifoplc, values, Net_SyncReport);

    {
        static int faultAt = -1;
        extern unsigned int g_moveThingsCount;
        if (faultAt < 0)
            faultAt = NNB_SyncTestFaultTick(nullptr);
        if (faultAt > 0 && g_moveThingsCount == (unsigned)faultAt)
        {
            randomseed += 12345;
            LOG_F(WARNING, "Test: the random seed was changed on this computer at its move %u (NNB_DESYNC_AT)", g_moveThingsCount);
        }
        // NNB_DESYNC_EVERY=<n>: again every n ticks (a game that keeps going its own way).
        static int faultEvery = -1, faultNext;
        if (faultEvery < 0)
        {
            faultEvery = NNB_SyncTestFaultEvery();
            faultNext = faultEvery;
        }
        if (faultEvery > 0 && !Net_ResyncQuiet() && (int)g_moveThingsCount >= faultNext && myconnectindex != connecthead)
        {
            faultNext = g_moveThingsCount + faultEvery;
            randomseed += 12345;
            LOG_F(WARNING, "Test: the random seed was changed on this computer at its move %u (NNB_DESYNC_EVERY)", g_moveThingsCount);
        }
    }

    if (FILE *const sl = Net_SyncLog())
    {
        extern unsigned int g_moveThingsCount;
        fprintf(sl, "W plc=%d mtc=%u", movefifoplc, g_moveThingsCount);
        for (int32_t i = 0; i < NUM_SYNC_TYPES; i++) fprintf(sl, " %u", values[i]);
        fprintf(sl, " tsf=%d ns=%d cmp=%u\n", tailspritefree, Numsprites, g_syncCheck.compared);
    }

    // Set NETDUKE_SYNCDUMP to write per-tick state to syncdump.txt for
    // diffing runs against each other when chasing desyncs.
    static FILE *syncDumpFile;
    static bool syncDumpChecked;
    if (!syncDumpChecked)
    {
        syncDumpChecked = true;
        if (getenv("NETDUKE_SYNCDUMP"))
            { char fn[40]; snprintf(fn, sizeof(fn), "syncdump-%d.txt", (int)nnb_debug_getpid()); syncDumpFile = fopen(fn, "a"); }
    }
#if KRANDDEBUG
    // With NETDUKE_KRD set (requires a KRANDDEBUG=1 build), record a backtrace
    // of every krand() call between ticks 8 and 20 and dump them to krd.txt.
    if (getenv("NETDUKE_KRD"))
    {
        extern unsigned int g_moveThingsCount;
        extern void krd_enable(int which);
        extern int32_t krd_print(const char *filename);
        if (g_moveThingsCount == 8)
            krd_enable(1);
        else if (g_moveThingsCount == 20)
        {
            LOG_F(INFO, "krd anchor: Net_GetSyncStat at %p", (void *)&Net_GetSyncStat);
            krd_print("krd.txt");
        }
    }
#endif
    {
        extern unsigned int g_moveThingsCount;
        extern void Net_DebugStateDump(const char *tag);
        if ((g_moveThingsCount & 7) == 0)
            Net_DebugStateDump("tick");
    }
    if (syncDumpFile)
    {
        extern unsigned int g_moveThingsCount;
        uint32_t acrc = 2166136261u;
        auto fnv = [&acrc](int32_t v) {
            for (int b = 0; b < 4; b++, v >>= 8)
                acrc = (acrc ^ (uint8_t)v) * 16777619u;
        };
        for (int32_t i = 0; i < MAXSPRITES; i++)
        {
            // STAT_MISC/STAT_FX sprites hold viewer-local state (ambience, eyecandy).
            if (sprite[i].statnum == MAXSTATUS || sprite[i].statnum == STAT_MISC || sprite[i].statnum == STAT_FX)
                continue;
            fnv(i); fnv(sprite[i].x); fnv(sprite[i].y); fnv(sprite[i].z);
            fnv(sprite[i].ang); fnv(sprite[i].extra); fnv(sprite[i].xvel);
            fnv(sprite[i].yvel); fnv(sprite[i].zvel); fnv(sprite[i].lotag);
            fnv(sprite[i].hitag); fnv(sprite[i].owner); fnv(sprite[i].statnum);
            fnv(actor[i].timetosleep);
            for (int t = 0; t < 10; t++)
                if (t != 1 && t != 4 && t != 5)  // T2/T5/T6 hold script pointers
                    fnv(actor[i].t_data[t]);
        }
        fprintf(syncDumpFile, "%u seed=%08x ws=%08x grand=%08x wg=%04x wp=%04x ns=%d acrc=%08x bj=%d oml=%d",
                g_moveThingsCount, (unsigned)randomseed, (unsigned)wrandomseed,
                (unsigned)g_globalRandom, (unsigned)g_random.global,
                (unsigned)g_random.playerweapon, Numsprites, acrc, g_lag.jitter, g_lag.hostminlag);
        for (int32_t ALL_PLAYERS(i))
            fprintf(syncDumpFile, " fd%d=%d", i, g_player[i].movefifoend - movefifoplc);
        for (int32_t PLAYING_PLAYERS(i))
        {
            auto pp = g_player[i].ps;
            fprintf(syncDumpFile, " p%d=%d,%d,%d,%x,%d,o=%d,%d,%d,cs=%d", i, (int32_t)pp->pos.x,
                    (int32_t)pp->pos.y, (int32_t)pp->pos.z, (unsigned)pp->q16ang,
                    (int32_t)sprite[pp->i].extra, (int32_t)pp->opos.x, (int32_t)pp->opos.y,
                    (int32_t)pp->opos.z, (int32_t)pp->cursectnum);
        }
        // NETDUKE_SYNCDUMP=2: also the STAT_MISC sprites (index:tile:queued for
        // deletion), which the checks leave out.
        static int const miscDump = getenv("NETDUKE_SYNCDUMP") ? atoi(getenv("NETDUKE_SYNCDUMP")) : 0;
        if (miscDump == 3)   // a cheap fingerprint of the same
        {
            uint32_t mh = 2166136261u;
            int mc = 0;
            for (int32_t k = headspritestat[STAT_MISC]; k >= 0; k = nextspritestat[k], mc++)
                mh = (mh ^ (uint32_t)(k * 65537 + sprite[k].picnum * 3 + ((actor[k].flags & SFLAG_QUEUEDFORDELETE) ? 1 : 0))) * 16777619u;
            fprintf(syncDumpFile, " dq=%d mc=%d mh=%08x", (int)g_spriteDeleteQueuePos, mc, mh);
            extern uint32_t S_SimSoundHash(int *count);
            int sc;
            uint32_t const sh = S_SimSoundHash(&sc);
            fprintf(syncDumpFile, " sc=%d sh=%08x sl=", sc, sh);
            extern void S_SimSoundList(FILE *f);
            S_SimSoundList(syncDumpFile);
        }
        else if (miscDump >= 2)
        {
            fprintf(syncDumpFile, " dq=%d ml=", (int)g_spriteDeleteQueuePos);
            for (int32_t k = headspritestat[STAT_MISC]; k >= 0; k = nextspritestat[k])
                fprintf(syncDumpFile, "%d:%d:%d,", k, (int)sprite[k].picnum, (actor[k].flags & SFLAG_QUEUEDFORDELETE) ? 1 : 0);
        }
        fputc('\n', syncDumpFile);
        fflush(syncDumpFile);

        // NETDUKE_STATEDUMP=<tick>: write per-sprite sim state for every tick
        // up to <tick>, one statedump_NNN.txt file each.
        static int32_t stateDumpTick = -2;
        if (stateDumpTick == -2)
        {
            char const *e = getenv("NETDUKE_STATEDUMP");
            stateDumpTick = e ? atoi(e) : -1;
        }
        if (stateDumpTick > 0 && (int32_t)g_moveThingsCount <= stateDumpTick)
        {
            char sfn[32];
            snprintf(sfn, sizeof(sfn), "statedump_%03u.txt", g_moveThingsCount);
            FILE *sf = fopen(sfn, "w");
            if (sf)
            {
                for (int32_t i = 0; i < MAXSPRITES; i++)
                {
                    if (sprite[i].statnum == MAXSTATUS)
                        continue;
                    fprintf(sf, "%d st=%d pic=%d %d,%d,%d a=%d e=%d v=%d,%d,%d lt=%d ht=%d ow=%d tts=%d td=",
                            i, (int32_t)sprite[i].statnum, (int32_t)sprite[i].picnum,
                            (int32_t)sprite[i].x, (int32_t)sprite[i].y, (int32_t)sprite[i].z,
                            (int32_t)sprite[i].ang, (int32_t)sprite[i].extra,
                            (int32_t)sprite[i].xvel, (int32_t)sprite[i].yvel,
                            (int32_t)sprite[i].zvel, (int32_t)sprite[i].lotag,
                            (int32_t)sprite[i].hitag, (int32_t)sprite[i].owner,
                            (int32_t)actor[i].timetosleep);
                    for (int t = 0; t < 10; t++)
                        fprintf(sf, "%d%c", (int32_t)actor[i].t_data[t], t == 9 ? '\n' : ',');
                }
                fclose(sf);
            }
        }
    }
}

////////////////////////////////////////////////////////////////////////
//
// Sync Message print
//
////////////////////////////////////////////////////////////////////////

void Net_DisplaySyncMsg(void)
{
    static unsigned int moveCount;
    static bool announced;
    extern unsigned int g_moveThingsCount;

    if (numplayers < 2)
        return;

    nnb_synccheck_t const *const sc = &g_syncCheck;
    if (!NNB_SyncFoundDifference(sc))
    {
        announced = false;
        return;
    }
    // With a host, a difference is repaired from the host's state within
    // moments (state sync): it goes in the log and the match plays on.
    bool const repaired = Net_ResyncApplies();
    if (!announced)
    {
        announced = true;
        moveCount = g_moveThingsCount;
        char what[200];
        NNB_SyncDescribe(sc, what, sizeof(what));
        if (repaired)
            LOG_F(WARNING, "State differs from the host's - %s (moveCount %u, tick %d)", what, g_moveThingsCount, sc->firstTick);
        else
        {
            S_PlaySound(DUKE_KILLED2);
            LOG_F(ERROR, "Out Of Sync - %s (moveCount %u, tick %d)", what, g_moveThingsCount, sc->firstTick);
        }
    }
    if (repaired)
        return;

    for (int32_t i = 0; i < sc->count; i++)
        if (sc->differs[i])
        {
            Bsprintf(tempbuf, "Out Of Sync - %s", sc->names[i]);
            printext256(4, 100 + (i * 8), 31, 1, tempbuf, 0);
        }

    Bsprintf(tempbuf, "FIRST at tick %d, moveCount %u", sc->firstTick, moveCount);
    printext256(4, 44, 31, 1, tempbuf, 0);

    int ypos = 180;
    for (int32_t i = 0; i < MAXPLAYERS && i < NNB_SYNC_MAXPLAYERS; i++)
        if (sc->player[i])
        {
            Bsprintf(tempbuf, "DESYNCHED: %s (IDX: %d)", g_player[i].user_name, i);
            printext256(4, ypos, 31, 0, tempbuf, 0);
            ypos += 8;
        }
}

// Always at the end of the packet: the values this machine has not sent yet.
void Net_AddSyncInfoToPacket(nnb_writer_t *w)
{
    if (g_gameQuit)  // leaving: nothing more to compare
    {
        NNB_Put8(w, 0);
        return;
    }
    if (!g_syncCheck.count)
        Net_SyncReset(0);
    // NNB_SyncPack lays its bytes down itself, in the room the writer has left.
    uint8_t room[1024];
    if (NNB_SyncPackMax(&g_syncCheck) > (int)sizeof(room))
    {
        w->ok = false;
        return;
    }
    NNB_PutBytes(w, room, NNB_SyncPack(&g_syncCheck, room));
}

void Net_GetSyncInfoFromPacket(nnb_reader_t *r, int otherconnectindex)
{
    if (!g_syncCheck.count)
        Net_SyncReset(0);
    // Not while not playing, from a player who has gone, or when leaving.
    bool const compare = ready2send && g_player[otherconnectindex].connected && !g_gameQuit;
    int left;
    nnb_reader_t const at = *r;
    const uint8_t *const rest = NNB_GetRest(r, &left);
    *r = at;
    int const n = NNB_SyncUnpack(&g_syncCheck, otherconnectindex, rest, left, compare, Net_SyncReport);
    if (n > 0)
        NNB_GetBytes(r, NULL, n);
}
