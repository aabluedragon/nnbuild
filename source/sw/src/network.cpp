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
#include "baselayer.h"
#include "mmulti.h"

#include "keys.h"
#include "game.h"
#include "grpscan.h"
#include "config.h"
#include "tags.h"
#include "names2.h"
#include "network.h"
#include "nnbbots.h"
#include "viewtrace.h"
#include "nnbtimestamp.h"
#include "panel.h"
#include "netshared.h"   // NNBuild: shared masterserver-client + file-transfer glue
#include "nnbmultifiles.h"
#include "nnbscore.h"    // NNBuild: scoreboard ping
#include "nnblatejoin.h" // NNBuild: taking players into a running match, the waits (every game)
#include "nnbpacket.h"   // NNBuild: the bytes of a message, one writer and reader for every game
#include "nnbresume.h"
#include "nnbrewind.h"   // NNBuild: lag compensation, a shot hits what the shooter saw (every game)
#include "nnbzeroping.h"  // NNBuild: the match's --zeroping fields, the match run ahead
extern int g_nnbNoLagComp;  // mmulti.cpp: --nolagcomp
#include "pal.h"
#include "demo.h"
#include "latejoin.h"
#include "scripting.h"

#include "weapon.h"
#include "text.h"

#include <string>
#include <vector>
#include <deque>
#if defined _WIN32
# include <process.h>
#elif defined __APPLE__
# include <mach-o/dyld.h>
# include <unistd.h>
#elif !defined __EMSCRIPTEN__
# include <unistd.h>
#endif
#include "menus.h"


/*
SYNC BUG NOTES:

    1.  Look at Prediction code first when player movement is involved.  If the
    prediction code changes any variable not in the Player or Players
    Sprite/User structure that effects movement then there will be a Out Of Sync
    problem.

    EXAMPLE:  Prediction player was updating a sop->drive_oangvel making it
    invalid for movement.  Look at DoPlayerBoatTurn for comment.

    2.  Changing movement variables in the draw code.  Because the draw code is
    called at a variable rate this don't work.  This includes using RANDOM_RANGE
    or RANDOM_P2 in the draw code.  This updates the random seed variable and is
    only for movement code.  Use STD_RANDOM_RANGE for draw code.

    3.  Plain old bugs such as using uninitialized local variables.

*/

//#undef MAXSYNCBYTES
//#define MAXSYNCBYTES 16
// The largest packet is a piece of a file or of the match sent to a joining
// player: 1024 bytes and a few of header (netshared.h, latejoin.cpp).  These
// were 576 bytes, which a file piece ran over by 455.
#define NET_PACKBUF_SIZE 2048
static uint8_t tempbuf[NET_PACKBUF_SIZE], packbuf[NET_PACKBUF_SIZE];
int PlayClock;
extern SWBOOL PauseKeySet;

// NNBuild: async netplay (gNET.Async) until the host says otherwise.
gNET gNet = [] { gNET g = {}; g.Async = TRUE; return g; }();
int g_swNetAsync = 1;
extern short PlayerQuitMenuLevel;
extern SWBOOL QuitFlag;

//#define NET_DEBUG_MSGS

#define TIMERUPDATESIZ 32u

//SW_PACKET fsync;

//Local multiplayer variables
// should move this to a local scope of faketimerhandler - do it when able to test
SW_PACKET loc;

//SW_PACKET oloc;

SWBOOL ready2send = 0;
bool g_netWaitForNewGame = false;

SWBOOL CommEnabled = FALSE;
uint8_t CommPlayers = 0;
unsigned int movefifoplc, movefifosendplc; //, movefifoend[MAX_SW_PLAYERS];
unsigned int MoveThingsCount;

// The buffer and clock of the lockstep loop every game shares (glue/nnblockstep.h).
nnb_lag_t g_lag = { 1 };

//
// Tic Duplication - so you can move multiple times per packet
//
typedef struct
{
    int32_t vel;
    int32_t svel;
    fix16_t q16angvel;
    fix16_t q16aimvel;
    fix16_t q16ang;
    fix16_t q16horiz;
    int32_t bits;
} SW_AVERAGE_PACKET;

int MovesPerPacket = 1;
SW_AVERAGE_PACKET AveragePacket;

void SyncReset(void);
int SyncPack(uint8_t *out);
int SyncPackMax(void);
void GetSyncInfoFromPacket(nnb_reader_t *r, int otherconnectindex);   // sync.cpp
void AddSyncInfoToPacket(nnb_writer_t *w);

// when you set totalclock to 0 also set this one
int ototalclock;
int smoothratio;
int save_totalclock;

// must start out as 0

SWBOOL GamePaused = FALSE;
SWBOOL NetBroadcastMode = TRUE;
SWBOOL NetModeOverride = FALSE;

// ---------------------------------------------------------------------------
// Async netplay (glue/nnbasync.h): the host never waits for a player.
// ---------------------------------------------------------------------------

// A player's outgoing inputs, each sent as the change from the one before; the
// host decodes it against the newest input it had from that player
// (s_asyncInLast), since the row before in the tick inputs may hold a stand-in.
static SW_PACKET s_asyncOutPrev, s_asyncOutCur;
// Host, for each player: its input numbering and lead, its newest input (also
// what a stand-in repeats), and what its late inputs did that no tick took yet.
static nnb_asyncin_t s_asyncIn[MAX_SW_PLAYERS_REG];
static SW_PACKET s_asyncInLast[MAX_SW_PLAYERS_REG], s_asyncInCarry[MAX_SW_PLAYERS_REG];
static nnb_asyncbase_t s_asyncBase[MAX_SW_PLAYERS_REG];   // what each tick's stand-in had (glue/nnbasync.h)
// Player: the host's reports of how early our inputs arrive, for our clock.
static nnb_asyncclock_t s_asyncClock;
// Player: its turning and walking the match has yet to use (glue/nnbasync.h).
// Walking turns by the input's angle, which a stand-in keeps; a turret and a
// vehicle turn by its turning, which the host carries.
static nnb_asyncowed_t s_asyncOwed;
// What a late input carries (glue/nnbasync.h): turning, aiming, walking.
struct Net_Owed
{
    enum { aimAxes = 2 };
    static int32_t get(SW_PACKET const &in, int k) { return k == 0 ? in.q16angvel : k == 1 ? in.q16aimvel : k == 2 ? in.vel : in.svel; }
    static void set(SW_PACKET &in, int k, int32_t v)
    {
        if (k == 0) in.q16angvel = v;
        else if (k == 1) in.q16aimvel = v;
        else if (k == 2) in.vel = NNB_AsyncClamp16(v);
        else in.svel = NNB_AsyncClamp16(v);
    }
};

// The match is async (master/slave only).
bool Net_Async(void)
{
    return gNet.Async && CommEnabled && !NetBroadcastMode;
}

// ---------------------------------------------------------------------------
// Lag compensation (glue/nnbrewind.h). Every input says in the four top bits
// of its view angle (game.h) how many ticks old the view was that it was made
// in; every machine keeps where each player's sprite was at the start of the
// last ticks (Net_RewindRecord, once a tick); and for the length of a
// player's shot that hits at once the other players' sprites stand where that
// player saw them (weapon.cpp). A player's sprite is what the others are drawn
// from and what a shot is tried against, so that is what is kept.
// The places kept are not part of a state: a machine that takes one keeps its
// own, which are the host's when it was in step, and after a few ticks in any
// case.
// ---------------------------------------------------------------------------
static nnb_rewind_t s_rewind;
static int32_t s_rewindLead[MAX_SW_PLAYERS_REG];   // host: how far ahead of its tick each player's last input came

#define SW_TICKS_A_SECOND (120 / synctics)

// The host: what a player's input may claim (its round trip time bounds it).
static void Net_RewindBound(int slot, SW_PACKET &in)
{
    unsigned const claimed = SW_InputRewind(&in);
    int const rtt = mmulti_slotrtt(slot);
    unsigned const age = NNB_RewindAllowed(claimed, rtt, SW_TICKS_A_SECOND, s_rewindLead[slot], g_nnbNoLagComp != 0);
    SW_InputSetRewind(&in, age);
    SW_InputSetZp(&in, NNB_ZpMatchStamp());   // and the match's --zeroping fields (glue/nnbzpfields.h)

    // Testing aid: NNB_REWINDLOG=2 says once a second what each player claims
    // and what it is allowed.
    static int const rewindLog = getenv("NNB_REWINDLOG") ? atoi(getenv("NNB_REWINDLOG")) : 0;
    if (rewindLog >= 2 && (Player[slot].movefifoend % SW_TICKS_A_SECOND) == 0)
        LOG_F(INFO, "Lag compensation: tick %u player %d claims a view %u ticks old, allowed %u (round trip %d ms, its input came %d ticks ahead)",
              Player[slot].movefifoend, slot, claimed, age, rtt, (int)s_rewindLead[slot]);
}

// At the start of a tick, before it is counted: where everybody is.
void Net_RewindRecord(void)
{
    if (!Net_Async())
        return;
    // (A tick run again after a state of an earlier tick was taken finds
    // what it found the first time: nnbrewind.h rubs nothing out.)
    int32_t const tick = (int32_t)movefifoplc;
    short p;
    TRAVERSE_CONNECT(p)
    {
        PLAYERp const pp = Player + p;
        int const i = pp->PlayerSprite;
        if ((unsigned)i >= MAXSPRITES)
            continue;
        SPRITEp const sp = &sprite[i];
        bool const alive = sp->statnum != MAXSTATUS && User[i] && User[i]->Health > 0 && !TEST(pp->Flags, PF_DEAD)
                           && !PlayerSpectates(pp) && (unsigned)sp->sectnum < (unsigned)numsectors;
        NNB_RewindRecord(&s_rewind, p, tick, sp->x, sp->y, sp->z, sp->sectnum, alive, 1024);
    }
}

// Player <pp> shoots: the others go where it saw them. Returns how many were
// moved, listed in <out> for Net_RewindBack. (Not in lockstep, where no host
// bounds what an input claims, and not in a predicted tick.)
int Net_RewindOthers(PLAYERp pp, sw_rewound_t *out)
{
    if (!Net_Async() || Prediction || pp < Player || pp >= Player + MAX_SW_PLAYERS_REG)
        return 0;
    unsigned const age = SW_InputRewind(&pp->input);
    if (!age)
        return 0;
    // The tick being run is movefifoplc-1 (it is counted at its start).
    return Net_RewindOthersAt(pp, (int32_t)movefifoplc - 1 - (int32_t)age, out);
}

// ... where they were at the start of tick <tick> (a missile moved on by its
// shooter's lag, --zeroping projectiles: weapon.cpp).
int Net_RewindOthersAt(PLAYERp pp, int32_t tick, sw_rewound_t *out)
{
    if (!Net_Async() || Prediction || g_nnbAhead || pp < Player || pp >= Player + MAX_SW_PLAYERS_REG)
        return 0;
    int n = 0;
    short q;
    TRAVERSE_CONNECT(q)
    {
        PLAYERp const qp = Player + q;
        if (qp == pp)
            continue;
        int const i = qp->PlayerSprite;
        auto const at = NNB_RewindAt(&s_rewind, q, tick);
        if (!at || (unsigned)i >= MAXSPRITES || sprite[i].statnum == MAXSTATUS || TEST(qp->Flags, PF_DEAD)
            || (unsigned)at->sect >= (unsigned)numsectors)
            continue;
        SPRITEp const sp = &sprite[i];
        out[n].spr = (short)i;
        out[n].sect = sp->sectnum;
        out[n].x = sp->x;
        out[n].y = sp->y;
        out[n].z = sp->z;
        n++;
        sp->x = at->x;
        sp->y = at->y;
        sp->z = at->z;
        if (at->sect != sp->sectnum)
            changespritesect(i, at->sect);
    }
    return n;
}

void Net_RewindBack(const sw_rewound_t *list, int n)
{
    for (int k = n - 1; k >= 0; k--)
    {
        int const i = list[k].spr;
        SPRITEp const sp = &sprite[i];
        if (sp->statnum == MAXSTATUS)   // (the shot took it out of the game: nothing to return)
            continue;
        sp->x = list[k].x;
        sp->y = list[k].y;
        sp->z = list[k].z;
        if (sp->sectnum != list[k].sect)
            changespritesect(i, list[k].sect);
    }
}

// How many ticks old the view was that the input of player <pp>'s tick was
// made in (what the host allowed of it).
int Net_RewindAge(PLAYERp pp)
{
    return (int)SW_InputRewind(&pp->input);
}

// For demos, whose states hold it (latejoin.cpp): a shot in the first ticks
// after a state is tried against where the others were before it.
void *Net_RewindKept(size_t *size)
{
    *size = Net_Async() ? sizeof(s_rewind) : 0;
    return &s_rewind;
}

static void Net_RewindReset(void)
{
    NNB_RewindReset(&s_rewind);
    memset(s_rewindLead, 0, sizeof(s_rewindLead));
}

// Weapon and inventory keys are numbers in the bits, acted on when they change.
#define SW_NUMBER_BITS (SK_WEAPON_MASK | SK_INV_HOTKEY_MASK)

// InventoryKeys acts on presses. A missing input can let go of a key
// while the real player is still holding it. When the delayed packet
// arrives that held key must not scroll the row a second time.
static constexpr unsigned kScrollKeys = BIT(SK_INV_LEFT) | BIT(SK_INV_RIGHT);
static constexpr unsigned kInventoryKeys = kScrollKeys | BIT(SK_INV_USE);
struct InventoryPress
{
    unsigned tick, keys;
};
static std::deque<InventoryPress> s_inventory[MAX_SW_PLAYERS_REG];
static unsigned s_inventoryHeld;

static void Net_QueueInventory(int slot, unsigned tick, unsigned keys)
{
    auto &queue = s_inventory[slot];
    if (keys && queue.size() < MOVEFIFOSIZ)
        queue.push_back({tick, keys});
}

// Host: play one real press per row, in order, even when a batch of
// late inputs contains several changes and a use. Leave a release
// between two presses of the same key. This uses the usual wire bits.
static void Net_PlayInventory(int slot, SW_PACKET &in)
{
    auto &queue = s_inventory[slot];
    auto const &pp = Player[slot];
    unsigned const previous = pp.movefifoend ? pp.inputfifo[(pp.movefifoend - 1) & (MOVEFIFOSIZ - 1)].bits : 0;
    in.bits &= ~kInventoryKeys;
    if (!queue.empty() && !(queue.front().keys & previous))
    {
        in.bits |= queue.front().keys;
        queue.pop_front();
    }
}

