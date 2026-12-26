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

// Joining a Shadow Warrior match that is already running, leaving it, and
// coming back.  Master/slave mode only (-net ... /n0): every player talks to
// the host alone.
//
// The game is a lockstep simulation: every computer runs the same ticks from
// the same input, and nothing but input travels.  A player who was not there
// from tick 0 therefore needs the whole state of the match, at a tick that the
// others have reached too, and from then on a place in the stream of input.
//
// WHO PLAYS.  mmulti counts places (numplayers, set by "/n0:<places>").  The
// players of the match are the game's own list (connecthead/connectpoint2),
// which is also the list mmulti sends to and listens to.  A host started with
// --startnow begins with itself alone in that list; the other places are open.
// A place taken at the transport (mmulti_slotconnected) but not in the list is
// a newcomer.
//
// A NEWCOMER, step by step (host = H, newcomer = N, the other players = P):
//
//   1. H sees the newcomer and says ANNOUNCE.  N, which was standing at the
//      first barrier of a normal start, leaves it and answers HELLO.
//   2. H sends the files N may lack (a user map), then LEVEL: which level, and
//      the rules.  N loads that level as for any start, and says HELLO again:
//      ready.  The match has run on all this time.
//   3. H says FREEZE to P and stops taking input itself.  Each P stops taking
//      input and answers; the answer travels behind its last input, so H then
//      has all the input there is.  H sends what it has not yet sent, and runs
//      the match to the last tick for which everybody's input is there: tick F.
//   4. H writes the match down (a saved game in memory, save.cpp), puts it in
//      the container every game sends its state in (glue/nnbstate.h: it
//      carries the build check, the tick, the size and the CRC, and packs it)
//      and sends that to N in CHUNKs.
//   5. H says GO to N and to P: run to tick F, take player N in, and count
//      ticks from 0 again.  H does the same.  N reads the match it was sent,
//      which is the match at tick F, and then takes itself in with the same
//      code (SW_NetAdmitPlayer).  That code uses the game's random numbers,
//      so the place N appears at is the same everywhere.
//   6. Everybody meets at a barrier (waitforeverybody) and the match goes on.
//
// LEAVING.  A player who quits says so in its input, as always, and every
// computer takes it out of the list at that tick.  A player who just stops
// (killed, cable pulled, browser tab closed) says nothing, and the match would
// wait for its input for ever: the host notices (no input for some seconds
// while the match waits for it; a closed browser connection; the same computer
// asking to connect again) and writes the "quit" input in its place.  Either
// way the place is free again once that tick has run.
//
// What is not in the saved game and has to travel with it is listed in
// save.cpp (NetExtras).
//
// STATE SYNC.  A player whose state of the match is not the host's any more,
// or who has fallen far behind, is sent the host's state and takes it in
// place while the match runs on: see the end of this file.
//
// THE STATE STREAM.  The host also sends that state to every player ten
// times a second, asked or not, and a player takes each one in place at the
// tick it is of: also at the end of this file.

#include "build.h"
#include "baselayer.h"
#include "mmulti.h"

#include "keys.h"
#include "names2.h"
#include "panel.h"
#include "nnbzeroping.h"
#include "nnbtimestamp.h"
#include "game.h"
#include "tags.h"
#include "lists.h"
#include "network.h"
#include "nnblatejoin.h"   // taking players into a running match (every game)
#include "nnbstate.h"      // the state a joiner receives, one container for every game
#include "nnbresync.h"     // state sync: the host's state repairs a player's, in place (every game)
#include "nnbstream.h"     // the state stream: the host's state goes to every player all the time (every game)
#include "nnbrewindstate.h"
#include "nnbsynccheck.h"  // the check of every tick, which finds a player whose state differs
#include "nnbpacket.h"     // the bytes of a message, one writer and reader for every game
#include "netshared.h"
#include "pal.h"
#include "menus.h"
#include "player.h"
#include "ninja.h"
#include "sprite.h"
#include "cache.h"
#include "config.h"
#include "text.h"
#include "sounds.h"
#include "latejoin.h"
#include "demo.h"
#include "nnbdemofile.h"

// What the second byte of a PACKET_TYPE_LATEJOIN packet says.
enum
{
    LJ_ANNOUNCE = 1,    // H -> N: a match is running here.           [format 4]
    LJ_HELLO,           // N -> H: [stage 1][level count 1][colour 1][auto run 1][name 32]
    LJ_LEVEL,           // H -> N: load this.                         [level count 1][level 2][skill 1][rules]
    LJ_FREEZE,          // H -> P: take no more input.                [number 1]
    LJ_FREEZE_ACK,      // P -> H: that was my last.                  [number 1]
    LJ_CHUNK,           // H -> N: a piece of the state (glue/nnbstate.h). [index 2][pieces 2][bytes 2][data]
    LJ_GO,              // H -> N, P: see LjGo below.
    LJ_ROSTER,          // H -> the players of a --latejoin start: who plays. [mask 2]
    LJ_REFUSE,          // H -> N: not this time.                     [reason 1]
};

enum { LJ_STAGE_LISTENING = 0, LJ_STAGE_LEVEL_LOADED = 1, LJ_STAGE_GIVING_UP = 255 };
enum { LJ_REFUSE_FAILED = 1, LJ_REFUSE_FORMAT };
enum { LJ_NOBODY = 255 };

#define LJ_CHUNK_SIZE         1000      // one piece and the transport's header fit a datagram
#define LJ_WINDOW             400       // pieces on their way at once; the transport holds 512

// How long, in milliseconds, before ...
#define LJ_INPUT_TIMEOUT      5000      // ... a player the match waits for is taken out of it
#define LJ_BARRIER_TIMEOUT    30000     // ... the same for a player who does not come to a barrier
#define LJ_ANNOUNCE_TIMEOUT   12000     // ... a newcomer that does not answer is forgotten
#define LJ_ANNOUNCE_TURN      3000      // ... a newcomer that does not answer yet lets the next one go first
#define LJ_NEWCOMER_READY     10000     // ... a newcomer that was sent the match and does not come to the barrier is taken out
#define LJ_PREPARE_TIMEOUT    120000    // ... the same for one that does not get its level loaded
#define LJ_PREPARE_SILENT     20000     // ... or that says nothing for this long while it should be loading
#define LJ_FREEZE_TIMEOUT     8000      // ... a player that does not answer FREEZE is taken out
#define LJ_FREEZE_SILENT      2000      // ... the same when its input had stopped coming before
#define LJ_STREAM_TIMEOUT     5000      // ... a newcomer that takes no more pieces is forgotten
#define LJ_JOINER_TIMEOUT     40000     // ... a newcomer gives up on a host that says nothing
#define LJ_KEEPALIVE          2000      // ... the host tells a waiting newcomer that it is still wanted
#define LJ_RETRY              3000      // ... the host tries again after it could not write the match down
#define LJ_RETRIES            10        // (that many times)
#define LJ_SCREEN_TIME        10000     // ... a screen between two levels goes on without a key
#define LJ_HOST_SILENT        20000     // ... a player gives up on a host whose input packets have stopped
#define LJ_HOST_BARRIER       60000     // ... the same for a host that does not come to a barrier

extern SWBOOL NewGame, ExitLevel, QuitFlag, ready2send, CommEnabled, NetBroadcastMode, FinishedLevel;
extern uint8_t CommPlayers;
extern int16_t OrigCommPlayers;
extern unsigned int movefifoplc, movefifosendplc;
extern int MovesPerPacket;
extern int ototalclock;
extern int GameVersion;
extern short Level, Skill;
extern char UserMapName[80];
extern char LevelName[20];
extern char CacheLastLevel[32];
extern USER puser[MAX_SW_PLAYERS_REG];
extern SWBOOL AutoNet;

void InitLevel(void);
void PlayerSpawnPosition(PLAYERp pp);
void DoSpawnTeleporterEffect(SPRITEp sp);
void DoPlayerBeginRun(PLAYERp pp);
void DoPlayerDivePalette(PLAYERp pp);
void DoPlayerNightVisionPalette(PLAYERp pp);
void DrawLoadLevelScreen(void);

// --- options, and what every computer of the match knows -------------------
static int s_lateJoin;          // this match takes players while it runs
static int s_startNow;          // host: start alone

// --- host: the players -----------------------------------------------------
static uint8_t  s_dead[MAX_SW_PLAYERS_REG];     // write a "quit" for this player
static uint8_t  s_left[MAX_SW_PLAYERS_REG];     // its "quit" has run; free the place
static nnb_silence_t s_heard;                   // when each player's input last came (glue/nnblatejoin.h)
static int      s_inputTimeout = LJ_INPUT_TIMEOUT;

// --- host: the newcomer ----------------------------------------------------
// The order of the steps, their times and the giving up are the ones every
// game shares (glue/nnblatejoin.h: NNB_JoinHostService); s_join.slot is the
// newcomer's place, -1: none.
static nnb_joinhost_t s_join = { NNB_ADMIT_IDLE, -1 };
#define s_hSlot (s_join.slot)
static int      s_hHeard;           // it has said HELLO
static uint32_t s_hHeardMs;         // when it last did
static int      s_hReadyLevel;      // the level count it has loaded, or -1
static int      s_hSentLevel;       // the level count it was told, or -1
static int      s_hRefuse;          // giving it up: the reason to tell it (LJ_REFUSE_*), 0: none
static const char *s_hWhy;          // why it is given up
static uint32_t s_seenMs[MAX_SW_PLAYERS_REG];   // when a newcomer was first seen in this place (0: none)
static uint32_t s_turnMs[MAX_SW_PLAYERS_REG];   // when it last had its turn at being asked
static int      s_newcomerSlot = -1;            // just taken in; awaited at the barrier
static int      s_hFailures;        // times the match could not be written down for it
static int      s_hRetrying;        // the match could not be written down for it ...
static uint32_t s_hRetryFrom;       // ... at this time: try again LJ_RETRY later
static int      s_hColor, s_hAutoRun;
static char     s_hName[32];
static uint8_t  s_levelCount;       // counts level starts on the host
// Stopping the match for a newcomer: the freeze record every game shares
// (glue/nnblatejoin.h). The host asks every player to stop; each answers with
// the freeze's number; the tick is named once all have (the last one
// everybody's input is here for).
static nnb_freeze_t s_freeze = { NNB_FREEZE_LATER };

// --- everybody -------------------------------------------------------------
static int      s_frozen;           // the host has stopped the match
static int      s_goPending;        // GO has arrived and has not been acted on
static int      s_enteredLate;

// [slot 1][tick 4][mask 2][colour 1][auto run 1][name 32]. The build check,
// size and CRC of the match the newcomer was sent are in the state itself.
struct LjGo
{
    int      slot;                  // the player to take in, or LJ_NOBODY
    uint32_t tick;                  // run to this tick first
    uint32_t mask;                  // the players of the match after that
    int      color, autoRun;
    char     name[32];
    // [no stop 1], and to the newcomer then every other player's input of
    // the tick before <tick> [SW_PACKET each, in the order of the places].
    int      noStop;                // the match does not stop: see HostTakeInNoStop
    SW_PACKET base[MAX_SW_PLAYERS_REG];
};
static LjGo s_go;

// Taking a newcomer in while the match runs (async, since 1.0.60): the host
// names the tick it makes next and says GO at once; from that tick on its
// tick inputs carry the newcomer's (SW_NetStartSlotInputs). Right before that
// tick runs, the host writes the match down and sends it to the newcomer,
// and every computer takes the newcomer in (SW_NetBeforeTick). Nobody waits:
// up to 1.0.59 every player stopped, answered, and met the others at a
// barrier, and the count of ticks began again, a quarter of a second or more
// that the match stood still for everybody. The newcomer loads the match of
// that tick and runs the ticks since from the host's tick inputs, which it
// kept meanwhile. (A lockstep match still stops.)
static LjGo s_admit = { LJ_NOBODY };
static void StreamFloor(int32_t tick);

// --- the newcomer ----------------------------------------------------------
static int      s_joiner;           // announced, and not in the match yet
static int      s_jRefused;
static int      s_jLevelPending;    // LEVEL has arrived and has not been acted on
static int      s_jLevelCount = -1, s_jLevel, s_jSkill;
static gNET     s_jNet;
static uint32_t s_jHeardMs;         // when the host last said anything about the join
static nnb_chunkin_t s_jIn;         // the pieces of the match, put together (glue/nnblatejoin.h)
static const char *s_jStatus = "";

void SW_NetSetLateJoin(int on)   { s_lateJoin = on; }
void SW_NetSetStartNow(int on)   { s_startNow = on; if (on) s_lateJoin = 1; }
int  SW_NetLateJoinEnabled(void) { return s_lateJoin; }
int  SW_NetStartNow(void)        { return s_startNow; }
int  SW_NetFrozen(void)          { return s_frozen; }

// For the log when the match has stood still: what it waits for.
void SW_NetDescribeStall(char *out, size_t size)
{
    int i;
    size_t len = snprintf(out, size, "frozen %d, newcomer slot %d step %d, input ends:", s_frozen, s_join.slot, s_join.phase);
    TRAVERSE_CONNECT(i)
        if (len < size)
            len += snprintf(out + len, size - len, " %d:%u%s%s%s", i, Player[i].movefifoend, Net_InStream(i) ? "" : "(not in stream)",
                            s_dead[i] ? "(dead)" : "", s_left[i] ? "(left)" : "");
}
int  SW_NetIsLateJoiner(void)    { return s_joiner; }
int  SW_NetSlotDead(int pnum)    { return (unsigned)pnum < MAX_SW_PLAYERS_REG && s_dead[pnum]; }

int SW_NetScreenTimeUp(uint32_t startMs)
{
    return s_lateJoin && CommEnabled && timerGetTicks() - startMs > LJ_SCREEN_TIME;
}

