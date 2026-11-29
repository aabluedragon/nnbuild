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
//   4. H writes the match down (a saved game in memory, save.cpp) and sends it
//      to N in CHUNKs.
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

#include "build.h"
#include "baselayer.h"
#include "mmulti.h"
#include "lz4.h"

#include "keys.h"
#include "names2.h"
#include "panel.h"
#include "game.h"
#include "tags.h"
#include "lists.h"
#include "network.h"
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

// What the second byte of a PACKET_TYPE_LATEJOIN packet says.
enum
{
    LJ_ANNOUNCE = 1,    // H -> N: a match is running here.           [format 4]
    LJ_HELLO,           // N -> H: [stage 1][level count 1][colour 1][auto run 1][name 32]
    LJ_LEVEL,           // H -> N: load this.                         [level count 1][level 2][skill 1][rules]
    LJ_FREEZE,          // H -> P: take no more input.                [number 1]
    LJ_FREEZE_ACK,      // P -> H: that was my last.                  [number 1]
    LJ_CHUNK,           // H -> N: a piece of the match.              [index 2][pieces 2][bytes 2][data]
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
static uint32_t s_inputMs[MAX_SW_PLAYERS_REG];  // when its input last came
static int      s_inputTimeout = LJ_INPUT_TIMEOUT;

// --- host: the newcomer ----------------------------------------------------
enum { LJH_IDLE, LJH_ANNOUNCE, LJH_PREPARE, LJH_FREEZE };
static int      s_hState;
static int      s_hSlot = -1;
static uint32_t s_hSince, s_hLastSend;
static int      s_hHeard;           // it has said HELLO
static uint32_t s_hHeardMs;         // when it last did
static int      s_hReadyLevel;      // the level count it has loaded, or -1
static int      s_hSentLevel;       // the level count it was told, or -1
static int      s_hAbort;           // it connected again, or gave up
static uint32_t s_seenMs[MAX_SW_PLAYERS_REG];   // when a newcomer was first seen in this place (0: none)
static uint32_t s_turnMs[MAX_SW_PLAYERS_REG];   // when it last had its turn at being asked
static int      s_newcomerSlot = -1;            // just taken in; awaited at the barrier
static int      s_hFailures;        // times the match could not be written down for it
static int      s_hRetrying;        // the match could not be written down for it ...
static uint32_t s_hRetryFrom;       // ... at this time: try again LJ_RETRY later
static int      s_hColor, s_hAutoRun;
static char     s_hName[32];
static uint8_t  s_levelCount;       // counts level starts on the host
static uint8_t  s_freezeNumber;
static uint8_t  s_freezeAck[MAX_SW_PLAYERS_REG];

// --- everybody -------------------------------------------------------------
static int      s_frozen;           // the host has stopped the match
static int      s_goPending;        // GO has arrived and has not been acted on
static int      s_enteredLate;

struct LjGo
{
    int      slot;                  // the player to take in, or LJ_NOBODY
    uint32_t tick;                  // run to this tick first
    uint32_t mask;                  // the players of the match after that
    uint32_t format;                // SW_NetSnapshotFormat() of the host
    int      color, autoRun;
    char     name[32];
    uint32_t rawSize, packedSize, crc;   // the match as sent in CHUNKs
};
#define LJ_GO_SIZE (2 + 1 + 4 + 2 + 4 + 1 + 1 + 32 + 4 + 4 + 4)
static LjGo s_go;

// --- the newcomer ----------------------------------------------------------
static int      s_joiner;           // announced, and not in the match yet
static int      s_jRefused;
static int      s_jLevelPending;    // LEVEL has arrived and has not been acted on
static int      s_jLevelCount = -1, s_jLevel, s_jSkill;
static gNET     s_jNet;
static uint32_t s_jHeardMs;         // when the host last said anything about the join
static uint8_t *s_jData;            // the pieces of the match
static uint8_t *s_jSeen;
static int      s_jPieces, s_jGot;
static const char *s_jStatus = "";

void SW_NetSetLateJoin(int on)   { s_lateJoin = on; }
void SW_NetSetStartNow(int on)   { s_startNow = on; if (on) s_lateJoin = 1; }
int  SW_NetLateJoinEnabled(void) { return s_lateJoin; }
int  SW_NetStartNow(void)        { return s_startNow; }
int  SW_NetFrozen(void)          { return s_frozen; }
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
    int last = -1;
    connecthead = -1;
    CommPlayers = 0;
    for (int i = 0; i < MAX_SW_PLAYERS_REG; i++)
    {
        if (!(mask & (1u << i)))
            continue;
        if (last < 0) connecthead = i;
        else connectpoint2[last] = i;
        last = i;
        CommPlayers++;
    }
    if (last >= 0)
        connectpoint2[last] = -1;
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
        s_hAbort = 1;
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
    pkt[0] = PACKET_TYPE_LATEJOIN;
    pkt[1] = LJ_ROSTER;
    NNB_put16((char *)&pkt[2], (uint16_t)mask);
    for (int i = connectpoint2[connecthead]; i >= 0; i = connectpoint2[i])
        mmulti_sendpacket(i, pkt, sizeof(pkt));