// Client: a stand-in can replace the predicted input hundreds of
// milliseconds before the host plays the missing press. Keep showing
// the local choice until that press appears in the host's input stream.
static void Net_ConfirmInventory(unsigned tick, unsigned pressed)
{
    auto &queue = s_inventory[myconnectindex];
    while (!queue.empty())
    {
        auto const &step = queue.front();
        if (pressed & step.keys)
            pressed &= ~step.keys;
        else if ((int32_t)(tick - step.tick) < (int32_t)MOVEFIFOSIZ)
            break; // Older hosts can combine or omit presses. Bound the preview.
        queue.pop_front();
    }
}

int Net_PendingInventory(int &end, bool &scroll)
{
    if (!Net_Async() || myconnectindex == connecthead || MovesPerPacket != 1)
        return 0;
    // PredictInventoryNum reads only confirmed rows up to this point.
    // Count each remaining press from the original controls exactly once.
    end = (int)Player[connecthead].movefifoend;
    auto const &queue = s_inventory[myconnectindex];
    scroll = !queue.empty();
    int delta = 0;
    for (auto const &step : queue)
        delta += !!(step.keys & BIT(SK_INV_RIGHT)) - !!(step.keys & BIT(SK_INV_LEFT));
    return delta;
}

// Async host: what a late input did that its tick's stand-in did not, kept for
// the player's next tick: its turning added up (vehicles and turrets; the view
// is the input's own absolute angle, which the next input carries anyway) and
// the buttons it pressed pressed then (a weapon or inventory key only if that
// tick has none). Only forward a new trigger press. The stand-ins already
// account for continuous fire.
static void Net_AsyncCarry(int slot, SW_PACKET &carry, SW_PACKET const &late, int32_t tick)
{
    NNB_AsyncCarryLate(&s_asyncBase[slot], tick, NNB_ASYNC_OWED_N, late, Net_Owed{});   // (less what its stand-in walked)
    uint32_t const fire = 1u << SK_SHOOT;
    int32_t bits = (late.bits & ~fire) | (s_asyncBase[slot].pressedFire & fire);
    if (carry.bits & SW_NUMBER_BITS)
        bits &= ~SW_NUMBER_BITS;
    carry.bits |= bits;
}

static void Net_AsyncTakeCarry(int slot, SW_PACKET &in, SW_PACKET &carry)
{
    NNB_AsyncTakeCarry(&s_asyncBase[slot], NNB_ASYNC_OWED_N, in, Net_Owed{});
    int32_t bits = carry.bits;
    if (in.bits & SK_WEAPON_MASK)
        bits &= ~SK_WEAPON_MASK;
    if (in.bits & SK_INV_HOTKEY_MASK)
        bits &= ~SK_INV_HOTKEY_MASK;
    in.bits |= bits;
    carry = {};
    if (MovesPerPacket == 1)
        Net_PlayInventory(slot, in);
}

// Missing input retains the game's held movement and buttons. The shared
// stand-in records any extrapolated turn before late input is applied.
static void Net_AsyncStandIn(int slot, SW_PACKET &in, int32_t tick)
{
    SW_PACKET const &last = s_asyncInLast[slot];
    if (NNB_AsyncStandInHolds(&s_asyncIn[slot]))
    {
        in = last;
        in.bits &= ~NNB_AsyncUnheldFire(s_asyncBase[slot], s_asyncIn[slot].missing);
        in.q16angvel = in.q16aimvel = 0;
    }
    else
    {
        in = {};
        in.q16ang = last.q16ang;
        in.q16horiz = last.q16horiz;
    }
    NNB_AsyncStandInMade(&s_asyncBase[slot], tick, NNB_ASYNC_OWED_N, in, Net_Owed{}, 2, s_asyncIn[slot].missing);
    Net_AsyncTakeCarry(slot, in, s_asyncInCarry[slot]);
    Net_RewindBound(slot, in);
}

// Async host: a player's input came. It fills its own tick if that is still to
// be sent (inputs come in order: the player's next row), and is otherwise
// carried into the next one.
static void Net_AsyncReceive(int slot, SW_PACKET const &in)
{
    PLAYERp const pp = Player + slot;
    SW_StreamHeard(slot, 0);   // (the state stream: a newcomer is in)
    if (MovesPerPacket == 1)
        Net_QueueInventory(slot, s_asyncIn[slot].next, in.bits & ~s_asyncInLast[slot].bits & kInventoryKeys);
    NNB_AsyncObserveInput(&s_asyncBase[slot], s_asyncIn[slot].next, in, Net_Owed{}, in.bits & (1u << SK_SHOOT));
    s_asyncInLast[slot] = in;
    int32_t const n = NNB_AsyncArrived(&s_asyncIn[slot], (int32_t)movefifosendplc);
    s_rewindLead[slot] = n - (int32_t)movefifosendplc;
    if (n < (int32_t)pp->movefifoend)
    {
        // (How old its view was is not carried: that is the next input's to
        // say, and the carry does not touch the view angle that holds it.)
        s_asyncIn[slot].late++;
        Net_AsyncCarry(slot, s_asyncInCarry[slot], in, n);
        return;
    }
    SW_PACKET &row = pp->inputfifo[pp->movefifoend & (MOVEFIFOSIZ - 1)];
    row = in;
    Net_AsyncTakeCarry(slot, row, s_asyncInCarry[slot]);
    Net_RewindBound(slot, row);
    pp->movefifoend++;
}

static void Net_AsyncReset(void)
{
    s_asyncOutPrev = s_asyncOutCur = {};
    s_inventoryHeld = 0;
    for (int p = 0; p < MAX_SW_PLAYERS_REG; p++)
    {
        NNB_AsyncInReset(&s_asyncIn[p]);
        s_inventory[p].clear();
        s_asyncInLast[p] = s_asyncInCarry[p] = {};
        NNB_AsyncBaseReset(&s_asyncBase[p]);
    }
    NNB_AsyncClockReset(&s_asyncClock);
    timerSlewClockStop();   // and a move of the input clock still being made
    NNB_AsyncOwedReset(&s_asyncOwed);
}


void netsendpacket(int ind, uint8_t* buf, int len)
{
    uint8_t bbuf[sizeof(packbuf) + PACKET_PROXY_HEAD];

    // send via master if in M/S mode and we are not the master, and the recipient is not the master and not ourselves
    if (!NetBroadcastMode && myconnectindex != connecthead && ind != myconnectindex && ind != connecthead)
    {
        if ((unsigned)len > sizeof(packbuf))
        {
            LOG_F(WARNING, "netsendpacket(): packet length > %d!", (int)sizeof(packbuf));
            len = sizeof(packbuf);
        }

#ifdef NET_DEBUG_MSGS
        buildprintf("netsendpacket() sends proxy to %d\nPlayerIndex=%d Contents:",connecthead,ind);
        for (int i=0; i<len; i++)
            buildprintf(" %02x", buf[i]);
        buildputs("\n");
#endif

        nnb_writer_t w = NNB_Writer(bbuf, sizeof(bbuf));
        NNB_Put8(&w, PACKET_TYPE_PROXY);
        NNB_Put8(&w, ind);
        NNB_PutBytes(&w, buf, len);

        sendpacket(connecthead, bbuf, w.len);
        return;
    }

    sendpacket(ind, buf, len);

#ifdef NET_DEBUG_MSGS
    buildprintf("netsendpacket() sends normal to %d\nContents:",ind);
    for (int i=0; i<len; i++)
        buildprintf(" %02x", buf[i]);
    buildputs("\n");
#endif
}

void netbroadcastpacket(uint8_t* buf, int len)
{
    int i;
    uint8_t bbuf[sizeof(packbuf) + PACKET_PROXY_HEAD];

    // broadcast via master if in M/S mode and we are not the master
    if (!NetBroadcastMode && myconnectindex != connecthead)
    {
        if ((unsigned)len > sizeof(packbuf))
        {
            LOG_F(WARNING, "netbroadcastpacket(): packet length > %d!", (int)sizeof(packbuf));
            len = sizeof(packbuf);
        }

#ifdef NET_DEBUG_MSGS
        buildprintf("netbroadcastpacket() sends proxy to %d\nPlayerIndex=255 Contents:",connecthead);
        for (i=0; i<len; i++)
            buildprintf(" %02x", buf[i]);
        buildputs("\n");
#endif

        nnb_writer_t w = NNB_Writer(bbuf, sizeof(bbuf));
        NNB_Put8(&w, PACKET_TYPE_PROXY);
        NNB_Put8(&w, 255);      // all
        NNB_PutBytes(&w, buf, len);

        sendpacket(connecthead, bbuf, w.len);
        return;
    }

    for (i = connecthead; i >= 0; i = connectpoint2[i])
    {
        if (i == myconnectindex) continue;
        sendpacket(i, buf, len);
#ifdef NET_DEBUG_MSGS
        buildprintf("netsendpacket() sends normal to %d\n",i);
#endif
    }
#ifdef NET_DEBUG_MSGS
    buildputs("Contents:");
    for (i=0; i<len; i++)
        buildprintf(" %02x", buf[i]);
    buildputs("\n");
#endif
}

int netgetpacket(int *ind, uint8_t* buf)
{
    int i;
    int len;

    // (buf is packbuf: never take more than it holds.)
    len = mmulti_getpacket_sized(ind, buf, NET_PACKBUF_SIZE);
    nnb_reader_t r = NNB_Reader(buf, len);
    uint8_t const type = NNB_Get8(&r);
    uint8_t const playerIndex = NNB_Get8(&r);
    if (!r.ok || type != PACKET_TYPE_PROXY)
    {
#ifdef NET_DEBUG_MSGS
        if (len > 0)
        {
            buildprintf("netgetpacket() gets normal from %d\nContents:",*ind);
            for (i=0; i<len; i++)
                buildprintf(" %02x", buf[i]);
            buildputs("\n");
        }
#endif
        return len;
    }

    // [PACKET_TYPE_PROXY][player 1][the packet]. To the host, [player] is who
    // it is for (255: everybody); passed on by the host, who sent it.
#ifdef NET_DEBUG_MSGS
    buildprintf("netgetpacket() got proxy from %d\nPlayerIndex=%d Contents:",*ind,playerIndex);
    for (i=PACKET_PROXY_HEAD; i<len; i++)
        buildprintf(" %02x", buf[i]);
    buildputs("\n");
#endif

    if (myconnectindex == connecthead)
    {
        // I am the master

        // A server owns this policy. Filter a player's proxy before forwarding
        // it, so a client cannot bypass sv_allow_custom_skins by changing its
        // local setting or sending a forged skin message.
        if (len >= PACKET_PROXY_HEAD + 7 && buf[PACKET_PROXY_HEAD] == PACKET_TYPE_PLAYER_SKIN &&
            buf[PACKET_PROXY_HEAD + 1] == 2 && !build_allowCustomPlayerSkins)
        {
            buf[PACKET_PROXY_HEAD + 1] = 0;
            buf[PACKET_PROXY_HEAD + 2] = 0;
            Bmemset(buf + PACKET_PROXY_HEAD + 3, 0, 4);
        }

        // Rewrite the player index to be the sender's connection number
        nnb_writer_t sender = NNB_WriterAt(buf, len, 1);
        NNB_Put8(&sender, *ind);

        if (playerIndex == 255)
        {
            // broadcast

            // Transmit to all the other players except ourselves and the sender
            for (i = connecthead; i >= 0; i = connectpoint2[i])
            {
                if (i == myconnectindex || i == *ind) continue;
#ifdef NET_DEBUG_MSGS
                buildprintf("netgetpacket(): distributing to %d\n", i);
#endif
                sendpacket(i, buf, len);
            }

            // Return the packet payload to the caller
            len -= PACKET_PROXY_HEAD;
            memmove(buf, buf + PACKET_PROXY_HEAD, len);
            return len;
        }
        else
        {
            // proxy send to a specific player

            i = playerIndex;

            // Transmit to the intended recipient
            if (i == myconnectindex)
            {
                len -= PACKET_PROXY_HEAD;
                memmove(buf, buf + PACKET_PROXY_HEAD, len);
                return len;
            }

#ifdef NET_DEBUG_MSGS
            buildprintf("netgetpacket(): forwarding to %d\n", i);
#endif
            sendpacket(i, buf, len);
            return 0;   // nothing for us to do
        }
    }
    else if (*ind == connecthead)
    {
        // I am a slave, and the proxy message came from the master
        *ind = playerIndex;
        len -= PACKET_PROXY_HEAD;
        memmove(buf, buf + PACKET_PROXY_HEAD, len);
        return len;
    }
    else
    {
        LOG_F(ERROR, "netgetpacket(): Got a proxy message from %d instead of %d", *ind, connecthead);
    }
    return 0;
}


// One tick's input as a change from the last: [flags 1], then what changed,
// in flag order: 1 vel (2 bytes), 2 svel (2), 4 q16angvel and q16ang (4 + 4),
// 8 q16aimvel and q16horiz (4 + 4), 16/32/64/128 a byte of bits (low first).
void EncodeBits(SW_PACKET *pak, SW_PACKET *old_pak, nnb_writer_t *w)
{
    uint8_t flags = 0;
    if (pak->vel != old_pak->vel)
        SET(flags, BIT(0));
    if (pak->svel != old_pak->svel)
        SET(flags, BIT(1));
    if ((pak->q16angvel != old_pak->q16angvel) || (pak->q16ang != old_pak->q16ang))
        SET(flags, BIT(2));
    if ((pak->q16aimvel != old_pak->q16aimvel) || (pak->q16horiz != old_pak->q16horiz))
        SET(flags, BIT(3));
    //won't work if > 4 bytes
    for (unsigned i = 0; i < sizeof(pak->bits); i++)
        if (TEST(pak->bits ^ old_pak->bits, 0xff<<(i<<3)))
            SET(flags, BIT(i+4));

    NNB_Put8(w, flags);
    if (TEST(flags, BIT(0)))
        NNB_Put16(w, (uint16_t)pak->vel);
    if (TEST(flags, BIT(1)))
        NNB_Put16(w, (uint16_t)pak->svel);
    if (TEST(flags, BIT(2)))
    {
        NNB_Put32(w, (uint32_t)pak->q16angvel);
        NNB_Put32(w, (uint32_t)pak->q16ang);
    }
    if (TEST(flags, BIT(3)))
    {
        NNB_Put32(w, (uint32_t)pak->q16aimvel);
        NNB_Put32(w, (uint32_t)pak->q16horiz);
    }
    for (unsigned i = 0; i < sizeof(pak->bits); i++)
        if (TEST(flags, BIT(i+4)))
            NNB_Put8(w, (uint32_t)pak->bits >> (i<<3));
}