int SW_NetEnteredLate(void)
{
    int const was = s_enteredLate;
    s_enteredLate = 0;
    return was;
}

static int IsHost(void) { return myconnectindex == connecthead; }

static int InPlayerList(int pnum)
{
    int i;
    TRAVERSE_CONNECT(i)
        if (i == pnum) return 1;
    return 0;
}

static uint32_t PlayerListMask(void)
{
    int i;
    uint32_t mask = 0;
    TRAVERSE_CONNECT(i)
        mask |= 1u << i;
    return mask;
}

static void SetPlayerList(uint32_t mask)
{
    CommPlayers = mmulti_connectlist_set(mask, MAX_SW_PLAYERS_REG);
}

// Frees a place at the transport, for whoever connects next.
static void FreePlace(int slot)
{
    mmulti_dropslot(slot);
    s_seenMs[slot] = s_turnMs[slot] = 0;
}

// ---------------------------------------------------------------------------
// Start-up.
// ---------------------------------------------------------------------------

// A request to connect has come from the address that holds this place.
//
// It is either the same request once more (a player keeps asking, four times a
// second, until the host's answer has reached it: on a slow line a second and
// a third request are on their way before that), or the game on that computer
// was started anew.  The first only wants the answer again.  For the second
// the place has to be freed first: its stream of packets belongs to the
// program that is gone.  mmulti gives no answer then (return 1), and the next
// request finds the place free.
//
// Told apart by time: the repeats come within moments of the first request.
#define LJ_HANDSHAKE_REPEATS 3000
static int ReconnectNotify(int slot)
{
    if ((unsigned)slot >= MAX_SW_PLAYERS_REG)
        return 1;

    if (InPlayerList(slot) || Net_InStream(slot))
    {
        // A player of the match (it has been one for longer than a
        // handshake takes: it got the whole match sent first).
        if (!s_dead[slot] && !s_left[slot])
        {
            LOG_F(INFO, "Player %d (%s) is connecting again; taking the old one out of the match", slot, Player[slot].PlayerName);
            s_dead[slot] = 1;
        }
        return 1;
    }

    // Somebody who has connected and is not a player yet.
    if (!s_seenMs[slot] || timerGetTicks() - s_seenMs[slot] < LJ_HANDSHAKE_REPEATS)
        return 0;

    if (slot == s_hSlot)
        NNB_JoinHostAbort(&s_join, "it went away or connected again");
    else
        FreePlace(slot);
    return 1;
}

void SW_NetBeforeConnect(void)
{
    char const *const timeout = Bgetenv("NNB_SW_NETTIMEOUT");
    if (timeout && atoi(timeout) >= 500)
        s_inputTimeout = atoi(timeout);

    if (!s_lateJoin)
        return;

    if (networkmode != MMULTI_MODE_MS)
    {
        LOG_F(WARNING, "--latejoin and --startnow need master/slave mode (/n0); a peer-to-peer match starts when everyone is here");
        s_lateJoin = s_startNow = 0;
        return;
    }

    if (!IsHost())
    {
        // The options are the host's; a player learns from the host whether
        // its match can be joined late.
        s_lateJoin = s_startNow = 0;
        return;
    }

    mmulti_allowlatejoin(s_startNow ? 1 : 2);
    LOG_F(INFO, "This match can be joined while it runs; it starts %s",
          s_startNow ? "at once" : "when one other player is here");
}

void SW_NetAfterConnect(void)
{
    if (!s_lateJoin && IsHost() && numplayers > 1)
        mmulti_setclosed(1);
    if (!s_lateJoin || !IsHost() || numplayers < 2)
        return;

    mmulti_setcallbacks(NULL, NULL, ReconnectNotify);

    // The players of the match.  With --startnow that is the host alone,
    // whoever else has connected by now: one way in for everybody.
    uint32_t mask = 1u << myconnectindex;
    if (!s_startNow)
        for (int i = 0; i < numplayers; i++)
            if (mmulti_slotconnected(i))
                mask |= 1u << i;
    SetPlayerList(mask);

    uint8_t pkt[4];
    nnb_writer_t w = NNB_Writer(pkt, sizeof(pkt));
    NNB_Put8(&w, PACKET_TYPE_LATEJOIN);
    NNB_Put8(&w, LJ_ROSTER);
    NNB_Put16(&w, mask);
    for (int i = connectpoint2[connecthead]; i >= 0; i = connectpoint2[i])
        mmulti_sendpacket(i, pkt, w.len);

    bool const dedicated = SW_ScoreHostHeadless();
    LOG_F(INFO, "Match starts with %d player(s); %d place(s) in all", NNB_PlayableSlots(CommPlayers, dedicated),
          NNB_PlayableSlots(numplayers, dedicated));
}

void SW_NetLevelStarted(void)
{
    s_levelCount++;
    s_goPending = 0;
    SW_NetInputEpochStarted();   // (loading the level took its time)
}

void SW_NetInputEpochStarted(void)
{
    uint32_t const now = timerGetTicks();
    for (int i = 0; i < MAX_SW_PLAYERS_REG; i++)
        NNB_SilenceHeard(&s_heard, i, now);
    s_frozen = 0;
}

uint32_t SW_NetHostSilentMs(void)
{
    if (!CommEnabled || NetBroadcastMode || IsHost() || !ready2send || numplayers < 2)
        return 0;
    return NNB_SilenceFor(&s_heard, connecthead, timerGetTicks());
}

void SW_NetHeardInput(int pnum)
{
    if ((unsigned)pnum < MAX_SW_PLAYERS_REG)
        NNB_SilenceHeard(&s_heard, pnum, timerGetTicks());
}

// A player: the host has gone, or has given this player up without this
// player learning of it (the word is in a packet that then never comes).
static void PlayerLostHost(const char *when)
{
    LOG_F(ERROR, "Nothing from the host for too long (%s); leaving the match", when);
    QuitFlag = TRUE;
    ready2send = 0;
}

// ---------------------------------------------------------------------------
// Leaving.
// ---------------------------------------------------------------------------

void SW_NetPlayerLeft(int pnum)
{
    if ((unsigned)pnum >= MAX_SW_PLAYERS_REG)
        return;
    LOG_F(INFO, "%s left the match (player %d)", Player[pnum].PlayerName, pnum);
    if (s_lateJoin && IsHost() && pnum != myconnectindex)
        s_left[pnum] = 1;   // the place is freed in HostWatchPlayers()
}

void SW_NetDroppedByHost(void)
{
    LOG_F(ERROR, "The host took this player out of the match: it had no word from here for too long");
    adduserquote("The host dropped you from the match.");
    QuitFlag = TRUE;
    ready2send = 0;
}

static void HostGiveUpOn(int pnum, const char *why)
{
    if (s_dead[pnum])
        return;
    s_dead[pnum] = 1;
    LOG_F(INFO, "Player %d (%s) %s; taking it out of the match", pnum, Player[pnum].PlayerName, why);
}

int SW_NetBarrierGiveUp(int pnum, uint32_t waited, bool endOfRound)
{
    if (s_lateJoin && !IsHost() && pnum == connecthead && !QuitFlag
        && waited > LJ_HOST_BARRIER)
    {
        PlayerLostHost("it did not get ready");
        return 0;
    }

    if (!s_lateJoin || !IsHost() || (unsigned)pnum >= MAX_SW_PLAYERS_REG)
        return 0;
    if (s_dead[pnum])
        return 1;
    if (mmulti_slotgone(pnum))
    {
        HostGiveUpOn(pnum, "closed its connection");
        return 1;
    }
    // A newcomer has the match already and only has to read it; everybody
    // else stands still until it has.
    if (waited > (pnum == s_newcomerSlot ? LJ_NEWCOMER_READY : LJ_BARRIER_TIMEOUT)
        || (endOfRound && mmulti_barriersilent(pnum, waited, s_inputTimeout)))
    {
        HostGiveUpOn(pnum, "did not get ready in time");
        return 1;
    }
    return 0;
}

// Host, every pass of the game loop.
static void HostWatchPlayers(void)
{
    uint32_t const now = timerGetTicks();

    for (int i = 0; i < numplayers && i < MAX_SW_PLAYERS_REG; i++)
    {
        if (i == myconnectindex)
            continue;

        // Its "quit" has run here and has gone out to the others: the place
        // can be taken again.
        if (s_left[i] && !InPlayerList(i) && !Net_InStream(i))
        {
            FreePlace(i);
            s_left[i] = s_dead[i] = 0;
            continue;
        }

        if (!InPlayerList(i) || s_dead[i] || s_left[i])
            continue;

        if (mmulti_slotgone(i))
            HostGiveUpOn(i, "closed its connection");
        // While the match is stopped nobody sends input; HostJoinMachine()
        // waits for the answers to FREEZE instead.
        else if (!s_frozen && Net_InStream(i) && Player[i].movefifoend <= movefifosendplc
                 && NNB_SilenceFor(&s_heard, i, now) > (uint32_t)s_inputTimeout)
            HostGiveUpOn(i, "sends no input");
    }
}

// ---------------------------------------------------------------------------
// A new player in the match.  Runs on every computer at the same tick, with
// the match in the same state, and has to leave it in the same state: nothing
// here may depend on which computer it runs on.
// ---------------------------------------------------------------------------
// A player's simulation state and its network queue live in the same
// structure. Spawning its body or loading a snapshot must not discard
// inputs which are already queued on this machine.
struct SlotInputs
{
    SW_PACKET fifo[MOVEFIFOSIZ];
    unsigned int end;

    void save(int slot)
    {
        memcpy(fifo, Player[slot].inputfifo, sizeof(fifo));
        end = Player[slot].movefifoend;
    }

    void restore(int slot) const
    {
        memcpy(Player[slot].inputfifo, fifo, sizeof(fifo));
        Player[slot].movefifoend = end;
    }
};

static void SW_NetAdmitPlayer(int slot, const char *name, int color, int autoRun)
{
    PLAYERp const pp = Player + slot;
    short i, nexti;

    // What a player who had this place earlier in the level left behind: its
    // body (kept, see RespawnSprite), its twin under water, its weapons on
    // screen.
    if (!SW_NetResyncRerun())
        SW_ForgetPlayerSkin(slot);
    short const oldBody = headspritestat[STAT_PLAYER0 + slot];
    TRAVERSE_SPRITE_STAT(headspritestat[STAT_PLAYER_UNDER0 + slot], i, nexti)
        KillSprite(i);
    pClearSpriteList(pp);

    int const ready = Player[connecthead].playerreadyflag;
    memset(pp, 0, sizeof(*pp));
    INITLIST(&pp->PanelSpriteList);
    pp->playerreadyflag = ready;        // has been to as many barriers as the host
    pp->PlayerVersion = GameVersion;
    memset(&puser[slot], 0, sizeof(puser[slot]));

    // As InitAllPlayers() does for everybody when a level starts.
    pp->q16horiz = pp->oq16horiz = pp->camq16horiz = pp->q16horizbase = fix16_from_int(100);
    pp->climb_ndx = 10;
    pp->Killer = -1;
    pp->ceiling_dist = PLAYER_RUN_CEILING_DIST;
    pp->floor_dist = PLAYER_RUN_FLOOR_DIST;
    pp->DoPlayerAction = DoPlayerBeginRun;
    pp->KeyPressFlags = 0xFFFFFFFF;
    memcpy(&pp->temp_pal[0], &palette_data[0][0], 768);

    // Into the list of players, which is kept in the order of the places.
    if (!InPlayerList(slot))
    {
        SetPlayerList(PlayerListMask() | (1u << slot));
    }

    // Where.  In a deathmatch, one of the starts picked with the game's own
    // random numbers, as after a death; otherwise the next start not yet used.
    if (gNet.MultiGameType == MULTI_GAME_COMMBAT || gNet.MultiGameType == MULTI_GAME_AI_BOTS)
    {
        memset(pp->HasKey, 0xFFFF, sizeof(pp->HasKey));
        SET(pp->Flags, PF_DEAD);
        PlayerSpawnPosition(pp);
        RESET(pp->Flags, PF_DEAD);
    }
    else
        PlayerSpawnPosition(pp);
    pp->lastcursectnum = pp->cursectnum;

    // The body, with what a player has at the start of a new game.
    SWBOOL const wasNewGame = NewGame;
    NewGame = TRUE;
    if (oldBody >= 0)
        InitPlayerSpriteOver(pp, oldBody);
    else
        InitPlayerSprite(pp);
    NewGame = wasNewGame;
    PlayerUpdateWeapon(pp, User[pp->PlayerSprite]->WeaponNum);

    // The rules of the match, and the player's own choices.
    if (gNet.AutoAim)
        SET(pp->Flags, PF_AUTO_AIM);
    if (autoRun)
        SET(pp->Flags, PF_LOCK_RUN);
    Bstrncpyz(pp->PlayerName, name, sizeof(pp->PlayerName));
    pp->TeamColor = (unsigned char)clamp(color, 0, 7);
    pp->SpriteP->pal = PALETTE_PLAYER0 + pp->TeamColor;
    User[pp->PlayerSprite]->spal = pp->SpriteP->pal;

    DoSpawnTeleporterEffect(pp->SpriteP);
    PlaySound(DIGI_TELEPORT, &pp->posx, &pp->posy, &pp->posz, v3df_none);

    LOG_F(INFO, "%s joined the match in progress (player %d)", pp->PlayerName, slot);
    if (slot != myconnectindex)
    {
        sprintf(ds, "%s has joined the game.", pp->PlayerName);
        adduserquote(ds);
    }
}

// ---------------------------------------------------------------------------
// Stopping the match at a tick, and starting it again.
// ---------------------------------------------------------------------------