    LOG_F(INFO, "Match starts with %d player(s); %d place(s) in all", (int)CommPlayers, numplayers);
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
    for (uint32_t &ms : s_inputMs)
        ms = now;
    s_frozen = 0;
}

void SW_NetHeardInput(int pnum)
{
    if ((unsigned)pnum < MAX_SW_PLAYERS_REG)
        s_inputMs[pnum] = timerGetTicks();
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

int SW_NetBarrierGiveUp(int pnum, uint32_t waitStart)
{
    if (s_lateJoin && !IsHost() && pnum == connecthead && !QuitFlag
        && timerGetTicks() - waitStart > LJ_HOST_BARRIER)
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
    if (timerGetTicks() - waitStart > (pnum == s_newcomerSlot ? LJ_NEWCOMER_READY : LJ_BARRIER_TIMEOUT))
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
                 && now - s_inputMs[i] > (uint32_t)s_inputTimeout)
            HostGiveUpOn(i, "sends no input");
    }
}

// ---------------------------------------------------------------------------
// A new player in the match.  Runs on every computer at the same tick, with
// the match in the same state, and has to leave it in the same state: nothing
// here may depend on which computer it runs on.
// ---------------------------------------------------------------------------
static void SW_NetAdmitPlayer(int slot, const char *name, int color, int autoRun)
{
    PLAYERp const pp = Player + slot;
    short i, nexti;

    // What a player who had this place earlier in the level left behind: its
    // body (kept, see RespawnSprite), its twin under water, its weapons on
    // screen.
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
    int pending = mmulti_getoutputcirclesize();
    if (pending <= LJ_WINDOW)
        return 1;

    uint32_t lastProgress = timerGetTicks();
    while (pending > LJ_WINDOW)
    {
        int other;
        mmulti_getpacket(&other, NULL);   // sends, and takes in acknowledgements; hands out nothing
        handleevents();
        int const remaining = mmulti_getoutputcirclesize();
        uint32_t const now = timerGetTicks();
        if (remaining < pending)
            lastProgress = now;
        else if (now - lastProgress > LJ_STREAM_TIMEOUT)
            return 0;
        pending = remaining;
    }
    return 1;
}

// ---------------------------------------------------------------------------
// Host: taking a newcomer in.
// ---------------------------------------------------------------------------

static void HostSend(int slot, int what, const uint8_t *body, int bodyLen)
{
    uint8_t pkt[64];
    pkt[0] = PACKET_TYPE_LATEJOIN;
    pkt[1] = (uint8_t)what;
    if (bodyLen > 0)
        memcpy(&pkt[2], body, bodyLen);
    mmulti_sendpacket(slot, pkt, 2 + bodyLen);
}