void DecodeBits(SW_PACKET *pak, SW_PACKET *old_pak, nnb_reader_t *r)
{
    uint8_t const flags = NNB_Get8(r);

    *pak = *old_pak;

    if (TEST(flags, BIT(0)))
        pak->vel = (int16_t)NNB_Get16(r);
    if (TEST(flags, BIT(1)))
        pak->svel = (int16_t)NNB_Get16(r);
    if (TEST(flags, BIT(2)))
    {
        pak->q16angvel = (fix16_t)NNB_Get32(r);
        pak->q16ang = (fix16_t)NNB_Get32(r);
    }
    if (TEST(flags, BIT(3)))
    {
        pak->q16aimvel = (fix16_t)NNB_Get32(r);
        pak->q16horiz = (fix16_t)NNB_Get32(r);
    }
    //won't work if > 4 bytes
    for (unsigned i = 0; i < sizeof(pak->bits); i++)
    {
        if (TEST(flags, BIT(i+4)))
        {
            RESET(pak->bits, 0xff<<(i<<3));
            SET(pak->bits, ((int)NNB_Get8(r))<<(i<<3));
        }
    }
}

void
PauseGame(void)
{
    if (PauseKeySet)
        return;

    if (GamePaused)
        return;

    if (!CommEnabled && numplayers < 2)
        GamePaused = TRUE;
}

void
ResumeGame(void)
{
    if (PauseKeySet)
        return;

    if (!CommEnabled && numplayers < 2)
        GamePaused = FALSE;
}

void
PauseAction(void)
{
    if (CommEnabled)
        return;
    ready2send = 0;
    save_totalclock = (int32_t) totalclock;
}

void
ResumeAction(void)
{
    if (CommEnabled)
        return;
    ready2send = 1;
    totalclock = save_totalclock;
}

void
SW_SendMessage(short pnum, const char *text)
{
    if (!CommEnabled)
        return;
    // NNBuild: what a tick says to the others, it says once. The match run
    // ahead (glue/nnbahead.h) runs a tick again at every picture, and a tick
    // is run again after the host's state was taken: the killer told the
    // others of a kill from each (a chat full of the same kill, and kills
    // the match never had).
    if (SW_NetResyncRerun())
        return;

    nnb_writer_t w = NNB_Writer(tempbuf, sizeof(tempbuf));
    NNB_Put8(&w, PACKET_TYPE_MESSAGE);
    NNB_PutBytes(&w, text, (int)strlen(text));
    NNB_Put8(&w, 0);
    netsendpacket(pnum, tempbuf, w.len);
}


// Host and clients create the same profiles. In team games, the palette
// is also the team, so keep it stable across maps and joins.
static void SW_BotProfiles(uint32_t mask, int hostColor, bool teams, bool dedicated)
{
    for (int i = 1; i < numplayers && i < MAX_SW_PLAYERS_REG; ++i)
    {
        if (!(mask & (1u << i))) continue;
        auto &bot = Player[i];
        // The host runs this slot, so there is no version handshake from it.
        extern int GameVersion;
        bot.PlayerVersion = GameVersion;
        bot.IsAI = TRUE;
        Bstrncpyz(bot.PlayerName, nnbots::name(i), sizeof(bot.PlayerName));
        bot.TeamColor = teams ? nnbots::team(i, hostColor, dedicated) : (hostColor+i)&7;
        if (bot.SpriteP && User[bot.PlayerSprite])
            User[bot.PlayerSprite]->spal = bot.SpriteP->pal = PALETTE_PLAYER0 + bot.TeamColor;
    }
}

void
InitNetPlayerOptions(void)
{
    SW_ResetPlayerSkins();
    if (myconnectindex == connecthead && nnbots::count)
        SW_BotProfiles(nnbots::mask(), gs.NetColor, gs.NetTeamPlay, SW_ScoreHostHeadless());
    PLAYERp pp = Player + myconnectindex;

    // if you don't have a name :(
    if (!CommPlayerName[0])
        sprintf(CommPlayerName, "PLAYER %d", myconnectindex + 1);

    Bstrupr(CommPlayerName);
    strcpy(pp->PlayerName, CommPlayerName);

    // myconnectindex palette
    pp->TeamColor = gs.NetColor;
    if (pp->SpriteP)
    {
        pp->SpriteP->pal = PALETTE_PLAYER0 + pp->TeamColor;
        User[pp->PlayerSprite]->spal = pp->SpriteP->pal;
    }

    SW_SendPlayerOptions();
}

void SW_SendPlayerOptions(void)
{
    if (CommEnabled)
    {
        uint8_t p[6 + PACKET_NAME_LEN];
        nnb_writer_t w = NNB_Writer(p, sizeof(p));
        NNB_Put8(&w, PACKET_TYPE_PLAYER_OPTIONS);
        NNB_Put8(&w, gs.AutoRun);
        NNB_Put8(&w, gs.NetColor);
        NNB_PutText(&w, CommPlayerName, PACKET_NAME_LEN);
        if (myconnectindex == connecthead && nnbots::count)
        {
            NNB_Put16(&w, nnbots::mask());
            // The host can group 1, 2, 4 or 8 simulation ticks per input.
            NNB_Put8(&w, (gs.NetTeamPlay ? 1 : 0) | (SW_ScoreHostHeadless() ? 2 : 0) |
                         ((MovesPerPacket - 1) << 2));
        }
        netbroadcastpacket(p, w.len);
    }
}

// NNBuild: a colour picked in the menu during a match is this player's at
// once, on its body and on every computer (it was used only from the next
// match on). Once a picture (drawscreen).
void SW_PlayerColorFrame(void)
{
    static int s_sent = -1;
    PLAYERp const pp = Player + myconnectindex;
    if (!CommEnabled || numplayers < 2 || !pp->SpriteP || NNB_DemoWatched())
    {
        s_sent = -1;
        return;
    }
    if (s_sent < 0)
        s_sent = pp->TeamColor;     // what the match started with
    if (gs.NetColor == s_sent || gs.NetColor >= 8)
        return;
    s_sent = gs.NetColor;
    pp->TeamColor = gs.NetColor;
    pp->SpriteP->pal = PALETTE_PLAYER0 + pp->TeamColor;
    if (User[pp->PlayerSprite])
        User[pp->PlayerSprite]->spal = pp->SpriteP->pal;
    SW_SendPlayerOptions();
}

bool SW_SetPlayerName(const char *name)
{
    char value[MAXPLAYERNAMELENGTH];
    while (*name == ' ')
        ++name;
    Bstrncpyz(value, name, sizeof(value));
    size_t length = Bstrlen(value);
    while (length && value[length - 1] == ' ')
        value[--length] = 0;
    if (!length)
        return false;

    Bstrupr(value);
    auto *player = &Player[myconnectindex];
    Bstrncpyz(CommPlayerName, value, sizeof(CommPlayerName));
    Bstrncpyz(player->PlayerName, value, sizeof(player->PlayerName));
    SetRedrawScreen(player);
    if (CommEnabled)
    {
        uint8_t packet[1 + PACKET_NAME_LEN];
        nnb_writer_t writer = NNB_Writer(packet, sizeof(packet));
        NNB_Put8(&writer, PACKET_TYPE_NAME_CHANGE);
        NNB_PutText(&writer, value, PACKET_NAME_LEN);
        netbroadcastpacket(packet, writer.len);
    }
    CONFIG_WriteSetup();
    return true;
}

void
SendVersion(int version)
{
//    short pnum;
    PLAYERp pp = Player + myconnectindex;

    if (!CommEnabled)
        return;

    pp->PlayerVersion = version;

    uint8_t p[5];
    nnb_writer_t w = NNB_Writer(p, sizeof(p));
    NNB_Put8(&w, PACKET_TYPE_VERSION);
    NNB_Put32(&w, (uint32_t)version);
    netbroadcastpacket(p, w.len);
}

void
CheckVersion(int GameVersion)
{
    short pnum;
#define VERSION_MSG "You cannot play with different versions!"

    if (!CommEnabled)
        return;

    TRAVERSE_CONNECT(pnum)
    {
        if (pnum != myconnectindex)
        {
            if (GameVersion != Player[pnum].PlayerVersion)
            {
                LOG_F(ERROR, "CheckVersion(): player %d has version %d, expecting %d",
                             pnum, Player[pnum].PlayerVersion, GameVersion);

                adduserquote(VERSION_MSG);
                adduserquote(VERSION_MSG);
                adduserquote(VERSION_MSG);
                adduserquote(VERSION_MSG);
                adduserquote(VERSION_MSG);
                adduserquote(VERSION_MSG);

                if (!Player[pnum].PlayerVersion)
                {
                    SW_SendMessage(pnum, VERSION_MSG);
                    SW_SendMessage(pnum, VERSION_MSG);
                    SW_SendMessage(pnum, VERSION_MSG);
                    SW_SendMessage(pnum, VERSION_MSG);
                    SW_SendMessage(pnum, VERSION_MSG);
                    SW_SendMessage(pnum, VERSION_MSG);
                }
            }
        }
    }
}

void
Connect(void)
{
    if (CommEnabled)
    {
#if 0
        int x1, x2, y1, y2;
        int screensize = xdim;
        extern short BorderTest[];

        // put up a tile
        x1 = (xdim >> 1) - (screensize >> 1);
        x2 = x1 + screensize - 1;
        y1 = ((ydim) >> 1) - (((screensize * (ydim)) / xdim) >> 1);
        y2 = y1 + ((screensize * (ydim)) / xdim) - 1;
        rotatespritetile(BorderTest[gs.BorderTile], 0, x1, y1, x2, y2, 0);
        nextpage();
#endif

        screenpeek = myconnectindex;
    }

    //InitTimingVars();                   // resettiming();
}

SWBOOL (*wfe_ExitCallback)(void);

// The wait every game shares (glue/nnblatejoin.h), on Shadow Warrior's players.
struct SwBarrier
{
    bool endOfRound;
    int32_t &ready(int p) { return Player[p].playerreadyflag; }

    uint32_t players()
    {
        uint32_t mask = 0;
        for (int i = connecthead; i >= 0; i = connectpoint2[i])
            mask |= 1u << i;
        return mask & ~nnbots::mask();
    }

    void send(int p, int32_t)
    {
        uint8_t pkt[1];
        nnb_writer_t w = NNB_Writer(pkt, sizeof(pkt));
        NNB_Put8(&w, PACKET_TYPE_PLAYER_READY);
        if (p >= 0)
            netsendpacket(p, pkt, w.len);
        else
            netbroadcastpacket(pkt, w.len);
    }

    // A match that takes players as it runs must not stand still for one who
    // has gone: the host stops waiting for it here and takes it out of the
    // match at the next game tick (latejoin.cpp, which also notices a host
    // that has gone).
    bool giveUp(int p, uint32_t ms) { return SW_NetBarrierGiveUp(p, ms, endOfRound) != 0; }
};

void
waitforeverybody(bool endOfRound)
{
    if (!CommEnabled)
        return;

    // A player entering a match that is already running takes no part in the
    // others' barriers until the host has put it into the match.
    if (SW_NetIsLateJoiner())
        return;

    LOG_F(INFO, "waitforeverybody() #%d", Player[myconnectindex].playerreadyflag + 1);

    SwBarrier game{endOfRound};
    nnb_barrier_t barrier;
    NNB_BarrierEnter(&barrier, game, myconnectindex, connecthead, NetBroadcastMode != 0, timerGetTicks());

    while (TRUE)
    {
        if (PlayerQuitMenuLevel >= 0)
        {
            MenuCommPlayerQuit(PlayerQuitMenuLevel);
            PlayerQuitMenuLevel = -1;
        }

        handleevents();
        getpackets();

        // The host said, while this player stood here, that its match is
        // already running (see latejoin.cpp).
        if (SW_NetIsLateJoiner())
        {
            Player[myconnectindex].playerreadyflag--;
            return;
        }

        if (quitevent || (wfe_ExitCallback && wfe_ExitCallback()))
        {
            uint8_t pkt[1];
            nnb_writer_t w = NNB_Writer(pkt, sizeof(pkt));
            NNB_Put8(&w, PACKET_TYPE_MENU_LEVEL_QUIT);
            netbroadcastpacket(pkt, w.len);
            TerminateGame();
            exit(0);
        }

        if (NNB_BarrierPoll(&barrier, game, timerGetTicks()) == NNB_BARRIER_DONE)
            return;

        // A wait that goes on for 5 seconds says whom it waits for, once.
        static uint32_t loggedFor;
        if (timerGetTicks() - barrier.start > 5000 && loggedFor != barrier.start)
        {
            loggedFor = barrier.start;
            char what[160];
            size_t len = 0;
            what[0] = 0;
            for (int p = connecthead; p >= 0 && len < sizeof(what); p = connectpoint2[p])
                len += snprintf(what + len, sizeof(what) - len, " %d:%d", p, Player[p].playerreadyflag);
            LOG_F(WARNING, "waitforeverybody() #%d has waited 5 s; ready counts:%s", barrier.target, what);
        }

        // (A player whose host has gone: see SW_NetBarrierGiveUp.)
        if (QuitFlag && SW_NetLateJoinEnabled() && myconnectindex != connecthead)
            return;
    }
}