// Runs the match to <tick>.  All the input for it is here: the host only names
// a tick it has sent the input for.  Returns 0 when the level or the game
// ended on the way.
static int RunToTick(uint32_t tick)
{
    while (movefifoplc < tick)
    {
        int i;
        TRAVERSE_CONNECT(i)
        {
            // Async player: our own input for the tick is the host's, in its
            // tick inputs; ours may have stopped short of the stop.
            if (i == myconnectindex && gNet.Async && !NetBroadcastMode && myconnectindex != connecthead)
                continue;
            if (Player[i].movefifoend <= movefifoplc)
            {
                LOG_F(ERROR, "Late join: no input from player %d for tick %u (stop is at %u)", i, movefifoplc, tick);
                return 1;
            }
        }

        domovethings();

        if (QuitFlag || ExitLevel)
            return 0;
    }
    return 1;
}

// The count of ticks starts at 0 again, with empty input queues on every
// computer.  Input that was sent and never run (a player's last moments before
// the stop) is gone with them.
static void StartInputAgain(void)
{
    InitNetVars();
    InitPrediction(&Player[myconnectindex]);
}

static void MeetAndGoOn(void)
{
    waitforeverybody();
    s_frozen = 0;
    ototalclock = (int32_t) totalclock;
    SW_NetInputEpochStarted();
}

int SW_NetDrainWindow(void)
{
    return mmulti_drainoutput(LJ_WINDOW, LJ_STREAM_TIMEOUT, NULL);
}

// ---------------------------------------------------------------------------
// Host: taking a newcomer in.
// ---------------------------------------------------------------------------

// A late-join message of kind <what>, its fields written after it.
static nnb_writer_t LjBegin(uint8_t *pkt, int cap, int what)
{
    nnb_writer_t w = NNB_Writer(pkt, cap);
    NNB_Put8(&w, PACKET_TYPE_LATEJOIN);
    NNB_Put8(&w, what);
    return w;
}

static void HostForgetNewcomer(int slot, const char *why, int refuse)
{
    LOG_F(WARNING, "Late join: giving up on the player in slot %d: %s", slot, why);
    if (refuse)
    {
        // Let the word arrive before the place is cut off: wait, for a
        // moment, until it has been acknowledged.
        uint8_t pkt[3];
        nnb_writer_t w = LjBegin(pkt, sizeof(pkt), LJ_REFUSE);
        NNB_Put8(&w, refuse);
        mmulti_sendpacket(slot, pkt, w.len);
        uint32_t const start = timerGetTicks();
        do
        {
            int other;
            mmulti_getpacket(&other, NULL);
            handleevents();
        }
        while (mmulti_getoutputcirclesize() > 0 && timerGetTicks() - start < 400);
    }
    mmulti_setextraslot(-1);
    FreePlace(slot);
}

static void HostSendLevel(void)
{
    uint8_t pkt[2 + 1 + 2 + 1 + sizeof(gNET)];
    nnb_writer_t w = LjBegin(pkt, sizeof(pkt), LJ_LEVEL);
    NNB_Put8(&w, s_levelCount);
    NNB_Put16(&w, (uint16_t)Level);
    NNB_Put8(&w, (uint8_t)(int8_t)Skill);
    NNB_PutBytes(&w, &gNet, sizeof(gNET));    // the rules, as the structure holds them
    mmulti_sendpacket(s_hSlot, pkt, w.len);
    s_hSentLevel = s_levelCount;
    s_join.since = timerGetTicks();     // it has the whole time again to load it
}

static void HostSendGo(const LjGo &go, int toNewcomer)
{
    uint8_t pkt[64 + MAX_SW_PLAYERS_REG * sizeof(SW_PACKET)];
    nnb_writer_t w = LjBegin(pkt, sizeof(pkt), LJ_GO);
    NNB_Put8(&w, go.slot);
    NNB_Put32(&w, go.tick);
    NNB_Put16(&w, (uint16_t)go.mask);
    NNB_Put8(&w, go.color);
    NNB_Put8(&w, go.autoRun);
    NNB_PutBytes(&w, go.name, 32);
    NNB_Put8(&w, go.noStop);
    if (toNewcomer && go.noStop)
        for (int p = 0; p < MAX_SW_PLAYERS_REG; p++)
            if ((go.mask & (1u << p)) && p != go.slot)
                NNB_PutBytes(&w, &Player[p].inputfifo[(go.tick - 1) & (MOVEFIFOSIZ - 1)], sizeof(SW_PACKET));

    if (toNewcomer)
        mmulti_sendpacket(go.slot, pkt, w.len);
    else
        netbroadcastpacket(pkt, w.len);
}

// Sends the match as it stands to the newcomer: one state container
// (glue/nnbstate.h) of the game's format, at the stop's tick, packed, its one
// section SAVE the saved game in memory. Returns 1 when it was sent, 0 when
// the newcomer stopped taking it, -1 when the match could not be written down.
static int HostSendMatch(const LjGo &go, bool waitAll = true)
{
    size_t rawSize = 0;
    uint8_t *const raw = SW_SaveNetSnapshot(&rawSize);
    if (!raw)
    {
        LOG_F(ERROR, "Late join: the match could not be written down");
        return -1;
    }

    nnb_statewriter_t sw;
    NNB_StateBegin(&sw);
    NNB_StateAdd(&sw, "SAVE", raw, (int32_t)rawSize);
    Xfree(raw);
    // Where every player was in the ticks before (lag compensation), for a
    // newcomer that comes in without the match stopping: a shot in its first
    // ticks is tried against those places on every machine, its own as well.
    if (go.noStop)
    {
        size_t rewindSize = 0;
        void const *const rewind = Net_RewindKept(&rewindSize);
        if (rewindSize)
            NNB_StateAdd(&sw, "RWND", rewind, (int32_t)rewindSize);
    }
    int32_t stateSize = 0;
    uint8_t *const state = NNB_StateFinish(&sw, NNB_GAME_SW, SW_NetSnapshotFormat(), go.tick, true, &stateSize);
    if (!state)
        return -1;

    int const pieces = (stateSize + LJ_CHUNK_SIZE - 1) / LJ_CHUNK_SIZE;
    uint8_t const head[2] = { PACKET_TYPE_LATEJOIN, LJ_CHUNK };
    int ok = NNB_ChunkSend(head, 2, state, stateSize, LJ_CHUNK_SIZE,
                           [&go](const uint8_t *pkt, int len) { mmulti_sendpacket(go.slot, (unsigned char *)pkt, len); },
                           [] { return SW_NetDrainWindow() != 0; });
    free(state);

    // Wait until the newcomer has all of it.  The others are told to take the
    // new player in only then: a newcomer that went away while the match was
    // on its way must not become a player they then stand waiting for.
    // (Not when the match does not stop: nobody waits for it then.)
    if (ok && waitAll)
        ok = mmulti_drainoutput(0, LJ_STREAM_TIMEOUT, NULL);

    if (ok)
        LOG_F(INFO, "Late join: sent the match to slot %d (%d bytes, %d packed, %d pieces)",
              go.slot, (int)rawSize, (int)stateSize, pieces);
    return ok;
}

static void HostBeginFreeze(void)
{
    PLAYERp const pp = Player + myconnectindex;

    s_frozen = 1;

    // A packet holds MovesPerPacket ticks of the same input: end on a whole one.
    while (pp->movefifoend & (MovesPerPacket - 1))
    {
        memcpy(&pp->inputfifo[pp->movefifoend & (MOVEFIFOSIZ - 1)],
               &pp->inputfifo[(pp->movefifoend - 1) & (MOVEFIFOSIZ - 1)], sizeof(SW_PACKET));
        pp->movefifoend++;
    }

    {
        int i;
        uint32_t need = 0;
        TRAVERSE_CONNECT(i)
            if (i != myconnectindex && !s_dead[i] && Net_InStream(i))
                need |= 1u << i;
        NNB_FreezeStart(&s_freeze, NNB_FREEZE_LATER, need);
    }

    uint8_t pkt[3];
    nnb_writer_t w = LjBegin(pkt, sizeof(pkt), LJ_FREEZE);
    NNB_Put8(&w, s_freeze.number);
    netbroadcastpacket(pkt, w.len);
}

// Every player has stopped: bring the match to one tick everywhere, send it to
// the newcomer, and go on together. Returns NNB_FINISH_*.
static int HostFinishFreeze(void)
{
    int i;
    int const slot = s_hSlot;

    // The last tick everybody's input is here for.
    uint32_t tick = Player[myconnectindex].movefifoend;
    TRAVERSE_CONNECT(i)
        if (Net_InStream(i) && !s_dead[i])
            tick = min(tick, (uint32_t)Player[i].movefifoend);

    Net_MasterSendInputs();
    if (movefifosendplc != tick)
    {
        // (A player given up on is written out of the stream on the way, and
        // may have held the count back or let it run on.)
        tick = movefifosendplc;
    }

    NNB_FreezeName(&s_freeze, (int32_t)tick);
    LOG_F(INFO, "Late join: the match stops at tick %d for the player in slot %d", s_freeze.tick, slot);
    NNB_FreezeStop(&s_freeze);      // every player has stopped; the match is run to that tick below

    LjGo go = {};
    go.slot = LJ_NOBODY;
    go.tick = tick;

    if (!RunToTick(tick))
    {
        // The level ended on the way.  The others must run to the same tick to
        // see it end; the newcomer is told about the next level when it runs.
        go.mask = PlayerListMask();
        HostSendGo(go, 0);
        return NNB_FINISH_AGAIN;
    }

    go.slot = slot;
    go.color = s_hColor;
    go.autoRun = s_hAutoRun;
    Bstrncpyz(go.name, s_hName, sizeof(go.name));

    int const sent = HostSendMatch(go);
    if (sent <= 0)
    {
        // Go on without the newcomer.
        go.slot = LJ_NOBODY;
        go.mask = PlayerListMask();
        HostSendGo(go, 0);
        int result = NNB_FINISH_FAILED;
        if (sent < 0 && ++s_hFailures < LJ_RETRIES)
        {
            // The game could not be written down as it stands now (a state
            // the save tables do not know).  It may be possible in a moment.
            s_hRetrying = 1;
            s_hRetryFrom = timerGetTicks();
            result = NNB_FINISH_AGAIN;
        }
        else
        {
            s_hWhy = sent < 0 ? "the match cannot be written down" : "the match did not reach it";
            s_hRefuse = LJ_REFUSE_FAILED;
        }
        StartInputAgain();
        MeetAndGoOn();
        return result;
    }

    go.mask = PlayerListMask() | (1u << slot);
    HostSendGo(go, 1);      // behind the pieces, on the same ordered channel
    HostSendGo(go, 0);      // to the players (the newcomer is not in the list yet)

    SW_NetAdmitPlayer(slot, go.name, go.color, go.autoRun);
    mmulti_setextraslot(-1);    // in the list now: mmulti serves it like the others
    s_dead[slot] = s_left[slot] = 0;
    s_seenMs[slot] = s_turnMs[slot] = 0;

    StartInputAgain();
    s_newcomerSlot = slot;
    MeetAndGoOn();
    s_newcomerSlot = -1;
    return NNB_FINISH_IN;
}

// Async: the newcomer comes in at the next tick the host makes, and nobody
// stops (s_admit). Returns NNB_FINISH_*.
static int HostTakeInNoStop(void)
{
    int const slot = s_hSlot;
    LjGo go = {};
    go.slot = slot;
    go.tick = movefifosendplc;      // (a whole packet's ticks are sent at a time: the next packet's first)
    go.mask = PlayerListMask() | (1u << slot);
    go.color = s_hColor;
    go.autoRun = s_hAutoRun;
    go.noStop = 1;
    Bstrncpyz(go.name, s_hName, sizeof(go.name));

    HostSendGo(go, 1);      // with every player's input of the tick before
    HostSendGo(go, 0);      // to the players (the newcomer is not in the list yet)
    SW_NetStartSlotInputs(slot, go.tick);
    s_admit = go;
    s_dead[slot] = s_left[slot] = 0;
    // Its first input comes once it has the match and has loaded it: the
    // time to wait for a player that has gone quiet starts then.
    NNB_SilenceHeard(&s_heard, slot, timerGetTicks());
    SW_StreamHeard(slot, 1);   // (nothing streamed to it before its own input)
    LOG_F(INFO, "Late join: slot %d comes in at tick %u; the match does not stop", slot, go.tick);
    return NNB_FINISH_IN;
}

// Every computer of the match, right before it runs a tick: a newcomer the
// match takes in without stopping comes in before the tick it was named for.
// (Again when that tick is run again from a state of before it: the state
// stream, state sync.) The host first writes the match down for it, as it
// stands before it is in, and sends it.
void SW_NetBeforeTick(void)
{
    if (s_admit.slot == LJ_NOBODY)
        return;
    if (movefifoplc > s_admit.tick + 64)
    {
        s_admit.slot = LJ_NOBODY;   // long in (a tick that far back is not run again)
        return;
    }
    if (movefifoplc < s_admit.tick || InPlayerList(s_admit.slot))
        return;
    if (movefifoplc > s_admit.tick)
    {
        // This game took the host's state of a later tick (it was far behind),
        // which holds the newcomer: it only goes into the list of players.
        LOG_F(WARNING, "Late join: player %d came in at tick %u, which this game went past (now %u)", s_admit.slot,
              s_admit.tick, (uint32_t)movefifoplc);
        SetPlayerList(PlayerListMask() | (1u << s_admit.slot));
        StreamFloor((int32_t)s_admit.tick);
        s_admit.slot = LJ_NOBODY;
        return;
    }
    int const slot = s_admit.slot;
    LjGo const admit = s_admit;
    if (IsHost())
    {
        // (No newcomer waits on this: it is sent, not waited for. One that
        // never gets it goes quiet and is let go as any player who does.)
        if (HostSendMatch(admit, false) <= 0)
            LOG_F(WARNING, "Late join: the match could not be sent to slot %d", slot);
        s_admit.slot = LJ_NOBODY;   // (the host runs no tick again)
    }
    // SW_NetStartSlotInputs has already started this stream. Clearing
    // its cursor would make the host synthesize every input since tick
    // zero and existing clients lose the newcomer's first packets.
    SlotInputs incoming;
    incoming.save(slot);
    SW_NetAdmitPlayer(slot, admit.name, admit.color, admit.autoRun);
    incoming.restore(slot);
    SW_SyncResetAt((int32_t)movefifoplc + MOVEFIFOSIZ);   // the checks of the match start again a while on, as after a restart
    StreamFloor((int32_t)admit.tick);   // no late state of before it (it has no newcomer in it)
    SW_DemoCut();       // (a demo being recorded: a key at this tick, the newcomer in it)
    if (IsHost())
    {
        mmulti_setextraslot(-1);    // in the list now: mmulti serves it like the others
        s_seenMs[slot] = s_turnMs[slot] = 0;
        NNB_SilenceHeard(&s_heard, slot, timerGetTicks());
    }
}