static void HostForgetNewcomer(const char *why, int refuse)
{
    int const slot = s_hSlot;
    LOG_F(WARNING, "Late join: giving up on the player in slot %d: %s", slot, why);
    if (refuse)
    {
        // Let the word arrive before the place is cut off: wait, for a
        // moment, until it has been acknowledged.
        uint8_t const reason = (uint8_t)refuse;
        HostSend(slot, LJ_REFUSE, &reason, 1);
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
    s_hSlot = -1;
    s_hState = LJH_IDLE;
    s_hAbort = 0;
}

static void HostSendLevel(void)
{
    uint8_t body[1 + 2 + 1 + sizeof(gNET)];
    body[0] = s_levelCount;
    NNB_put16((char *)&body[1], (uint16_t)Level);
    body[3] = (uint8_t)(int8_t)Skill;
    memcpy(&body[4], &gNet, sizeof(gNET));
    HostSend(s_hSlot, LJ_LEVEL, body, sizeof(body));
    s_hSentLevel = s_levelCount;
    s_hSince = timerGetTicks();
}

static void HostSendGo(const LjGo &go, int toNewcomer)
{
    uint8_t pkt[LJ_GO_SIZE];
    int j = 0;
    pkt[j++] = PACKET_TYPE_LATEJOIN;
    pkt[j++] = LJ_GO;
    pkt[j++] = (uint8_t)go.slot;
    NNB_put32((char *)&pkt[j], go.tick); j += 4;
    NNB_put16((char *)&pkt[j], (uint16_t)go.mask); j += 2;
    NNB_put32((char *)&pkt[j], go.format); j += 4;
    pkt[j++] = (uint8_t)go.color;
    pkt[j++] = (uint8_t)go.autoRun;
    memcpy(&pkt[j], go.name, 32); j += 32;
    NNB_put32((char *)&pkt[j], go.rawSize); j += 4;
    NNB_put32((char *)&pkt[j], go.packedSize); j += 4;
    NNB_put32((char *)&pkt[j], go.crc); j += 4;

    if (toNewcomer)
        mmulti_sendpacket(go.slot, pkt, j);
    else
        netbroadcastpacket(pkt, j);
}

// Sends the match as it stands to the newcomer.  Fills in the sizes in <go>.
// Returns 1 when it was sent, 0 when the newcomer stopped taking it, -1 when
// the match could not be written down.
static int HostSendMatch(LjGo &go)
{
    size_t rawSize = 0;
    uint8_t *const raw = SW_SaveNetSnapshot(&rawSize);
    if (!raw)
    {
        LOG_F(ERROR, "Late join: the match could not be written down");
        return -1;
    }

    int const bound = LZ4_compressBound((int)rawSize);
    char *const packed = (char *)Xmalloc(bound);
    int const packedSize = LZ4_compress_default((const char *)raw, packed, (int)rawSize, bound);
    Xfree(raw);
    if (packedSize <= 0)
    {
        Xfree(packed);
        return -1;
    }

    int const pieces = (packedSize + LJ_CHUNK_SIZE - 1) / LJ_CHUNK_SIZE;
    int ok = 1;
    for (int seq = 0; seq < pieces && ok; seq++)
    {
        int const len = min(LJ_CHUNK_SIZE, packedSize - seq * LJ_CHUNK_SIZE);
        uint8_t pkt[8 + LJ_CHUNK_SIZE];
        pkt[0] = PACKET_TYPE_LATEJOIN;
        pkt[1] = LJ_CHUNK;
        NNB_put16((char *)&pkt[2], (uint16_t)seq);
        NNB_put16((char *)&pkt[4], (uint16_t)pieces);
        NNB_put16((char *)&pkt[6], (uint16_t)len);
        memcpy(&pkt[8], &packed[seq * LJ_CHUNK_SIZE], len);
        mmulti_sendpacket(go.slot, pkt, 8 + len);
        ok = SW_NetDrainWindow();
    }

    go.rawSize = (uint32_t)rawSize;
    go.packedSize = (uint32_t)packedSize;
    go.crc = NNB_FileCrc(packed, packedSize);
    Xfree(packed);

    // Wait until the newcomer has all of it.  The others are told to take the
    // new player in only then: a newcomer that went away while the match was
    // on its way must not become a player they then stand waiting for.
    uint32_t lastProgress = timerGetTicks();
    int pending = mmulti_getoutputcirclesize();
    while (ok && pending > 0)
    {
        int other;
        mmulti_getpacket(&other, NULL);
        handleevents();
        int const remaining = mmulti_getoutputcirclesize();
        uint32_t const now = timerGetTicks();
        if (remaining < pending)
            lastProgress = now;
        else if (now - lastProgress > LJ_STREAM_TIMEOUT)
            ok = 0;
        pending = remaining;
    }

    if (ok)
        LOG_F(INFO, "Late join: sent the match to slot %d (%d bytes, %d packed, %d pieces)",
              go.slot, (int)rawSize, packedSize, pieces);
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

    s_freezeNumber++;
    memset(s_freezeAck, 0, sizeof(s_freezeAck));

    uint8_t pkt[3] = { PACKET_TYPE_LATEJOIN, LJ_FREEZE, s_freezeNumber };
    netbroadcastpacket(pkt, sizeof(pkt));

    s_hState = LJH_FREEZE;
    s_hSince = timerGetTicks();
}

// Every player has stopped: bring the match to one tick everywhere, send it to
// the newcomer, and go on together.
static void HostFinishFreeze(void)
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

    LOG_F(INFO, "Late join: the match stops at tick %u for the player in slot %d", tick, slot);

    LjGo go = {};
    go.slot = LJ_NOBODY;
    go.tick = tick;
    go.format = SW_NetSnapshotFormat();

    if (!RunToTick(tick))
    {
        // The level ended on the way.  The others must run to the same tick to
        // see it end; the newcomer is told about the next level when it runs.
        go.mask = PlayerListMask();
        HostSendGo(go, 0);
        s_hState = LJH_PREPARE;
        s_hSince = timerGetTicks();
        return;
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
        if (sent < 0 && ++s_hFailures < LJ_RETRIES)
        {
            // The game could not be written down as it stands now (a state
            // the save tables do not know).  It may be possible in a moment.
            s_hState = LJH_PREPARE;
            s_hSince = timerGetTicks();
            s_hRetrying = 1;
            s_hRetryFrom = s_hSince;
        }
        else
            HostForgetNewcomer(sent < 0 ? "the match cannot be written down" : "the match did not reach it", LJ_REFUSE_FAILED);
        StartInputAgain();
        MeetAndGoOn();
        return;
    }

    go.mask = PlayerListMask() | (1u << slot);
    HostSendGo(go, 1);      // behind the pieces, on the same ordered channel
    HostSendGo(go, 0);      // to the players (the newcomer is not in the list yet)

    SW_NetAdmitPlayer(slot, go.name, go.color, go.autoRun);
    mmulti_setextraslot(-1);    // in the list now: mmulti serves it like the others
    s_hSlot = -1;
    s_hState = LJH_IDLE;
    s_dead[slot] = s_left[slot] = 0;
    s_seenMs[slot] = s_turnMs[slot] = 0;

    StartInputAgain();
    s_newcomerSlot = slot;
    MeetAndGoOn();
    s_newcomerSlot = -1;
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

static void HostJoinMachine(void)
{
    uint32_t const now = timerGetTicks();

    if (s_hSlot < 0)
    {
        // Whoever has connected and is not a player.  Of several, the one
        // whose turn is longest ago.
        int pick = -1;
        for (int i = 1; i < numplayers && i < MAX_SW_PLAYERS_REG; i++)
        {
            if (!mmulti_slotconnected(i) || InPlayerList(i) || Net_InStream(i) || s_left[i])
                continue;

            if (!s_seenMs[i])
            {
                s_seenMs[i] = now | 1;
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
            return;

        s_hSlot = pick;
        s_hState = LJH_ANNOUNCE;
        s_hSince = now;
        s_hLastSend = 0;
        s_hHeard = 0;
        s_hReadyLevel = s_hSentLevel = -1;
        s_hAbort = 0;
        s_hFailures = 0;
        s_hRetrying = 0;
        s_dead[pick] = 0;
        s_turnMs[pick] = now | 1;
        mmulti_setextraslot(pick);     // not in the list: have mmulti serve it all the same
    }

    if (s_hAbort)
    {
        HostForgetNewcomer("it went away or connected again", 0);
        return;
    }

    switch (s_hState)
    {
    case LJH_ANNOUNCE:
        if (s_hHeard)
        {
            // It is listening.  Files first (a user map), so that they are
            // there when it loads the level.
            Net_SendGameFiles(s_hSlot);
            HostSendLevel();
            s_hState = LJH_PREPARE;
            break;
        }
        if (now - s_hLastSend > 500)
        {
            uint8_t body[4];
            NNB_put32((char *)body, SW_NetSnapshotFormat());
            HostSend(s_hSlot, LJ_ANNOUNCE, body, sizeof(body));
            s_hLastSend = now;
        }
        if (now - s_hSince > LJ_ANNOUNCE_TURN)
        {
            // Not a word yet: still starting, or gone.  mmulti serves one
            // such place at a time, so let another newcomer have its turn, if
            // there is one; this one's comes again (its answer, if it gives
            // one meanwhile, is kept for it).
            for (int i = 1; i < numplayers && i < MAX_SW_PLAYERS_REG; i++)
            {
                if (i == s_hSlot || !mmulti_slotconnected(i) || InPlayerList(i) || Net_InStream(i) || s_left[i])
                    continue;
                mmulti_setextraslot(-1);
                s_hSlot = -1;
                s_hState = LJH_IDLE;
                break;
            }
            if (s_hSlot >= 0)
            {
                if (now - s_seenMs[s_hSlot] > LJ_ANNOUNCE_TIMEOUT)
                    HostForgetNewcomer("it does not answer", 0);
                else
                    s_hSince = now;
            }
        }
        break;

    case LJH_PREPARE:
        if (s_hSentLevel != s_levelCount)
            HostSendLevel();            // the level has changed since it was told
        else if (s_hReadyLevel == s_levelCount && ready2send && !ExitLevel
                 && (!s_hRetrying || now - s_hRetryFrom >= LJ_RETRY))
            HostBeginFreeze();
        else if (now - s_hSince > LJ_PREPARE_TIMEOUT)
            HostForgetNewcomer("it did not get the level loaded", LJ_REFUSE_FAILED);
        else if (now - s_hHeardMs > LJ_PREPARE_SILENT)
            HostForgetNewcomer("it has stopped answering", 0);
        else if (now - s_hLastSend > LJ_KEEPALIVE)
        {
            // Still wanted.  (Between two levels the host says nothing.)
            uint8_t body[4];
            NNB_put32((char *)body, SW_NetSnapshotFormat());
            HostSend(s_hSlot, LJ_ANNOUNCE, body, sizeof(body));
            s_hLastSend = now;
        }
        break;

    case LJH_FREEZE:
    {
        int i, waiting = 0;
        TRAVERSE_CONNECT(i)
        {
            if (i == myconnectindex || s_dead[i] || !Net_InStream(i) || s_freezeAck[i] == s_freezeNumber)
                continue;
            if (mmulti_slotgone(i))
                HostGiveUpOn(i, "closed its connection");
            else if (now - s_hSince > LJ_FREEZE_TIMEOUT
                     || (now - s_hSince > LJ_FREEZE_SILENT && now - s_inputMs[i] > (uint32_t)s_inputTimeout))
                HostGiveUpOn(i, "does not answer");
            else
                waiting = 1;
        }
        if (!waiting)
            HostFinishFreeze();
        break;
    }
    }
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

void SW_NetService(void)
{
    if (!CommEnabled || NetBroadcastMode)
        return;

    if (!IsHost())
    {
        if (s_goPending)
            PlayerGo();
        else if (s_lateJoin && ready2send && timerGetTicks() - s_inputMs[connecthead] > LJ_HOST_SILENT)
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
    if (len < 2)
        return 0;

    int const host = IsHost();

    if (!host && from == connecthead)
        s_jHeardMs = timerGetTicks();

    switch (pkt[1])
    {
    case LJ_ROSTER:
        if (host || from != connecthead || len < 4)
            break;
        s_lateJoin = 1;
        SetPlayerList(NNB_get16(&pkt[2]));
        OrigCommPlayers = numplayers;
        LOG_F(INFO, "The host's match starts with %d player(s) and can be joined while it runs", (int)CommPlayers);
        break;

    case LJ_ANNOUNCE:
        if (host || from != connecthead || len < 6 || s_joiner || ready2send)
            break;
        s_lateJoin = 1;
        s_joiner = 1;
        s_jStatus = "Waiting for the host";
        // Until it is taken in, this player and the host are all it knows of.
        SetPlayerList((1u << connecthead) | (1u << myconnectindex));
        OrigCommPlayers = numplayers;
        LOG_F(INFO, "Late join: the host's match is already running");
        if (NNB_get32(&pkt[2]) != SW_NetSnapshotFormat())
            s_jRefused = LJ_REFUSE_FORMAT;
        return 1;

    case LJ_HELLO:
        if (!host || from != s_hSlot || len < 6 + 32)
            break;
        if (pkt[2] == LJ_STAGE_GIVING_UP)
        {
            s_hAbort = 1;
            break;
        }
        s_hHeard = 1;
        s_hHeardMs = timerGetTicks();
        s_hReadyLevel = pkt[2] == LJ_STAGE_LEVEL_LOADED ? pkt[3] : -1;
        s_hColor = pkt[4];
        s_hAutoRun = pkt[5];
        memcpy(s_hName, &pkt[6], 32);
        s_hName[31] = 0;
        break;

    case LJ_LEVEL:
        if (host || !s_joiner || from != connecthead || len < 6 + (int)sizeof(gNET))
            break;
        s_jLevelCount = pkt[2];
        s_jLevel = (int16_t)NNB_get16(&pkt[3]);
        s_jSkill = (int8_t)pkt[5];
        memcpy(&s_jNet, &pkt[6], sizeof(gNET));
        s_jLevelPending = 1;
        return 1;

    case LJ_FREEZE:
        if (host || s_joiner || from != connecthead || len < 3)
            break;
        s_frozen = 1;
        {
            uint8_t ack[3] = { PACKET_TYPE_LATEJOIN, LJ_FREEZE_ACK, pkt[2] };
            netsendpacket(connecthead, ack, sizeof(ack));
        }
        break;

    case LJ_FREEZE_ACK:
        if (host && len >= 3 && (unsigned)from < MAX_SW_PLAYERS_REG)
            s_freezeAck[from] = pkt[2];
        break;

    case LJ_CHUNK:
    {
        if (host || !s_joiner || from != connecthead || len < 8)
            break;
        int const seq = NNB_get16(&pkt[2]), pieces = NNB_get16(&pkt[4]), bytes = NNB_get16(&pkt[6]);
        if (pieces <= 0 || seq >= pieces || bytes > LJ_CHUNK_SIZE || len < 8 + bytes)
            break;
        if (!s_jData || pieces != s_jPieces)
        {
            Xfree(s_jData);
            Xfree(s_jSeen);
            s_jData = (uint8_t *)Xmalloc(pieces * LJ_CHUNK_SIZE);
            s_jSeen = (uint8_t *)Xcalloc(pieces, 1);
            s_jPieces = pieces;
            s_jGot = 0;
        }
        if (!s_jSeen[seq])
        {
            memcpy(&s_jData[seq * LJ_CHUNK_SIZE], &pkt[8], bytes);
            s_jSeen[seq] = 1;
            s_jGot++;
        }
        s_jStatus = "Receiving the match";
        break;
    }

    case LJ_GO:
    {
        if (host || from != connecthead || len < LJ_GO_SIZE)
            break;
        int j = 2;
        s_go.slot = pkt[j++];
        s_go.tick = NNB_get32(&pkt[j]); j += 4;
        s_go.mask = NNB_get16(&pkt[j]); j += 2;
        s_go.format = NNB_get32(&pkt[j]); j += 4;
        s_go.color = pkt[j++];
        s_go.autoRun = pkt[j++];
        memcpy(s_go.name, &pkt[j], 32); j += 32;
        s_go.name[31] = 0;
        s_go.rawSize = NNB_get32(&pkt[j]); j += 4;
        s_go.packedSize = NNB_get32(&pkt[j]); j += 4;
        s_go.crc = NNB_get32(&pkt[j]); j += 4;
        s_goPending = 1;
        return 1;   // what follows belongs to the match after the stop
    }

    case LJ_REFUSE:
        if (host || !s_joiner || from != connecthead || len < 3)
            break;
        s_jRefused = pkt[2];
        return 1;
    }

    return 0;
}

// ---------------------------------------------------------------------------
// The newcomer.
// ---------------------------------------------------------------------------

static void JoinerSay(int stage)
{
    uint8_t pkt[6 + 32] = {};
    pkt[0] = PACKET_TYPE_LATEJOIN;
    pkt[1] = LJ_HELLO;
    pkt[2] = (uint8_t)stage;
    pkt[3] = (uint8_t)s_jLevelCount;
    pkt[4] = (uint8_t)gs.NetColor;
    pkt[5] = (uint8_t)(gs.AutoRun != 0);
    // (as InitNetPlayerOptions() names a player at a normal start)
    if (!CommPlayerName[0])
        sprintf(CommPlayerName, "PLAYER %d", myconnectindex + 1);
    Bstrupr(CommPlayerName);
    Bstrncpyz((char *)&pkt[6], CommPlayerName, 32);
    netsendpacket(connecthead, pkt, sizeof(pkt));
}

static void JoinerDraw(void)
{
    short w, h;
    DrawLoadLevelScreen();
    sprintf(ds, "JOINING A MATCH IN PROGRESS");
    MNU_MeasureString(ds, &w, &h);
    MNU_DrawString(TEXT_TEST_COL(w), 170, ds, 1, 16);
    MNU_MeasureString(s_jStatus, &w, &h);
    MNU_DrawString(TEXT_TEST_COL(w), 180, s_jStatus, 1, 16);
    videoNextPage();
}

static int JoinerFail(const char *why)
{
    LOG_F(ERROR, "Late join failed: %s", why);
    JoinerSay(LJ_STAGE_GIVING_UP);
    int other;
    mmulti_getpacket(&other, NULL);
    Xfree(s_jData); s_jData = NULL;
    Xfree(s_jSeen); s_jSeen = NULL;
    s_joiner = 0;
    return 0;
}

// The host said GO: read the match and step into it.
static int JoinerEnter(void)
{
    s_goPending = 0;

    if (s_go.slot != myconnectindex)
        return JoinerFail("the host let somebody else in");
    if (s_go.format != SW_NetSnapshotFormat())
        return JoinerFail("the host runs another build or other game data");
    if (!s_jData || s_jGot < s_jPieces || s_go.packedSize > (uint32_t)(s_jPieces * LJ_CHUNK_SIZE)
        || NNB_FileCrc((const char *)s_jData, (int)s_go.packedSize) != s_go.crc)
        return JoinerFail("the match arrived incomplete");

    uint8_t *const raw = (uint8_t *)Xmalloc(s_go.rawSize + 1);
    int const got = LZ4_decompress_safe((const char *)s_jData, (char *)raw, (int)s_go.packedSize, (int)s_go.rawSize);
    Xfree(s_jData); s_jData = NULL;
    Xfree(s_jSeen); s_jSeen = NULL;
    if (got != (int)s_go.rawSize)
    {
        Xfree(raw);
        return JoinerFail("the match could not be unpacked");
    }

    // The level is loaded; what is read now takes the place of all of it.
    int const failed = SW_LoadNetSnapshot(raw, s_go.rawSize);
    Xfree(raw);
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

    StartInputAgain();
    s_joiner = 0;       // one of the players from here on
    s_enteredLate = 1;
    LOG_F(INFO, "Late join: in the match as player %d, level %d, %d player(s)", myconnectindex, (int)Level, (int)CommPlayers);
    MeetAndGoOn();
    return 1;
}

int SW_NetLateJoinClient(void)
{
    uint32_t lastSay = 0, lastDraw = 0;
    int levelLoaded = 0;

    ready2send = 0;
    s_jHeardMs = timerGetTicks();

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
            s_jStatus = "Waiting for the host to stop the match";
            lastSay = 0;
            s_jHeardMs = timerGetTicks();   // (loading took its time)
        }

        if (s_goPending)
            return JoinerEnter();

        if (now - lastSay > 500)
        {
            JoinerSay(levelLoaded ? LJ_STAGE_LEVEL_LOADED : LJ_STAGE_LISTENING);
            lastSay = now;
        }
        if (now - lastDraw > 100)
        {
            JoinerDraw();
            lastDraw = now;
        }
        if (timerGetTicks() - s_jHeardMs > LJ_JOINER_TIMEOUT)
            return JoinerFail("the host does not answer");
    }
}