SWBOOL MyCommPlayerQuit(void)
{
    PLAYERp pp;
    short i;
    short prev_player = 0;
    bool anyQuit = false;

    TRAVERSE_CONNECT(i)
    {
        if (TEST_SYNC_KEY(Player + i, SK_QUIT_GAME))
        {
            if (!NetBroadcastMode && i == connecthead)
            {
                // If it's the master, it should first send quit message to the slaves.
                // Each slave should automatically quit after receiving the message.
                // (In a demo the host is whoever it was: the match ended with
                // this tick for the others, and went on for the host.)
                if (i == myconnectindex || SW_DemoWatching())
                    continue;
                QuitFlag = TRUE;
                ready2send = 0;
                return TRUE;
            }

            anyQuit = true;

            if (i != myconnectindex)
            {
                sprintf(ds,"%s has quit the game.",Player[i].PlayerName);
                adduserquote(ds);
            }
        }
    }

    if (!anyQuit)
        return FALSE;

    TRAVERSE_CONNECT(i)
    {
        pp = Player + i;
        if (!TEST_SYNC_KEY(pp, SK_QUIT_GAME) || (!NetBroadcastMode && i == connecthead))
        {
            prev_player = i;
            continue;
        }

        // Two connections may have expired together while the map was
        // loading. Retire every departing actor, including its vehicle.
        if (SW_NetLateJoinEnabled() && pp->sop_control && pp->sop)
        {
            void DoPlayerStopOperate(PLAYERp pp);
            DoPlayerStopOperate(pp);
        }
        // RespawnSprite reuses the body on rejoin. Retire both views
        // without spawning blood, changing the angle or consuming RNG.
        for (auto *body : { pp->SpriteP, pp->UnderSpriteP })
        {
            if (!body)
                continue;
            SET(body->cstat, CSTAT_SPRITE_INVISIBLE);
            RESET(body->cstat, CSTAT_SPRITE_BLOCK|CSTAT_SPRITE_BLOCK_HITSCAN|CSTAT_SPRITE_BLOCK_MISSILE);
        }

        // if I get my own messages get out to DOS QUICKLY!!!
        if (i == myconnectindex && !SW_DemoWatching())
        {
            QuitFlag = TRUE;
            ready2send = 0;
            return TRUE;
        }

        // for COOP mode
        if (screenpeek == i)
        {
            screenpeek = connectpoint2[i];
            if (screenpeek < 0)
                screenpeek = connecthead;
        }

        DSPRINTF(ds,"MyCommPlayerQuit %d", i);
        DebugWriteString(ds);

        if (i == connecthead)
            connecthead = connectpoint2[connecthead];
        else
            connectpoint2[prev_player] = connectpoint2[i];

        // In a match that takes players as it runs, numplayers is the
        // number of places, taken or free: the place stays, for this
        // player to come back to or for another.
        if (!SW_NetLateJoinEnabled())
            numplayers--;
        CommPlayers--;
        SW_NetPlayerLeft(i);
    }

    return FALSE;
}

SWBOOL MenuCommPlayerQuit(short quit_player)
{
    short i;
    short prev_player = 0;
    short pnum;

    // tell everyone else you left the game
    TRAVERSE_CONNECT(pnum)
    {
        if (pnum != quit_player)
        {
            sprintf(ds,"%s has quit the game.",Player[myconnectindex].PlayerName);
            SW_SendMessage(pnum, ds);
        }
    }

    TRAVERSE_CONNECT(i)
    {
        // have to reorder the connect list
        if (i != quit_player)
        {
            prev_player = i;
            continue;
        }

        // for COOP mode
        if (screenpeek == i)
        {
            screenpeek = connectpoint2[i];
            if (screenpeek < 0)
                screenpeek = connecthead;
        }

        DSPRINTF(ds,"MenuPlayerQuit %d", quit_player);
        DebugWriteString(ds);

        if (i == connecthead)
            connecthead = connectpoint2[connecthead];
        else
            connectpoint2[prev_player] = connectpoint2[i];

        if (!SW_NetLateJoinEnabled())
            numplayers--;
        CommPlayers--;
        SW_NetPlayerLeft(i);
    }

    return FALSE;
}

void ErrorCorrectionQuit(void)
{
    int oldtotalclock;
    short j;

    if (CommPlayers > 1)
    {
        for (j = 0; j < MAX_SW_PLAYERS; j++)
        {
            oldtotalclock = (int32_t) totalclock;
            while (totalclock < oldtotalclock + synctics)
            {
                handleevents();
                getpackets();
            }

            nnb_writer_t w = NNB_Writer(tempbuf, sizeof(tempbuf));
            NNB_Put8(&w, PACKET_TYPE_NULL_PACKET);
            netbroadcastpacket(tempbuf, w.len);
        }
    }
}

static nnb_ping_t s_swPing;

void
InitNetVars(void)
{
    s_swPing = {};
    short pnum;
    PLAYERp pp;

    memset(&loc, 0, sizeof(loc));

    TRAVERSE_CONNECT(pnum)
    {
        pp = Player + pnum;
        pp->movefifoend = 0;
        memset(pp->inputfifo,0,sizeof(pp->inputfifo));
    }
    movefifoplc = 0;
    movefifosendplc = 0;
    PredictReset();

    syncstate = 0;
    SyncReset();

    NNB_LagReset(&g_lag);
    // Async: inputs are numbered from 0 again, each player's first one
    // encoded and decoded against the same zeroed base.
    Net_AsyncReset();

    memset(&AveragePacket, 0, sizeof(AveragePacket));
    Net_StreamReset();
    SW_NetInputEpochStarted();
    SW_NetResyncNewCount();     // a state on its way to a player is of the old count (state sync)
    Net_RewindReset();          // and where everybody was (lag compensation)
    SW_DemoNewCount();
}

// ---------------------------------------------------------------------------
// Whose input a host's packet holds (master/slave mode).
//
// A host's packet for a tick holds the input of every player, one after the
// other, with nothing to say whose is whose: both ends have to know the list.
// That list was the list of players in the game, which changes when a tick
// with a "quit" in it is run -- at a different moment on every computer.  A
// player who got the packet for the tick after a quit before running the quit
// tick itself read it with the old list, one input too many, and the rest of
// the packet as nonsense.  It took three players and two packets arriving
// together, so it was rare.
//
// The list is now kept apart from the game's: s_stream holds the players
// whose input is in the next packet.  A player leaves it when the packet with
// its "quit" is written (host) or read (the others), which is the same point
// in the stream of packets for everybody, whatever tick each one is running.
// ---------------------------------------------------------------------------
static uint32_t s_stream;
static std::deque<std::vector<uint8_t>> s_heldTicks;   // a newcomer's, until it is in (SW_NetReadHeldTicks)

void Net_StreamReset(void)
{
    short pnum;
    s_stream = 0;
    TRAVERSE_CONNECT(pnum)
        s_stream |= 1u << pnum;
}

int Net_InStream(int pnum)
{
    return (s_stream >> pnum) & 1;
}

#define TRAVERSE_STREAM(i) for (i = 0; i < MAX_SW_PLAYERS_REG; i++) if (Net_InStream(i))

// Host: write and send the packet of every tick for which all the input is
// here.  The first part of this was the end of UpdateInputs().
void Net_MasterSendInputs(void)
{
    int i, j;
    PLAYERp pp;

    if (!CommEnabled || NetBroadcastMode || myconnectindex != connecthead)
        return;

    while (1)
    {
        TRAVERSE_STREAM(i)
        {
            // A player the host has given up on (latejoin.cpp) gets a "quit"
            // written for it, in place of the input that does not come.
            // (Never for a tick this computer has run already: it ran it
            // with the input that was there.)
            if (i != myconnectindex && SW_NetSlotDead(i) && movefifosendplc >= movefifoplc)
            {
                for (j = 0; j < MovesPerPacket; j++)
                {
                    SW_PACKET *const in = &Player[i].inputfifo[(movefifosendplc + j) & (MOVEFIFOSIZ - 1)];
                    if (Player[i].movefifoend <= movefifosendplc + j)
                        memset(in, 0, sizeof(*in));
                    SET(in->bits, BIT(SK_QUIT_GAME));
                }
                if (Player[i].movefifoend < movefifosendplc + MovesPerPacket)
                    Player[i].movefifoend = movefifosendplc + MovesPerPacket;
            }

            // Async: the host never waits for a player (its own input sets
            // the pace); a player whose input is not here gets a stand-in.
            if (Net_Async() && i != myconnectindex)
            {
                while (Player[i].movefifoend <= movefifosendplc)
                {
                    Net_AsyncStandIn(i, Player[i].inputfifo[Player[i].movefifoend & (MOVEFIFOSIZ - 1)], (int32_t)Player[i].movefifoend);
                    Player[i].movefifoend++;
                }
                continue;
            }

            if (/* (!playerquitflag[i]) && */ (Player[i].movefifoend <= movefifosendplc))
                return;
        }

        // [type], every TIMERUPDATESIZ ticks (in async also at tick 8:
        // NNB_AsyncReportDue) [lag 1] of each player but the host, then the
        // input of each player in the stream, then the check values.
        nnb_writer_t w = NNB_Writer(packbuf, sizeof(packbuf));
        NNB_Put8(&w, PACKET_TYPE_MASTER_TO_SLAVE);

        // Fix timers and buffer/jitter value
        // Async: how early each player's inputs arrive (its lead), for its clock.
        if (NNB_AsyncReportDue(movefifosendplc, TIMERUPDATESIZ, Net_Async()))
        {
            static int const asyncLog = getenv("NNB_ASYNCLOG") ? 1 : 0;   // testing aid
            TRAVERSE_STREAM(i)
            {
                if (i == connecthead) continue;
                if (asyncLog && Net_Async())
                    LOG_F(INFO, "async: tick %u player %d lead %d late %d stand-ins %d", movefifosendplc, i,
                          (int)NNB_AsyncLeadByte(&s_asyncIn[i]), (int)s_asyncIn[i].late, (int)s_asyncIn[i].standins);
                NNB_Put8(&w, (uint8_t)(Net_Async() ? NNB_AsyncLeadByte(&s_asyncIn[i]) : NNB_LagReport(&g_lag, i)));
                NNB_AsyncNewReport(&s_asyncIn[i]);
            }

            NNB_LagClearMins(&g_lag);
        }

        TRAVERSE_STREAM(i)
        {
            /* if (playerquitflag[i]) continue; */
            pp = Player + i;

#if !BIT_CODEC
            NNB_PutBytes(&w, &pp->inputfifo[movefifosendplc & (MOVEFIFOSIZ - 1)], sizeof(SW_PACKET));
#else
            EncodeBits(&pp->inputfifo[(movefifosendplc) & (MOVEFIFOSIZ - 1)],
                       &pp->inputfifo[(movefifosendplc - 1) & (MOVEFIFOSIZ - 1)],
                       &w);
#endif
            //pp->movefifoend++;
        }

#if SYNC_TEST
        AddSyncInfoToPacket(&w);
#endif

        TRAVERSE_STREAM(i)
        /* if (!playerquitflag[i])*/
        {
            if (i == connecthead) continue;
            netsendpacket(i, packbuf, w.len);
            /*
            pp = Player + i;
            if (TEST(pp->inputfifo[movefifosendplc & (MOVEFIFOSIZ - 1)].bits,QUITBIT)
               playerquitflag[i] = 1;
            */
        }
        // Master player should quit only after notifying all peers
        if (TEST(Player[myconnectindex].inputfifo[movefifosendplc & (MOVEFIFOSIZ - 1)].bits, BIT(SK_QUIT_GAME)))
            QuitFlag = TRUE;

        // Whoever quits in this tick is not in the packets after it.
        TRAVERSE_STREAM(i)
        {
            if (i != connecthead && TEST(Player[i].inputfifo[movefifosendplc & (MOVEFIFOSIZ - 1)].bits, BIT(SK_QUIT_GAME)))
                s_stream &= ~(1u << i);
        }

        movefifosendplc += MovesPerPacket;
    }
}

void
InitTimingVars(void)
{
    PlayClock = 0;

    // resettiming();
    totalsynctics = 0;
    totalclock = 0;
    ototalclock = 0;
    randomseed = 17L;

    MoveSkip8 = 2;
    MoveSkip2 = 0;
    MoveSkip4 = 1;                      // start slightly offset so these
    // don't move the same
    // as the Skip2's
    MoveThingsCount = 0;

    // CTW REMOVED
    //if (gTenActivated)
    //	tenResetClock();
    // CTW REMOVED END

}



void
AddSyncInfoToPacket(nnb_writer_t *w)
{
    // glue/nnbsynccheck.h lays its bytes down itself; then they go in.
    uint8_t room[1024];
    if (SyncPackMax() > (int)sizeof(room))
    {
        w->ok = false;
        return;
    }
    NNB_PutBytes(w, room, SyncPack(room));
}

// Renamed: the canonical faketimerhandler is a dispatcher in gameselect.cpp.
void SW_faketimerhandler(void) { ; }

static void Net_SendClientInput(SW_PACKET const *made)
{
    nnb_writer_t w = NNB_Writer(packbuf, sizeof(packbuf));
    NNB_Put8(&w, PACKET_TYPE_SLAVE_TO_MASTER);

    auto *pp = Player + myconnectindex;
    if (made)
    {
        // As the change from the input we sent before (the host keeps it).
        s_asyncOutPrev = s_asyncOutCur;
        s_asyncOutCur = *made;
        if (MovesPerPacket == 1)
            Net_QueueInventory(myconnectindex, pp->movefifoend, made->bits & ~s_asyncOutPrev.bits & kScrollKeys);
        EncodeBits(&s_asyncOutCur, &s_asyncOutPrev, &w);
    }
    else
    {
#if !BIT_CODEC
    NNB_PutBytes(&w, &pp->inputfifo[(pp->movefifoend - 1) & (MOVEFIFOSIZ - 1)], sizeof(SW_PACKET));
#else
    EncodeBits(&pp->inputfifo[(pp->movefifoend - 1) & (MOVEFIFOSIZ - 1)],
               &pp->inputfifo[(pp->movefifoend - 2) & (MOVEFIFOSIZ - 1)],
               &w);
#endif
    }

#if SYNC_TEST
    AddSyncInfoToPacket(&w);
#endif

    netsendpacket(connecthead, packbuf, w.len);
}