// Host, every pass of the game loop.
// Times in this file are milliseconds of a clock that started when the
// computer did (timerGetTicks), cut to 32 bits.  Only the time between two
// readings means anything: after 24.8 days of running, a reading is above
// 2^31 and wrongly negative as a signed number, and after 49.7 days it starts
// again at 0.  So no reading is ever compared with a fixed value such as 0.

// Is newcomer a's turn at being asked before b's?  The one that never had a
// turn first, then the one whose turn was longest ago.
static int TurnBefore(int a, int b)
{
    if (!s_turnMs[a] || !s_turnMs[b])
        return !s_turnMs[a] && s_turnMs[b];
    return (int32_t)(s_turnMs[a] - s_turnMs[b]) < 0;
}

// Is there a newcomer other than the one in <slot>, to let it have its turn?
static int OtherNewcomer(int slot)
{
    for (int i = 1; i < numplayers && i < MAX_SW_PLAYERS_REG; i++)
        if (i != slot && mmulti_slotconnected(i) && !InPlayerList(i) && !Net_InStream(i) && !s_left[i])
            return 1;
    return 0;
}

static void HostAnnounce(int slot)
{
    uint8_t pkt[6];
    nnb_writer_t w = LjBegin(pkt, sizeof(pkt), LJ_ANNOUNCE);
    NNB_Put32(&w, SW_NetSnapshotFormat());
    mmulti_sendpacket(slot, pkt, w.len);
}

// Shadow Warrior's steps of taking a newcomer in, in the order every game
// shares (glue/nnblatejoin.h).
struct SwJoinHost
{
    const char *why() { return s_hWhy ? s_hWhy : "it failed"; }

    // Whoever has connected and is not a player.  Of several, the one whose
    // turn is longest ago.
    int pick(uint32_t now)
    {
        if (s_admit.slot != LJ_NOBODY)
            return -1;      // one is on its way in (SW_NetBeforeTick)
        int pick = -1;
        for (int i = 1; i < numplayers && i < MAX_SW_PLAYERS_REG; i++)
        {
            if (!mmulti_slotconnected(i) || InPlayerList(i) || Net_InStream(i) || s_left[i])
                continue;

            if (!s_seenMs[i])
            {
                s_seenMs[i] = NNB_ActiveTimestamp(now);
                s_turnMs[i] = 0;
                char addr[80];
                mmulti_getslotaddrstr(i, addr, sizeof(addr));
                LOG_F(INFO, "Late join: a player is here for slot %d (%s)", i, addr);
            }
            else if (now - s_seenMs[i] > LJ_ANNOUNCE_TIMEOUT)
            {
                // Connected, and then never a word: it went away at once.
                LOG_F(WARNING, "Late join: giving up on the player in slot %d: it does not answer", i);
                FreePlace(i);
                continue;
            }

            if (pick < 0 || TurnBefore(i, pick))
                pick = i;
        }
        if (pick < 0)
            return -1;

        s_hHeard = 0;
        s_hReadyLevel = s_hSentLevel = -1;
        s_hFailures = 0;
        s_hRetrying = 0;
        s_hRefuse = 0;
        s_hWhy = NULL;
        s_dead[pick] = 0;
        s_turnMs[pick] = NNB_ActiveTimestamp(now);
        mmulti_setextraslot(pick);     // not in the list: have mmulti serve it all the same
        return pick;
    }

    void offer(int slot) { HostAnnounce(slot); }

    // Not a word yet after its turn: still starting, or gone.  mmulti serves
    // one such place at a time, so let another newcomer have its turn, if
    // there is one; this one's comes again (its answer, if it gives one
    // meanwhile, is kept for it).
    int answered(int slot, uint32_t ms)
    {
        if (s_hHeard)
            return 1;
        if (ms <= LJ_ANNOUNCE_TURN)
            return 0;
        if (OtherNewcomer(slot))
            return -1;
        if (timerGetTicks() - s_seenMs[slot] > LJ_ANNOUNCE_TIMEOUT)
        {
            s_hWhy = "it does not answer";
            return -2;
        }
        return 0;
    }

    // It is listening.  Files first (a user map), so that they are there when
    // it loads the level.
    void prepare(int slot)
    {
        Net_SendGameFiles(slot);
        HostSendLevel();
    }

    int prepared(int, uint32_t now)
    {
        if (s_hSentLevel != s_levelCount)
            HostSendLevel();            // the level has changed since it was told
        else if (s_hReadyLevel == s_levelCount && ready2send && !ExitLevel
                 && (!s_hRetrying || now - s_hRetryFrom >= LJ_RETRY))
            return 1;
        else if (now - s_hHeardMs > LJ_PREPARE_SILENT)
        {
            s_hWhy = "it has stopped answering";
            return -1;
        }
        return 0;
    }

    // Still wanted.  (Between two levels the host says nothing.)
    void keepAlive(int slot) { HostAnnounce(slot); }

    // Async: the match does not stop (HostTakeInNoStop).
    void freeze()
    {
        s_hRefuse = 0;
        if (!Net_Async())
            HostBeginFreeze();
    }

    int frozen(uint32_t ms)
    {
        if (Net_Async())
            return 1;
        int i, waiting = 0;
        TRAVERSE_CONNECT(i)
        {
            if (i == myconnectindex || s_dead[i] || !Net_InStream(i))
                NNB_FreezeExcuse(&s_freeze, i);
            if (i == myconnectindex || s_dead[i] || !Net_InStream(i) || NNB_FreezeHasAck(&s_freeze, i))
                continue;
            if (mmulti_slotgone(i))
                HostGiveUpOn(i, "closed its connection");
            else if (ms > LJ_FREEZE_TIMEOUT
                     || (ms > LJ_FREEZE_SILENT && NNB_SilenceFor(&s_heard, i, timerGetTicks()) > (uint32_t)s_inputTimeout))
                HostGiveUpOn(i, "does not answer");
            else
                waiting = 1;
        }
        return !waiting && NNB_FreezeAllAnswered(&s_freeze);
    }

    int finish(int) { return Net_Async() ? HostTakeInNoStop() : HostFinishFreeze(); }

    void forget(int slot, const char *why)
    {
        if (!why)
        {
            mmulti_setextraslot(-1);    // its turn comes again
            return;
        }
        HostForgetNewcomer(slot, why, s_hRefuse);
    }
};

static void HostJoinMachine(void)
{
    // A newcomer that does not get its level loaded (LJ_PREPARE_TIMEOUT) is
    // told so; the others it says nothing to.
    static nnb_joinlimits_t const limits = { 500, 0, LJ_KEEPALIVE, LJ_PREPARE_TIMEOUT, 0 };
    SwJoinHost game;
    uint32_t const now = timerGetTicks();
    if (s_join.phase == NNB_ADMIT_PREPARE && now - s_join.since > LJ_PREPARE_TIMEOUT)
        s_hRefuse = LJ_REFUSE_FAILED;
    NNB_JoinHostService(&s_join, game, limits, now);
}

// ---------------------------------------------------------------------------
// A player of the match: the host says GO.
// ---------------------------------------------------------------------------
static void PlayerGo(void)
{
    s_goPending = 0;

    if (!RunToTick(s_go.tick))
    {
        s_frozen = 0;   // the level ended; its end sorts out the rest
        return;
    }

    if (s_go.slot != LJ_NOBODY)
        SW_NetAdmitPlayer(s_go.slot, s_go.name, s_go.color, s_go.autoRun);

    if (PlayerListMask() != s_go.mask)
        LOG_F(ERROR, "Late join: the players here (%x) are not the host's (%x)", PlayerListMask(), s_go.mask);

    StartInputAgain();
    MeetAndGoOn();
}

// A match that has run no tick for 3 seconds says what it stands on, once:
// whose input has come how far, whether input is being taken at all, and the
// clocks that drive it.
static void StallWatch(void)
{
    static uint32_t since;
    static unsigned int at = UINT32_MAX;
    uint32_t const now = timerGetTicks();
    if (at != movefifoplc || ExitLevel)
    {
        at = movefifoplc;
        since = now;
        return;
    }
    if (!since || now - since <= 3000)
        return;
    since = 0;      // once for this stop
    char what[256];
    SW_NetDescribeStall(what, sizeof(what));
    LOG_F(WARNING, "The match has run no tick for 3 s at move %u: ready2send %d, totalclock %d, ototalclock %d, %s",
          movefifoplc, (int)ready2send, (int)totalclock, ototalclock, what);
}

void SW_NetService(void)
{
    if (!CommEnabled || NetBroadcastMode)
        return;

    StallWatch();

    if (!IsHost())
    {
        if (s_goPending)
            PlayerGo();
        else if (s_lateJoin && ready2send && NNB_SilenceFor(&s_heard, connecthead, timerGetTicks()) > LJ_HOST_SILENT)
            PlayerLostHost("no input packets");
        return;
    }

    if (!s_lateJoin)
        return;

    HostWatchPlayers();
    // UpdateInputs() sends the ticks that are complete, and stops being
    // reached when this computer has a hundred ticks of its own input waiting:
    // which is what happens while a player who has gone holds everything up.
    // The "quit" written for that player has to go out all the same.
    Net_MasterSendInputs();
    HostJoinMachine();
}

// ---------------------------------------------------------------------------
// Packets.
// ---------------------------------------------------------------------------
int SW_NetLateJoinPacket(int from, const uint8_t *pkt, int len)
{
    // [PACKET_TYPE_LATEJOIN][what], then the fields of <what>. A message too
    // short for its fields is left alone (r.ok false).
    nnb_reader_t r = NNB_Reader(pkt, len);
    NNB_Get8(&r);
    uint8_t const what = NNB_Get8(&r);
    if (!r.ok)
        return 0;

    int const host = IsHost();

    if (!host && from == connecthead)
        s_jHeardMs = timerGetTicks();

    switch (what)
    {
    case LJ_ROSTER:
    {
        uint16_t const mask = NNB_Get16(&r);
        if (host || from != connecthead || !r.ok)
            break;
        s_lateJoin = 1;
        SetPlayerList(mask);
        OrigCommPlayers = numplayers;
        // The roster precedes receipt of the host's spectator flag.
        LOG_F(INFO, "The host's match starts with %d connections and can be joined while it runs", (int)CommPlayers);
        break;
    }

    case LJ_ANNOUNCE:
    {
        uint32_t const format = NNB_Get32(&r);
        if (host || from != connecthead || !r.ok || s_joiner || ready2send)
            break;
        s_lateJoin = 1;
        s_joiner = 1;
        s_jStatus = "Waiting for the host";
        // Until it is taken in, this player and the host are all it knows of.
        SetPlayerList((1u << connecthead) | (1u << myconnectindex));
        OrigCommPlayers = numplayers;
        LOG_F(INFO, "Late join: the host's match is already running");
        if (format != SW_NetSnapshotFormat())
            s_jRefused = LJ_REFUSE_FORMAT;
        return 1;
    }

    case LJ_HELLO:
    {
        uint8_t const stage = NNB_Get8(&r), levelCount = NNB_Get8(&r);
        uint8_t const color = NNB_Get8(&r), autoRun = NNB_Get8(&r);
        char name[32];
        NNB_GetText(&r, name, sizeof(name));
        if (!host || from != s_hSlot || !r.ok)
            break;
        if (stage == LJ_STAGE_GIVING_UP)
        {
            NNB_JoinHostAbort(&s_join, "it went away or connected again");
            break;
        }
        s_hHeard = 1;
        s_hHeardMs = timerGetTicks();
        s_hReadyLevel = stage == LJ_STAGE_LEVEL_LOADED ? levelCount : -1;
        s_hColor = color;
        s_hAutoRun = autoRun;
        memcpy(s_hName, name, sizeof(s_hName));
        break;
    }

    case LJ_LEVEL:
    {
        uint8_t const levelCount = NNB_Get8(&r);
        int16_t const level = (int16_t)NNB_Get16(&r);
        int8_t const skill = (int8_t)NNB_Get8(&r);
        gNET net;
        NNB_GetBytes(&r, &net, sizeof(gNET));
        if (host || !s_joiner || from != connecthead || !r.ok)
            break;
        s_jLevelCount = levelCount;
        s_jLevel = level;
        s_jSkill = skill;
        s_jNet = net;
        s_jLevelPending = 1;
        return 1;
    }

    case LJ_FREEZE:
    {
        uint8_t const number = NNB_Get8(&r);
        if (host || s_joiner || from != connecthead || !r.ok)
            break;
        s_frozen = 1;
        uint8_t ack[3];
        nnb_writer_t w = LjBegin(ack, sizeof(ack), LJ_FREEZE_ACK);
        NNB_Put8(&w, number);
        netsendpacket(connecthead, ack, w.len);
        break;
    }

    case LJ_FREEZE_ACK:
    {
        uint8_t const number = NNB_Get8(&r);
        if (host && r.ok && (unsigned)from < MAX_SW_PLAYERS_REG)
            NNB_FreezeAck(&s_freeze, from, number);
        break;
    }

    case LJ_CHUNK:
    {
        if (host || !s_joiner || from != connecthead)
            break;
        int n;
        const uint8_t *const piece = NNB_GetRest(&r, &n);
        NNB_ChunkIn(&s_jIn, piece, n, LJ_CHUNK_SIZE, 65535);
        s_jStatus = "Receiving the match";
        // A match that did not stop: its last piece. What follows (the
        // state stream's first key, ...) is for the player this one is once
        // it is in: read it after that.
        if (s_goPending && s_go.noStop && NNB_ChunkInComplete(&s_jIn))
            return 1;
        break;
    }

    case LJ_GO:
    {
        LjGo go = {};
        go.slot = NNB_Get8(&r);
        go.tick = NNB_Get32(&r);
        go.mask = NNB_Get16(&r);
        go.color = NNB_Get8(&r);
        go.autoRun = NNB_Get8(&r);
        NNB_GetText(&r, go.name, sizeof(go.name));
        go.noStop = NNB_Get8(&r);
        if (host || from != connecthead || !r.ok)
            break;
        if (go.noStop && !s_joiner)
        {
            // A player of the match: the newcomer's input is in the host's
            // tick inputs from <tick> on, which come right behind this; it is
            // taken in right before that tick runs (SW_NetBeforeTick).
            if (go.slot == LJ_NOBODY || go.slot >= MAX_SW_PLAYERS_REG)
                break;
            SW_NetStartSlotInputs(go.slot, go.tick);
            s_admit = go;
            LOG_F(INFO, "Late join: player %d comes in at tick %u; the match does not stop", go.slot, go.tick);
            break;
        }
        if (go.noStop)
            for (int p = 0; p < MAX_SW_PLAYERS_REG; p++)
                if ((go.mask & (1u << p)) && p != go.slot)
                    NNB_GetBytes(&r, &go.base[p], sizeof(SW_PACKET));
        if (!r.ok)
            break;
        s_go = go;
        s_goPending = 1;
        return 1;   // what follows belongs to the match after the stop
    }

    case LJ_REFUSE:
    {
        uint8_t const reason = NNB_Get8(&r);
        if (host || !s_joiner || from != connecthead || !r.ok)
            break;
        s_jRefused = reason;
        return 1;
    }
    }

    return 0;
}