void
UpdateInputs(int rows)
{
    int i;
    PLAYERp pp;

    ototalclock += synctics;

    getpackets();

    // The host has stopped the match to take a player in (latejoin.cpp): the
    // input already sent is the last of this stretch.  This has to be asked
    // here, after getpackets(), which is where the host's word arrives.
    if (SW_NetFrozen())
        return;

// TENSW: this way we are guaranteed that the most advanced player is no more
// than 200 frames ahead of the most laggy. We're more healthy if the queue
// doesn't overflow, that's for sure.
// (Counted with a sign: after a state taken in place that is ahead of this
// player's own input (state sync), the game is ahead of the input for a
// moment, and the unsigned difference then stopped all input for good.)
    if ((int)(Player[myconnectindex].movefifoend - movefifoplc) >= 100)
        return;

    if (Net_Async() && myconnectindex != connecthead && MovesPerPacket == 1)
        NNB_AsyncPlayerCatchUp(&s_asyncOwed, NNB_ASYNC_OWED_N, Player[myconnectindex].movefifoend, (int32_t)movefifoplc,
                               (int32_t)Player[connecthead].movefifoend, MOVEFIFOSIZ,
                               [](int32_t t) -> SW_PACKET & { return Player[myconnectindex].inputfifo[t & (MOVEFIFOSIZ - 1)]; },
                               [](int32_t, SW_PACKET &in) {
                                   in.q16ang = Player[myconnectindex].camq16ang;
                                   in.q16horiz = Player[myconnectindex].camq16horiz;
                                   Net_SendClientInput(&in);
                               }, Net_Owed{}, NNB_AsyncInitialLead(mmulti_slotjoinrtt(connecthead), 120 / synctics),
                               s_asyncClock, { SW_StreamResumeEpoch(), PACKET_TYPE_RESUME,
                                               [](uint8_t *msg, int len) { netsendpacket(connecthead, msg, len); } });

    bool const packetHeading = getinput(&loc, FALSE, rows);

    if (Net_Async() && myconnectindex != connecthead && MovesPerPacket == 1)
    {
        unsigned const mask = 1u << SK_SHOOT;
        loc.bits = (loc.bits & ~mask) | NNB_AsyncTriggers(s_asyncOwed, rows, loc.bits & mask);
        // Catch-up sends neutral packets without sampling controls. They
        // must not turn a held button into a second physical press.
        unsigned const held = loc.bits & kInventoryKeys;
        loc.bits &= ~s_inventoryHeld;
        s_inventoryHeld = held;
    }
    if (nnbround::intermission())
    {
        loc.bits &= BIT(SK_QUIT_GAME);
        loc.vel = loc.svel = 0;
        loc.q16angvel = loc.q16aimvel = 0;
    }
    AveragePacket.vel += loc.vel;
    AveragePacket.svel += loc.svel;
    AveragePacket.q16angvel += loc.q16angvel;
    AveragePacket.q16aimvel += loc.q16aimvel;
    AveragePacket.q16ang = packetHeading ? loc.q16ang : Player[myconnectindex].camq16ang;
    AveragePacket.q16horiz = Player[myconnectindex].camq16horiz;
    if (rows > 1 && MovesPerPacket == 1 && PredictionOn && !PedanticMode && !ppp->sop_control &&
        !TEST(ppp->Flags, PF_DEAD) && TEST(ppp->Flags2, PF2_INPUT_CAN_AIM))
        AveragePacket.q16horiz = ppp->q16horiz + (AveragePacket.q16horiz - ppp->q16horiz) / rows;
    SET(AveragePacket.bits, loc.bits);

    Bmemset(&loc, 0, sizeof(loc));

    pp = Player + myconnectindex;

    if (pp->movefifoend & (MovesPerPacket-1))
    {
        memcpy(&pp->inputfifo[pp->movefifoend & (MOVEFIFOSIZ - 1)],
               &pp->inputfifo[(pp->movefifoend-1) & (MOVEFIFOSIZ - 1)],
               sizeof(SW_PACKET));

        pp->movefifoend++;
        return;
    }

    loc.vel = AveragePacket.vel / MovesPerPacket;
    loc.svel = AveragePacket.svel / MovesPerPacket;
    loc.q16angvel = fix16_div(AveragePacket.q16angvel, fix16_from_int(MovesPerPacket));
    loc.q16aimvel = fix16_div(AveragePacket.q16aimvel, fix16_from_int(MovesPerPacket));
    loc.q16ang = AveragePacket.q16ang;
    loc.q16horiz = AveragePacket.q16horiz;
    loc.bits = AveragePacket.bits;

    // Lag compensation (glue/nnbrewind.h): how many ticks old the view is that
    // this input is made in: its number less the ticks this machine has run.
    // (Not in lockstep, whose inputs are not the host's to bound.)
    SW_InputSetRewind(&loc, 0);
    if (Net_Async() && numplayers >= 2 && !g_nnbNoLagComp)
        SW_InputSetRewind(&loc, NNB_RewindOwn((int32_t)pp->movefifoend, (int32_t)movefifoplc));
    // The match's --zeroping fields (glue/nnbzpfields.h): the host stamps its
    // own input, and every other one it plays (Net_RewindBound).
    SW_InputSetZp(&loc, Net_Async() && numplayers >= 2 && myconnectindex == connecthead ? NNB_ZpMatchStamp() : 0);

    memset(&AveragePacket, 0, sizeof(AveragePacket));

    // Async player (glue/nnbasync.h): our input goes into our game at once,
    // where the prediction plays it, and to the host; the host's tick inputs
    // replace it with what the match used. When those are here already for
    // this tick (our clock fell behind the host's), they stay.
    bool const asyncPlayer = Net_Async() && myconnectindex != connecthead;
    SW_PACKET const made = loc;
    if (!asyncPlayer || pp->movefifoend >= Player[connecthead].movefifoend)
        pp->inputfifo[Player[myconnectindex].movefifoend & (MOVEFIFOSIZ - 1)] = loc;
    if (asyncPlayer)
    {
        viewtrace_move(pp->movefifoend, made.vel, made.svel);
        NNB_AsyncOwedMade(&s_asyncOwed, NNB_ASYNC_OWED_N, &pp->inputfifo[pp->movefifoend & (MOVEFIFOSIZ - 1)], pp->movefifoend < Player[connecthead].movefifoend, made, Net_Owed{});
    }
    pp->movefifoend++;
    Bmemset(&loc, 0, sizeof(loc));

    if (CommEnabled && myconnectindex == connecthead && !NNB_DemoWatched())
        for (i = 1; i <= nnbots::count; ++i)
        {
            if (!Net_InStream(i)) continue;
            auto &bot = Player[i];
            unsigned const tick = pp->movefifoend - 1;
            auto &input = bot.inputfifo[tick & (MOVEFIFOSIZ-1)];
            if (nnbround::intermission())
            {
                input = {};
                input.q16ang = bot.camq16ang;
                input.q16horiz = bot.camq16horiz;
            }
            else computergetinput(i, &input);
            // The receivers repeat this packet over all of its ticks.
            // Fill the same rows here, including the ones UpdateInputs
            // skips under -f2, -f4 or -f8.
            for (int j = 1; j < MovesPerPacket; ++j)
                bot.inputfifo[(tick+j) & (MOVEFIFOSIZ-1)] = input;
            bot.movefifoend = tick + MovesPerPacket;
        }

    if (!CommEnabled)
    {
        TRAVERSE_CONNECT(i)
        {
            if (i != myconnectindex)
            {
                memset(&Player[i].inputfifo[Player[i].movefifoend & (MOVEFIFOSIZ - 1)], 0, sizeof(Player[i].inputfifo[0]));
                Player[i].movefifoend++;
            }
        }
        return;
    }

    TRAVERSE_CONNECT(i)
    {
        if (i != myconnectindex)
            NNB_LagNote(&g_lag, i, (int)(Player[myconnectindex].movefifoend - 1) - (int)Player[i].movefifoend);
    }

    if (NNB_LagUpdateDue(Player[myconnectindex].movefifoend - 1, TIMERUPDATESIZ))
        NNB_LagUpdate(&g_lag);

    // If this isn't the master, and the player decided to quit, leave
    // the game after sending the message. Otherwise, before processing
    // local message with SK_QUIT bit, we may wait in MoveLoop for another
    // message with input from one of the peers, only to never get any,
    // as the peer in question already removed this player from its list.
    if ((NetBroadcastMode || (myconnectindex != connecthead)) &&
        TEST(pp->inputfifo[(pp->movefifoend - 1) & (MOVEFIFOSIZ - 1)].bits, BIT(SK_QUIT_GAME)))
        QuitFlag = TRUE;

    if (NetBroadcastMode)
    {
        nnb_writer_t w = NNB_Writer(packbuf, sizeof(packbuf));
        NNB_Put8(&w, PACKET_TYPE_BROADCAST);

        if (((Player[myconnectindex].movefifoend - 1) & (TIMERUPDATESIZ - 1)) == 0 /* CTW REMOVED && !gTenActivated */)
        {
            if (myconnectindex == connecthead)
            {
                for (i = connectpoint2[connecthead]; i >= 0; i = connectpoint2[i])
                    NNB_Put8(&w, (uint8_t)NNB_LagReport(&g_lag, i));
            }
            else
            {
                totalclock -= synctics * NNB_LagClockShift(&g_lag, connecthead);
            }

            NNB_LagClearMins(&g_lag);
        }

        pp = Player + myconnectindex;

#if !BIT_CODEC
        NNB_PutBytes(&w, &pp->inputfifo[(Player[myconnectindex].movefifoend - 1) & (MOVEFIFOSIZ - 1)], sizeof(SW_PACKET));
#else
        EncodeBits(&pp->inputfifo[(Player[myconnectindex].movefifoend - 1) & (MOVEFIFOSIZ - 1)],
                   &pp->inputfifo[(Player[myconnectindex].movefifoend - 2) & (MOVEFIFOSIZ - 1)],
                   &w);
#endif

#if SYNC_TEST
        AddSyncInfoToPacket(&w);
#endif

        netbroadcastpacket(packbuf, w.len);

        return;
    } // NetBroadcastMode

    // SLAVE CODE
    if (myconnectindex != connecthead)  // I am the Slave
    {
        if (((Player[myconnectindex].movefifoend - 1) & (TIMERUPDATESIZ - 1)) == 0)
        {
            if (!asyncPlayer)
                totalclock -= synctics * NNB_LagClockShift(&g_lag, connecthead);
            NNB_LagClearMins(&g_lag);
        }
        // Async: keep our inputs arriving a little before the host sends
        // their ticks; from when the host's report comes, over a few ticks
        // (timerSlewClock: moved at once, the predicted view jumped).
        if (asyncPlayer)
            timerSlewClock(synctics * NNB_AsyncClockUpdate(&s_asyncClock, timerClockSlewing()));
        Net_SendClientInput(asyncPlayer ? &made : nullptr);
        return;
    }

    // I am MASTER...
    Net_MasterSendInputs();
}

void
checkmasterslaveswitch(void)
{
}

// --- NNBuild masterserver/lobby, ported onto SW's net path ----------------
// The masterserver module (source/nnbuild/src/masterserver.cpp) is only
// linked in the combined `nnbuild` binary, not in the standalone `sw`/voidsw
// build. Declaring its API weak lets this same object file link both ways: in
// the combined binary the symbols bind to Duke's game-agnostic implementation;
// in the standalone SW build they stay null and every call is guarded away.
// The weak Masterserver_* client API is shared in netshared.h.

// Client-side NAT-punch: a joining client asks the masterserver to open a hole
// toward the server it is trying to reach. -punchto sets the server address,
// -masteraddr sets the masterserver. Fired (throttled) from SW's connect cycle.
static char s_swPunchTarget[128] = "";
static char s_swMasterAddr[128]  = "";
void Net_SetPunchTarget(const char *addr) { Bstrncpyz(s_swPunchTarget, addr, sizeof(s_swPunchTarget)); }
void Net_SetMasterAddr(const char *addr)  { Bstrncpyz(s_swMasterAddr,  addr, sizeof(s_swMasterAddr)); }

// Client lobby query: ask a masterserver for its list of advertised servers.
// This is the backend a future in-menu server browser calls; -lobbylist <addr>
// exercises it from the console. nnb_msserver_t + the weak Masterserver_QueryList
// come from netshared.h.

// The lobby keeps the matches of every game. Tell it which one this is, so that
// lists hold Shadow Warrior matches only. The shareware episode cannot play with
// the full game, so it goes by its own name.
static void Net_LobbyIdentify(void)
{
    NNB_SetLobbyGame(SW_SHAREWARE ? "sw-shareware" : "sw");
}

int Net_QueryLobby(const char *masterAddr) { Net_LobbyIdentify(); return NNB_QueryLobby(masterAddr, "SW"); }  // -lobbylist (shared)

// --- in-menu server browser backend -----------------------------------------
int Net_QueryLobbyList(const char *masterAddr, sw_lobby_server *out, int maxout)
{
    if (!Masterserver_QueryList) return -1;
    Net_LobbyIdentify();
    nnb_msserver_t list[16];
    int const cap = maxout < 16 ? maxout : 16;
    int32_t const n = Masterserver_QueryList(masterAddr, list, cap, 1200);
    for (int i = 0; i < n && i < maxout; i++)
    {
        Bstrncpyz(out[i].addr,  list[i].addr,  sizeof(out[i].addr));
        Bstrncpyz(out[i].addr6, list[i].addr6, sizeof(out[i].addr6));
        Bstrncpyz(out[i].name, list[i].name, sizeof(out[i].name));
        Bstrncpyz(out[i].map,  list[i].map,  sizeof(out[i].map));
        out[i].players = list[i].players;
        out[i].maxplayers = list[i].maxplayers;
        Bstrncpyz(out[i].info, list[i].info, sizeof(out[i].info));
    }
    return n;
}

int Net_QueryLobbyListBegin(const char *masterAddr)
{
    if (!Masterserver_QueryListBegin || !Masterserver_QueryListPoll) return 0;
    Net_LobbyIdentify();
    Masterserver_QueryListBegin(masterAddr);
    return 1;
}

int Net_QueryLobbyListPoll(sw_lobby_server *out, int maxout, int *count)
{
    nnb_msserver_t list[16];
    int32_t n = 0;
    if (!Masterserver_QueryListPoll(list, maxout < 16 ? maxout : 16, &n))
        return 0;
    for (int i = 0; i < n && i < maxout; i++)
    {
        Bstrncpyz(out[i].addr,  list[i].addr,  sizeof(out[i].addr));
        Bstrncpyz(out[i].addr6, list[i].addr6, sizeof(out[i].addr6));
        Bstrncpyz(out[i].name, list[i].name, sizeof(out[i].name));
        Bstrncpyz(out[i].map,  list[i].map,  sizeof(out[i].map));
        out[i].players = list[i].players;
        out[i].maxplayers = list[i].maxplayers;
        Bstrncpyz(out[i].info, list[i].info, sizeof(out[i].info));
    }
    *count = n;
    return 1;
}

// The record the lobby code knows a listed server by.
static void Net_LobbyRecord(const sw_lobby_server *server, nnb_msserver_t *out)
{
    Bmemset(out, 0, sizeof(*out));
    Bstrncpyz(out->addr,  server->addr,  sizeof(out->addr));
    Bstrncpyz(out->addr6, server->addr6, sizeof(out->addr6));
    Bstrncpyz(out->name,  server->name,  sizeof(out->name));
    Bstrncpyz(out->map,   server->map,   sizeof(out->map));
    Bstrncpyz(out->info,  server->info,  sizeof(out->info));
    out->players = server->players;
    out->maxplayers = server->maxplayers;
}

int Net_LobbyPing(const sw_lobby_server *server)
{
    if (!Masterserver_Ping) return -2;
    nnb_msserver_t record;
    Net_LobbyRecord(server, &record);
    return Masterserver_Ping(&record);
}

const char *Net_LobbyDescribe(const sw_lobby_server *server, int line, char *out, int outsize)
{
    if (outsize > 0) out[0] = 0;
    if (!Masterserver_DescribeMatch) return out;
    nnb_msserver_t record;
    Net_LobbyRecord(server, &record);
    return Masterserver_DescribeMatch(&record, line, out, outsize);
}

const char *Net_LobbyInfo(const sw_lobby_server *server, const char *key, char *out, int outsize)
{
    nnb_msserver_t record;
    Net_LobbyRecord(server, &record);
    return NNB_Info(&record, key, out, outsize);
}

const char *Net_GetMasterAddr(void) { return s_swMasterAddr[0] ? s_swMasterAddr : NNB_DEFAULT_MASTERSERVER; }

// Reaching a browser-picked server before joining it (see network.h).
EDUKE32_STATIC_ASSERT(sizeof(sw_join_status) == sizeof(nnb_msjoin_t));

int Net_BrowserJoinBegin(const sw_lobby_server *server)
{
#ifdef __EMSCRIPTEN__
    (void)server;
    return 0; // the page establishes the WebTransport or WebRTC connection
#else
    if (!Masterserver_JoinBegin)
        return 0;
    nnb_msserver_t target;
    Bmemset(&target, 0, sizeof(target));
    Bstrncpyz(target.addr,  server->addr,  sizeof(target.addr));
    Bstrncpyz(target.addr6, server->addr6, sizeof(target.addr6));
    Bstrncpyz(target.name,  server->name,  sizeof(target.name));
    return Masterserver_JoinBegin(&target, Net_GetMasterAddr(), NNB_JOIN_PORT, 1);
#endif
}

int Net_BrowserJoinPoll(sw_join_status *status)
{
    return Masterserver_JoinPoll ? Masterserver_JoinPoll(status) : SWJOIN_FAILED;
}

void Net_BrowserJoinCancel(void)
{
    if (Masterserver_JoinCancel) Masterserver_JoinCancel();
}

#include "nnbmenulaunch.h"

void SW_CaptureMenuLaunch(int argc, char const * const *argv)
{
#ifndef __EMSCRIPTEN__
    NNB_CaptureNetworkLaunch(argc, argv);
#endif
}

bool Net_JoinServerBrowser(const char *serverAddr)
{
    if (CommEnabled)
        return false;

    char host[128], endpoint[144];
    int port = 23513;
    if (!NNB_ParseEndpoint(serverAddr, host, sizeof(host), port))
        return false;
    Bsnprintf(endpoint, sizeof(endpoint), Bstrchr(host, ':') ? "[%s]:%d" : "%s:%d", host, port);
#ifdef __EMSCRIPTEN__
    CONFIG_WriteSetup();
    mmulti_webrestart("join", endpoint);
    return true;
#else
    return NNB_LaunchNetworkGame("sw", endpoint, 0, SW_SHAREWARE ? 4 : MAX_SW_PLAYERS_REG, Net_GetMasterAddr(), CommPlayerName, [] { CONFIG_WriteSetup(); });
#endif
}

bool SW_HostFromMenu(int port)
{
#ifdef __EMSCRIPTEN__
    (void)port;
    return false;
#else
    return !CommEnabled && NNB_LaunchNetworkGame("sw", nullptr, port, SW_SHAREWARE ? 4 : MAX_SW_PLAYERS_REG, Net_GetMasterAddr(), CommPlayerName, [] { CONFIG_WriteSetup(); });
#endif
}

// -joinlobby <masteraddr>: query the masterserver, pick the first advertised
// server, and hand its address to SW's mmulti connect (with NAT-punch armed).
// This is the discover+join core of a server browser, driven from the command
// line so it is verifiable without menu rendering.
static char s_autoJoinMaster[128] = "";
char s_autoJoinServer[128] = "";  // filled by Net_ResolveAutoJoin; read by InitGame
void Net_SetAutoJoin(const char *masterAddr) { Bstrncpyz(s_autoJoinMaster, masterAddr, sizeof(s_autoJoinMaster)); }

int Net_ResolveAutoJoin(void)
{
    if (!s_autoJoinMaster[0])
        return 0;
    if (!Masterserver_QueryList)
    {
        LOG_F(WARNING, "joinlobby: no masterserver support in this build");
        return 0;
    }
    Net_LobbyIdentify();   // the first listed server has to be a Shadow Warrior one
    nnb_msserver_t list[16];
    int32_t const n = Masterserver_QueryList(s_autoJoinMaster, list, 16, 1500);
    if (n <= 0)
    {
        LOG_F(WARNING, "joinlobby: no servers advertised at %s", s_autoJoinMaster);
        return 0;
    }
    Bstrncpyz(s_autoJoinServer, list[0].addr[0] ? list[0].addr : list[0].addr6, sizeof(s_autoJoinServer));
    Net_SetPunchTarget(s_autoJoinServer);   // arm NAT punch toward the chosen server
    Net_SetMasterAddr(s_autoJoinMaster);
    LOG_F(INFO, "joinlobby: joining \"%s\" at %s (via masterserver %s)",
          list[0].name, s_autoJoinServer, s_autoJoinMaster);
    return 1;
}

void Net_ClientPunchAttempt(void)
{
    if (mmulti_queueposition())
        return;
    if (!Masterserver_MakePunchReq)              // weak-absent in the standalone SW build
        return;
    if (!s_swPunchTarget[0] || !s_swMasterAddr[0])  // only a lobby/manual joiner sets these
        return;
    // By the clock, not by counting calls: the connect cycle that calls this spins
    // as fast as it can, and the lobby ignores an address that sends too much.
    static uint32_t lastAsked = 0;
    uint32_t const now = timerGetTicks();
    if (lastAsked && (now - lastAsked) < 3000)
        return;
    lastAsked = NNB_ActiveTimestamp(now);

    char msEp[128];
    unsigned char pbuf[160];
    int32_t const plen = Masterserver_MakePunchReq(s_swMasterAddr, s_swPunchTarget,
                                                   msEp, sizeof(msEp), pbuf, sizeof(pbuf));
    if (plen > 0)
    {
        mmulti_sendraw_str(msEp, pbuf, plen);    // request goes out our game socket
        LOG_F(INFO, "SW: requested NAT punch to %s via masterserver %s", s_swPunchTarget, msEp);
    }
}

extern char LevelName[20];

// Enable advertising this server to a masterserver (from -advertise <addr>). Shared.
void Net_SetAdvertise(const char *addr) { NNB_SetAdvertise(addr); }

// Called each net tic from getpackets(): service NAT-punch requests and pulse
// this server's presence (host only). Mirrors Duke's Net_HostAdvertise().

// The level table's titles are already in normal capitals; the skill names
// start with '^', the menu's mark for the letter of a shortcut.
static const char *Net_ListName(const char *name, char *out, size_t size)
{
    size_t n = 0;
    for (; name && *name && n + 1 < size; name++)
        if (*name != '^')
            out[n++] = *name;
    out[n] = 0;
    return out;
}

// What this match says about itself in the lobby's list, besides its name,
// map and player counts (the keys are listed in masterserver.h; Duke's
// Net_SetLobbyInfo sets the same). Set before every report: what changed
// goes out with the next one.
static void Net_SetLobbyInfo(void)
{
    extern short Level, Skill;
    extern char UserMapName[80];
    char text[64];

    // The game data. The group file found by name can be another one than the
    // game loaded (-gamegrp), so its name is used only when it is of the same
    // kind, shareware or full.
    char const *edition = SW_SHAREWARE ? "Shadow Warrior Shareware" : "Shadow Warrior";
    if (g_selectedGrp && g_selectedGrp->type && g_selectedGrp->type->name
        && !(g_selectedGrp->type->gameflags & GAMEFLAG_SHAREWARE) == !SW_SHAREWARE)
        edition = g_selectedGrp->type->name;
    nnb_matchinfo_t m = {};
    m.edition = edition;

    // The map: one of the game's own levels, with its title, or a map file.
    m.userMap = UserMapName[0] != 0;
    char const *title = NULL;
    if (!m.userMap && Level >= 0 && Level < MAX_LEVELS_CROSSPLAY + 2)
        title = LevelInfo[Level].Description;
    if (title && title[0] == ' ')
        title = NULL;   // the title screen's level has no title
    if (title)
        m.mapTitle = Net_ListName(title, text, sizeof(text));

    // The kind of match.
    char const *mode = "";
    switch (gNet.MultiGameType)
    {
    case MULTI_GAME_COMMBAT:
    case MULTI_GAME_COMMBAT_NO_RESPAWN:
        if (gNet.TeamPlay)
            mode = gNet.NoRespawn ? "Team Deathmatch, no respawn" : "Team Deathmatch";
        else
            mode = gNet.NoRespawn ? "Deathmatch, no respawn" : "Deathmatch";
        break;
    case MULTI_GAME_COOPERATIVE: mode = "Cooperative"; break;
    case MULTI_GAME_AI_BOTS:     mode = "Bots"; break;
    }
    m.mode = mode;

    // Monsters, and how hard they are. Skill is -1 without monsters, else 0 to
    // 3; the list counts from 1.
    char skillText[64];
    m.monsters = Skill >= 0 && Skill < (int)ARRAY_SIZE(SkillNames);
    if (m.monsters)
    {
        m.skill = Skill + 1;
        m.skillName = Net_ListName(SkillNames[Skill], skillText, sizeof(skillText));
    }

    m.web = mmulti_webplayersallowed();
    NNB_SetMatchInfo(NNB_SetInfo, &m);   // its own names are cased by Net_ListName above
}

void Net_HostAdvertise(void)
{
    if (!Masterserver_IsAdvertising)  // weak-absent in the standalone SW build
        return;
    if (myconnectindex != connecthead || !Masterserver_IsAdvertising())
        return;

    static int punchFnRegistered = 0;
    if (!punchFnRegistered && Masterserver_SetPunchFn)
    {
        Masterserver_SetPunchFn(mmulti_punchto_str);  // opens a NAT hole toward waiting clients
        punchFnRegistered = 1;
    }
    if (Masterserver_HostPump)
        Masterserver_HostPump();

    char map[24];
    Bstrncpyz(map, LevelName[0] ? LevelName : "SW", sizeof(map));

    // Who is here now, and how many the match has room for. While the host waits
    // for players, numplayers is the number of slots, so count the ones in use.
    int present = 0;
    NNB_LobbyRoster roster;
    for (int i = 0; i < numplayers; i++)
        if (mmulti_slotconnected(i) && !mmulti_slotgone(i))
        {
            ++present;
            if (i != connecthead || !g_forceHeadless) roster.add(Player[i].PlayerName);
        }

    Net_LobbyIdentify();
    Net_SetLobbyInfo();
    roster.publish(NNB_SetInfo);
    char const *name = Player[connecthead].PlayerName;
    // (with the facts every game reports alike: the program, its version, and
    // whether it is a 32- or 64-bit build, which a newcomer must match)
    NNB_HostAdvertisePulse(1, name && name[0] ? name : "NNBuild SW server",
                           mmulti_getport(), present, numplayers, map, g_forceHeadless);
}

// ===== Mid-game file transfer (ported from Duke oldnet.cpp) ==================
// Host streams the game files a joiner needs (extra GRPs given via -netfile, and
// the current usermap) as two custom packets over mmulti's reliable channel; the
// client dedups by size+CRC, writes any missing file, and mounts group files.
extern char UserMapName[80];
// Chunk size / max files / crc / byte helpers are shared in netshared.h (NNB_*).
static nnb_netfiles_t s_swNetFiles;   // --netfile (netshared.h)
void Net_AddNetFile(const char *path) { NNB_NetFilesAdd(&s_swNetFiles, path); }

// NNB_HaveFile (shared check: size and CRC-32) lives in netshared.h.

// mmulti transport callback for the shared NNB_SendFile. ctx carries the target slot
// (-1 = all connected joiners); SW streams over mmulti's reliable channel.
static void Net_SendCbSW(void *ctx, const void *buf, int len)
{
    int const slot = (int)(intptr_t)ctx;
    for (int i = 0; i < numplayers; i++)
        if (i != myconnectindex && (slot < 0 ? mmulti_slotconnected(i) : (i == slot && mmulti_slotconnected(i))))
            mmulti_sendpacket(i, (unsigned char *)buf, len);
    // A file of more than half a megabyte is more pieces than the transport
    // holds for one player; wait for some to arrive before adding more.
    SW_NetDrainWindow();
}

// Host: say which user map the match is played on, or that it is played on
// none. Sending the map's file is not enough: a player started without -map
// would receive the file and still load the level its own options name, and
// the two games would differ from the first tick. The size and checksum let
// the player pick the right file when it has more than one of that name.
//   [type][size 4][checksum 4][name length 1][name]
static void Net_SendUserMapName(int slot, nnb_xferoffer_t const &map)
{
    // A joining player has a flat copy. Sending the host's directory
    // consumed the old 63-byte field before the filename even began.
    uint8_t pkt[10 + sizeof(UserMapName)];
    char const *const name = map.size ? map.name : NNB_XferBaseName(UserMapName);
    int const namelen = (int)Bstrlen(name);
    nnb_writer_t w = NNB_Writer(pkt, sizeof(pkt));
    NNB_Put8(&w, PACKET_TYPE_USER_MAP);
    NNB_Put32(&w, (uint32_t)map.size);
    NNB_Put32(&w, map.crc);
    NNB_Put8(&w, namelen);
    NNB_PutBytes(&w, name, namelen);
    Net_SendCbSW((void *)(intptr_t)slot, pkt, w.len);
}

// A numbered level in the new-game packet is also present when a custom
// map overrides that number. Clear the override on the ordered game channel
// before announcing a switch back to a built-in level.
void SW_ClearNetworkUserMap()
{
    if (myconnectindex == connecthead && UserMapName[0])
    {
        UserMapName[0] = 0;
        Net_SendUserMapName(-1, {});
    }
}

static nnb_xferoffer_t s_lastFile;