// ---------------------------------------------------------------------------
// The newcomer.
// ---------------------------------------------------------------------------

static void JoinerSay(int stage)
{
    uint8_t pkt[6 + 32];
    nnb_writer_t w = LjBegin(pkt, sizeof(pkt), LJ_HELLO);
    NNB_Put8(&w, stage);
    NNB_Put8(&w, s_jLevelCount);
    NNB_Put8(&w, gs.NetColor);
    NNB_Put8(&w, gs.AutoRun != 0);
    // (as InitNetPlayerOptions() names a player at a normal start)
    if (!CommPlayerName[0])
        sprintf(CommPlayerName, "PLAYER %d", myconnectindex + 1);
    Bstrupr(CommPlayerName);
    NNB_PutText(&w, CommPlayerName, 32);
    netsendpacket(connecthead, pkt, w.len);
}

static void JoinerDraw(void)
{
    DrawLoadLevelScreen();
    SW_DrawNetworkMapStatus(s_jLevelCount >= 0 ? s_jLevel : -1, 170, s_jStatus);
    videoNextPage();
}

static int JoinerFail(const char *why)
{
    LOG_F(ERROR, "Late join failed: %s", why);
    JoinerSay(LJ_STAGE_GIVING_UP);
    int other;
    mmulti_getpacket(&other, NULL);
    NNB_ChunkInFree(&s_jIn);
    SW_NetForgetHeldTicks();
    s_joiner = 0;
    return 0;
}

// The host said GO: read the match and step into it.
static int JoinerEnter(void)
{
    s_goPending = 0;

    if (s_go.slot != myconnectindex)
        return JoinerFail("the host let somebody else in");
    if (!NNB_ChunkInComplete(&s_jIn))
        return JoinerFail("the match arrived incomplete");

    // The container (glue/nnbstate.h) checks the host's build and game data,
    // the size and the CRC, and unpacks; its error says what was wrong.
    nnb_state_t state;
    bool const opened = NNB_StateOpen(&state, s_jIn.data, NNB_ChunkInSize(&s_jIn), NNB_GAME_SW, SW_NetSnapshotFormat());
    NNB_ChunkInFree(&s_jIn);
    if (!opened)
        return JoinerFail(state.error);
    int32_t saveSize = 0;
    const uint8_t *const save = NNB_StateFind(&state, "SAVE", &saveSize);
    if (!save || state.tick != s_go.tick)
    {
        NNB_StateFree(&state);
        return JoinerFail(save ? "the match is of another tick than the host's stop" : "the match is missing a part");
    }

    // The level is loaded; what is read now takes the place of all of it.
    int const failed = SW_LoadNetSnapshot(save, (size_t)saveSize);
    if (!failed && s_go.noStop)
    {
        int32_t rewindSize = 0;
        uint8_t const *const rewind = NNB_StateFind(&state, "RWND", &rewindSize);
        size_t mine = 0;
        void *const record = Net_RewindKept(&mine);
        if (rewind && mine && (size_t)rewindSize == mine)
            memcpy(record, rewind, mine);
    }
    NNB_StateFree(&state);
    if (failed)
        return JoinerFail("the match could not be read");

    // The match as it was read is the match at the stop, before this player
    // was in it.  Step in the way everybody else puts this player in.
    SW_NetAdmitPlayer(myconnectindex, s_go.name, s_go.color, s_go.autoRun);
    if (PlayerListMask() != s_go.mask)
        LOG_F(ERROR, "Late join: the players here (%x) are not the host's (%x)", PlayerListMask(), s_go.mask);

    // What only this computer knows about its own player.
    PLAYERp const pp = Player + myconnectindex;
    if (gs.MouseAimingOn)
        SET(pp->Flags, PF_MOUSE_AIMING_ON);
    screenpeek = myconnectindex;
    SetRedrawScreen(pp);
    DoPlayerDivePalette(pp);
    DoPlayerNightVisionPalette(pp);

    if (s_go.noStop)
    {
        // In at the tick the host named, as everybody else: the host's tick
        // inputs go on from there (those that came meanwhile are read now),
        // each player's against its input of the tick before, which came
        // with the GO; ours against zero. Our own inputs are numbered from
        // that tick too: the host files the n-th that comes from us in tick
        // tick+n (HostTakeInNoStop, NNB_AsyncArrived). Up to 1.0.59 our count
        // was set to the host's, and every input of ours went into the
        // match's ticks that many before its number, the one the prediction
        // played it in: every start, stop and turn ran early in the match.
        // The ticks since are run as our inputs come to them; the host's
        // report of how early those arrive moves our clock on
        // (NNB_AsyncClockUpdate). (Not by moving the input clock back here,
        // as the other games do: a player whose clock was moved so worked out
        // ticks of its own some seconds later, its random seed apart from the
        // host's, tests/statestream "sw clean". Shadow Warrior's drawing reads
        // that clock: it turns the security cameras by it, sprite tags of the
        // match, jsector.cpp; most likely that.)
        uint32_t const tick = s_go.tick;
        SW_NetInputsAt(tick);
        for (int p = 0; p < MAX_SW_PLAYERS_REG; p++)
            if ((s_go.mask & (1u << p)) && p != myconnectindex)
                Player[p].inputfifo[(tick - 1) & (MOVEFIFOSIZ - 1)] = s_go.base[p];
        SW_SyncResetAt((int32_t)tick + MOVEFIFOSIZ);
        StreamFloor((int32_t)tick);
        s_joiner = 0;       // one of the players from here on (the tick inputs are read, not kept)
        SW_NetReadHeldTicks();
        s_enteredLate = 1;
        s_frozen = 0;
        ready2send = 1;
        ototalclock = (int32_t)totalclock;
        LOG_F(INFO, "Late join: in the match as player %d at tick %u, level %d, %d player(s); the match did not stop (%u of its ticks to run)",
              myconnectindex, tick, (int)Level, NNB_PlayableSlots(CommPlayers, gNet.HostSpectates),
              Player[connecthead].movefifoend - tick);
        return 1;
    }

    StartInputAgain();
    s_joiner = 0;       // one of the players from here on
    s_enteredLate = 1;
    LOG_F(INFO, "Late join: in the match as player %d, level %d, %d player(s)", myconnectindex, (int)Level,
          NNB_PlayableSlots(CommPlayers, gNet.HostSpectates));
    MeetAndGoOn();
    return 1;
}

int SW_NetLateJoinClient(void)
{
    uint32_t lastSay = 0, lastDraw = 0;
    int levelLoaded = 0;

    // Shadow Warrior's steps of coming into a running match. The host has
    // offered the place already (ANNOUNCE made this player a newcomer).
    struct SwJoining
    {
        bool offered() { return s_joiner != 0; }
        void answer() { JoinerSay(LJ_STAGE_LISTENING); }
        // (A match that did not stop says GO first; the match follows.)
        bool here() { return s_goPending != 0 && (!s_go.noStop || NNB_ChunkInComplete(&s_jIn)); }
        bool enter() { return JoinerEnter() != 0; }
        uint32_t heard() { return s_jHeardMs; }
        void fail(const char *why) { JoinerFail(why); }
    } game;
    nnb_joining_t coming;

    ready2send = 0;
    s_jHeardMs = timerGetTicks();
    NNB_JoiningStart(&coming, s_jHeardMs);

    while (1)
    {
        handleevents();
        getpackets();

        uint32_t const now = timerGetTicks();

        if (quitevent)
            return JoinerFail("closed by the player");
        if (s_jRefused)
            return JoinerFail(s_jRefused == LJ_REFUSE_FORMAT
                              ? "the host runs another build or other game data"
                              : "the host could not take this player in");

        if (s_jLevelPending)
        {
            // The level and the rules of the match.  Loading it here, before
            // the match is stopped for this player, keeps that stop short; it
            // also leaves the engine as a level start leaves it, which a saved
            // game counts on.
            s_jLevelPending = 0;
            s_jStatus = "Loading the level";
            JoinerDraw();

            if (levelLoaded)
                TerminateLevel();
            Level = (short)s_jLevel;
            Skill = (short)s_jSkill;
            gNet = s_jNet;
            NewGame = TRUE;
            InitLevel();
            if (Bstrcasecmp(CacheLastLevel, LevelName) != 0)
                DoTheCache();
            levelLoaded = 1;
            LOG_F(INFO, "Late join: level %d is loaded; asking the host for the match", (int)Level);
            s_jStatus = "Synchronizing with the host";
            lastSay = 0;
            s_jHeardMs = timerGetTicks();   // (loading took its time)
        }

        if (now - lastSay > 500)
        {
            JoinerSay(levelLoaded ? LJ_STAGE_LEVEL_LOADED : LJ_STAGE_LISTENING);
            lastSay = now;
        }
        if (now - lastDraw > 100)
        {
            JoinerDraw();
            lastDraw = timerGetTicks();
        }

        // The order every game shares (glue/nnblatejoin.h): in when the
        // match and the GO are here; given up when the host says nothing.
        int const r = NNB_JoiningService(&coming, game, 0, LJ_JOINER_TIMEOUT, timerGetTicks());
        if (r <= 0)
            return r == 0;
    }
}

// ---------------------------------------------------------------------------
// State sync (glue/nnbresync.h): the host's state of the match is the truth.
//
// A player whose state is not the host's any more (the check of every tick
// finds it, on the host and on the player), or who has fallen far behind the
// match, gets the host's state of one tick and takes it in place: it reads it
// between two ticks, makes the state's tick the next one to run, and the tick
// loop (MoveLoop) runs the ticks played since again from the input it already
// holds, silently. The match does not stop and nobody else notices. Up to
// 1.0.38 such a player read "GAME OUT OF SYNC! Restart the game." for the
// rest of the match. A peer-to-peer match (/n1) has no host whose state could
// be sent, and still shows that.
//
// The state is the one a newcomer reads (HostSendMatch): a saved game in
// memory, which holds nothing packed, here in a container that is not packed
// either, so that the second state a player needs goes as its difference from
// the first. For that difference to be small the saved game is spread out:
// every sprite's record gets a place of its own, where in the saved game
// itself each shot fired moves all that follows it (SW_SaveNetState in
// save.cpp; a few KB then instead of a hundred). A newcomer's is written with
// the match stopped at a tick every player has reached. This one the host
// writes between two of its own ticks while the match runs on, and the player
// gets to that tick by itself.
//
// A saved game holds, inside the players' structures, things that are this
// computer's own; they are kept over the load (ResyncLoad): the input queues
// and their counts, how many barriers each player has been to, this player's
// view, the fade of the screen, the voices a player's words are heard on.
//
// What the player hears goes on over the load, music and sounds: a loaded
// game stops them all, this does not (Sounds3DKeepBegin in sounds.cpp). Only
// the sound of a sprite that is not there any more, or is another thing now,
// is ended. The ticks that are run again make no sound: theirs were heard.
//
// Nothing in Shadow Warrior is tied to a tick without coming through the
// input queues. A player who leaves, or whom the host gives up on, leaves by
// a "quit" in its input, and a pause is a key in the input too: a tick that
// is run again does them again. A newcomer taken in and a new level start the
// count of ticks again; a state of the old count is dropped on both ends then
// (SW_NetResyncNewCount), and the player asks again if it still has to.
//
//   NNB_RESYNC_TEST=<n>   (player) ask for the state every n ticks although
//                         nothing is wrong: every load must leave it in sync
//   NNB_RESYNC_EVERY=<ms> (host) least time between two states for a player
//   NNB_DESYNC_AT / NNB_DESYNC_EVERY  (player) spoil the game on purpose (sync.cpp)
//
// The state stream (glue/nnbstream.h): the host does not wait to be
// asked. Ten times a second (--staterate <n>; 0: only on asking, as above) it
// writes that same state down right after a tick and every player gets what
// changed in it: a whole state now and then through the pieces above (a key),
// and in between the difference from the last key, in datagrams that go once
// and may get lost (mmulti's second lane). A player takes each one in place
// as above, before the tick it is of (SW_NetStreamTick), or goes back to it
// and runs the tick or two since again. No check value is acted on while
// that goes on: a difference is gone with the next state.
//
// A state taken ten times a second must not be seen or heard. What is kept
// over such a load beyond the list above: the prediction of this player and
// its record (PredictKeep in predict.cpp: the view is drawn on from where it
// was), and where each weapon on screen was drawn (PredictWeaponsKeep). It
// writes nothing to the log.
//
//   NNB_STREAMLOG=1       a line a second with the counts, on both ends
// ---------------------------------------------------------------------------
extern nnb_synccheck_t g_swSync;            // sync.cpp
void SyncMessageForget(void);               // sync.cpp
void PauseMultiPlayHere(SWBOOL paused);     // player.cpp