// Joiner: take the host's word for the user map. The packet follows the map's
// file on the same ordered channel, so the file is in place by now, and both
// arrive before the host's first "ready", so before any level is chosen.
static void Net_ReceiveUserMapName(const uint8_t *pkt, int pktlen)
{
    nnb_reader_t r = NNB_ReaderAt(pkt, pktlen, 1);
    int const      size    = (int)NNB_Get32(&r);
    uint32_t const crc     = NNB_Get32(&r);
    int const      namelen = NNB_Get8(&r);
    auto const last = s_lastFile;
    s_lastFile = {};
    if (!r.ok || namelen != NNB_ReadLeft(&r) || namelen >= (int)sizeof(UserMapName))
        return SW_JoinFailed("Invalid map selection from the host.");

    if (namelen <= 0)
    {
        if (UserMapName[0])
            LOG_F(INFO, "SW: the host plays no user map, so %s is not used", UserMapName);
        UserMapName[0] = '\0';
        return;
    }

    char name[sizeof(UserMapName)];
    if (!NNB_GetBytes(&r, name, namelen))
        return;
    name[namelen] = '\0';

    // Older hosts could send their relative path. Prefer the downloaded
    // copy, but accept a matching local file under that path too.
    if ((int)Bstrlen(name) != namelen)
        return SW_JoinFailed("Invalid map name from the host.");

    // Through 1.0.73, a 63-byte prefix of the host's path could end
    // anywhere, even in a directory name. Its final offer still names
    // the whole file. Verify that file on disk below, even for cache hits.
    bool const truncated = namelen == 63 && size > 0 && last.size == size && last.crc == crc &&
                           Bstrlen(last.name) < sizeof(UserMapName);
    char const *const base = truncated ? last.name : NNB_XferBaseName(name);
    if (!NNB_XferValidName(base))
        return SW_JoinFailed("Invalid map name from the host.");

    bool const plainPath = name[0] != '/' && name[0] != '\\' && !Bstrchr(name, ':') && !Bstrstr(name, "..");
    const char *use = NULL;
    if (size > 0)
    {
        if (NNB_HaveFile(base, size, crc)) use = base;
        else if (plainPath && base != name && NNB_HaveFile(name, size, crc)) use = name;
    }

    if (!use)
    {
        LOG_F(ERROR, "SW: the host's user map %s is not here, or is a different file", base);
        return SW_JoinFailed("Could not verify the host's map. Please reconnect.");
    }

    Bstrncpyz(UserMapName, use, sizeof(UserMapName));
    LOG_F(INFO, "SW: the host's match is on user map %s", UserMapName);
}

static nnb_multifiles_t s_swFiles;

void Net_SendGameFiles(int slot)
{
    if (myconnectindex != connecthead) return;
    nnb_mapfiles_t const files(UserMapName, &s_swNetFiles, false);
    for (int i = 0; i < numplayers; ++i)
        if (i != myconnectindex && !nnbots::controls(i) && (slot < 0 || slot == i) && mmulti_slotconnected(i))
            s_swFiles.start(i, files, Net_SendCbSW, PACKET_TYPE_FILE_HEADER, PACKET_TYPE_FILE_CHUNK, "SW",
                            [](int to, nnb_filebatch_t const &batch) { Net_SendUserMapName(to, batch.map); });
}

void SW_WaitForGameFiles() { s_swFiles.wait(); }
bool SW_SendingGameFiles(int slot)
{
    return (unsigned)slot < MAXMULTIPLAYERS && s_swFiles.batches[slot].pending;
}

// NNBuild: scoreboard ping (glue/nnbscore.h). The host probes every player
// once a second and passes on the times it measured; nothing here touches the
// game's state.
int SW_ScorePing(int pnum)
{
    return NNB_PingOf(&s_swPing, pnum);
}

SWBOOL SW_ScoreHostHeadless(void)
{
    return NNB_PingHostHeadless(&s_swPing, myconnectindex == connecthead, g_forceHeadless);
}

static void SW_ScorePingPulse(void)
{
    if (myconnectindex != connecthead || numplayers < 2)
        return;
    uint8_t buf[NNB_PROBE_ROOM];
    int const len = NNB_PingSkinProbe(&s_swPing, PACKET_TYPE_SCORE_PING, numplayers, g_forceHeadless, myconnectindex, buf, false);
    if (len <= 0)
        return;
    short i;
    TRAVERSE_CONNECT(i)
    {
        if (i != myconnectindex)
            sendpacket(i, buf, len);
    }
}

static nnb_filerecv_t s_swRecv;   // incoming file reassembly (shared receiver, netshared.h)
bool SW_DownloadProgress(char *out, size_t capacity)
{
    return NNB_XferProgress(&s_swRecv.download.in, out, capacity, timerGetTicks());
}
// The file receiver (NNB_RecvFileHeader/Chunk) reads SW's global packbuf; see the
// dispatch below. Reassembly/CRC/write/mount are shared in netshared.h.

// A player: the host's inputs of a tick (PACKET_TYPE_MASTER_TO_SLAVE, in
// packbuf).
static void Net_ReadHostTick(int otherconnectindex, int packbufleng)
{
    int i, j;
    PLAYERp pp;
    SW_PACKET tempinput;
    nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 1);

    // The tick this packet is for.  Every other player's input comes
    // from these packets alone, so the host's count is the tick.
    unsigned int const tick = Player[connecthead].movefifoend;
    SW_NetHeardInput(otherconnectindex);

    if (NNB_AsyncReportDue(tick, TIMERUPDATESIZ, Net_Async()))
    {
        TRAVERSE_STREAM(i)
        {
            if (i == connecthead) continue;
            // if (playerquitflag[i]) continue;
            int8_t const lag = (int8_t)NNB_Get8(&r);
            if (i == myconnectindex)
            {
                g_lag.hostminlag = lag;
                NNB_AsyncClockReport(&s_asyncClock, lag);   // async: how early our inputs arrive
            }
        }
    }

    uint32_t quitters = 0;

    TRAVERSE_STREAM(i)
    {
        /* if (playerquitflag[i]) continue;) */
        pp = Player + i;

#if !BIT_CODEC
        if (i != myconnectindex)
            NNB_GetBytes(&r, &pp->inputfifo[pp->movefifoend++ & (MOVEFIFOSIZ - 1)], sizeof(SW_PACKET));
        else
            NNB_GetBytes(&r, NULL, sizeof(SW_PACKET));
#else
        if (i == myconnectindex)
        {
            // The host's copy of this player's own input for the tick.
            // It is the input this player sent, unless the host gave
            // up waiting and wrote a "quit" in its place.
            DecodeBits(&tempinput,
                       &pp->inputfifo[(tick - 1) & (MOVEFIFOSIZ - 1)],
                       &r);
            if (TEST(tempinput.bits, BIT(SK_QUIT_GAME))
                && !TEST(pp->inputfifo[tick & (MOVEFIFOSIZ - 1)].bits, BIT(SK_QUIT_GAME)))
                SW_NetDroppedByHost();
            // Async: what the match used for the tick (a stand-in when
            // ours came late) replaces the input we put there and
            // predicted with. Our count of inputs stays ours.
            // What it lacks of our turning goes into our next input, as the
            // host puts it into our next tick.
            if (Net_Async())
            {
                if (MovesPerPacket == 1)
                    Net_ConfirmInventory(tick, tempinput.bits & ~pp->inputfifo[(tick - 1) & (MOVEFIFOSIZ - 1)].bits);
                if (tick < pp->movefifoend && (pp->inputfifo[tick & (MOVEFIFOSIZ - 1)].bits & ~tempinput.bits & BIT(SK_SHOOT)))
                    NNB_AheadDelayedTrigger(tick);
                NNB_AsyncOwedHostRow(&s_asyncOwed, NNB_ASYNC_OWED_N, tick < pp->movefifoend ? &pp->inputfifo[tick & (MOVEFIFOSIZ - 1)] : nullptr, tempinput,
                                     tick + 1 < pp->movefifoend ? &pp->inputfifo[(tick + 1) & (MOVEFIFOSIZ - 1)] : nullptr, Net_Owed{});
                pp->inputfifo[tick & (MOVEFIFOSIZ - 1)] = tempinput;
            }
        }
        else
        {
            DecodeBits(&pp->inputfifo[(pp->movefifoend) & (MOVEFIFOSIZ - 1)],
                       &pp->inputfifo[(pp->movefifoend - 1) & (MOVEFIFOSIZ - 1)],
                       &r);
            if (TEST(pp->inputfifo[pp->movefifoend & (MOVEFIFOSIZ - 1)].bits, BIT(SK_QUIT_GAME)) && i != connecthead)
                quitters |= 1u << i;
            pp->movefifoend++;
        }
#endif
    }

    // The rest is the host's check values (glue/nnbsynccheck.h).
#if SYNC_TEST
    GetSyncInfoFromPacket(&r, otherconnectindex);
#endif

    TRAVERSE_STREAM(i)
        if (i != myconnectindex)
            for (j=1; j<MovesPerPacket; j++)
            {
                pp = Player + i;

                memcpy(
                    &pp->inputfifo[pp->movefifoend & (MOVEFIFOSIZ - 1)],
                    &pp->inputfifo[(pp->movefifoend-1) & (MOVEFIFOSIZ - 1)],
                    sizeof(SW_PACKET));

                pp->movefifoend++;
            }

    // Whoever quits in this tick is not in the packets after it.
    s_stream &= ~quitters;

}

// A newcomer the match took in without stopping (latejoin.cpp): the host's
// tick inputs that came while it waited for the state of the match, read once
// it has loaded it (they start at the tick it came in at).
void SW_NetReadHeldTicks(void)
{
    while (!s_heldTicks.empty())
    {
        std::vector<uint8_t> const &t = s_heldTicks.front();
        int const len = min((int)t.size(), (int)sizeof(packbuf));
        memcpy(packbuf, t.data(), len);
        Net_ReadHostTick(connecthead, len);
        s_heldTicks.pop_front();
    }
}

void SW_NetForgetHeldTicks(void) { s_heldTicks.clear(); }

// A player taken in while the match runs (latejoin.cpp): from tick <tick> on
// its input is in the host's tick inputs, on every computer alike. They carry
// each input as the change from the one of the tick before, so that one is
// zero for it everywhere; the host numbers its inputs from <tick>.
void SW_NetStartSlotInputs(int slot, uint32_t tick)
{
    PLAYERp const pp = Player + slot;
    s_stream |= 1u << slot;
    memset(pp->inputfifo, 0, sizeof(pp->inputfifo));
    pp->movefifoend = tick;
    NNB_AsyncInReset(&s_asyncIn[slot]);
    s_inventory[slot].clear();
    s_asyncIn[slot].next = (int32_t)tick;
    s_asyncInLast[slot] = s_asyncInCarry[slot] = {};
    NNB_AsyncBaseReset(&s_asyncBase[slot]);
}

// The newcomer, once in at <tick> (latejoin.cpp): its own counts start there,
// with nothing of the tick before; the players of the match are the list's.
void SW_NetInputsAt(uint32_t tick)
{
    short pnum;
    memset(&loc, 0, sizeof(loc));
    for (pnum = 0; pnum < MAX_SW_PLAYERS_REG; pnum++)
    {
        Player[pnum].movefifoend = tick;
        memset(Player[pnum].inputfifo, 0, sizeof(Player[pnum].inputfifo));
    }
    movefifoplc = tick;
    movefifosendplc = tick;
    PredictStartAt((int)tick);
    syncstate = 0;
    NNB_LagReset(&g_lag);
    Net_AsyncReset();
    memset(&AveragePacket, 0, sizeof(AveragePacket));
    Net_StreamReset();
    SW_NetInputEpochStarted();
}

void
getpackets(void)
{
    int otherconnectindex, packbufleng;
    int i, j, sb;
    PLAYERp pp;
    SW_PACKET tempinput;

    timerUpdateClock();

    Net_HostAdvertise();  // masterserver/lobby heartbeat + NAT punch (host only)

    if (!CommEnabled || QuitFlag || MultiPlayQuitFlag)
        s_swRecv.reset();
    if (!CommEnabled)
        return;

    if (!QuitFlag && !MultiPlayQuitFlag)
    {
        if (char const *reason = mmulti_hostclosed(ready2send, SW_NetIsLateJoiner()))
        {
            s_swRecv.reset();
#ifdef __EMSCRIPTEN__
            mmulti_webrestart("menu", reason);
#else
            mmulti_uninitmultiplayers();
            NNB_LaunchNetworkGame("sw", nullptr, 0, 0, Net_GetMasterAddr(), CommPlayerName,
                                  [] { CONFIG_WriteSetup(); }, reason);
            QuitFlag = TRUE;
            return;
#endif
        }
    }

    if (myconnectindex == connecthead)
        s_swFiles.poll();
    else
    {
        NNB_RecvFilePoll(&s_swRecv, "SW");
        if (s_swRecv.holdPush())
        {
            mmulti_getpacket(&otherconnectindex, nullptr);
            return;
        }
    }

    SW_ScorePingPulse();

    static int32_t lastSkinPolicy = -1;
    static uint32_t lastSkinPolicyClock;
    if (myconnectindex == connecthead && numplayers > 1 &&
        (lastSkinPolicy != !!build_allowCustomPlayerSkins || timerGetTicks() - lastSkinPolicyClock >= 1000))
    {
        lastSkinPolicy = !!build_allowCustomPlayerSkins;
        lastSkinPolicyClock = timerGetTicks();
        SW_CrossplaySetSkinPolicy(lastSkinPolicy);
        uint8_t policy[2] = { PACKET_TYPE_SKIN_POLICY, (uint8_t)lastSkinPolicy };
        netbroadcastpacket(policy, sizeof(policy));
    }

    while ((packbufleng = netgetpacket(&otherconnectindex, packbuf)) > 0)
    {
        switch (packbuf[0])
        {
        case PACKET_TYPE_BROADCAST:
        case SERVER_GENERATED_BROADCAST:
            ////DSPRINTF(ds,"Receive Broadcast %d, ready2send %d",otherconnectindex, ready2send);
            //MONO_PRINT(ds);

            //ASSERT(ready2send);
            //if (!ready2send)
            //    break;

        {
            nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 1);

            if ((Player[otherconnectindex].movefifoend & (TIMERUPDATESIZ - 1)) == 0)
            {
                if (otherconnectindex == connecthead)
                {
                    for (i = connectpoint2[connecthead]; i >= 0; i = connectpoint2[i])
                    {
                        int8_t const lag = (int8_t)NNB_Get8(&r);
                        if (i == myconnectindex)
                            g_lag.hostminlag = lag;
                    }
                }
            }

            pp = Player + otherconnectindex;

#if !BIT_CODEC
            NNB_GetBytes(&r, &pp->inputfifo[pp->movefifoend & (MOVEFIFOSIZ - 1)], sizeof(SW_PACKET));
#else
            DecodeBits(&pp->inputfifo[(pp->movefifoend) & (MOVEFIFOSIZ - 1)],
                       &pp->inputfifo[(pp->movefifoend - 1) & (MOVEFIFOSIZ - 1)],
                       &r);
#endif

            pp->movefifoend++;

            // Packet Duplication
            for (i = 1; i < MovesPerPacket; i++)
            {
                memcpy(
                    &pp->inputfifo[pp->movefifoend & (MOVEFIFOSIZ - 1)],
                    &pp->inputfifo[(pp->movefifoend-1) & (MOVEFIFOSIZ - 1)],
                    sizeof(SW_PACKET));

                pp->movefifoend++;
            }

#if SYNC_TEST
            GetSyncInfoFromPacket(&r, otherconnectindex);
#endif

            //DSPRINTF(ds,"Receive packet size %d",j);
            //MONO_PRINT(ds);

            break;
        }

        case PACKET_TYPE_MASTER_TO_SLAVE:
        {
            // A newcomer that the match took in without stopping, still
            // waiting for the state of the match: kept until it is in
            // (latejoin.cpp, SW_NetReadHeldTicks).
            if (SW_NetIsLateJoiner())
            {
                s_heldTicks.emplace_back(packbuf, packbuf + packbufleng);
                break;
            }
            Net_ReadHostTick(otherconnectindex, packbufleng);
            break;
        }

        case PACKET_TYPE_RESUME:
            if (Net_Async() && MovesPerPacket == 1 && myconnectindex == connecthead &&
                (unsigned)otherconnectindex < MAX_SW_PLAYERS_REG && otherconnectindex != myconnectindex &&
                NNB_AsyncAcceptResume(s_asyncIn[otherconnectindex], s_asyncBase[otherconnectindex],
                                      (int32_t)movefifosendplc, SW_StreamResumeEpoch(), NNB_ReaderAt(packbuf, packbufleng, 1)))
                SW_NetHeardInput(otherconnectindex);
            break;
        case PACKET_TYPE_SLAVE_TO_MASTER:
        {
            // Here master is receiving
            pp = Player + otherconnectindex;
            nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 1);

            if (Net_Async())
            {
                SW_PACKET in;
                DecodeBits(&in, &s_asyncInLast[otherconnectindex], &r);
                SW_NetHeardInput(otherconnectindex);
#if SYNC_TEST
                GetSyncInfoFromPacket(&r, otherconnectindex);
#endif
                if (r.ok && otherconnectindex != myconnectindex)
                    Net_AsyncReceive(otherconnectindex, in);
                break;
            }

#if !BIT_CODEC
            NNB_GetBytes(&r, &pp->inputfifo[Player[otherconnectindex].movefifoend & (MOVEFIFOSIZ - 1)], sizeof(SW_PACKET));
#else
            DecodeBits(&pp->inputfifo[(Player[otherconnectindex].movefifoend) & (MOVEFIFOSIZ - 1)],
                       &pp->inputfifo[(Player[otherconnectindex].movefifoend - 1) & (MOVEFIFOSIZ - 1)],
                       &r);
#endif

            Player[otherconnectindex].movefifoend++;
            SW_NetHeardInput(otherconnectindex);

#if SYNC_TEST
            GetSyncInfoFromPacket(&r, otherconnectindex);
#endif

            // Tic duping
            for (i = 1; i < MovesPerPacket; i++)
            {
                memcpy(&pp->inputfifo[(Player[otherconnectindex].movefifoend) & (MOVEFIFOSIZ - 1)],
                       &pp->inputfifo[(Player[otherconnectindex].movefifoend - 1) & (MOVEFIFOSIZ - 1)],
                       sizeof(SW_PACKET));
                Player[otherconnectindex].movefifoend++;
            }

            break;
        }

        case PACKET_TYPE_MESSAGE:
        {
            PLAYERp tp = Player + myconnectindex;

            pp = Player + otherconnectindex;

            PlaySound(DIGI_PMESSAGE,&tp->posx,&tp->posy,&tp->posz,v3df_dontpan);

            nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 1);
            int n;
            const uint8_t *const text = NNB_GetRest(&r, &n);
            n = min<int>(n, 255);   // (a line is under 256: SW_SendMessage; ds holds more)
            memcpy(ds, text, n);
            ds[n] = 0;
            adduserquote(ds);
            break;
        }

        case PACKET_TYPE_RTS:
        {
            nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 1);
            uint8_t const num = NNB_Get8(&r);
            if (r.ok)
                PlaySoundRTS(num);

            break;
        }


        case PACKET_TYPE_NEW_GAME:
        {
            extern SWBOOL NewGame, ShortGameMode;
            extern short TimeLimitTable[];

            // In a match that takes players as it runs, the rules are the
            // host's: a player's "new game" from the menu is not followed.
            if (SW_NetLateJoinEnabled() && otherconnectindex != connecthead)
                break;

            pp = Player + otherconnectindex;

            // Dukes New Game Packet
            //level_number //volume_number //player_skill //monsters_off //respawn_monsters
            //respawn_items //respawn_inventory //coop //marker //friendlyfire //boardname

            // (layout: network.h)
            nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 1);
            bool const startupBarrier = NNB_Get8(&r) == 1;
            SWBOOL const autoAim = NNB_Get8(&r);
            uint8_t const level = NNB_Get8(&r);
            NNB_Get8(&r);                                   // episode (unused)
            int8_t const skill = (int8_t)NNB_Get8(&r);
            uint8_t const gameType = NNB_Get8(&r);
            SWBOOL const hurtTeammate = NNB_Get8(&r), spawnMarkers = NNB_Get8(&r), teamPlay = NNB_Get8(&r);
            uint8_t const killLimit = NNB_Get8(&r), timeLimit = NNB_Get8(&r);
            SWBOOL const nuke = NNB_Get8(&r), hostSpectates = NNB_Get8(&r);
            SWBOOL const async = NNB_Get8(&r);
            if (!r.ok)
                break;
            // Async netplay is the host's choice.
            if (otherconnectindex == connecthead)
            {
                gNet.Async = async;
                g_netWaitForNewGame = startupBarrier && !AutoNet;
            }

            ready2send = 0;

            Level = level;
            Skill = skill;

            gNet.HurtTeammate = hurtTeammate;
            gNet.SpawnMarkers = spawnMarkers;
            gNet.TeamPlay   = teamPlay;
            gNet.AutoAim    = autoAim;
            gNet.Nuke       = nuke;
            gNet.HostSpectates = hostSpectates;
            gNet.KillLimit          = killLimit*10;
            gNet.TimeLimit          = TimeLimitTable[timeLimit]*60*120;

            if (ShortGameMode)
            {
                gNet.KillLimit /= 10;
                gNet.TimeLimit /= 2;
            }

            gNet.TimeLimitClock = gNet.TimeLimit;
            gNet.MultiGameType = gameType+1;

            // settings for No Respawn Commbat mode
            if (gNet.MultiGameType == MULTI_GAME_COMMBAT_NO_RESPAWN)
            {
                gNet.MultiGameType = MULTI_GAME_COMMBAT;
                gNet.NoRespawn = TRUE;
            }
            else
            {
                gNet.NoRespawn = FALSE;
            }

            ExitLevel = TRUE;
            NewGame = TRUE;
            ResetMenuInput();

            // send a dummy packet to see when it arrives
            //tempbuf[0] = PACKET_TYPE_DUMMY;
            //sendpacket(otherconnectindex, tempbuf, 1);

            ////DSPRINTF(ds,"Level %d, Skill %d, AutoAim %d",Level, Skill, gs.AutoAim);
            //MONO_PRINT(ds);

            break;
        }

        case PACKET_TYPE_DUMMY:
            ////DSPRINTF(ds,"Got Dummy Packet!!!");
            //MONO_PRINT(ds);
            break;

        case PACKET_TYPE_VERSION:
        {
            pp = Player + otherconnectindex;
            nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 1);
            int const version = (int)NNB_Get32(&r);
            if (r.ok)
                pp->PlayerVersion = version;
            break;
        }

        case PACKET_TYPE_PLAYER_OPTIONS:
        {
            pp = Player + otherconnectindex;
            nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 1);
            SWBOOL const autoRun = NNB_Get8(&r);
            uint8_t const color = NNB_Get8(&r);
            char name[PACKET_NAME_LEN];
            NNB_GetText(&r, name, sizeof(name));
            if (!r.ok)
                break;

            // auto run
            if (autoRun)
                SET(pp->Flags, PF_LOCK_RUN);
            else
                RESET(pp->Flags, PF_LOCK_RUN);

            // palette
            if (pp->TeamColor != color)
                LOG_F(INFO, "Player %d's colour is now %d", otherconnectindex, color);
            pp->TeamColor = color;
            if (pp->SpriteP)
            {
                pp->SpriteP->pal = PALETTE_PLAYER0 + pp->TeamColor;
                User[pp->PlayerSprite]->spal = pp->SpriteP->pal;
            }

            // names
            strcpy(pp->PlayerName, name);
            if (otherconnectindex == connecthead && NNB_ReadLeft(&r) == 3)
            {
                uint32_t mask = NNB_Get16(&r);
                unsigned flags = NNB_Get8(&r);
                int const moves = 1 + (flags >> 2);
                if (moves == 1 || moves == 2 || moves == 4 || moves == 8) MovesPerPacket = moves;
                SW_BotProfiles(mask, color, flags & 1, flags & 2);
            }

            break;
        }

        case PACKET_TYPE_PLAYER_SKIN:
        {
            nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 1);
            int const kind = NNB_Get8(&r);
            int const value = NNB_Get8(&r);
            uint32_t const skinKey = packbufleng >= 7 ? NNB_Get32(&r) : 0;
            if (r.ok)
                SW_CrossplayReceivePlayerSkin(otherconnectindex, kind, value, skinKey);
            break;
        }

        case PACKET_TYPE_SKIN_POLICY:
        {
            nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 1);
            int const allowCustomSkins = NNB_Get8(&r);
            if (r.ok && otherconnectindex == connecthead)
                SW_CrossplaySetSkinPolicy(allowCustomSkins);
            break;
        }

        case PACKET_TYPE_NAME_CHANGE:
        {
            pp = Player + otherconnectindex;
            nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 1);
            char name[PACKET_NAME_LEN];
            NNB_GetText(&r, name, sizeof(name));
            if (!r.ok)
                break;

            if (name[0] && Bstrcmp(pp->PlayerName, name) != 0)
            {
                LOG_F(INFO, "Player %d changed their name to %s", otherconnectindex, name);
                Bstrncpyz(pp->PlayerName, name, sizeof(pp->PlayerName));
                SetRedrawScreen(Player + myconnectindex);
            }
            break;
        }


        case PACKET_TYPE_MENU_LEVEL_QUIT:
        {
            PlayerQuitMenuLevel = otherconnectindex;
            break;
        }

        // State sync (latejoin.cpp): a player asks for the host's state of the
        // match, a piece of it comes, or a player says it took it. The pieces
        // are only kept here; the state is taken between two ticks (MoveLoop).
        case PACKET_TYPE_RESYNC_ASK:
        case PACKET_TYPE_RESYNC_PIECE:
        case PACKET_TYPE_RESYNC_DONE:
            SW_NetResyncPacket(otherconnectindex, packbuf, packbufleng);
            break;

        case PACKET_TYPE_PLAYER_READY:
            Player[otherconnectindex].playerreadyflag++;
            // It's important to return from getpackets() when a ready packet comes in and
            // you are inside waitforeverybody(). Otherwise multiple ready packets can come
            // in inside one waitforeverybody() which causes havoc if that w4e is protecting
            // an initialization step which (heh) for example resets the playerreadyflag count.
            return;
        //break;

        case PACKET_TYPE_DONT_USE:
            break;

        case PACKET_TYPE_NULL_PACKET:
            break;

        case PACKET_TYPE_PROXY:
            LOG_F(ERROR, "getpackets(): nested proxy packets!?");
            break;

        case PACKET_TYPE_FILE_HEADER:   // mid-game file transfer (host -> joiner)
            if (otherconnectindex == connecthead && myconnectindex != connecthead)
            {
                NNB_RecvFileHeader(&s_swRecv, (const uint8_t *)packbuf, packbufleng, "SW",
                                   SW_SHAREWARE ? "shadow_warrior_shareware" : "shadow_warrior",
                                   [](uint32_t id, uint8_t reply) { mmulti_filereply(PACKET_TYPE_FILE_HEADER, id, reply); },
                                   &s_lastFile);
                if (s_swRecv.holdPush()) return;
            }
            break;
        case PACKET_TYPE_FILE_CHUNK:
            if (otherconnectindex == connecthead && myconnectindex != connecthead)
                NNB_RecvFileChunk(&s_swRecv, (const uint8_t *)packbuf, packbufleng, "SW");
            break;
        case PACKET_TYPE_USER_MAP:      // which user map the match is on; only the host says
            if (otherconnectindex == connecthead && myconnectindex != connecthead)
                Net_ReceiveUserMapName((const uint8_t *)packbuf, packbufleng);
            break;

        case PACKET_TYPE_SERVER_COMMAND:   // server scripts (scripting.cpp)
        case PACKET_TYPE_SERVER_MESSAGE:
            SW_ScriptPacket(otherconnectindex, (const uint8_t *)packbuf, packbufleng);
            break;
        case PACKET_TYPE_SCORE_PING:    // scoreboard ping; not game state
        {
            uint8_t reply[NNB_ECHO_ROOM];
            if (myconnectindex == connecthead)
                NNB_PingReceive(&s_swPing, packbuf, packbufleng, otherconnectindex, 1, reply);
            else if (otherconnectindex == connecthead)
            {
                int const rlen = NNB_PingSkinReply(&s_swPing, packbuf, packbufleng, connecthead, myconnectindex, reply);
                if (rlen > 0) sendpacket(connecthead, reply, rlen);
            }
            break;
        }

        case PACKET_TYPE_LATEJOIN:      // entering a running match (latejoin.cpp)
            // Like a "ready", some of these end a stretch of the match: what
            // comes after them must wait until the game has acted on them.
            if (SW_NetLateJoinPacket(otherconnectindex, (const uint8_t *)packbuf, packbufleng))
                return;
            break;

        default:
            DSPRINTF(ds,"Packet type unknown %d",packbuf[0]);
            MONO_PRINT(ds);
        }
    }
}