static nnb_resynchost_t   s_resyncHost[MAX_SW_PLAYERS_REG];
static nnb_resyncplayer_t s_resyncPlayer;
// The state stream (glue/nnbstream.h): the host's side and a player's.
extern int g_nnbStateRate;      // mmulti.cpp: --staterate (glue/netargs.h)
extern int g_nnbStateKb;        // mmulti.cpp: --statekb
static nnb_streamhost_t   s_streamHost;
static nnb_streamplayer_t s_streamPlayer;
static void StreamFloor(int32_t tick) { NNB_StreamPlayerFloor(&s_streamPlayer, tick); }
// The state stream waits for a newcomer's own input (glue/nnbstream.h,
// NNB_StreamHostNewcomer).
void SW_StreamHeard(int slot, int newcomer)
{
    if (newcomer)
        NNB_StreamHostNewcomer(&s_streamHost, slot);
    else
        NNB_StreamHostHeard(&s_streamHost, slot);
}
static int s_resyncRerun;       // the tick being run was run before (a player, after it took a state)
static int s_resyncGaveUp;      // a player: the host's state could not be used, three times over

// This player's view, which only its own computer moves: where it looks (the
// mouse turns it every frame; the game sets it now and then, at a teleporter
// or on a ladder) and the flags of looking up and down. The others take where
// it looks from its input. (In the pedantic mode the game moves all of it.)
struct ResyncView
{
    fix16_t camq16ang, camq16horiz, q16horizbase, q16horizoff, oq16ang, oq16horiz;
    int flags;
    // The view from behind (F7, game.cpp): a key of this computer's, set in
    // its own copy of its player alone; how far the camera has drawn back
    // and from which side. (Taken from the host's state, ten times a second,
    // the view went back to the eyes at once.)
    int cameraDist;
    short outsideAng;
};
#define RESYNC_VIEW_FLAGS (PF_MOUSE_AIMING_ON | PF_LOOKING | PF_LOCK_HORIZ | PF_VIEW_FROM_OUTSIDE)
static ResyncView s_resyncView;

static void ResyncKeepView(ResyncView *v)
{
    PLAYERp const pp = Player + myconnectindex;
    v->camq16ang = pp->camq16ang;
    v->camq16horiz = pp->camq16horiz;
    v->q16horizbase = pp->q16horizbase;
    v->q16horizoff = pp->q16horizoff;
    v->oq16ang = pp->oq16ang;
    v->oq16horiz = pp->oq16horiz;
    v->flags = pp->Flags & RESYNC_VIEW_FLAGS;
    v->cameraDist = pp->camera_dist;
    v->outsideAng = pp->view_outside_dang;
}

static void ResyncPutView(const ResyncView *v)
{
    if (PedanticMode)
        return;
    PLAYERp const pp = Player + myconnectindex;
    pp->camq16ang = v->camq16ang;
    pp->camq16horiz = v->camq16horiz;
    pp->q16horizbase = v->q16horizbase;
    pp->q16horizoff = v->q16horizoff;
    pp->oq16ang = v->oq16ang;
    pp->oq16horiz = v->oq16horiz;
    pp->Flags = (pp->Flags & ~RESYNC_VIEW_FLAGS) | v->flags;
    pp->camera_dist = v->cameraDist;
    pp->view_outside_dang = v->outsideAng;
}

// The match has a host whose state repairs a player's.
int SW_NetResyncRepairs(void)
{
    return CommEnabled && !NetBroadcastMode;
}

// ... and it can be written down or taken now: a level is running and the
// match is not stopped for a newcomer.
static int ResyncApplies(void)
{
    return SW_NetResyncRepairs() && numplayers > 1 && ready2send && !ExitLevel && !QuitFlag
           && !s_joiner && !s_frozen && !s_goPending;
}

// A test: this computer, a player of the match, is too slow for it for a
// while (NNB_SLOW_TICK), falls behind and is given the state to jump to.
// After each tick it runs.
void SW_NetResyncTestSlowTick(void)
{
    if (SW_NetResyncRepairs() && numplayers > 1 && myconnectindex != connecthead)
        NNB_ResyncTestSlowTick((int32_t)movefifoplc);
}

// (And a tick of the match run ahead, glue/nnbahead.h: nothing of it is heard,
// said or kept but the state, which is taken back.)
int SW_NetResyncRerun(void) { return s_resyncRerun || SW_DemoQuiet() || g_nnbAhead; }
int SW_NetResyncQuiet(void) { return s_resyncRerun || NNB_ResyncPlayerQuiet(&s_resyncPlayer); }
int SW_NetResyncGaveUp(void) { return s_resyncGaveUp; }

// The game loop is about to run tick <tick>. Nonzero when this computer ran
// it before and runs it again from the host's state: it makes no sound and
// says nothing twice (SW_NetResyncRerun), and leaves this player's view as it
// is, which had what that tick did to it the first time
// (SW_NetResyncTickEnd, after the tick).
int SW_NetResyncTickBegin(int32_t tick)
{
    s_resyncRerun = NNB_ResyncPlayerQuiet(&s_resyncPlayer) && tick < s_resyncPlayer.catchUpTo;
    if (s_resyncRerun)
        ResyncKeepView(&s_resyncView);
    return s_resyncRerun;
}

void SW_NetResyncTickEnd(void)
{
    if (!s_resyncRerun)
        return;
    s_resyncRerun = 0;
    // (Not when the tick ended the level or the game: the players' sprites
    // are gone then.)
    if (!ExitLevel && !QuitFlag)
        ResyncPutView(&s_resyncView);
    // That was the last of them: a sound that waited for its sprite to be
    // made again has it now (sounds.cpp).
    if ((int32_t)movefifoplc >= s_resyncPlayer.catchUpTo)
        Sounds3DKeepRerunDone();
}

// The count of ticks starts again (a level, a newcomer taken in): a state on
// its way is of the old count. What a player holds stays the base of its next
// one; if the two ends do not agree on it any more, the player says so and
// gets a whole one.
void SW_NetResyncNewCount(void)
{
    pWeaponAheadReset();
    NNB_ZpReset();
    NNB_ResyncHostNewCount(s_resyncHost, MAX_SW_PLAYERS_REG);
    NNB_ResyncPlayerNewCount(&s_resyncPlayer);
    // The state stream: the next state is a key of the new count, and a
    // player takes no snapshot before it holds that key.
    NNB_StreamHostNewCount(&s_streamHost);
    NNB_StreamPlayerNewCount(&s_streamPlayer);
    Sounds3DKeepRerunDone();    // (no tick of the old count is run again now)
    s_resyncRerun = 0;
    s_resyncGaveUp = 0;
}

// The part of a state sync state that holds the match: a snapshot, spread
// out so that two of them differ only where the match does (save.cpp).
#define RESYNC_SECTION "SPRD"

// Player: reads the host's state (an unpacked container) in place of this
// computer's and makes its tick the next one to run. Returns NULL, or why it
// could not.
// <stream>: one of the states that come all the time (the state stream). It
// says nothing, and leaves the prediction of this player going.
// What is this computer's own and is inside the structures a saved game
// holds, kept over an in-place load (ResyncLoad; the match run ahead,
// SW_NetAheadRestore): every player's input and how much of it is here, and
// how many barriers each has been to (what has come over the network, which
// the host's copy of is the host's); this player's view; the fade of the
// screen, which each computer works out for the player it shows.
struct ResyncOwn
{
    struct
    {
        SlotInputs inputs;
        int ready;
        // The voices of this computer's sound that a player's words and the
        // nuke's countdown are heard on.
        SWBOOL talking;
        int talkNum, talkHandle, nukeHandle;
    } kept[MAX_SW_PLAYERS_REG];
    ResyncView view;
    short fadeAmt, fadeTics;
    unsigned char startColor;
    SWBOOL nightVision;
    unsigned char tempPal[sizeof(Player[0].temp_pal)];
    SWBOOL wasPaused;
    // The music of a boss is this computer's own as well: it begins when this
    // player first sees the boss, as the screen is drawn (BossHealthMeter),
    // and a saved game holds that it did.
    SWBOOL bossSeen[3];
    short bossWas[3];

    // Before the load: Values() and Begin(). (<inputs>: the input queues
    // too; the run ahead leaves them alone. The run ahead keeps the values
    // before it runs, and they are this computer's of that moment.)
    void Keep(bool inputs = true)
    {
        Values(inputs);
        Begin();
    }

    void Values(bool inputs = true)
    {
        for (int i = 0; i < MAX_SW_PLAYERS_REG && inputs; i++)
        {
            kept[i].inputs.save(i);
            kept[i].ready = Player[i].playerreadyflag;
        }
        for (int i = 0; i < MAX_SW_PLAYERS_REG; i++)
        {
            kept[i].talking = Player[i].PlayerTalking;
            kept[i].talkNum = Player[i].TalkVocnum;
            kept[i].talkHandle = Player[i].TalkVocHandle;
            kept[i].nukeHandle = Player[i].nukevochandle;
        }
        ResyncKeepView(&view);
        PLAYERp const shown = Player + screenpeek;
        fadeAmt = shown->FadeAmt, fadeTics = shown->FadeTics;
        startColor = shown->StartColor;
        nightVision = shown->NightVision;
        memcpy(tempPal, shown->temp_pal, sizeof(tempPal));
        wasPaused = GamePaused;
        extern SWBOOL serpwasseen, sumowasseen, zillawasseen;
        extern short BossSpriteNum[3];
        bossSeen[0] = serpwasseen, bossSeen[1] = sumowasseen, bossSeen[2] = zillawasseen;
        memcpy(bossWas, BossSpriteNum, sizeof(bossWas));
    }

    // (<sounds>: their sprites are looked at after the load; the run ahead
    // has the same sprites again, and holds the sounds as they are.)
    void Begin(bool sounds = true)
    {
        // The weapons on screen are made anew by the load: where each was
        // drawn last goes with it to the new one (predict.cpp).
        PredictWeaponsKeep();
        // What this computer hears goes on: its sounds are not stopped as a
        // loaded game's are (sounds.cpp).
        if (sounds)
            Sounds3DKeepBegin();
        else
            Sounds3DHold(TRUE);
    }

    // After it.
    void PutInputs(bool inputs = true)
    {
        for (int i = 0; i < MAX_SW_PLAYERS_REG && inputs; i++)
        {
            kept[i].inputs.restore(i);
            Player[i].playerreadyflag = kept[i].ready;
        }
        for (int i = 0; i < MAX_SW_PLAYERS_REG; i++)
        {
            Player[i].PlayerTalking = kept[i].talking;
            Player[i].TalkVocnum = kept[i].talkNum;
            Player[i].TalkVocHandle = kept[i].talkHandle;
            Player[i].nukevochandle = kept[i].nukeHandle;
        }
    }

    // (<palettes>: the two fades that stay are looked at again; not after the
    // run ahead, which leaves the palette as it was.)
    void PutView(bool palettes = true)
    {
        ResyncPutView(&view);
        // The screen is faded as it was; the two fades that stay for as long
        // as their cause does (under water, night vision) are looked at again.
        PLAYERp const pp = Player + screenpeek;
        pp->FadeAmt = fadeAmt;
        pp->FadeTics = fadeTics;
        pp->StartColor = startColor;
        pp->NightVision = nightVision;
        memcpy(pp->temp_pal, tempPal, sizeof(tempPal));
        if (palettes)
        {
            DoPlayerDivePalette(pp);
            DoPlayerNightVisionPalette(pp);
        }
        // The numbers on the status bar are drawn once and stay until they
        // change; they are this computer's own (the host draws none for this
        // player) and went with the state it had. They are drawn again.
        SetRedrawScreen(Player + myconnectindex);
        if (GamePaused != wasPaused)
            PauseMultiPlayHere(GamePaused);
    }
};

// The match run ahead (glue/nnbahead.h, net_ahead.cpp): the match's state,
// kept, and taken back after the run as it was. All of it is this computer's
// own of a moment ago: nothing in it is the host's.
static uint8_t *s_aheadImage;
static size_t s_aheadBytes, s_aheadCap;
static int32_t s_aheadTick;
static ResyncOwn s_aheadOwn;
static bool s_aheadKept;
// The end of the level, which is not in the state: a run in which this player
// works the exit switch (zero ping, environment) sets them, and the level
// number with them, which the state puts back. Left set, the level ended
// here alone, into the level it had been (the number put back), while the
// match went on to the next: this player was then on another map than the
// others, and the host took it out of the match.
static SWBOOL s_aheadExitLevel, s_aheadFinishedLevel;

bool SW_NetAheadSave(void)
{
    s_aheadKept = SW_SaveNetAhead(&s_aheadImage, &s_aheadCap, &s_aheadBytes);
    s_aheadTick = (int32_t)movefifoplc;
    s_aheadOwn.Values(false);
    s_aheadExitLevel = ExitLevel;
    s_aheadFinishedLevel = FinishedLevel;
    return s_aheadKept;
}

bool SW_NetAheadRestore(void)
{
    if (!s_aheadKept)
        return false;
    ExitLevel = s_aheadExitLevel;
    FinishedLevel = s_aheadFinishedLevel;
    s_aheadOwn.Begin(false);
    int const failed = SW_LoadNetStreamInPlace(s_aheadImage, s_aheadBytes);
    Sounds3DHold(FALSE);
    s_aheadOwn.PutInputs(false);
    if (failed)
    {
        LOG_F(ERROR, "Zero ping: the match run ahead could not be taken back; leaving the match");
        QuitFlag = TRUE;
        ready2send = 0;
        return false;
    }
    CommPlayers = 0;
    int i;
    TRAVERSE_CONNECT(i)
        CommPlayers++;
    s_aheadOwn.PutView(false);
    movefifoplc = (unsigned int)s_aheadTick;
    PredictWeaponsPut();
    PredictKeep(s_aheadTick, FALSE);
    return true;
}

// A jump to a newer stream tick can skip the pickup handler entirely. Only
// use the host's pickup fade when this player's inventory actually increased.
struct PickupBeforeJump
{
    int weapons, health, armor;
    short ammo[MAX_WEAPONS], percent[MAX_INVENTORY];
    int8_t items[MAX_INVENTORY];
    unsigned char keys[NUM_KEYS];

    void keep(PLAYERp p)
    {
        weapons = p->WpnFlags;
        health = p->PlayerSprite >= 0 && User[p->PlayerSprite] ? User[p->PlayerSprite]->Health : 0;
        armor = p->Armor;
        memcpy(ammo, p->WpnAmmo, sizeof(ammo));
        memcpy(items, p->InventoryAmount, sizeof(items));
        memcpy(percent, p->InventoryPercent, sizeof(percent));
        memcpy(keys, p->HasKey, sizeof(keys));
    }

    const char *picked(PLAYERp p) const
    {
        if (health <= 0 || p->PlayerSprite < 0 || !User[p->PlayerSprite] || User[p->PlayerSprite]->Health <= 0 ||
            p->StartColor != kPickupFlashColor || !p->FadeAmt)
            return nullptr;
        for (int w = 0; w < MAX_WEAPONS; ++w)
            if ((p->WpnFlags & ~weapons & BIT(w)) && DamageData[w].weapon_name)
                return DamageData[w].weapon_name;
        for (int w = 0; w < MAX_WEAPONS; ++w)
            if (p->WpnAmmo[w] > ammo[w] && DamageData[w].ammo_name)
                return DamageData[w].ammo_name;
        for (int i = 0; i < MAX_INVENTORY; ++i)
            if (p->InventoryAmount[i] > items[i] || p->InventoryPercent[i] > percent[i])
                return InventoryData[i].Name;
        for (int i = 0; i < NUM_KEYS; ++i)
            if (p->HasKey[i] && !keys[i]) return "Key";
        if (p->Armor > armor) return "Armor";
        if (User[p->PlayerSprite]->Health > health) return "Health";
        return nullptr;
    }
};

static const char *ResyncLoad(const uint8_t *container, int32_t size, int32_t *outTick, bool stream = false)
{
    double const t0 = timerGetFractionalTicks();
    int32_t const was = (int32_t)movefifoplc;   // the tick this computer was about to run
    nnb_state_t state;
    // (It is not packed and is read where it lies.)
    if (!NNB_StateOpenEx(&state, container, size, NNB_GAME_SW, SW_NetSnapshotFormat(), true))
        return state.error;
    int32_t saveSize = 0;
    const uint8_t *const save = NNB_StateFind(&state, RESYNC_SECTION, &saveSize);
    if (!save || saveSize <= 0)
    {
        NNB_StateFree(&state);
        return "it is missing a part";
    }
    int32_t const tick = (int32_t)state.tick;

    // The match's input from that tick on has to be here still: the ticks
    // since are run again from it (or, when the state is ahead of this
    // computer, the match goes on from it).
    int i;
    int32_t newest = 0;
    for (i = 0; i < MAX_SW_PLAYERS_REG; i++)
        if (InPlayerList(i) || Net_InStream(i))
            newest = max(newest, (int32_t)Player[i].movefifoend);
    if (tick > (int32_t)Player[connecthead].movefifoend || newest - tick > (int32_t)MOVEFIFOSIZ - 4)
    {
        NNB_StateFree(&state);
        return "the match's input since its tick is not here any more";
    }

    // What is this computer's own and is inside the structures a saved game
    // holds: every player's input and how much of it is here, and how many
    // barriers each has been to (what has come over the network, which the
    // host's copy of is the host's); this player's view; the fade of the
    // screen, which each computer works out for the player it shows.
    static ResyncOwn own;
    bool const jumped = stream && tick > was && screenpeek == myconnectindex;
    PickupBeforeJump pickup{};
    if (jumped) pickup.keep(Player + myconnectindex);
    own.Keep();
    extern SWBOOL serpwasseen, sumowasseen, zillawasseen;
    extern short BossSpriteNum[3];
    extern uint8_t RedBookSong[40];
    auto const &bossSeen = own.bossSeen;
    auto const &bossWas = own.bossWas;
    int const failed = SW_LoadNetStateInPlace(save, (size_t)saveSize);
    if (!failed && tick > was)
    {
        size_t bytes;
        auto const rw = static_cast<nnb_rewind_t *>(Net_RewindKept(&bytes));
        if (bytes)
            NNB_RewindReadHistory(&state, *rw, tick, numsectors);
    }
    NNB_StateFree(&state);
    int soundsEnded = 0;
    if (failed > 0)
    {
        Sounds3DKeepEnd(TRUE, &soundsEnded, FALSE);
        return "it does not fit this version of the game";
    }

    own.PutInputs();
    // At one input per packet UpdateInputs accounts for the skipped rows
    // with NNB_AsyncCatchUp. Advancing the clock as well sampled the same
    // controls a second time for the whole gap. Only grouped packets
    // still depend on the older clock-based catch-up.
    if (MovesPerPacket != 1 && gNet.Async && myconnectindex != connecthead && (int32_t)Player[myconnectindex].movefifoend < tick)
        totalclock += synctics * ((int32_t)Player[connecthead].movefifoend - (int32_t)Player[myconnectindex].movefifoend);
    // ... but for the sounds of sprites that are not there any more. (When
    // the state is of a tick gone by, such a sprite may be made again in the
    // ticks that are run again now: its sound waits for that.)
    int const soundsOn = Sounds3DKeepEnd(!failed, &soundsEnded, !failed && tick < was);
    // (A boss that was dead in this computer's game and lives in the host's
    // has not been seen yet: its music begins again when it is.)
    serpwasseen = bossSeen[0] && !(bossWas[0] == -2 && BossSpriteNum[0] != -2);
    sumowasseen = bossSeen[1] && !(bossWas[1] == -2 && BossSpriteNum[1] != -2);
    zillawasseen = bossSeen[2] && !(bossWas[2] == -2 && BossSpriteNum[2] != -2);
    // The level's music comes back when a boss dies, in the tick it dies in
    // (DoDeathSpecial and the like). One that died in ticks this computer
    // does not play, the state being ahead of it, has it come back here.
    // (In a tick that is run again the call is made again and does nothing:
    // that music is playing.)
    for (i = 0; i < 3 && !failed; i++)
        if (BossSpriteNum[i] == -2 && bossWas[i] != -2)
        {
            if (!SW_SHAREWARE && gs.MusicOn)
                PlaySong(0, RedBookSong[Level], TRUE, FALSE);
            break;
        }
    CommPlayers = 0;
    TRAVERSE_CONNECT(i)
        CommPlayers++;

    if (failed || !InPlayerList(myconnectindex))
    {
        // The level this computer had is gone and the host's is not here
        // whole (a state that passed the container's checks and still cannot
        // be read: it should not happen), or this player is not in the host's
        // match any more. There is nothing to play on with.
        LOG_F(ERROR, "State sync: %s; leaving the match",
              failed ? "the host's state could not be read to its end" : "this player is not in the host's state of the match");
        if (failed)
        {
            StopFX();
            Terminate3DSounds();
        }
        QuitFlag = TRUE;
        ready2send = 0;
        return failed ? "it could not be read to its end" : "this player is not in it";
    }

    if (!InPlayerList(screenpeek))
        screenpeek = myconnectindex;
    const char *item = jumped ? pickup.picked(Player + myconnectindex) : nullptr;
    own.PutView();
    if (item)
    {
        PutStringInfo(Player + myconnectindex, item);
        SetFadeAmt(Player + myconnectindex, kPickupFlashAmount, kPickupFlashColor);
    }

    // Play on from the state's tick: the tick loop runs the ticks since again
    // from the input in the queues. The check values of a tick are worked out
    // before it runs and carry the number of the next one (getsyncstat): this
    // computer's from tick + 1 on are of the state it had, and are worked out
    // again as those ticks run.
    movefifoplc = (unsigned int)tick;
    PredictWeaponsPut();
    // A state of the stream is, as a rule, the one this game had worked out
    // itself: the prediction goes on as it is, and the view with it. Only a
    // state of a tick this game had not got to yet (it had fallen behind
    // and jumps) leaves the prediction nothing to go on from.
    if (stream)
        PredictKeep(tick, tick > was);
    else
        PredictRestart(tick);
    // (Whether this computer's own check had found its game differing: it
    // has said so then.)
    bool const foundHere = NNB_SyncPlayerDiffers(&g_swSync, connecthead);
    NNB_SyncRewind(&g_swSync, tick + 1);
    SyncMessageForget();
    s_resyncGaveUp = 0;

    // A state this player did not ask for: the host's check found this
    // player's game differing before this computer's own did (the host's
    // values for those ticks were still on their way here, and the check,
    // which begins again at the state's tick, will not see them). This
    // computer's log gets its line as well, as when it finds the difference
    // itself (SyncReport).
    // (Not for a state of the stream: it comes whether anything differs or
    // not, and nobody is told. It is taken ten times a second: no line.)
    if (!stream)
    {
        if (!foundHere && !NNB_ResyncInWaiting(&s_resyncPlayer.in))
            LOG_F(ERROR, "Game out of sync with the other players (the host found it first), before move %d", tick);
        LOG_F(INFO, "State sync: the state of tick %d loaded in %.1f ms (%d sounds go on, %d do not)", tick,
              timerGetFractionalTicks() - t0, soundsOn, soundsEnded);
    }
    *outTick = tick;
    return nullptr;
}

static void ResyncSay(int level, const char *text)
{
    if (level == NNB_RESYNC_SAY_WARN)
        LOG_F(WARNING, "%s", text);
    else
        LOG_F(INFO, "%s", text);
}

// Host: the state of the match at the tick it has run to (the next one it
// runs), in a container that is not packed (free() it); NULL if it could not
// be written down now.
static uint8_t *ResyncWrite(int32_t *size, int32_t *tick)
{
    // (Written behind the room the container needs in front of its one part,
    // so that a block of this size is not copied again.)
    size_t rawSize = 0;
    size_t const head = NNB_STATE_HEAD + 8;
    size_t bytes;
    auto const rw = static_cast<nnb_rewind_t const *>(Net_RewindKept(&bytes));
    size_t const tail = bytes ? NNB_REWIND_BYTES + 8 : 0;
    uint8_t *const raw = SW_SaveNetState(&rawSize, head, tail);
    if (!raw)
        return nullptr;
    nnb_statewriter_t sw;
    NNB_StateBeginIn(&sw, raw, (int32_t)(head + rawSize + tail), RESYNC_SECTION, (int32_t)rawSize);
    if (bytes)
        NNB_RewindWriteHistory(&sw, *rw, (int32_t)movefifoplc);
    *tick = (int32_t)movefifoplc;
    return NNB_StateFinish(&sw, NNB_GAME_SW, SW_NetSnapshotFormat(), movefifoplc, false, size);
}

// What the two sequencers (glue/nnbresync.h) need of this game.
struct SwResyncHost
{
    bool there(int p)
    {
        return p != myconnectindex && InPlayerList(p) && Net_InStream(p) && !s_dead[p] && !s_left[p] && mmulti_slotconnected(p);
    }
    const char *name(int p) { return Player[p].PlayerName; }
    bool differs(int p) { return NNB_SyncPlayerDiffers(&g_swSync, p); }
    int32_t firstTick() { return g_swSync.firstTick; }
    bool mayWrite() { return !s_frozen && s_admit.slot == LJ_NOBODY; }   // (not while a newcomer is named and not in: SW_NetBeforeTick)
    uint8_t *write(int32_t *size, int32_t *tick)
    {
        double const t0 = timerGetFractionalTicks();
        uint8_t *const state = ResyncWrite(size, tick);
        if (state)
            LOG_F(INFO, "State sync: the state of tick %u (%d bytes) written in %.1f ms", movefifoplc, *size,
                  timerGetFractionalTicks() - t0);
        else    // (a state the save tables do not know; it may be possible in a moment)
            LOG_F(WARNING, "State sync: the match could not be written down at tick %u", movefifoplc);
        return state;
    }
    int chunk() { return LJ_CHUNK_SIZE; }
    bool room(int p) { return mmulti_slotwindow(p) < 192; }
    int keyBudget(int p, int bytes) { return mmulti_keybudget(p, bytes); }
    void send(int p, int id, const uint8_t *piece, int len, bool key = false)
    {
        uint8_t pkt[2 + NNB_RESYNC_PIECE_HEAD + NNB_RESYNC_PIECE_MAX];
        pkt[0] = PACKET_TYPE_RESYNC_PIECE;
        pkt[1] = (uint8_t)id;
        memcpy(pkt + 2, piece, len);
        if (key) mmulti_sendkey(p, pkt, 2 + len);
        else mmulti_sendpacket(p, pkt, 2 + len);
    }
    void say(int level, const char *text) { ResyncSay(level, text); }
};

struct SwResyncPlayer
{
    int32_t tick() { return (int32_t)movefifoplc; }
    int32_t hostEnd() { return (int32_t)Player[connecthead].movefifoend; }
    bool differs(int32_t *tick)
    {
        if (!NNB_SyncPlayerDiffers(&g_swSync, connecthead))
            return false;
        *tick = g_swSync.firstTick;
        return true;
    }
    void ask(int why, int32_t tick, int32_t base)
    {
        uint8_t pkt[16];
        nnb_writer_t w = NNB_Writer(pkt, sizeof(pkt));
        NNB_Put8(&w, PACKET_TYPE_RESYNC_ASK);
        NNB_Put8(&w, why);
        NNB_Put32(&w, (uint32_t)tick);
        NNB_Put32(&w, (uint32_t)base);
        mmulti_sendpacket(connecthead, pkt, w.len);
    }
    void done(int32_t tick, int32_t at, bool ok)
    {
        // The check values that carry a tick's number are of the state before
        // the tick before it (getsyncstat): the first ones of the state taken
        // carry its tick + 1.
        if (ok && at < tick + 1)
            at = tick + 1;
        uint8_t pkt[16];
        nnb_writer_t w = NNB_Writer(pkt, sizeof(pkt));
        NNB_Put8(&w, PACKET_TYPE_RESYNC_DONE);
        NNB_Put32(&w, (uint32_t)tick);
        NNB_Put32(&w, (uint32_t)at);
        NNB_Put8(&w, ok);
        mmulti_sendpacket(connecthead, pkt, w.len);
    }
    const char *load(const uint8_t *container, int32_t size, int32_t *tick) { return ResyncLoad(container, size, tick); }
    // (The state stream's: the same, saying nothing.)
    const char *take(const uint8_t *container, int32_t size, int32_t *tick) { return ResyncLoad(container, size, tick, true); }
    // (Which ticks are run again, and so are silent, the game loop asks tick
    // by tick: SW_NetResyncTickBegin.)
    void quiet(bool) { }
    // The state is the present's again: the loops played are the game
    // logic's, not those of ticks this computer jumped over (a door's grind).
    void settled() { Sounds3DSettleLoops(); }
    void giveUp(const char *)
    {
        // Shadow Warrior had no way out of a lost sync but to say so, and it
        // says so again now (SyncStatMessage) until a state can be used: this
        // goes on asking for one.
        s_resyncGaveUp = 1;
    }
    void say(int level, const char *text) { ResyncSay(level, text); }
};

// The state stream's host (glue/nnbstream.h): as state sync's, and the lane
// that may lose some.
struct SwStreamHost : SwResyncHost
{
    // (Ten times a second: it says nothing.)
    uint8_t *write(int32_t *size, int32_t *tick) { return ResyncWrite(size, tick); }
    void stream(int p, const uint8_t *datagram, int len) { mmulti_sendstream(p, datagram, len); }
};

// What came on that lane: on a player, the pieces of the host's snapshots.
static void StreamRead(void)
{
    uint8_t buf[MMULTI_STREAM_MAX];
    int other = -1, len;
    while ((len = mmulti_getstream(&other, buf, sizeof(buf))) > 0)
        if (other == connecthead && !IsHost() && SW_NetResyncRepairs())
            NNB_StreamPlayerDatagram(&s_streamPlayer, buf, len);
}

// A player, before every tick the game loop runs: the host's state of that
// tick, if it is here, takes the place of what this game worked out. Nonzero
// when a state was taken: the next tick to run is then the state's (the same
// one as a rule; an earlier one, to be run again; or a later one, when this
// computer had fallen behind), and the loop looks again at whether the input
// for it is here.
int SW_NetStreamTick(void)
{
    if (IsHost() || !ResyncApplies())
        return 0;
    // (Input is read from more places than the game loop: a state that came
    // with it has to be seen before the tick it allows is run.)
    StreamRead();
    SwResyncPlayer game;
    return NNB_StreamPlayerTick(&s_streamPlayer, &s_resyncPlayer, game, timerGetTicks(),
                                nnb_streampass_t::beforeTick, &g_swSync, &NNB_Zp().effects);
}

// The host, right after every tick it has run: the state of the match goes
// to the players when one is due.
void SW_NetStreamAfterTick(void)
{
    if (!IsHost() || !ResyncApplies())
        return;
    s_streamHost.hz = g_nnbStateRate;
    s_streamHost.kb = g_nnbStateKb;
    SwStreamHost game;
    if (NNB_StreamHostState(&s_streamHost, MAX_SW_PLAYERS_REG, game, timerGetTicks(), &g_swSync))
        mmulti_flushpackets();      // on its way now, not with the next packet of input
}

// Once a frame, between two ticks of a running match (MoveLoop).
void SW_NetResyncService(void)
{
    StreamRead();
    if (!ResyncApplies())
        return;
    uint32_t const now = timerGetTicks();
    if (IsHost())
    {
        s_streamHost.hz = g_nnbStateRate;
        s_streamHost.kb = g_nnbStateKb;
        if (NNB_StreamHz(&s_streamHost) > 0)
        {
            // The state goes to every player all the time: nothing is asked
            // for, and no check value is acted on (they are counted).
            SwStreamHost game;
            NNB_StreamHostPump(&s_streamHost, MAX_SW_PLAYERS_REG, game, now);   // (the states themselves: SW_NetStreamAfterTick)
            g_swSync.streamMask = ~(1u << myconnectindex);
        }
        else
        {
            SwResyncHost game;
            NNB_ResyncHostRun(s_resyncHost, MAX_SW_PLAYERS_REG, game, now);
            g_swSync.streamMask = 0;
        }
    }
    else
    {
        SwResyncPlayer game;
        // (First the stream's: it takes a key out of the same pieces.)
        NNB_StreamPlayerRun(&s_streamPlayer, &s_resyncPlayer, game, now);
        NNB_ResyncPlayerRun(&s_resyncPlayer, game, now);
        NNB_StreamPlayerTick(&s_streamPlayer, &s_resyncPlayer, game, now,
                             nnb_streampass_t::poll, &g_swSync, &NNB_Zp().effects);
        g_swSync.streamMask = s_streamPlayer.key.have ? 1u << connecthead : 0;
    }
}

// A packet of state sync (the layouts are in network.h).
void SW_NetResyncPacket(int from, const uint8_t *pkt, int len)
{
    if (!SW_NetResyncRepairs() || len < 1)
        return;
    int const host = IsHost();
    switch (pkt[0])
    {
    case PACKET_TYPE_RESYNC_ASK:
    {
        // A player asks for the state of the match.
        nnb_reader_t r = NNB_ReaderAt(pkt, len, 1);
        int const why = NNB_Get8(&r);
        int32_t const tick = (int32_t)NNB_Get32(&r);
        int32_t const base = (int32_t)NNB_Get32(&r);
        if (r.ok && host && (unsigned)from < MAX_SW_PLAYERS_REG && from != myconnectindex && InPlayerList(from))
            NNB_ResyncHostAsked(&s_resyncHost[from], why, tick, base, timerGetTicks());
        break;
    }
    case PACKET_TYPE_RESYNC_PIECE:
        // A piece of the state this player takes in place (SW_NetResyncService).
        if (!host && from == connecthead && len > 2)
            NNB_ResyncPlayerPiece(&s_resyncPlayer, pkt + 1, len - 1);
        break;
    case PACKET_TYPE_RESYNC_DONE:
    {
        nnb_reader_t r = NNB_ReaderAt(pkt, len, 1);
        int32_t const tick = (int32_t)NNB_Get32(&r);
        int32_t const at = (int32_t)NNB_Get32(&r);
        int const ok = NNB_Get8(&r);
        if (!r.ok || !host || (unsigned)from >= MAX_SW_PLAYERS_REG || from == myconnectindex)
            break;
        if (NNB_StreamHostAck(&s_streamHost, from, at, ok != 0))    // (the answer to a key of the state stream)
            break;
        char text[256];
        // Its values are compared again from the tick it plays on from.
        if (NNB_ResyncHostAnswered(&s_resyncHost[from], Player[from].PlayerName, tick, at, ok != 0, timerGetTicks(), text, sizeof(text)))
            NNB_SyncForgive(&g_swSync, from, at);
        if (text[0])
            LOG_F(INFO, "%s", text);
        break;
    }
    }
}

// ---------------------------------------------------------------------------
// Demos (demo.cpp): the state of state sync, with what loads the level it is
// of in front: the level, the skill, the rules, the user map, and where
// everybody was (lag compensation).
// ---------------------------------------------------------------------------
extern char UserMapName[80];
extern short PlayingLevel;

uint8_t *SW_DemoState(int32_t *size)
{
    int32_t len = 0, tick = 0;
    uint8_t *const state = ResyncWrite(&len, &tick);
    if (!state)
        return nullptr;
    size_t rewindSize = 0;
    void const *const rewind = Net_RewindKept(&rewindSize);
    size_t const head = 4 + 2 + 1 + sizeof(gNET) + sizeof(UserMapName) + 4 + rewindSize;
    auto const out = (uint8_t *)malloc(head + (size_t)len);
    if (out)
    {
        nnb_writer_t w = NNB_Writer(out, (int)head);
        NNB_Put32(&w, (uint32_t)sizeof(gNET));
        NNB_Put16(&w, (uint16_t)PlayingLevel);
        NNB_Put8(&w, (uint8_t)(int8_t)Skill);
        NNB_PutBytes(&w, &gNet, sizeof(gNET));
        NNB_PutText(&w, UserMapName[0] ? NNB_DemoSafeName(UserMapName).c_str() : "", sizeof(UserMapName));
        NNB_Put32(&w, (uint32_t)rewindSize);
        NNB_PutBytes(&w, rewind, (int)rewindSize);
        memcpy(out + head, state, (size_t)len);
        *size = (int32_t)head + len;
    }
    free(state);
    return out;
}

// Whether a demo's state has set up a level (InitLevel): the one thing to take
// down before another, or at the demo's end. A demo that could not begin (it
// is of other game data, say) has none, and TerminateLevel on nothing set up
// goes through lists that were never made.
static bool s_demoLevelUp;

void SW_DemoEndLevel(void)
{
    if (!s_demoLevelUp)
        return;
    s_demoLevelUp = false;
    TerminateLevel();
}

// The world becomes the state's; <newLevel>: the level it is of is not loaded.
// NULL, or why it could not.
const char *SW_DemoLoad(const uint8_t *bytes, int32_t size, bool newLevel)
{
    static char const other[] = "its states are of another version of NNBuild";
    int const fixed = 4 + 2 + 1 + (int)sizeof(gNET) + (int)sizeof(UserMapName) + 4;
    if (size < fixed)
        return other;
    nnb_reader_t r = NNB_Reader(bytes, size);
    if (NNB_Get32(&r) != sizeof(gNET))
        return other;
    int const level = (int16_t)NNB_Get16(&r), skill = (int8_t)NNB_Get8(&r);
    gNET rules;
    NNB_GetBytes(&r, &rules, sizeof(rules));
    char map[sizeof(UserMapName)];
    NNB_GetText(&r, map, sizeof(map));
    gNet = rules;
    size_t mine = 0;
    void *const rewind = Net_RewindKept(&mine);
    uint32_t const rewindSize = NNB_Get32(&r);
    if (rewindSize != mine || (uint32_t)(size - fixed) < rewindSize)
        return other;

    nnb_state_t state;
    if (!NNB_StateOpenEx(&state, bytes + fixed + rewindSize, size - fixed - (int32_t)rewindSize, NNB_GAME_SW, SW_NetSnapshotFormat(), true))
        return state.error;
    int32_t saveSize = 0;
    const uint8_t *const save = NNB_StateFind(&state, RESYNC_SECTION, &saveSize);
    int32_t const tick = (int32_t)state.tick;
    if (!save || saveSize <= 0)
    {
        NNB_StateFree(&state);
        return "a state in it is missing a part";
    }

    if (newLevel)
    {
        // As a newcomer to a match does (SW_NetLateJoinClient).
        SW_DemoEndLevel();
        s_demoLevelUp = true;
        Level = (short)level;
        Skill = (short)skill;
        gNet = rules;
        Bstrncpyz(UserMapName, map, sizeof(UserMapName));
        NewGame = TRUE;
        InitLevel();
        if (Bstrcasecmp(CacheLastLevel, LevelName) != 0)
            DoTheCache();
    }
    int soundsEnded = 0;
    if (!newLevel)
        Sounds3DKeepBegin();
    int const failed = SW_LoadNetStateInPlace(save, (size_t)saveSize, newLevel);
    if (!newLevel)
        Sounds3DKeepEnd(TRUE, &soundsEnded, FALSE);
    NNB_StateFree(&state);
    if (failed)
        return "the game could not load a state of it";

    memcpy(rewind, bytes + fixed, rewindSize);
    movefifoplc = (unsigned int)tick;
    for (int i = 0; i < MAX_SW_PLAYERS_REG; i++)
        Player[i].movefifoend = (unsigned int)tick;
    CommPlayers = 0;
    int i;
    TRAVERSE_CONNECT(i)
        CommPlayers++;
    return nullptr;
}
