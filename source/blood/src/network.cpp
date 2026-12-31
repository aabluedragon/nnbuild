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
#include "build.h"
#include "mmulti.h"
#include "pragmas.h"
#ifndef NETCODE_DISABLE
#include "enet.h"
#include "nnbspectator.h"
#include "enet_webnet.h"     // players in web browsers join through the same socket
#endif
#include "compat.h"
#include "crc32.h"
#include "renderlayer.h"
#include "callback.h"
#include "chatpipe.h"
#include "config.h"
#include "controls.h"
#include "eventq.h"
#include "globals.h"
#include "network.h"
#include "nnbzeroping.h"
#include "movementaim.h"
#include "weapon.h"
#include "actor.h"
#include "tile.h"
#include "gameutil.h"
#include "nnbbots.h"
#include "nnbrotation.h"
#include "netshared.h"       // NNBuild: shared masterserver-client + file-transfer glue
#include "netshared_enet.h"  // shared enet-transport glue (NAT punch)
#include <deque>
#include <vector>
#include "nnbscore.h"        // NNBuild: scoreboard ping
#include "nnbsynccheck.h"    // NNBuild: the desync check every game uses
#include "nnblockstep.h"     // NNBuild: the lockstep loop every game shares
#include "nnblatejoin.h"     // NNBuild: taking players into a running match, the waits (every game)
#include "nnbstate.h"        // NNBuild: the state of the match for a newcomer, one container for every game
#include "nnbresync.h"       // NNBuild: state sync, the host's state repairs a player's in place (every game)
#include "nnbstream.h"       // NNBuild: the state stream, the host's state goes to every player all the time (every game)
#include "nnbresume.h"
#include "nnbrewindstate.h"
#include "nnbsimloops.h"     // NNBuild: the loops the game logic has on, in the state
extern int g_nnbStateRate;   // mmulti.cpp: --staterate (glue/netargs.h)
extern int g_nnbStateKb;     // mmulti.cpp: --statekb
#include "nnbrewind.h"       // NNBuild: lag compensation, a shot hits what the shooter saw (every game)
extern int g_nnbNoLagComp;   // mmulti.cpp: --nolagcomp
#include "nnbpacket.h"       // NNBuild: writing and reading the bytes of a message (every game)
#include "ai.h"
#include "blood.h"
#include "endgame.h"
#include "levels.h"
#include "loadsave.h"
#include "matchdemo.h"
#include "demo.h"
#include "menu.h"
#include "mirrors.h"
#include "player.h"
#include "sectorfx.h"
#include "screen.h"
#include "asound.h"
#include "weather.h"
#include "db.h"
#include "seq.h"
#include "sfx.h"
#include "sound.h"
#include "view.h"

char packet[576];
bool gStartNewGame = 0;
PACKETMODE gPacketMode = PACKETMODE_1;
static PACKETMODE s_localPacketMode = PACKETMODE_0;

// Keep the command-line preference for a later game on this machine.
// A participant in a running match must use its host's input layout.
static void netUseHostPacketMode(PACKETMODE mode)
{
    if (s_localPacketMode == PACKETMODE_0)
        s_localPacketMode = gPacketMode;
    gPacketMode = mode;
    LOG_F(INFO, "Blood net: using the host's %s packet mode", mode == PACKETMODE_2 ? "broadcast" : "master/slave");
}
ClockTicks gNetFifoClock = 0;
int gNetFifoTail = 0;
int gNetFifoHead[kMaxPlayers];
int gNetFifoMasterTail = 0;
GINPUT gFifoInput[256][kMaxPlayers];

// ---------------------------------------------------------------------------
// NNBuild: async netplay (glue/nnbasync.h): the host never waits for a player.
// ---------------------------------------------------------------------------
int gNetAsyncChoice = 1;
// Host, for each player: its input numbering and lead, its newest input (what
// a stand-in repeats), and what its late inputs did that no tick took yet.
// (An input travels whole, not as a change, so nothing more is kept.)
static nnb_asyncin_t s_asyncIn[kMaxPlayers];
static GINPUT s_asyncInLast[kMaxPlayers], s_asyncInCarry[kMaxPlayers];
static nnb_asyncbase_t s_asyncBase[kMaxPlayers];   // what each tick's stand-in had (glue/nnbasync.h)
// Player: the host's reports of how early our inputs arrive, for our clock.
static nnb_asyncclock_t s_asyncClock;
// Player: its turning and walking the match has yet to use (glue/nnbasync.h).
static nnb_asyncowed_t s_asyncOwed;
static BloodMovementAim s_walkAim;
// What a late input carries (glue/nnbasync.h): turning, looking, walking.
struct netOwed
{
    enum { aimAxes = 2 };
    static int32_t get(GINPUT const &in, int k) { return k == 0 ? in.q16turn : k == 1 ? in.q16mlook : k == 2 ? in.forward : in.strafe; }
    static void set(GINPUT &in, int k, int32_t v)
    {
        if (k == 0) in.q16turn = v;
        else if (k == 1) in.q16mlook = v;
        else if (k == 2) in.forward = NNB_AsyncClamp16(v);
        else in.strafe = NNB_AsyncClamp16(v);
    }
};

bool netAsync(void)
{
    return gPacketStartGame.bAsync && gPacketMode == PACKETMODE_1 && numplayers > 1;
}

// The live camera has already seen these local mouse deltas. A late host
// row moves them into future simulation ticks. Keep them in the camera until
// those ticks take them up, so repaying a turn cannot accelerate the view.
void netCaptureAim(nnb_poseaim_t &pose, int32_t tick, int32_t from)
{
    s_walkAim.end = s_walkAim.first;
    if (gNetMode != NETWORK_CLIENT || !netAsync())
    {
        pose = {};
        return;
    }
    NNB_AsyncCaptureAim(pose, s_asyncOwed, tick, gNetFifoHead[myconnectindex], gNetFifoHead[connecthead], 256,
                        [](int t) -> GINPUT const & { return gFifoInput[t & 255][myconnectindex]; }, netOwed{});
    if (pose.tick == tick && from >= 0 && !VanillaMode())
        s_walkAim.prepare(from, tick, pose.aim.pending[0],
                          [](int t) { return gFifoInput[t & 255][myconnectindex].q16turn; });
}

int32_t netWalkHeading(int32_t tick, int32_t predicted)
{
    return s_walkAim.heading(tick, predicted);
}

// The match is an async one, whether or not anybody is in it with the host yet
// (a newcomer is taken in without stopping it: BlJoinHost).
static bool netAsyncMatch(void)
{
    return gPacketStartGame.bAsync && gPacketMode == PACKETMODE_1;
}

// Async host: what a late input did that its tick's stand-in did not, kept for
// the player's next tick: its turning and looking add up, its walking less
// what the stand-in walked (glue/nnbasync.h), and its events (a key, an item
// used, a weapon chosen) happen then. Preserve a new trigger press even
// when the next input already released it.
static void netAsyncCarry(int p, GINPUT &carry, GINPUT const &late, int32_t tick)
{
    NNB_AsyncCarryLate(&s_asyncBase[p], tick, NNB_ASYNC_OWED_N, late, netOwed{});
    carry.keyFlags.word |= late.keyFlags.word;
    carry.keyFlags.isTyping = 0; // transient status follows the latest row
    carry.useFlags.byte |= ctrlUseKeys(late.useFlags);   // (how old its view was is the next input's to say)
    if (late.newWeapon)
        carry.newWeapon = late.newWeapon;
}

static void netAsyncTakeCarry(int p, GINPUT &in, GINPUT &carry)
{
    NNB_AsyncTakeCarry(&s_asyncBase[p], NNB_ASYNC_OWED_N, in, netOwed{});
    in.buttonFlags.shoot |= carry.buttonFlags.shoot;
    in.buttonFlags.shoot2 |= carry.buttonFlags.shoot2;
    in.keyFlags.word |= carry.keyFlags.word;
    in.useFlags.byte |= ctrlUseKeys(carry.useFlags);
    if (!in.newWeapon)
        in.newWeapon = carry.newWeapon;
    carry = {};
}

// Lag compensation (below, "Lag compensation"): the host bounds what a
// player's input says of how old its view was.
static int32_t s_rewindLead[kMaxPlayers];   // host: how far ahead of its tick each player's last input came
static void netRewindBound(int p, GINPUT &in);

// Missing input retains the game's held movement and buttons. The shared
// stand-in records any extrapolated turn before late input is applied.
static void netAsyncStandIn(int p, GINPUT &in, int32_t tick)
{
    GINPUT const &last = s_asyncInLast[p];
    in = {};
    if (NNB_AsyncStandInHolds(&s_asyncIn[p]))
    {
        in = ctrlHeldInput(last);
        auto const released = NNB_AsyncUnheldFire(s_asyncBase[p], s_asyncIn[p].missing);
        if (released & 1)
            in.buttonFlags.shoot = 0;
        if (released & 2)
            in.buttonFlags.shoot2 = 0;
        in.useFlags.rewind = last.useFlags.rewind;   // (the fire button it holds is held in the view it was pressed in)
    }
    in.keyFlags.isTyping = last.keyFlags.isTyping;
    in.buttonFlags.inMenu = last.buttonFlags.inMenu;
    NNB_AsyncStandInMade(&s_asyncBase[p], tick, NNB_ASYNC_OWED_N, in, netOwed{}, 2, s_asyncIn[p].missing);
    netAsyncTakeCarry(p, in, s_asyncInCarry[p]);
    netRewindBound(p, in);
}

static PlayerActivity netActivity(GINPUT const &input)
{
    if (input.buttonFlags.inMenu)
        return kActivityMenu;
    return input.keyFlags.isTyping ? kActivityTyping : kActivityNone;
}

static void netStreamHeard(int p, bool bNewcomer);
// Async host: a player's input came. It fills its own tick if that is still to
// be sent (inputs come in order: the player's next one), and is otherwise
// carried into the next.
static void netAsyncReceive(int p, GINPUT const &in)
{
    netStreamHeard(p, false);   // (the state stream: a newcomer is in)
    NNB_AsyncObserveInput(&s_asyncBase[p], s_asyncIn[p].next, in, netOwed{},
                          in.buttonFlags.shoot | (in.buttonFlags.shoot2 << 1));
    s_asyncInLast[p] = in;
    int32_t const n = NNB_AsyncArrived(&s_asyncIn[p], gNetFifoMasterTail);
    s_rewindLead[p] = n - gNetFifoMasterTail;
    if (n < gNetFifoHead[p])
    {
        s_asyncIn[p].late++;
        s_asyncInCarry[p].buttonFlags.shoot |= s_asyncBase[p].pressedFire & 1;
        s_asyncInCarry[p].buttonFlags.shoot2 |= (s_asyncBase[p].pressedFire >> 1) & 1;
        netAsyncCarry(p, s_asyncInCarry[p], in, n);
        return;
    }
    GINPUT &row = gFifoInput[gNetFifoHead[p]&255][p];
    row = in;
    netAsyncTakeCarry(p, row, s_asyncInCarry[p]);
    netRewindBound(p, row);
    gPlayerActivity[p] = netActivity(row);
    gNetFifoHead[p]++;
}

static void netRewindReset(void);

// Inputs are numbered from 0 again (a new count of ticks: netResetState, and
// the state of the match loaded when a player joins).
void netAsyncReset(void)
{
    for (int p = 0; p < kMaxPlayers; p++)
    {
        NNB_AsyncInReset(&s_asyncIn[p]);
        s_asyncInLast[p] = s_asyncInCarry[p] = {};
        NNB_AsyncBaseReset(&s_asyncBase[p]);
    }
    NNB_AsyncClockReset(&s_asyncClock);
    timerSlewClockStop();   // and a move of the input clock still being made
    NNB_AsyncOwedReset(&s_asyncOwed);
    s_walkAim = {};
    netRewindReset();   // and where everybody was (lag compensation) is of the old count
}

// Every machine: from tick <nTick> on, the host's tick inputs carry the input of
// the newcomer in <p> (a match that does not stop for it); the host numbers its
// inputs from there.
static void netStartSlotInputs(int p, int nTick)
{
    gFifoInput[(nTick-1)&255][p] = {};
    gNetFifoHead[p] = nTick;
    NNB_AsyncInReset(&s_asyncIn[p]);
    s_asyncIn[p].next = nTick;
    s_asyncInLast[p] = s_asyncInCarry[p] = {};
    NNB_AsyncBaseReset(&s_asyncBase[p]);
    s_rewindLead[p] = 0;
}
nnb_lag_t gNetLag = { 1 };   // NNBuild: the buffer and clock of the lockstep loop every game shares (glue/nnblockstep.h)
unsigned int gChecksum[4];
nnb_synccheck_t gBloodSync;   // glue/nnbsynccheck.h
int gInitialNetPlayers = 0;
PlayerActivity gPlayerActivity[kMaxPlayers];
int gPlayerReady[kMaxPlayers];
bool bNoResend = true;
bool gRobust = false;
bool bOutOfSync = false;
bool ready2send = false;
bool gNetNotifyProfileUpdate = false; // inform the user that their gProfile settings will update upon next respawn (needed to keep game in sync)
static bool netTakeName(int nPlayer);   // NNBuild: a new name counts at once (below)
static bool netTakeLooks(int nPlayer);  // NNBuild: a new colour or model shows at once (below)
bool gNetNotifySpectating = false; // inform every player that we're spectating

NETWORKMODE gNetMode = NETWORK_NONE;

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
// NNBuild: the web build joins the host named in its page's address (?join=).
// When the join comes to nothing, or the host is lost, the page loads again
// without that address, which brings the game back at its menu, and says why
// (nnbRestart in platform/web/index.html). Does not return.
static void netWebBackToMenu(const char *reason)
{
    LOG_F(INFO, "%s Returning to the menu.", reason);
    mmulti_webrestart("menu", reason);
}
#endif
char gNetAddress[48];
// PORT-TODO: Use different port?
int gNetPort = kNetDefaultPort;
int gNetPortLocal = -1;

const short kNetVersion = 0x252;   // 0x252: nine network slots for a dedicated eight-player Bloodbath
                                   // 0x251: --zeroping's projectiles and environment (glue/nnbzpfields.h): the host's choice rides in every input (SYNCFLAGS::zpMatch)
                                   // 0x250: a dedicated host's slot has no player sprite
                                   // 0x24f: lag compensation (glue/nnbrewind.h): four bits of every input say how old the view was, and every computer acts on them;
                                   // 0x24e: the state stream (glue/nnbstream.h): a third enet channel, and DONE also answers a key;
                                   // 0x24d: state sync (packets 236 to 238, glue/nnbresync.h); 0x24c: async netplay (PKT_STARTGAME.bAsync, glue/nnbasync.h)
                                     // 0x247: the shared file transfer (glue/nnbxfer.h); 0x248: the state of the match in pieces;
                                   // 0x249: the state in the container every game shares (glue/nnbstate.h), messages by glue/nnbpacket.h;
                                   // 0x24a: the state is the same for 32-bit and 64-bit programs;
                                   // 0x24b: a spectator's body is out of the world (playerHideSpectators), so the
                                   // world goes on differently from 0x24a's

PKT_STARTGAME gPacketStartGame;

// NNBuild: joining a match that is already running. The notes are above
// netLateJoinUpdate().
bool gNetLateJoin = false;
bool gNetStartNow = false;
int gNetMaxPlayers = 0;
bool gNetJoining = false;

enum {
    kNetJoinNone = 0,
    kNetJoinConnected,      // connected and told to wait; it is still loading the game
    kNetJoinReady,          // it asked for the state of the match
};
static char s_joinState[kMaxPlayers];       // host: players who are connected but not in the match yet
static PROFILE s_joinProfile[kMaxPlayers];  // host: their names and settings
static bool s_playerGone[kMaxPlayers];      // the connection to this player is lost; it leaves the game with the host's inputs
static bool s_quitInjected[kMaxPlayers];    // host: the input that takes it out of the game has been made
static bool s_freezePending = false;        // player: the host asked us to stop at s_freezeTick
static int s_freezeTick = 0;
static char s_goState = 0;                  // player: the host's answer after the stop. 1: a player comes in, 2: nobody does
static int s_goPlayer = 0;
static PROFILE s_goProfile;

// The host schedules one spawn at a time, but the reliable game channel
// can deliver several to a client before it runs the first spawn tick.
// Keep the announcements (and early disconnects) in simulation order.
struct BlAdmission
{
    int slot, tick;
    PROFILE profile;
    bool disconnected;
};
static nnb_pendingjoins_t<BlAdmission, kMaxPlayers> s_admissions;
static bool s_newGamePending;
static int s_lastJoinTick = -1;
static int s_lastJoinSlot = -1;
static PKT_STARTGAME s_requestedGame;

static bool netScheduleAdmission(int slot, int tick, PROFILE profile)
{
    profile.name[MAXPLAYERNAME-1] = 0;
    if (!s_admissions.add({ slot, tick, profile, false }))
        return false;
    netStartSlotInputs(slot, tick);
    LOG_F(INFO, "Blood net: player %d (%s) comes in at tick %d; the match does not stop", slot, profile.name, tick);
    return true;
}

// Decode the host's input row in slot order, even when our simulation
// hasn't spawned all the players whose inputs are already on the wire.
static int netTickPlayers(int nTick, int *pList)
{
    int n = 0;
    for (int p = connecthead; p >= 0; p = connectpoint2[p])
        pList[n++] = p;
    for (int i = 0; i < s_admissions.count && s_admissions.entries[i].tick <= nTick; ++i)
    {
        int const slot = s_admissions.entries[i].slot;
        int k = 0;
        while (k < n && pList[k] < slot)
            ++k;
        if (k < n && pList[k] == slot)
            continue;
        memmove(pList + k + 1, pList + k, (n - k) * sizeof(*pList));
        pList[k] = slot;
        ++n;
    }
    return n;
}

// Packets of the game channel that belong to joining a running match.
enum {
    kNetPktJoinReady  = 242,    // joining player -> host: send me the state
    kNetPktJoinFreeze = 243,    // host -> players: stop at this tick
    kNetPktJoinGo     = 244,    // host -> players: add this player (or nobody) and go on
    kNetPktJoinState  = 245,    // host -> joining player: a piece of the state (glue/nnblatejoin.h)
    kNetPktServerCommand = 246, // player -> host: a "!command" for the host's script (scripting.cpp)
    kNetPktServerMessage = 247, // host -> player: a line of the host's script, shown as "Server: ..."
    kNetPktScorePing  = 239,    // host -> players: the players' pings, for the player list (not game state)
    // State sync (glue/nnbresync.h, netResyncUpdate below).
    kNetPktResyncAsk   = 236,   // player -> host: send me the state of the match. [why 1][tick 4][base tick 4]
    kNetPktResyncState = 237,   // host -> that player: a piece of it. [id 1][piece 2][pieces 2][bytes 2][data]
    kNetPktResyncDone  = 238,   // player -> host: what became of it. [tick 4][at 4][ok 1]
    kNetPktInputResume = 235,   // player -> host: input gap after a suspension
};

// Why the host turned a connection away (the number that comes with the disconnect).
enum {
    kNetByeFull = 1,
    kNetByeInProgress,
    kNetByeDifferentBuild,
    kNetByeShutdown,
    kNetByeState,
    kNetByeFiles,
};

// The state of the match is a saved game, and a saved game is made of the
// program's own structures. Host and joining player must have them alike.
// Their pointers are left out of it (LoadSave::WriteParts), so a 32-bit and a
// 64-bit program can be in one match; the sizes are those of what it holds.
struct PKT_JOININFO {
    short netVersion, byteVersion;
    int sizePlayer, sizeXSprite, sizeSprite, sizeXSector, sizeXWall, sizeGameOptions, sizeProfile;
    char zIniName[32];  // the episode file, without its folder, in capitals: it names the levels, and the game looks at it
};

static void netJoinInfoFill(PKT_JOININFO *pInfo)
{
    memset(pInfo, 0, sizeof(*pInfo));
    pInfo->netVersion = kNetVersion;
    pInfo->byteVersion = BYTEVERSION;
    pInfo->sizePlayer = LoadSave::NetPlayerSize();
    pInfo->sizeXSprite = LoadSave::NetXSpriteSize();
    pInfo->sizeSprite = (int)sizeof(spritetype);
    pInfo->sizeXSector = (int)sizeof(XSECTOR);
    pInfo->sizeXWall = (int)sizeof(XWALL);
    pInfo->sizeGameOptions = (int)sizeof(GAMEOPTIONS);
    pInfo->sizeProfile = (int)sizeof(PROFILE);
    const char *pzIni = BloodIniFile;
    for (const char *p = BloodIniFile; *p; p++)
        if (*p == '/' || *p == '\\')
            pzIni = p+1;
    Bstrncpyz(pInfo->zIniName, pzIni, sizeof(pInfo->zIniName));
    Bstrupr(pInfo->zIniName);
}

// Why the two differ, for the log.
static void netJoinInfoDescribe(char *pzText, size_t nTextSize, const PKT_JOININFO *pTheirs, const PKT_JOININFO *pMine)
{
    if (Bstrcmp(pTheirs->zIniName, pMine->zIniName))
        Bsnprintf(pzText, nTextSize, "it plays %.31s and we play %.31s", pTheirs->zIniName, pMine->zIniName);
    else
        Bsnprintf(pzText, nTextSize, "the two programs are not built alike (net version %x and %x, save version %d and %d, "
                  "player data of %d and %d bytes)", pTheirs->netVersion, pMine->netVersion, pTheirs->byteVersion,
                  pMine->byteVersion, pTheirs->sizePlayer, pMine->sizePlayer);
}

// The state of the match (kNetPktJoinState) is one container every game
// shares (glue/nnbstate.h). Its format is the checksum of PKT_JOININFO: a
// newcomer whose program or episode file differs from the host's is told so.
// Its sections:
//   JOIN  the player list as every machine has it and the counts the waits use
//   RNG   the game's random numbers: a saved game does not hold their seed
//   PLYR  the settings the players changed, to be used when they next enter the level
//   PNET  playerNetStateWrite()
//   SAVE  the saved game
static uint32_t netStateFormat(void)
{
    PKT_JOININFO info;
    netJoinInfoFill(&info);
    return Bcrc32(&info, sizeof(info), 0);
}

extern unsigned int randSeed;           // misc.cpp
extern int gChokeCounter[kMaxPlayers];  // blood.cpp
extern int gLevelStartCount;            // blood.cpp

#ifndef NETCODE_DISABLE
ENetAddress gNetENetAddress;
ENetAddress gNetENetAddressLocal;
ENetHost *gNetENetServer;
ENetHost *gNetENetClient;
ENetPeer *gNetENetPeer;
ENetPeer *gNetPlayerPeer[kMaxPlayers];
// A new process at the old endpoint waits for the quit input to be
// consumed. Until then the old player's slot belongs to the running match.
static ENetPeer *s_rejoinPeer[kMaxPlayers];
bool gNetENetInit = false;

#define kENetFifoSize 2048

//ENetPacket *gNetServerPacketFifo[kENetFifoSize];
//int gNetServerPacketHead, gNetServerPacketTail;
ENetPacket *gNetPacketFifo[kENetFifoSize];
int gNetPacketHead, gNetPacketTail;

enum BLOOD_ENET_CHANNEL {
    BLOOD_ENET_SERVICE = 0,
    BLOOD_ENET_GAME,
    // NNBuild: the lane that may lose some (the state stream, glue/nnbstream.h):
    // the host's snapshots, each datagram sent once, in no order
    // (ENET_PACKET_FLAG_UNSEQUENCED), and not held back by a message of the
    // other two that waits for its acknowledgement.
    BLOOD_ENET_STREAM,
    BLOOD_ENET_KEYS,
    BLOOD_ENET_FILES,  // client replies to content offers
    BLOOD_ENET_CHANNEL_MAX
};

// The most bytes of one datagram of that lane, as mmulti's MMULTI_STREAM_MAX
// for the other games: with enet's own bytes it is one datagram on every kind
// of connection (a browser's carries 1099; when enet puts other messages of
// the same moment into the same datagram, a browser's is cut in two and put
// together again, webnet_frag.h).
enum { kNetStreamMax = 1040 };

enum BLOOD_SERVICE {
    BLOOD_SERVICE_CONNECTINFO = 0,
    BLOOD_SERVICE_CONNECTID,
    BLOOD_SERVICE_SENDTOID,
    BLOOD_SERVICE_LATEJOIN,     // NNBuild: host -> new connection: the match is running, this is your number, wait
};

static nnb_chunkin_t s_joinStateIn;   // joining player: the pieces of the state (kNetPktJoinState), put together (glue/nnblatejoin.h)

// State sync (netResyncUpdate): what the host keeps for each player, and what a player keeps.
static nnb_resynchost_t s_resyncHost[kMaxPlayers];
static nnb_resyncplayer_t s_resyncPlayer;
static nnb_resyncplayer_t s_joinKey;  // A baseline can arrive before the joining state.
static int s_resyncSavedSound;      // player: the sound setting while a tick is run again silently
static bool s_resyncTickAgain;      // player: the tick being run is one of those (netResyncTickBegin)
static bool s_resyncStraySounds;    // player: sounds of sprites that may be other ones now wait to be looked at (sfxResyncNote)
// The state stream (netStreamTick, netStreamAfterTick): the host's side and a player's.
static nnb_streamhost_t s_streamHost;
// The state stream waits for a newcomer's own input (glue/nnbstream.h,
// NNB_StreamHostNewcomer).
static void netStreamHeard(int p, bool bNewcomer)
{
    if (bNewcomer)
        NNB_StreamHostNewcomer(&s_streamHost, p);
    else
        NNB_StreamHostHeard(&s_streamHost, p);
}
static nnb_streamplayer_t s_streamPlayer;
// A newcomer's state stream packets that came before it was in (BLOOD_ENET_STREAM).
static std::deque<std::vector<uint8_t>> s_heldStream;

// The state of the match goes in pieces of this size, and no more than
// kNetJoinWindow bytes of them wait to be acknowledged at a time.
enum { kNetJoinChunk = 4096, kNetJoinWindow = 128*1024, kNetJoinMaxBytes = 64<<20 };

void netServerDisconnect(void)
{
    if (gNetMode != NETWORK_SERVER)
        return;
    enet_shutdown_server(gNetENetServer, kNetByeShutdown);
    for (int p = 0; p < kMaxPlayers; p++)
        gNetPlayerPeer[p] = s_rejoinPeer[p] = NULL;
}

void netClientDisconnect(void)
{
    ENetEvent event;
    if (gNetMode != NETWORK_CLIENT || gNetENetPeer == NULL)
        return;
    enet_peer_disconnect_later(gNetENetPeer, 0);
    bool bDisconnectStatus = false;
    if (enet_host_service(gNetENetClient, &event, 3000) > 0)
    {
        switch (event.type)
        {
        case ENET_EVENT_TYPE_DISCONNECT:
        case ENET_EVENT_TYPE_DISCONNECT_TIMEOUT:
            bDisconnectStatus = true;
            break;
        default:
            break;
        }
    }
    if (!bDisconnectStatus)
        enet_peer_reset(gNetENetPeer);
    gNetENetPeer = NULL;
}
#endif

void netResetToSinglePlayer(void)
{
    BL_DemoCut();
    myconnectindex = connecthead = 0;
    gInitialNetPlayers = gNetPlayers = numplayers = 1;
    connectpoint2[0] = -1;
    gGameOptions.nGameType = kGameTypeSinglePlayer;
    gNetMode = NETWORK_NONE;
    UpdateNetworkMenus();
    gGameMenuMgr.Deactivate();
    gNetNotifyProfileUpdate = false;
    gPlayerRoundEnding = 0;
    r_mirrormodemulti = 0;
}

static void netSendPacket(int nDest, char *pBuffer, int nSize, int from = -1)
{
#ifndef NETCODE_DISABLE
    if (gNetMode == NETWORK_NONE)
        return;
    netUpdate();

    if (gNetMode == NETWORK_SERVER)
    {
        if (gNetPlayerPeer[nDest] != NULL)
        {
            ENetPacket *pNetPacket = enet_packet_create(NULL, nSize + 1, ENET_PACKET_FLAG_RELIABLE);
            nnb_writer_t w = NNB_Writer(pNetPacket->data, nSize + 1);
            NNB_Put8(&w, nnbots::controls(from) ? from : myconnectindex);
            NNB_PutBytes(&w, pBuffer, nSize);
            enet_peer_send(gNetPlayerPeer[nDest], BLOOD_ENET_GAME, pNetPacket);
            enet_host_service(gNetENetServer, NULL, 0);
        }
    }
    else
    {
        if (nDest == 0)
        {
            ENetPacket *pNetPacket = enet_packet_create(NULL, nSize + 1, ENET_PACKET_FLAG_RELIABLE);
            nnb_writer_t w = NNB_Writer(pNetPacket->data, nSize + 1);
            NNB_Put8(&w, myconnectindex);
            NNB_PutBytes(&w, pBuffer, nSize);
            enet_peer_send(gNetENetPeer, BLOOD_ENET_GAME, pNetPacket);
        }
        else
        {
            ENetPacket *pNetPacket = enet_packet_create(NULL, nSize + 3, ENET_PACKET_FLAG_RELIABLE);
            nnb_writer_t w = NNB_Writer(pNetPacket->data, nSize + 3);
            NNB_Put8(&w, BLOOD_SERVICE_SENDTOID);
            NNB_Put8(&w, nDest);
            NNB_Put8(&w, myconnectindex);
            NNB_PutBytes(&w, pBuffer, nSize);
            enet_peer_send(gNetENetPeer, BLOOD_ENET_SERVICE, pNetPacket);
        }
        enet_host_service(gNetENetClient, NULL, 0);
    }

    netUpdate();
#endif
}

static void netSendPacketAll(char *pBuffer, int nSize, int from = -1)
{
    for (int p = connecthead; p >= 0; p = connectpoint2[p])
        if (p != myconnectindex && !nnbots::controls(p))
            netSendPacket(p, pBuffer, nSize, from);
}

void netResetState(void)
{
    nnbots::reset();
    s_newGamePending = false;
    s_lastJoinTick = s_lastJoinSlot = -1;
    gNetFifoClock = gFrameClock = totalclock = 0;
    gNetFifoMasterTail = 0;
    viewResetPrediction();
    gNetFifoTail = 0;
    memset(gNetFifoHead, 0, sizeof(gNetFifoHead));
    NNB_LagReset(&gNetLag);
    netSyncReset();
    memset(gPlayerActivity, 0, sizeof(gPlayerActivity));
    memset(s_quitInjected, 0, sizeof(s_quitInjected)); // the input that removes a lost player went with the old inputs
    netAsyncReset();   // async: inputs are numbered from 0 again
    netResyncNewCount();   // state sync: a state on its way to a player is of the old count of ticks
}

static void CalcGameChecksum(int randomSample)
{
    memset(gChecksum, 0, sizeof(gChecksum));
    gChecksum[0] = randomSample;
    for (int p = connecthead; p >= 0; p = connectpoint2[p])
    {
        if (!gPlayer[p].pSprite)
            continue;

        gChecksum[1] ^= gPlayer[p].CalcNonSpriteChecksum();

        int *pBuffer = (int*)gPlayer[p].pSprite;
        int sum = 0;
        int length = sizeof(spritetype)/4;
        while (length--)
        {
            sum += *pBuffer++;
        }
        gChecksum[2] ^= sum;

        gChecksum[3] ^= gPlayer[p].pXSprite->CalcChecksum();
    }
}

// The parts of the checksum (CalcGameChecksum), for the messages.
static const char *const s_syncNames[4] = { "random numbers", "player data", "player sprites", "player extra sprite data" };

// A loss of sync: in the log, where a host without a screen and the tests can
// see it. In a match with a host that is all: the host's state puts the
// player right again (state sync, netResyncUpdate), and nobody has to know.
// Between equals (-broadcast) there is no state that is the true one, and
// the match stays lost: there it is said on the screen as before.
static void netSyncReport(nnb_synccheck_t *sc, int nCheck, int nPlayer, int32_t nFrame, uint32_t, uint32_t)
{
    LOG_F(ERROR, "Game out of sync: player %d (%s) differs from this machine (player %d) at frame %d: %s",
          nPlayer, (unsigned)nPlayer < kMaxPlayers ? gProfile[nPlayer].name : "?", myconnectindex, nFrame, sc->names[nCheck]);
    if (gPacketMode == PACKETMODE_1)
        return;
    char buffer[80];
    snprintf(buffer, sizeof(buffer), "OUT OF SYNC (%d) %d", nPlayer, nCheck);
    viewSetErrorMessage(buffer);
    bOutOfSync = 1;
}

// Every check forgotten: a new level, a loaded game, a late join.
void netSyncReset(void)
{
    // Four 32-bit sums every eight frames, at most four of them a packet.
    NNB_SyncSetup(&gBloodSync, 4, 4, 4, 8, s_syncNames);
    bOutOfSync = 0;
}

// This machine's checksum of frame <nFrame> (every eighth).
void netRecordChecksum(int nFrame)
{
    // Blood consumes one gameplay random number here before processing
    // weapons. Both prediction passes must advance it on the same frames
    // or a different pellet spread can shatter an intact prop locally.
    int const randomSample = wrand();
    if (g_nnbAhead)
        return;
    if (!gBloodSync.count)
        netSyncReset();
    CalcGameChecksum(randomSample);
    NNB_SyncRecord(&gBloodSync, nFrame, gChecksum, netSyncReport);
}

// The rest of a packet from <nPlayer>: its checksums (glue/nnbsynccheck.h).
static void netGetChecksums(int nPlayer, nnb_reader_t *r)
{
    if (!gBloodSync.count)
        netSyncReset();
    bool const bCompare = gGameOptions.nGameType != kGameTypeSinglePlayer && numplayers > 1;
    int nLeft = 0;
    const uint8_t *const p = NNB_GetRest(r, &nLeft);
    if (nLeft > 0)
        NNB_SyncUnpack(&gBloodSync, nPlayer, p, nLeft, bCompare, netSyncReport);
}

// This machine's checksums, at the end of an input packet.
static void netPutChecksums(nnb_writer_t *w)
{
    if (!gBloodSync.count)
        netSyncReset();
    if (!w->ok || w->len + NNB_SyncPackMax(&gBloodSync) > w->cap)
    {
        w->ok = false;
        return;
    }
    w->len += NNB_SyncPack(&gBloodSync, w->buf + w->len);
}

// One player's input as it travels: the flags of what changed, the movement,
// then only the parts the flags name (the flags are set here from the input).
static void netPutInput(nnb_writer_t *w, GINPUT *pInput)
{
    if (pInput->buttonFlags.byte)
        pInput->syncFlags.buttonChange = 1;
    if (pInput->keyFlags.word)
        pInput->syncFlags.keyChange = 1;
    if (pInput->useFlags.byte)
        pInput->syncFlags.useChange = 1;
    if (pInput->newWeapon)
        pInput->syncFlags.weaponChange = 1;
    if (pInput->q16mlook)
        pInput->syncFlags.mlookChange = 1;
    NNB_Put8(w, pInput->syncFlags.byte);
    NNB_Put16(w, (uint16_t)pInput->forward);
    NNB_Put32(w, (uint32_t)pInput->q16turn);
    NNB_Put16(w, (uint16_t)pInput->strafe);
    if (pInput->syncFlags.buttonChange)
        NNB_Put8(w, pInput->buttonFlags.byte);
    if (pInput->syncFlags.keyChange)
        NNB_Put16(w, pInput->keyFlags.word);
    if (pInput->syncFlags.useChange)
        NNB_Put8(w, pInput->useFlags.byte);
    if (pInput->syncFlags.weaponChange)
        NNB_Put8(w, pInput->newWeapon);
    if (pInput->syncFlags.mlookChange)
        NNB_Put32(w, (uint32_t)pInput->q16mlook);
}

static void netGetInputFields(nnb_reader_t *r, GINPUT *pInput)
{
    memset(pInput, 0, sizeof(GINPUT));
    pInput->syncFlags.byte = NNB_Get8(r);
    pInput->forward = (int16_t)NNB_Get16(r);
    pInput->q16turn = (fix16_t)NNB_Get32(r);
    pInput->strafe = (int16_t)NNB_Get16(r);
    if (pInput->syncFlags.buttonChange)
        pInput->buttonFlags.byte = NNB_Get8(r);
    if (pInput->syncFlags.keyChange)
        pInput->keyFlags.word = NNB_Get16(r);
    if (pInput->syncFlags.useChange)
        pInput->useFlags.byte = NNB_Get8(r);
    if (pInput->syncFlags.weaponChange)
        pInput->newWeapon = NNB_Get8(r);
    if (pInput->syncFlags.mlookChange)
        pInput->q16mlook = (fix16_t)NNB_Get32(r);
}

short netGetPacket(short *pSource, char *pMessage)
{
#ifndef NETCODE_DISABLE
    if (gNetMode == NETWORK_NONE)
        return 0;
    netUpdate();
    while (gNetPacketTail != gNetPacketHead)
    {
        ENetPacket *pEPacket = gNetPacketFifo[gNetPacketTail];
        gNetPacketTail = (gNetPacketTail+1)%kENetFifoSize;
        nnb_reader_t r = NNB_Reader(pEPacket->data, (int)pEPacket->dataLength);
        int nSize = (int)pEPacket->dataLength-1;
        if (nSize <= 0 || nSize > (int)sizeof(packet)) // NNBuild: nothing the game sends this way is larger than its buffer
        {
            enet_packet_destroy(pEPacket);
            continue;
        }
        *pSource = NNB_Get8(&r);     // the sender, then the message
        NNB_GetBytes(&r, pMessage, nSize);
        enet_packet_destroy(pEPacket);
        netUpdate();
        return nSize;
    }
    netUpdate();
#endif
    return 0;
}

// ===== Lag compensation (NNBuild, glue/nnbrewind.h) ==========================
//
// A player sees the others where they were some ticks ago: the newest tick
// its own computer has run, while the input it makes now is played by the
// match some ticks later. So every input says in four bits how old the view
// was that it was made in (USEFLAGS::rewind: filled in by netGetInput, bounded
// by the host in netRewindBound), every computer keeps where each player's
// sprite was at the start of the last ticks (netRewindRecord, in
// ProcessFrame), and where a player's weapon hits at once the other players
// stand where that player saw them: for the trace of a vector shot
// (actFireVector), and for the search of what such a weapon is aimed at
// (UpdateAimVector: the aiming help, and the victim of the voodoo doll). Not
// for what flies: a missile is aimed, and flies, in the present. Every
// computer does the same from the same inputs.
//
// Which tick's places. The other players are drawn from their sprites, and a
// shot is tried against their sprites: the sprite's place is what is kept.
// The input numbered H was made when this computer had run N ticks, with the
// others' sprites where they were at the start of tick N; H-N is what the
// input says. Tick H plays the input: the player turns first, then its
// weapon is processed (ProcessInput). What the weapon fires as its button is
// pressed goes where the player looks in that tick, and the others are put
// where they were at the start of tick H less its bits: tick N. But what a
// running animation fires (WeaponPlay at the top of WeaponProcess: the tommy
// gun's next bullet, the shotgun's blast) goes where the tick before left the
// player's aim (UpdateAimVector comes after it). For those the others are
// put where the tick before would have put them: the place of one tick
// earlier (netRewindAimOfLastTick). Tried a tick late, a shot aimed dead on
// at a running player would be a step beside it.
//
// The places kept are not part of a state: a computer that takes one keeps
// its own, which are the host's when it was in step, and after 32 ticks in
// any case. The bits are read from the inputs of the last ticks (gFifoInput),
// which every computer has as the host sent them; they are not kept in the
// players' records.
//
//   NNB_REWINDLOG=1       a line for every vector shot of a player (actor.cpp)
//   NNB_REWINDLOG=2       and one a second for each player, of what its input
//                         claimed and what the host allowed (netRewindBound)
static nnb_rewind_t s_rewind;
static bool s_rewindLastTick;   // what is fired now was aimed in the tick before (WeaponProcess)
static int s_rewindMoved, s_rewindMovedSector;   // for the log: players put back so far, and how many of them into another sector

// A new count of ticks (a level, a newcomer taken in; on every computer at
// the same tick): nothing kept.
static void netRewindReset(void)
{
    NNB_RewindReset(&s_rewind);
    memset(s_rewindLead, 0, sizeof(s_rewindLead));
    s_rewindLastTick = false;
}

// The host: what a player's input may claim (its round trip time bounds it).
static void netRewindBound(int p, GINPUT &in)
{
    ENetPeer const *const pPeer = gNetPlayerPeer[p];
    int const nClaimed = in.useFlags.rewind;
    in.useFlags.rewind = NNB_RewindAllowed(in.useFlags.rewind, pPeer ? (int)pPeer->roundTripTime : 0, kTicsPerSec, s_rewindLead[p],
                                           g_nnbNoLagComp != 0);
    in.syncFlags.zpMatch = NNB_ZpMatchStamp();   // and the match's --zeroping fields (glue/nnbzpfields.h)
    // Testing aid: NNB_REWINDLOG=2 also says, once a second for each player,
    // what its input claimed and what it was allowed.
    static int const bLog = getenv("NNB_REWINDLOG") ? atoi(getenv("NNB_REWINDLOG")) : 0;
    if (bLog >= 2 && gNetFifoMasterTail % kTicsPerSec == 0)
        LOG_F(INFO, "Lag compensation: player %d at tick %d says its view is %d ticks old and is allowed %d (round trip %d ms, its input came %d ticks early); %d players put back so far, %d of them into another sector; its aiming help is %d",
              p, (int)gNetFifoMasterTail, nClaimed, (int)in.useFlags.rewind, pPeer ? (int)pPeer->roundTripTime : 0, (int)s_rewindLead[p],
              s_rewindMoved, s_rewindMovedSector, (int)gProfile[p].nAutoAim);
}

// How old player <p>'s view was in its input of tick <nTick>, as the match
// has it. Lockstep has none (its players send none, and what a changed
// program sends is not acted on).
int netRewindAge(int nTick, int p)
{
    return netAsync() && nTick >= 0 ? (int)gFifoInput[nTick&255][p].useFlags.rewind : 0;
}

// At the start of a tick, before it is counted: where everybody is.
void netRewindRecord(void)
{
    if (gGameOptions.nGameType == kGameTypeSinglePlayer)
        return;
    for (int p = connecthead; p >= 0; p = connectpoint2[p])
    {
        PLAYER const *const pPlayer = &gPlayer[p];
        int const nSprite = pPlayer->nSprite;
        if ((unsigned)nSprite >= kMaxSprites || pPlayer->pSprite != &sprite[nSprite] || !pPlayer->pXSprite)
            continue;
        spritetype const *const pSprite = pPlayer->pSprite;
        bool const bAlive = pSprite->statnum == kStatDude && pPlayer->pXSprite->health > 0
                            && (unsigned)pSprite->sectnum < (unsigned)numsectors;
        NNB_RewindRecord(&s_rewind, p, gNetFifoTail, pSprite->x, pSprite->y, pSprite->z, pSprite->sectnum, bAlive, 1024);
    }
}

// WeaponProcess, around what a running animation fires: those shots were
// aimed in the tick before (see above).
void netRewindAimOfLastTick(bool bLastTick)
{
    s_rewindLastTick = bLastTick;
}

// Player <nPlayer> fires a shot that hits at once, or (<bAim>) its weapon's
// aim of this tick is being made: the other players go where it saw them.
// Returns how many were moved, listed in <pOut> (room for kMaxPlayers) for
// netRewindBack. <pnAge>, if given: how old the view was that counts.
static int netRewindOthersTo(int nPlayer, int nAt, NETREWOUND *pOut);
int netRewindOthers(int nPlayer, NETREWOUND *pOut, bool bAim, int *pnAge)
{
    if (pnAge)
        *pnAge = 0;
    if ((unsigned)nPlayer >= kMaxPlayers || gGameOptions.nGameType == kGameTypeSinglePlayer)
        return 0;
    // The tick being run is gNetFifoTail-1 (it is counted at its start); or,
    // for this player's own weapon run ahead of the match (weapon.cpp), that
    // of its input.
    int const nTick = (gWeaponAhead ? WeaponAheadTickNow() : gNetFifoTail - 1) - ((s_rewindLastTick && !bAim) ? 1 : 0);
    int const nAge = netRewindAge(nTick, nPlayer);
    if (pnAge)
        *pnAge = nAge;
    if (nAge <= 0)
        return 0;
    return netRewindOthersTo(nPlayer, nTick - nAge, pOut);
}

// The others go where they stood at the start of tick <nAt> (for one step of
// a projectile player <nPlayer> fired, moved on by its lag: weapon.cpp). Not
// in the match run ahead, nor in this player's weapon run ahead: the inputs
// those play were made with no lag.
int netRewindOthersAt(int nPlayer, int nAt, NETREWOUND *pOut)
{
    if ((unsigned)nPlayer >= kMaxPlayers || !netAsync() || gWeaponAhead || g_nnbAhead)
        return 0;
    return netRewindOthersTo(nPlayer, nAt, pOut);
}

static int netRewindOthersTo(int nPlayer, int nAt, NETREWOUND *pOut)
{
    if (nAt >= gNetFifoTail)
        return 0;
    int n = 0;
    for (int q = connecthead; q >= 0; q = connectpoint2[q])
    {
        if (q == nPlayer)
            continue;
        PLAYER const *const pOther = &gPlayer[q];
        int const nSprite = pOther->nSprite;
        nnb_rewindat_t const *const pAt = NNB_RewindAt(&s_rewind, q, nAt);
        if (!pAt || (unsigned)nSprite >= kMaxSprites || pOther->pSprite != &sprite[nSprite] || !pOther->pXSprite)
            continue;
        spritetype *const pSprite = &sprite[nSprite];
        if (pSprite->statnum != kStatDude || pOther->pXSprite->health == 0 || (unsigned)pSprite->sectnum >= (unsigned)numsectors
            || (unsigned)pAt->sect >= (unsigned)numsectors)
            continue;
        NETREWOUND *const pBack = &pOut[n++];
        pBack->nSprite = (short)nSprite;
        pBack->nSector = pSprite->sectnum;
        pBack->nNext = nextspritesect[nSprite];
        pBack->x = pSprite->x;
        pBack->y = pSprite->y;
        pBack->z = pSprite->z;
        pSprite->x = pAt->x;
        pSprite->y = pAt->y;
        pSprite->z = pAt->z;
        s_rewindMoved++;
        if (pAt->sect != pSprite->sectnum)
        {
            ChangeSpriteSect(nSprite, pAt->sect);
            s_rewindMovedSector++;
        }
    }
    return n;
}

// And back, the last one first: each to its place, and into its sector's
// list where it was (nothing else enters or leaves a list in between, so
// the state differs only by what the shot did).
void netRewindBack(NETREWOUND const *pList, int nCount)
{
    for (int k = nCount - 1; k >= 0; k--)
    {
        NETREWOUND const *const pBack = &pList[k];
        spritetype *const pSprite = &sprite[pBack->nSprite];
        pSprite->x = pBack->x;
        pSprite->y = pBack->y;
        pSprite->z = pBack->z;
        if (pSprite->sectnum != pBack->nSector)
        {
            RemoveSpriteSect(pBack->nSprite);
            InsertSpriteSectBefore(pBack->nSprite, pBack->nSector, pBack->nNext);
        }
    }
}

// ===== Mid-game file transfer (ported from the SW/Duke version) ==============
// Host streams joiner-needed files (extra files via -netfile) over Blood's own
// netSendPacket, in two commands; the client dedups by size+CRC, writes missing
// files, and mounts group files. Commands 240/241 (NNB_FILE_HEADER/CHUNK) unused by
// Blood. Wire constants + crc/byte helpers are shared in netshared.h (NNB_*).
static nnb_netfiles_t s_blNetFiles;   // --netfile (netshared.h)
static nnb_filerecv_t s_blRecv;   // incoming file reassembly (shared receiver, netshared.h)

void Net_AddNetFile(const char *path) { NNB_NetFilesAdd(&s_blNetFiles, path); }

#ifndef NETCODE_DISABLE
static nnb_enetfiles_t<kMaxPlayers, BLOOD_ENET_FILES> s_blFiles;
static int netPlayerOfPeer(ENetPeer *pPeer);

static void netFilesSent(ENetPeer *pPeer)
{
    int const nPlayer = netPlayerOfPeer(pPeer);
    if (nPlayer <= 0 || s_joinState[nPlayer] != kNetJoinConnected)
        return;
    uint8_t buffer[2];
    nnb_writer_t w = NNB_Writer(buffer, sizeof(buffer));
    NNB_Put8(&w, BLOOD_SERVICE_LATEJOIN);
    NNB_Put8(&w, nPlayer);
    ENetPacket *pEPacket = enet_packet_create(buffer, w.len, ENET_PACKET_FLAG_RELIABLE);
    enet_peer_send(pPeer, BLOOD_ENET_SERVICE, pEPacket);
}

// A file reply can arrive in netUpdate itself. Do not recurse into netUpdate
// through netSendPacket, and keep the sender byte of the normal game lane.
static void Net_SendCbBlood(void *ctx, const void *buf, int len)
{
    auto *peer = (ENetPeer *)ctx;
    auto *packet = enet_packet_create(nullptr, len+1, ENET_PACKET_FLAG_RELIABLE);
    if (!packet)
        return;
    packet->data[0] = (uint8_t)myconnectindex;
    memcpy(packet->data + 1, buf, len);
    if (enet_peer_send(peer, BLOOD_ENET_GAME, packet) < 0)
        enet_packet_destroy(packet);
    enet_host_service(gNetENetServer, nullptr, 0);
}

static void Net_SendFileBlood(int nDest, const char *name, int fileIndex, int fileTotal)
{
    auto *peer = gNetPlayerPeer[nDest];
    if (!peer)
        return;
    // A map change can race a late join. Restart the pending offers with
    // the new map instead of inserting a pushed header in an open request.
    if (s_blFiles.forPeer(peer).pending)
        Net_SendGameFiles(nDest);
    else
        NNB_SendFile(Net_SendCbBlood, peer, name, fileIndex, fileTotal, NNB_FILE_HEADER, NNB_FILE_CHUNK, "Blood");
}

static void netFileHeader(uint8_t const *data, int len)
{
    NNB_RecvFileHeader(&s_blRecv, data, len, "Blood", gBloodShareware ? "blood_shareware" : "blood",
                       [](uint32_t id, uint8_t reply) { NNB_EnetFileReply(gNetENetPeer, BLOOD_ENET_FILES, id, reply); });
}

static void netOfferedMap(char *name)
{
    *name = 0;
    if (!gPacketStartGame.userMap || !gPacketStartGame.userMapName[0])
        return;
    Bstrncpyz(name, gPacketStartGame.userMapName, BMAX_PATH);
    if (!Bstrrchr(NNB_XferBaseName(name), '.') && strlen(name) + 4 < BMAX_PATH)
        strcat(name, ".map");
}

void Net_SendGameFiles(int nDest)
{
    if (gNetMode != NETWORK_SERVER || !gNetPlayerPeer[nDest]) return;
    char name[BMAX_PATH];
    netOfferedMap(name);
    nnb_mapfiles_t const files(name, &s_blNetFiles, false);
    auto *peer = gNetPlayerPeer[nDest];
    if (s_blFiles.begin(peer, files, Net_SendCbBlood, "Blood"))
        netFilesSent(peer);
}

// A host can also change to a user map while playing. A player may
// not have it. Before, only --netfile files went, so a joiner lacked a map the host had loaded with "map <file>" and
// players already in loaded the wrong level. One who has it (same size and CRC) skips it. Sent before the message that
// names it, on the same ordered lane.
void netSendUserMap(int nDest)
{
    if (gNetMode != NETWORK_SERVER || !gPacketStartGame.userMap || !gPacketStartGame.userMapName[0])
        return;
    char name[BMAX_PATH];
    netOfferedMap(name);
    for (int i = 0; i < s_blNetFiles.count; i++)
        if (!Bstrcasecmp(NNB_XferBaseName(s_blNetFiles.path[i]), NNB_XferBaseName(name)))
            return;   // (it goes with the --netfile files)
    if (nDest >= 0)
    {
        Net_SendFileBlood(nDest, name, 1, 1);
        return;
    }
    // A player still loading can already have received the previous
    // map's files. Send it the next one before its first state too.
    for (int p = 0; p < kMaxPlayers; ++p)
        if (p != myconnectindex && (netPlayerInGame(p) || s_joinState[p] != kNetJoinNone))
            Net_SendFileBlood(p, name, 1, 1);
}

#else
static void netFileHeader(uint8_t const *, int) {}
void Net_SendGameFiles(int) {}
void netSendUserMap(int) {}
#endif

#ifndef NETCODE_DISABLE
static void netServerDropJoiner(int nPlayer, int nReason);
static void netResyncGotAsk(int nPlayer, nnb_reader_t *r);    // state sync (below)
static void netResyncGotDone(int nPlayer, nnb_reader_t *r);
static bool netResyncApplies(void);
static void netFinishJoinRoster();
#else
static void netFinishJoinRoster() { }
static void netServerDropJoiner(int, int) { }
static void netResyncGotAsk(int, nnb_reader_t *) { }
static void netResyncGotDone(int, nnb_reader_t *) { }
static bool netResyncApplies(void) { return false; }
#endif

// NNBuild: the players' pings for the player list (glue/nnbscore.h). Enet
// measures the round trip to each player; once a second the host passes the
// times on, with whether it plays. Nothing here touches the game's state.
static nnb_ping_t s_scorePing;

int netScorePing(int nPlayer)
{
    return NNB_PingOf(&s_scorePing, nPlayer);
}

bool netScoreHostHeadless(void)
{
    return (gNetMode == NETWORK_CLIENT && (gGameOptions.uNetGameFlags & kNetGameFlagDedicatedHost))
        || NNB_PingHostHeadless(&s_scorePing, gNetMode == NETWORK_SERVER, g_forceHeadless);
}

static int netPlayingCount()
{
    return NNB_PlayableSlots(numplayers, netScoreHostHeadless());
}

static void netScorePingPulse(void)
{
#ifndef NETCODE_DISABLE
    if (gNetMode != NETWORK_SERVER || numplayers < 2)
        return;
    for (int p = 0; p < kMaxPlayers && p < NNB_SCORE_MAXSLOTS; p++)
        s_scorePing.ms[p] = (p != myconnectindex && gNetPlayerPeer[p]) ? (uint16_t)(gNetPlayerPeer[p]->roundTripTime > 9999 ? 9999 : gNetPlayerPeer[p]->roundTripTime) : 0;
    uint8_t buf[NNB_PROBE_ROOM + 1];
    int const nLen = NNB_PingSkinProbe(&s_scorePing, kNetPktScorePing, kMaxPlayers, g_forceHeadless, myconnectindex, buf);
    if (nLen <= 0)
        return;
    s_scorePing.known = 1;
    for (int p = connecthead; p >= 0; p = connectpoint2[p])
        if (p != myconnectindex)
            netSendPacket(p, (char *)buf, nLen);
#endif
}

void netGetPackets(void)
{
    short nPlayer;
    short nSize;
    char buffer[128];
    ChatPipe_Poll();
    netScorePingPulse();
    // NNBuild: a player on its way into a running match leaves what comes in
    // the queue (2048 packets: a minute of ticks) until it has loaded the
    // state: the host's tick inputs from the tick it comes in at are counted
    // from that tick once it is loaded (netLateJoinEnter). The wait for the
    // state reads events (gameHandleEvents); until 1.0.60 that read the first
    // of them and counted them under the old numbers, lost, and every later
    // tick went under the number of a tick that many before: the player's own
    // inputs, numbered as the host numbers them, ran in its match that many
    // ticks before its prediction played them (a crouch three ticks early,
    // and every start, stop and turn). The state's pieces and files are taken
    // as they come (netUpdate).
    if (gNetJoining && gNetMode == NETWORK_CLIENT)
    {
        netUpdate();
        return;
    }
    while ((nSize = netGetPacket(&nPlayer, packet)) > 0)
    {
        if (nPlayer < 0 || nPlayer >= kMaxPlayers) // NNBuild: the sender's number indexes the player arrays below
            continue;
        nnb_reader_t r = NNB_Reader(packet, nSize);
        switch (NNB_Get8(&r))
        {
        case 0: // From master
        {
            int const nTick = gNetFifoHead[connecthead];   // the tick these inputs are for
            int list[kMaxPlayers + 1];
            int const nList = netTickPlayers(nTick, list);
            for (int k = 0; k < nList; k++)
            {
                int const p = list[k];
                if (p != myconnectindex)
                {
                    GINPUT *pInput = &gFifoInput[gNetFifoHead[p]&255][p];
                    netGetInputFields(&r, pInput);
                    gPlayerActivity[p] = netActivity(*pInput);
                    gNetFifoHead[p]++;
                }
                else
                {
                    // Our own, as the host passed it on. Lockstep: the same as
                    // ours, read past. Async: what the match used for the tick
                    // (a stand-in when ours came late); it replaces the input
                    // we put there and predicted with. Our count stays ours.
                    // What it lacks of our turning (a stand-in) goes into our
                    // next input, as the host puts it into our next tick.
                    GINPUT mine;
                    netGetInputFields(&r, &mine);
                    if (netAsync())
                    {
                        int const nMade = gNetFifoHead[myconnectindex];
                        auto const &local = gFifoInput[nTick&255][p].buttonFlags;
                        if (nTick < nMade && ((local.shoot && !mine.buttonFlags.shoot) || (local.shoot2 && !mine.buttonFlags.shoot2)))
                            NNB_AheadDelayedTrigger(nTick);
                        NNB_AsyncOwedHostRow(&s_asyncOwed, NNB_ASYNC_OWED_N, nTick < nMade ? &gFifoInput[nTick&255][p] : nullptr, mine,
                                             nTick + 1 < nMade ? &gFifoInput[(nTick+1)&255][p] : nullptr, netOwed{});
                        gFifoInput[nTick&255][p] = mine;
                    }
                }
            }
            if (NNB_AsyncReportDue(gNetFifoHead[connecthead]-1, 16, netAsync()))
            {
                for (int k = 0; k < nList; k++)
                {
                    int const p = list[k];
                    if (p == connecthead)
                        continue;
                    int nLag = (int8_t)NNB_Get8(&r);
                    if (p == myconnectindex)
                    {
                        gNetLag.hostminlag = nLag;
                        NNB_AsyncClockReport(&s_asyncClock, nLag);   // async: how early our inputs arrive
                    }
                }
            }
            netGetChecksums(nPlayer, &r);
            break;
        }
        case kNetPktInputResume:
            if (netAsync() && myconnectindex == connecthead && nPlayer != myconnectindex)
                NNB_AsyncAcceptResume(s_asyncIn[nPlayer], s_asyncBase[nPlayer], gNetFifoMasterTail, s_streamHost.epoch, r);
            break;
        case 1: // From slave
        {
            if (netAsync() && myconnectindex == connecthead)
            {
                GINPUT in;
                netGetInputFields(&r, &in);
                netGetChecksums(nPlayer, &r);
                if (r.ok && nPlayer != myconnectindex)
                    netAsyncReceive(nPlayer, in);
                break;
            }
            GINPUT *pInput = &gFifoInput[gNetFifoHead[nPlayer]&255][nPlayer];
            netGetInputFields(&r, pInput);
            gPlayerActivity[nPlayer] = netActivity(*pInput);
            gNetFifoHead[nPlayer]++;
            netGetChecksums(nPlayer, &r);
            break;
        }
        case 2:
        {
            if (nPlayer == connecthead && (gNetFifoHead[nPlayer]&15) == 0)
            {
                for (int p = connectpoint2[connecthead]; p >= 0; p = connectpoint2[p])
                {
                    int nLag = (int8_t)NNB_Get8(&r);
                    if (p == myconnectindex)
                        gNetLag.hostminlag = nLag;
                }
            }
            GINPUT *pInput = &gFifoInput[gNetFifoHead[nPlayer]&255][nPlayer];
            netGetInputFields(&r, pInput);
            gPlayerActivity[nPlayer] = netActivity(*pInput);
            gNetFifoHead[nPlayer]++;
            netGetChecksums(nPlayer, &r);
            break;
        }
        case 8: // team message
        {
            char zText[96];     // with the name it fits the line (buffer)
            NNB_Get32(&r);  // the sender's number
            int nLength = 0;
            const uint8_t *pText = NNB_GetRest(&r, &nLength);
            nLength = ClipRange(nLength, 0, (int)sizeof(zText) - 1);
            memcpy(zText, pText, nLength);
            zText[nLength] = 0;   // (it came with its 0; this is in case it did not)
            const char *pPacket = zText;
            if (pPacket[0] != '/' || (pPacket[0] == '/' && (!pPacket[1] || (pPacket[1] >= '1' && pPacket[1] <= '8' && pPacket[1] - '1' == myconnectindex))))
            {
                sprintf(buffer, !VanillaMode() ? "%s (TEAM): %s" : "%s (TEAM) : %s", gProfile[nPlayer].name, pPacket);
                viewSetMessage(buffer, gColorMsg && !VanillaMode() ? playerColorPalMessage(gPlayer[nPlayer].teamId) : 0);
                if (gChatSnd) // trigger message beep
                    sndStartSample("DMRADIO", 128, -1);
            }
            break;
        }
        case 3:
        {
            char zText[96];     // with the name it fits the line (buffer)
            NNB_Get32(&r);  // the sender's number
            int nLength = 0;
            const uint8_t *pText = NNB_GetRest(&r, &nLength);
            nLength = ClipRange(nLength, 0, (int)sizeof(zText) - 1);
            memcpy(zText, pText, nLength);
            zText[nLength] = 0;   // (it came with its 0; this is in case it did not)
            const char *pPacket = zText;
            if (pPacket[0] != '/' || (pPacket[0] == '/' && (!pPacket[1] || (pPacket[1] >= '1' && pPacket[1] <= '8' && pPacket[1] - '1' == myconnectindex))))
            {
                sprintf(buffer, !VanillaMode() ? "%s: %s" : "%s : %s", gProfile[nPlayer].name, pPacket);
                viewSetMessage(buffer, gColorMsg && !VanillaMode() ? playerColorPalMessage(gPlayer[nPlayer].teamId) : 0);
                if (gChatSnd) // trigger message beep
                    sndStartSample("DMRADIO", 128, -1);
            }
            break;
        }
        case 4:
        {
            if (gPlayer[nPlayer].pXSprite && (gPlayer[nPlayer].pXSprite->health == 0) && !VanillaMode()) // if player is dead, don't play taunt
                break;
            int nTaunt = NNB_Get8(&r);
            if (gPlayer[nPlayer].pSprite && (nTaunt >= 10) && !VanillaMode()) // cultist talk
            {
                nTaunt = ClipRange(nTaunt-10, 0, 4);
                sfxPlay3DSoundCP(gPlayer[nPlayer].pSprite, 1008+nTaunt, 1, 0, 0, 128);
                break;
            }
            nTaunt = ClipRange(nTaunt, 0, 9);
            if (gPlayer[nPlayer].pSprite && !VanillaMode())
                sfxPlay3DSoundCP(gPlayer[nPlayer].pSprite, 4400+nTaunt, 1, 0, 0, 128);
            else
                sndStartSample(4400+nTaunt, 128, 1, 0, nPlayer);
            break;
        }
        case 6:
            sprintf(buffer, "%s is now spectating", gProfile[nPlayer].name);
            viewSetMessage(buffer, gColorMsg && !VanillaMode() ? playerColorPalMessage(gPlayer[nPlayer].teamId) : 0);
            break;
        case 7:
            // A normal logoff is sent by the departing player. The
            // connection may already have been removed during the wait.
            if ((int)NNB_Get32(&r) != nPlayer || !r.ok || nPlayer == myconnectindex || !netPlayerInGame(nPlayer))
                break;
            netWaitForEveryone(0);
            if (netPlayerInGame(nPlayer))
                netPlayerQuit(nPlayer);
            netWaitForEveryone(0);
            break;
        case 248:
        {
            char szMapPath[BMAX_PATH];
            int nLength = 0;
            const uint8_t *pPath = NNB_GetRest(&r, &nLength);
            nLength = ClipRange(nLength, 0, BMAX_PATH-1);
            memcpy(szMapPath, pPath, nLength);
            szMapPath[nLength] = '\0';
            NetAlertMissingMap(!testkopen(szMapPath, 0));
            break;
        }
        case 249:
            if (nPlayer != connecthead || myconnectindex == connecthead)
                break;
            nPlayer = (int)NNB_Get32(&r);
            if (!r.ok || nPlayer <= 0 || nPlayer >= kMaxPlayers || nPlayer == myconnectindex)
                break;
            // The host can already have lost this connection while we
            // are still a few ticks behind the announced spawn. Keep the
            // notice with that admission, before it has a player record.
            if (BlAdmission *a = s_admissions.find(nPlayer))
            {
                a->disconnected = true;
                break;
            }
            if (!netPlayerInGame(nPlayer))
                break;
            if (gPacketMode == PACKETMODE_1)
            {
                // NNBuild: the host lost this player. Taking it out here, at whatever tick
                // this machine happens to be on, put the machines out of sync. Its last
                // input, made by the host, has the quit flag: every machine takes it out
                // at that tick (ProcessFrame). Until then nobody waits for it.
                s_playerGone[nPlayer] = true;
                break;
            }
            netPlayerQuit(nPlayer);
            netWaitForEveryone(0);
            break;
        case 250:
            gPlayerReady[nPlayer]++;
            break;
        case 251:
            if (s_joinState[nPlayer] != kNetJoinNone) // NNBuild: not in the match yet; its profile comes with kNetPktJoinReady
                break;
            if (!NNB_GetBytes(&r, &gProfile[nPlayer], sizeof(PROFILE)))
                break;
            if (gPlayerMsg.IsWhitespaceOnly(gProfile[nPlayer].name))
                Bstrncpyz(gProfile[nPlayer].name, gPlayerNames[nPlayer], MAXPLAYERNAME);
            gProfileNet[nPlayer] = gProfile[nPlayer];
            break;
        case 253:
            if (!NNB_GetBytes(&r, &gProfileNet[nPlayer], sizeof(PROFILE)))
                break;
            if (gPlayerMsg.IsWhitespaceOnly(gProfileNet[nPlayer].name))
                Bstrncpyz(gProfileNet[nPlayer].name, gPlayerNames[nPlayer], MAXPLAYERNAME);
            netTakeName(nPlayer);
            netTakeLooks(nPlayer);
            break;
        case 252:
        {
            if (gPacketMode == PACKETMODE_1 && nPlayer != connecthead)
                break;
            PKT_STARTGAME startGame;
            NNB_Get32(&r);  // the sender's number
            NNB_GetBytes(&r, &startGame, sizeof(startGame));
            if (!r.ok || startGame.version != kNetVersion)
                ThrowError("\nThese versions of Blood cannot play together.\n");
            if (gNetMode == NETWORK_CLIENT)
                netFinishJoinRoster();
            gPacketStartGame = startGame;
            gStartNewGame = 1;
            SetGameVanillaMode(0); // turn off vanilla mode for multiplayer so menus don't get bugged
            gPlayerRoundEnding = 0;
            break;
        }
        case 255:
            keystatus[1] = 1;
            break;
        case kNetPktServerCommand: // NNBuild: server scripts (scripting.cpp)
        case kNetPktServerMessage:
        {
            char zText[kScriptTextMax + 1];
            int nLength = 0;
            const uint8_t *pText = NNB_GetRest(&r, &nLength);
            nLength = ClipRange(nLength - 1, 0, kScriptTextMax);   // the text, then its 0
            memcpy(zText, pText, nLength);
            zText[nLength] = 0;
            bloodScriptPacket(nPlayer, packet[0] == kNetPktServerCommand, zText);
            break;
        }
        case kNetPktJoinReady:  // NNBuild: a player who connected while the match runs has loaded the game
        {
            if (gNetMode != NETWORK_SERVER || nPlayer <= 0 || nPlayer >= kMaxPlayers || s_joinState[nPlayer] != kNetJoinConnected)
                break;
            PKT_JOININFO theirs, mine;
            PROFILE profile;
            NNB_GetBytes(&r, &theirs, sizeof(theirs));
            NNB_GetBytes(&r, &profile, sizeof(profile));
            if (!r.ok)
                break;
            netJoinInfoFill(&mine);
            theirs.zIniName[sizeof(theirs.zIniName)-1] = 0;
            if (memcmp(&theirs, &mine, sizeof(mine)))
            {
                char zWhy[256];
                netJoinInfoDescribe(zWhy, sizeof(zWhy), &theirs, &mine);
                LOG_F(WARNING, "Blood net: player %d cannot join: %s", nPlayer, zWhy);
                netServerDropJoiner(nPlayer, kNetByeDifferentBuild);
                break;
            }
            s_joinProfile[nPlayer] = profile;
            s_joinProfile[nPlayer].name[MAXPLAYERNAME-1] = 0;
            if (gPlayerMsg.IsWhitespaceOnly(s_joinProfile[nPlayer].name))
                Bstrncpyz(s_joinProfile[nPlayer].name, gPlayerNames[nPlayer], MAXPLAYERNAME);
            s_joinState[nPlayer] = kNetJoinReady;
            LOG_F(INFO, "Blood net: player %d (%s) is ready to join the match", nPlayer, s_joinProfile[nPlayer].name);
            break;
        }
        case kNetPktJoinFreeze: // NNBuild: the host stops the match at this tick to let a player in
            if (gNetMode == NETWORK_CLIENT && nPlayer == connecthead)
            {
                int const nTick = (int)NNB_Get32(&r);
                if (!r.ok)
                    break;
                s_freezeTick = nTick;
                s_freezePending = true;
            }
            break;
        case kNetPktJoinGo:     // NNBuild: the host's answer once every machine has stopped
            if (gNetMode == NETWORK_CLIENT && nPlayer == connecthead)
            {
                bool const bJoin = NNB_Get8(&r) != 0;
                int const nWho = NNB_Get8(&r);
                PROFILE profile;
                NNB_GetBytes(&r, &profile, sizeof(profile));
                // Older lockstep hosts end the packet after the profile.
                // A running async match always needs the admission tick.
                bool const bHasTick = NNB_ReadLeft(&r) != 0;
                bool const bNoStop = bHasTick && NNB_Get8(&r) != 0;
                int const nTick = bHasTick ? (int)NNB_Get32(&r) : 0;
                if (!r.ok || (!bHasTick && netAsyncMatch()))
                    break;
                if (bNoStop)
                {
                    // The match does not stop: the newcomer's input is in the
                    // host's tick inputs from <nTick> on, which come behind
                    // this; it comes in right before that tick runs.
                    if (!bJoin || nWho <= 0 || nWho >= kMaxPlayers || netPlayerInGame(nWho))
                        break;
                    netScheduleAdmission(nWho, nTick, profile);
                    break;
                }
                s_goState = bJoin ? 1 : 2;
                s_goPlayer = nWho;
                s_goProfile = profile;
                s_goProfile.name[MAXPLAYERNAME-1] = 0;
            }
            break;
        case kNetPktResyncAsk:  // NNBuild: state sync: a player asks for the state of the match,
            netResyncGotAsk(nPlayer, &r);
            break;
        case kNetPktResyncDone: // ... or says what became of the one it was sent
            netResyncGotDone(nPlayer, &r);
            break;
        case kNetPktScorePing:  // NNBuild: the players' pings, for the player list
            if (nPlayer == connecthead && gNetMode == NETWORK_CLIENT)
            {
                uint8_t reply[NNB_ECHO_ROOM];
                int const n = NNB_PingSkinReply(&s_scorePing, (const uint8_t *)packet, nSize, nPlayer, myconnectindex, reply);
                // Echo the probe even without a skin change. A hidden tab
                // can poll ENet while there are no frames to sample input.
                if (n > 0)
                    netSendPacket(connecthead, (char *)reply, n);
            }
            break;
        case NNB_FILE_HEADER:   // NNBuild mid-game file transfer (host -> joiner)
            if (nPlayer == connecthead && gNetMode == NETWORK_CLIENT)
                netFileHeader((const uint8_t *)packet, nSize);
            break;
        case NNB_FILE_CHUNK:
            if (nPlayer == connecthead && gNetMode == NETWORK_CLIENT)
                NNB_RecvFileChunk(&s_blRecv, (const uint8_t *)packet, nSize, "Blood");
            break;
        }
    }
}

static void netAnnounceLostPlayer(int nPlayer)
{
    // netSendPacket can service another disconnect. Keep the shared
    // packet buffer intact for the caller.
    char quitPacket[8];
    nnb_writer_t w = NNB_Writer(quitPacket, sizeof(quitPacket));
    NNB_Put8(&w, 249);
    NNB_Put32(&w, nPlayer);
    netSendPacketAll(quitPacket, w.len);
}

void netBroadcastPlayerLogoff(int nPlayer)
{
    if (numplayers < 2)
        return;
    netWaitForEveryone(0);
    // A client through 1.0.90 discards a disconnect that precedes the
    // spawn on its own timeline. We now have a ready message from each
    // survivor at the removal tick. They all know the slot, so repeat
    // the notice to release any peer still waiting for that player's reply.
    if (gNetMode == NETWORK_SERVER && numplayers > 2 && s_playerGone[nPlayer])
        netAnnounceLostPlayer(nPlayer);
    netPlayerQuit(nPlayer);
    if (nPlayer != myconnectindex)
        netWaitForEveryone(0);
}

void netBroadcastMyLogoff(bool bRestart)
{
    if (numplayers < 2)
        return;
    nnb_writer_t w = NNB_Writer(packet, sizeof(packet));
    NNB_Put8(&w, 7);
    NNB_Put32(&w, myconnectindex);
    netSendPacketAll(packet, w.len);
    netWaitForEveryone(0);
    ready2send = 0;
    gQuitGame = true;
    if (bRestart)
        gRestartGame = true;
    netDeinitialize();
    netResetToSinglePlayer();
}

void netBroadcastPlayerInfo(int nPlayer)
{
    PROFILE *pProfile = &gProfile[nPlayer];
    Bstrncpyz(pProfile->name, szPlayerName, sizeof(szPlayerName));
    if (gPlayerMsg.IsWhitespaceOnly(pProfile->name))
        Bstrncpyz(pProfile->name, gPlayerNames[nPlayer], MAXPLAYERNAME);
    pProfile->nAutoAim = gAutoAim;
    pProfile->nWeaponSwitch = gWeaponSwitch;
    pProfile->bWeaponFastSwitch = gWeaponFastSwitch;
    pProfile->nTeamPreference = gPlayerTeamPreference;
    pProfile->nColorPreference = gPlayerColorPreference;
    pProfile->nModel = gPlayerModel;
    pProfile->nWeaponHBobbing = gWeaponHBobbing;
    gProfileNet[nPlayer] = gProfile[nPlayer];
    if (numplayers < 2)
        return;
    pProfile->skill = gProfileNet[nPlayer].skill = gSkill; // only update skill if in multiplayer
    nnb_writer_t w = NNB_Writer(packet, sizeof(packet));
    NNB_Put8(&w, 251);
    NNB_PutBytes(&w, pProfile, sizeof(PROFILE));
    netSendPacketAll(packet, w.len);
    if (gNetMode == NETWORK_SERVER)
        for (int i = 1; i <= nnbots::count; ++i)
        {
            PROFILE &bot = gProfile[i];
            bot = *pProfile;
            Bstrncpyz(bot.name, nnbots::name(i), sizeof(bot.name));
            bot.nAutoAim = 0;
            bot.nTeamPreference = 1+nnbots::team(i, pProfile->nTeamPreference == 2, g_forceHeadless);
            bot.nColorPreference = 0;
            gProfileNet[i] = bot;
            nnb_writer_t profile = NNB_Writer(packet, sizeof(packet));
            NNB_Put8(&profile, 251);
            NNB_PutBytes(&profile, &bot, sizeof(bot));
            netSendPacketAll(packet, profile.len, i);
        }
}

// NNBuild: a new name counts at once. The rest of a profile changed during a
// match waits for the player's next spawn, when every computer takes it at the
// same tick (playerStart), since it changes how the game plays; the name only
// shows. True if the name changed.
static bool netTakeName(int nPlayer)
{
    PROFILE &now = gProfile[nPlayer];
    PROFILE const &next = gProfileNet[nPlayer];
    if (!Bstrncmp(now.name, next.name, MAXPLAYERNAME))
        return false;
    char was[MAXPLAYERNAME];
    Bstrncpyz(was, now.name, sizeof(was));
    Bstrncpyz(now.name, next.name, sizeof(now.name));
    LOG_F(INFO, "Blood net: player %d (%s) is now %s", nPlayer, was, now.name);
    if (gGameStarted && was[0])
    {
        char message[96];
        Bsnprintf(message, sizeof(message), "\r%s\r is now \r%s\r", was, now.name);
        viewSetMessage(message, 0, MESSAGE_PRIORITY_INI);
    }
    return true;
}

// An appearance change takes effect when the profile arrives. In a team
// match only the model can change immediately. The team owns the colour.
static bool netTakeLooks(int nPlayer)
{
    PROFILE &now = gProfile[nPlayer];
    PROFILE const &next = gProfileNet[nPlayer];
    bool const teams = gGameOptions.nGameType == kGameTypeTeams;
    if (!gGameStarted || (now.nModel == next.nModel && (teams || now.nColorPreference == next.nColorPreference)))
        return false;
    now.nModel = next.nModel;
    if (teams) return true;
    now.nColorPreference = next.nColorPreference;
    PLAYER *const pPlayer = &gPlayer[nPlayer];
    if (now.nColorPreference > 0 && !(gGameOptions.uNetGameFlags & kNetGameFlagVanillaColors))
        pPlayer->teamIdPal = now.nColorPreference - 1;
    else
        pPlayer->teamIdPal = pPlayer->teamId & 3;
    if (pPlayer->pSprite && pPlayer->pXSprite && pPlayer->pXSprite->health > 0)
        pPlayer->pSprite->pal = playerColorPalDefault(pPlayer->teamIdPal);
    LOG_F(INFO, "Blood net: player %d (%s) now has colour %d, model %d", nPlayer, now.name, now.nColorPreference, now.nModel);
    return true;
}

// These parts of a profile wait for the next spawn.
static bool netProfileWaits(PROFILE const &now, PROFILE const &next)
{
    bool const looksWait = gGameOptions.nGameType == kGameTypeTeams;
    return now.nAutoAim != next.nAutoAim || now.nWeaponSwitch != next.nWeaponSwitch ||
           now.bWeaponFastSwitch != next.bWeaponFastSwitch || now.skill != next.skill ||
           now.nTeamPreference != next.nTeamPreference || (looksWait && now.nColorPreference != next.nColorPreference) ||
           now.nWeaponHBobbing != next.nWeaponHBobbing;
}

void netBroadcastPlayerInfoUpdate(int nPlayer)
{
    PROFILE *pProfile = &gProfileNet[nPlayer];
    Bstrncpyz(pProfile->name, szPlayerName, sizeof(szPlayerName));
    if (gPlayerMsg.IsWhitespaceOnly(pProfile->name))
        Bstrncpyz(pProfile->name, gPlayerNames[nPlayer], MAXPLAYERNAME);
    netTakeName(nPlayer);
    pProfile->nAutoAim = gAutoAim;
    pProfile->nWeaponSwitch = gWeaponSwitch;
    pProfile->bWeaponFastSwitch = gWeaponFastSwitch;
    pProfile->nTeamPreference = gPlayerTeamPreference;
    pProfile->nColorPreference = gPlayerColorPreference;
    pProfile->nModel = gPlayerModel;
    pProfile->nWeaponHBobbing = gWeaponHBobbing;
    if (numplayers < 2)
        return;
    pProfile->skill = gSkill; // only update skill if in multiplayer
    nnb_writer_t w = NNB_Writer(packet, sizeof(packet));
    NNB_Put8(&w, 253);
    NNB_PutBytes(&w, pProfile, sizeof(PROFILE));
    netSendPacketAll(packet, w.len);
    netTakeLooks(nPlayer);
    gNetNotifyProfileUpdate = netProfileWaits(gProfile[nPlayer], *pProfile);
}

static void netStartRequestedGame()
{
    s_newGamePending = false;
    gPacketStartGame = s_requestedGame;
    gStartNewGame = true;
    if (gNetMode == NETWORK_SERVER && g_forceHeadless)
        gPacketStartGame.uNetGameFlags |= kNetGameFlagDedicatedHost;

    netSendUserMap(-1);
    if (numplayers < 2)
        return;
    gPacketStartGame.version = kNetVersion;
    nnb_writer_t w = NNB_Writer(packet, sizeof(packet));
    NNB_Put8(&w, 252);
    NNB_Put32(&w, myconnectindex);
    NNB_PutBytes(&w, &gPacketStartGame, sizeof(PKT_STARTGAME));
    netSendPacketAll(packet, w.len);
}

// NNBuild: a level change in a network game. The start packet names the level every machine loads: a user map by
// its file (sent to every player first: theirs may lack it), else the episode's level. Both commands kept the user map
// of the match's start, so after a start on a user map every change loaded that map again, and "map <file>" sent the
// players to the level the slot had before.
void netChangeLevel(int nEpisode, int nLevel, const char *pzUserMap)
{
    PKT_STARTGAME request = gPacketStartGame;
    request.episodeId = nEpisode;
    request.levelId = nLevel;
    request.userMap = pzUserMap != NULL;
    Bstrncpyz(request.userMapName, pzUserMap ? pzUserMap : "", sizeof(request.userMapName));
    netRequestNewGame(request);
    gGameMenuMgr.Deactivate();
}

void netCheckRound()
{
    if (gNetMode != NETWORK_SERVER || !gGameStarted || gStartNewGame || s_newGamePending ||
        gGameOptions.nGameType < kGameTypeBloodBath) return;
    auto const limits = nnbround::options.withDefaults(gPlayerRoundTimeLimit / kTicsPerSec, gPlayerRoundScoreLimit);
    if (!limits.enabled()) return;

    nnbround::Standings board(gGameOptions.nGameType == kGameTypeTeams);
    for (int p = connecthead; p >= 0; p = connectpoint2[p])
    {
        if (playerIsSpectator(p) || (p == connecthead && netScoreHostHeadless()) || !gPlayer[p].pSprite) continue;
        if (!board.teams) board.player(gProfile[p].name, gPlayer[p].fragCount);
        else if ((unsigned)gPlayer[p].teamId < 2)
        {
            int const id = gPlayer[p].teamId;
            board.team(id, gPlayerScores[id], true, id ? "Red" : "Blue");
        }
    }
    if (!nnbround::update(timerGetTicks(), limits, board)) return;

    int const episode = gGameOptions.nEpisode, level = gGameOptions.nLevel;
    char const *file = gPacketStartGame.userMap ? gPacketStartGame.userMapName : nullptr;
    auto const next = nnbround::nextMap(episode+1, level+1, file, [](nnbround::Map const &m) {
        if (m.file[0]) return testkopen(m.file, 0) != 0;
        return m.episode <= gEpisodeCount && m.level <= gEpisodeInfo[m.episode-1].nLevels;
    });
    if (next.level) return netChangeLevel(next.episode-1, next.level-1, nullptr);
    if (next.file[0] || file) return netChangeLevel(episode, level, next.file[0] ? next.file : file);
    int const count = gEpisodeInfo[episode].nLevels;
    netChangeLevel(episode, level+1 < count ? level+1 : 0, nullptr);
}

void netRequestNewGame(PKT_STARTGAME const &request)
{
    // Commands can run while collecting inputs. Keep the current options
    // (including async mode) intact for the rest of this map and for any
    // pending join snapshot. Commit the request once the roster is final.
    s_requestedGame = request;
    if (gNetMode == NETWORK_SERVER && gGameStarted && ready2send && netAsyncMatch())
        s_newGamePending = true;
    else
        netStartRequestedGame();
}

void netBroadcastTaunt(int nPlayer, int nTaunt)
{
    if (gPlayer[nPlayer].pXSprite && (gPlayer[nPlayer].pXSprite->health == 0) && !VanillaMode()) // if player is dead, don't send taunt message
        return;
    if (gPlayer[nPlayer].tauntTime == (gLevelTime>>6))
        return;
    gPlayer[nPlayer].tauntTime = (gLevelTime>>6);
    if (numplayers > 1)
    {
        nnb_writer_t w = NNB_Writer(packet, sizeof(packet));
        NNB_Put8(&w, 4);
        NNB_Put8(&w, nTaunt);
        netSendPacketAll(packet, w.len);
    }
    sndStartSample(4400+nTaunt, 128, 1, 0, nPlayer);
}

void netBroadcastTauntRandom(int nPlayer)
{
    if (gPlayer[nPlayer].pXSprite && (gPlayer[nPlayer].pXSprite->health == 0) && !VanillaMode()) // if player is dead, don't send taunt message
        return;
    if (gPlayer[nPlayer].tauntTime == (gLevelTime>>6))
        return;
    gPlayer[nPlayer].tauntTime = (gLevelTime>>6);
    const int nTaunt = QRandom(5);
    if (numplayers > 1)
    {
        nnb_writer_t w = NNB_Writer(packet, sizeof(packet));
        NNB_Put8(&w, 4);
        NNB_Put8(&w, 10+nTaunt);
        netSendPacketAll(packet, w.len);
    }
    sndStartSample(1008+nTaunt, 2, 1, 0, nPlayer);
}

void netBroadcastUserMapPath(const char *pzMapFilename)
{
    if (numplayers > 1)
    {
        int nSize = strlen(pzMapFilename);
        nnb_writer_t w = NNB_Writer(packet, sizeof(packet));
        NNB_Put8(&w, 248);
        NNB_PutBytes(&w, pzMapFilename, nSize+1);
        if (w.ok)
            netSendPacketAll(packet, w.len);
    }
}

void netBroadcastMessage(int nPlayer, const char *pzMessage, const char bTeamMessage)
{
    if (numplayers > 1)
    {
        int nSize = strlen(pzMessage);
        nnb_writer_t w = NNB_Writer(packet, sizeof(packet));
        NNB_Put8(&w, !bTeamMessage ? 3 : 8);
        NNB_Put32(&w, nPlayer);
        NNB_PutBytes(&w, pzMessage, nSize+1);
        if (!w.ok)
            return;
        if (!bTeamMessage)
        {
            netSendPacketAll(packet, w.len);
        }
        else
        {
            for (int p = connecthead; p >= 0; p = connectpoint2[p])
            {
                if ((p != myconnectindex) && (gPlayer[p].teamId == gPlayer[myconnectindex].teamId))
                    netSendPacket(p, packet, w.len);
            }
        }
    }
}

// NNBuild: server scripts (scripting.cpp). A "!command" goes to the host
// only; the host's answers go to one player (or all), shown as "Server: ...".
// Only shown, never simulated. Own buffers: netSendPacket may run netUpdate.
void netSendServerText(int nDest, bool bCommand, const char *pzText)
{
    if (gNetMode == NETWORK_NONE || !pzText)
        return;
    char buffer[2 + kScriptTextMax + 1];
    int const nSize = ClipHigh((int)strlen(pzText), kScriptTextMax);
    nnb_writer_t w = NNB_Writer(buffer, sizeof(buffer));
    NNB_Put8(&w, bCommand ? kNetPktServerCommand : kNetPktServerMessage);
    NNB_PutBytes(&w, pzText, nSize);
    NNB_Put8(&w, 0);
    netSendPacket(nDest, buffer, w.len);
}

void netBroadcastNotifySpectating(int nPlayer)
{
    if (gNetNotifySpectating)
        return;
    gNetNotifySpectating = true;
    if (numplayers > 1)
    {
        nnb_writer_t w = NNB_Writer(packet, sizeof(packet));
        NNB_Put8(&w, 6);
        NNB_Put32(&w, nPlayer);
        netSendPacketAll(packet, w.len);
    }
}

// NNBuild: the wait every game shares (glue/nnblatejoin.h), on Blood's
// players. Blood's players all hear each other here: each waits for everyone.
struct BloodBarrier
{
    int32_t &ready(int p) { return gPlayerReady[p]; }

    uint32_t players()
    {
        uint32_t mask = 0;
        for (int p = connecthead; p >= 0; p = connectpoint2[p])
            mask |= 1u << p;
        return mask & ~nnbots::mask();
    }

    void send(int, int32_t)
    {
        nnb_writer_t w = NNB_Writer(packet, sizeof(packet));
        NNB_Put8(&w, 250);
        netSendPacketAll(packet, w.len);
        // Blood uses an all-to-all ready exchange even on a listen server.
        // The host acknowledges for its local players on the same channel.
        if (gNetMode == NETWORK_SERVER)
            for (int i = 1; i <= nnbots::count; ++i)
                netSendPacketAll(packet, w.len, i);
    }

    bool giveUp(int p, uint32_t) { return s_playerGone[p] != 0; }   // a lost player will never answer
};

void netWaitForEveryone(char a1, char const *destination, bool loaded)
{
    if (numplayers < 2 || BL_DemoWatching())
        return;
    BloodBarrier game;
    uint32_t lastDraw = timerGetTicks();
    nnb_barrier_t barrier;
    NNB_BarrierEnter(&barrier, game, myconnectindex, connecthead, true, timerGetTicks());
    do
    {
        if (keystatus[sc_Escape] && a1)
            exit(0);
        gameHandleEvents();
        faketimerhandler();
        uint32_t const now = timerGetTicks();
        if (destination && !g_forceHeadless && now - lastDraw >= 150)
        {
            char progress[96];
            viewLoadingScreen(gStatsPicnum, "Entering map", destination,
                              NNB_XferProgress(&s_blRecv.download.in, progress, sizeof(progress), now) ? progress : nullptr);
            NNB_MapWaitProgress(destination, loaded, barrier.start);
            videoNextPage();
            lastDraw = timerGetTicks();
        }
        if (g_forceHeadless) // NNBuild: a host without a window gives the processor to others while it waits
            idle(1);
        if (gRestartGame || gNetPlayers <= 1)
            break;
    } while (NNB_BarrierPoll(&barrier, game, timerGetTicks()) != NNB_BARRIER_DONE);
}

void netBroadcastFrag(const char *pzString)
{
    // NNBuild: not from a tick run again, nor from the match run ahead.
    if (numplayers < 2 || netResyncTickAgain())
        return;
    if (pzString)
    {
        int nLength = strlen(pzString);
        if (nLength > 0)
        {
            nnb_writer_t w = NNB_Writer(packet, sizeof(packet));
            NNB_Put8(&w, 5);
            NNB_PutBytes(&w, pzString, nLength+1);
            if (w.ok)
                netSendPacketAll(packet, w.len);
        }
    }
}

void netSendEmptyPackets(void)
{
    ClockTicks nClock = totalclock;
    nnb_writer_t w = NNB_Writer(packet, sizeof(packet));
    NNB_Put8(&w, 254);
    for (int i = 0; i < 8; i++)
    {
        if (nClock <= totalclock)
        {
            nClock = totalclock+kTicsPerFrame;
            netSendPacketAll(packet, w.len);
        }
    }
}

// NNBuild: a player whose connection is lost sends no more input, and every
// machine waits for its input. The host makes one for it, with the quit flag,
// after the last one it really sent. ProcessFrame takes the player out when it
// reaches that input, which is the same tick on every machine.
static void netInputForLostPlayers(void)
{
    if (myconnectindex != connecthead)
        return;
    for (int p = connectpoint2[connecthead]; p >= 0; p = connectpoint2[p])
    {
        if (s_playerGone[p] && !s_quitInjected[p])
        {
            GINPUT *pInput = &gFifoInput[gNetFifoHead[p]&255][p];
            memset(pInput, 0, sizeof(GINPUT));
            pInput->keyFlags.quit = 1;
            gNetFifoHead[p]++;
            s_quitInjected[p] = true;
        }
    }
}

void netMasterUpdate(void)
{
    if (myconnectindex != connecthead)
        return;
    netInputForLostPlayers();
    char v4 = 0;
    do
    {
        // Async (glue/nnbasync.h): never wait for a player. The ticks go at
        // the pace of our own input; a player whose input for a tick is not
        // here gets a stand-in, and its input, when it comes, fills no later
        // tick.
        int list[kMaxPlayers + 1];
        int const nList = netTickPlayers(gNetFifoMasterTail, list);
        if (netAsync() && gNetFifoHead[myconnectindex] > gNetFifoMasterTail)
            for (int k = 0; k < nList; k++)
            {
                int const p = list[k];
                if (p != connecthead)
                    while (gNetFifoHead[p] <= gNetFifoMasterTail)
                    {
                        netAsyncStandIn(p, gFifoInput[gNetFifoHead[p]&255][p], gNetFifoHead[p]);
                        gNetFifoHead[p]++;
                    }
            }
        for (int k = 0; k < nList; k++)
            if (gNetFifoMasterTail >= gNetFifoHead[list[k]])
            {
                if (v4)
                    return;
                nnb_writer_t w = NNB_Writer(packet, sizeof(packet));
                NNB_Put8(&w, 254);
                for (int p = list[k]; p >= 0; p = connectpoint2[p])
                    netSendPacket(p, packet, w.len);
                return;
            }
        v4 = 1;
        nnb_writer_t w = NNB_Writer(packet, sizeof(packet));
        NNB_Put8(&w, 0);
        for (int k = 0; k < nList; k++)
        {
            int const p = list[k];
            GINPUT *pInput = &gFifoInput[gNetFifoMasterTail&255][p];
            netPutInput(&w, pInput);
            gPlayerActivity[p] = netActivity(*pInput);
        }
        if (NNB_AsyncReportDue(gNetFifoMasterTail, 16, netAsync()))
        {
            // Async: how early each player's inputs arrive (its lead), for its clock.
            static int const asyncLog = getenv("NNB_ASYNCLOG") ? 1 : 0;   // testing aid
            for (int k = 0; k < nList; k++)
            {
                int const p = list[k];
                if (p == connecthead)
                    continue;
                if (asyncLog && netAsync())
                    LOG_F(INFO, "async: tick %d player %d lead %d late %d stand-ins %d", gNetFifoMasterTail, p,
                          (int)NNB_AsyncLeadByte(&s_asyncIn[p]), (int)s_asyncIn[p].late, (int)s_asyncIn[p].standins);
                NNB_Put8(&w, netAsync() ? NNB_AsyncLeadByte(&s_asyncIn[p]) : NNB_LagReport(&gNetLag, p));
                NNB_AsyncNewReport(&s_asyncIn[p]);
            }
            NNB_LagClearMins(&gNetLag);
        }
        netPutChecksums(&w);
        for (int k = 0; k < nList; k++)
            if (list[k] != connecthead)
            {
                netSendPacket(list[k], packet, w.len);
            }
        gNetFifoMasterTail++;
    } while (1);
}

static void netSendClientInput(GINPUT input)
{
    nnb_writer_t w = NNB_Writer(packet, sizeof(packet));
    NNB_Put8(&w, 1);
    netPutInput(&w, &input);
    netPutChecksums(&w);
    netSendPacket(connecthead, packet, w.len);
}

static nnbots::Interest bloodBotInterest(int n)
{
    using namespace nnbots;
    auto const &s = sprite[n];
    int const type = s.type;
    if (s.statnum == kStatProjectile) return Projectile;
    // data1 counts down the damaging part of the explosion. A barrel
    // caught in the fire can detonate after the first blast has faded.
    if (s.statnum == kStatExplosion && s.extra > 0 && s.extra < kMaxXSprites && xsprite[s.extra].data1)
        return Blast;
    if ((s.cstat & 32768) || !s.xrepeat || !s.yrepeat) return Ignore;
    if (s.statnum == kStatThing)
    {
        if (type == kThingWallCrack && s.extra > 0 && s.extra < kMaxXSprites &&
            xsprite[s.extra].txID && xsprite[s.extra].health && !xsprite[s.extra].locked) return Crack;
        if (type == kThingTNTBarrel && s.extra > 0 && s.extra < kMaxXSprites && xsprite[s.extra].burnTime)
            return Blast;
        if (type == kThingArmedTNTStick || type == kThingArmedTNTBundle ||
            type == kThingArmedSpray || type == kThingArmedProxBomb || type == kThingArmedRemoteBomb)
            return Blast;
    }
    if (s.statnum == kStatDude && type >= kDudeBase && type < kDudeMax && !IsPlayerSprite(&s) &&
        type != kDudeInnocent && type != kDudeBurningInnocent &&
        s.extra > 0 && s.extra < kMaxXSprites && xsprite[s.extra].health > 0) return Enemy;
    if (s.statnum != kStatItem) return Ignore;
    if (type >= kItemWeaponBase && type < kItemWeaponMax) return Weapon;
    if (type >= kItemAmmoBase && type < kItemAmmoMax) return Ammo;
    if (type >= kItemKeyBase && type < kItemKeyMax) return Key;
    if (type >= kItemHealthDoctorBag && type <= kItemHealthRedPotion) return Health;
    if (type == kItemDivingSuit) return Air;
    if (type >= kItemArmorAsbest && type <= kItemArmorSuper) return Armor;
    return type >= kItemBase && type < kItemFlagABase ? Powerup : Ignore;
}

static GINPUT bloodBotInput(int slot)
{
    using namespace nnbots;
    World w = {};
    w.hz = kTicsPerSec;
    w.height = 45 << 8;
    w.jumpHeight = 80 << 8;
    w.aimThrow = [](int d, int rise, bool throughOpening) {
        // processTNT reaches full power in two seconds. ThrowBundle
        // gives the bundle some lift even at a level pitch. Aim lower
        // at a nearby wall. Stay further back when throwing through
        // an opening so the arc clears the sill and any chain reaction.
        int const pitch = clamp(rise*6/(d+1)-10, -20, 12);
        int const hold = clamp((d+1550)/220, 30, 55);
        return Throw{throughOpening ? 11300 : 6900, throughOpening ? 12700 : 9600, pitch, hold};
    };
    // CheckProximity measures horizontal distance in groups of 16 units.
    w.blastClearance = (explodeInfo[kExplosionNapalm].radius << 4) + 320;
    w.rules = gGameOptions.nGameType == kGameTypeCoop ? Cooperative :
              gGameOptions.nGameType == kGameTypeTeams ? TeamDeathmatch : Deathmatch;
    w.interest = bloodBotInterest;
    // The game numbers keys 1..7 and can leave the pickup in place
    // for other players who still need it.
    w.card = [](int n) {
        int const key = sprite[n].type-kItemKeyBase;
        return (unsigned)key < kItemKeyMax-kItemKeyBase ? 1 << (key+1) : 0;
    };
    w.requiredKeys = [](int s) {
        int const extra = sector[s].extra;
        if (extra <= 0 || extra >= kMaxXSectors) return 0;
        auto const &door = xsector[extra];
        return door.Key && (door.Push || door.Wallpush) &&
               sector[s].ceilingz == sector[s].floorz ? 1 << door.Key : 0;
    };
    w.propRadius = [](int n) {
        auto const &s = sprite[n];
        if (s.statnum == kStatExplosion && (unsigned)s.type < kExplodeMax)
            return explodeInfo[s.type].radius << 4;
        if (s.type == kThingTNTBarrel) return explodeInfo[kExplosionLarge].radius << 4;
        return 0;
    };
    w.underwater = IsUnderwaterSector;
    w.door = [](int s) {
        int const extra = sector[s].extra;
        if (sector[s].type != kSectorSlideMarked || extra <= 0 || extra >= kMaxXSectors) return NoDoor;
        auto const &door = xsector[extra];
        if (door.locked || door.state || door.busy) return NoDoor;
        // A horizontally sliding door has full headroom even when
        // closed. Its panel, rather than its sector, may handle Use.
        if (door.Wallpush) return ManualDoor;
        if (!door.rxID) return NoDoor;
        for (int n = headspritesect[s]; n >= 0; n = nextspritesect[n])
        {
            int const id = sprite[n].extra;
            if (id > 0 && id < kMaxXSprites && xsprite[id].Push && !xsprite[id].locked &&
                xsprite[id].txID == door.rxID && (sprite[n].cstat & 1)) return ManualDoor;
        }
        int const end = sector[s].wallptr + sector[s].wallnum;
        for (int i = sector[s].wallptr; i < end; ++i)
        {
            int const id = wall[i].extra;
            if (id > 0 && id < kMaxXWalls && xwall[id].triggerPush && !xwall[id].locked &&
                xwall[id].txID == door.rxID) return ManualDoor;
        }
        return NoDoor;
    };
    w.lift = [](int s) {
        int const extra = sector[s].extra;
        if (sector[s].type != kSectorZMotion || extra <= 0 || extra >= kMaxXSectors) return NoLift;
        auto const &lift = xsector[extra];
        // ActionScan uses Wallpush from the landing, Push inside.
        // Doors also use Z-Motion but close the gap at one end.
        if (lift.locked || !lift.Push || !lift.Wallpush || lift.onFloorZ == lift.offFloorZ ||
            lift.onFloorZ - lift.onCeilZ < (45 << 8) || lift.offFloorZ - lift.offCeilZ < (45 << 8)) return NoLift;
        return ManualLift;
    };
    w.danger = [](int s) {
        // An open, dry room-over-room floor (e.g. the crypt) has a
        // perfectly walkable floorz but drops anyone standing on it.
        int const link = gUpperLink[s];
        if ((unsigned)link < kMaxSprites && sprite[link].type == kMarkerUpStack) return true;
        if (tileGetSurfType(s, 0x4000) == kSurfLava) return true;
        int const extra = sector[s].extra;
        if (extra <= 0 || extra >= kMaxXSectors) return false;
        // A sliding door can still have a wide portal when its two
        // panels are already closing. Brake outside or clear the doorway
        // before the gap becomes narrower than the player's clip radius.
        auto const &door = xsector[extra];
        if (sector[s].type == kSectorSlideMarked && door.state && door.busy < 65536) return true;
#ifdef NOONE_EXTENSIONS
        if (gModernMap && sector[s].type == kSectorDamage && !xsector[extra].state) return false;
#endif
        return sector[s].type == kSectorDamage || xsector[extra].damageType > 0;
    };
    for (int i = connecthead; i >= 0; i = connectpoint2[i])
    {
        auto const &p = gPlayer[i];
        if (playerIsSpectator(i) || !p.pSprite || !p.pXSprite || (unsigned)p.nSprite >= kMaxSprites)
            continue;
        auto &a = w.players[i];
        a.sprite = p.nSprite;
        a.angle = fix16_to_int(p.q16ang);
        a.eyeZ = p.zView;
        a.health = (p.pXSprite->health + 15) >> 4;
        a.team = p.teamId;
        a.human = !controls(i);
        a.firing = p.weaponTimer > 0 && p.curWeapon != kWeaponPitchfork;
        // A visible muzzle flash gives away a shadow even without Beast Vision.
        a.cloaked = !p.flashEffect && powerupCheck(&gPlayer[i], kPwUpShadowCloak) &&
                    !powerupCheck(&gPlayer[slot], kPwUpBeastVision);
        if (i != slot) continue;
        for (int k = 1; k < (int)ARRAY_SIZE(p.hasKey); ++k)
            if (p.hasKey[k]) a.keys |= 1 << k;
        a.healing = p.packSlots[kPackMedKit].curAmount > 0;
        if (p.packSlots[kPackBeastVision].curAmount && !p.packSlots[kPackBeastVision].isActive)
            a.combatItem = kPackBeastVision;
        if (p.hasWeapon[kWeaponTNT] && p.ammoCount[5] > 0)
        {
            a.demolition = kWeaponTNT;
            a.primed = p.curWeapon == kWeaponTNT && p.weaponState == 3 && !p.weaponTimer;
        }
        a.armor = p.armor[0] >> 4;
        a.swimming = p.posture == kPostureSwim;
        if (p.isUnderwater && !p.packSlots[kPackDivingSuit].curAmount) a.air = p.underwaterTime / kTicsPerFrame;
        switch (p.curWeapon)
        {
            case kWeaponPitchfork: case kWeaponBeast: a.style = Melee; break;
            case kWeaponTommy: case kWeaponTesla: a.style = Automatic; break;
            case kWeaponShotgun: a.style = Shotgun; break;
            case kWeaponFlare: case kWeaponLifeLeech: a.style = Missile; a.speed = 700; break;
            case kWeaponNapalm:
                a.style = Explosive;
                a.launchDelay = 3; // the firing QAV calls FireNapalm after the windup
                a.speed = missileInfo[kMissileFireballNapalm-kMissileBase].velocity >> 12;
                if (gGameOptions.bNapalmFalloff && !VanillaMode())
                    a.speed += (a.speed >> 4) + (a.speed >> 5);
                break;
            case kWeaponTNT: case kWeaponProxyTNT: case kWeaponRemoteTNT:
                a.style = Explosive; a.speed = 320; break;
        }
        // Ammo slots differ from weapon numbers. Use the same item table as
        // the pickup code, including the shareware loadout.
        struct Choice { int weapon, pickup; };
        static Choice const priority[] = {
            {kWeaponTommy, kItemWeaponTommygun}, {kWeaponShotgun, kItemWeaponSawedoff},
            {kWeaponTesla, kItemWeaponTeslaCannon}, {kWeaponNapalm, kItemWeaponNapalmLauncher},
            {kWeaponFlare, kItemWeaponFlarePistol}
        };
        bool upgrade = p.curWeapon == kWeaponPitchfork || p.curWeapon == kWeaponFlare;
        for (auto k : priority)
        {
            int const ammo = gWeaponItemData[k.pickup-kItemWeaponBase].ammoType;
            if (!p.hasWeapon[k.weapon] || (unsigned)ammo >= ARRAY_SIZE(p.ammoCount) || !p.ammoCount[ammo]) continue;
            if (upgrade)
            {
                if (p.curWeapon != k.weapon) a.upgrade = k.weapon;
                upgrade = false;
            }
            if (k.weapon == kWeaponShotgun && k.weapon != p.curWeapon) a.shortWeapon = k.weapon;
            if (k.weapon == kWeaponNapalm && k.weapon != p.curWeapon)
            {
                a.longWeapon = k.weapon;
                a.longExplosive = true;
            }
            if (k.weapon != kWeaponNapalm && a.close < 0) a.close = k.weapon;
        }
        if (a.close < 0) a.close = kWeaponPitchfork;
        if (a.primed) a.upgrade = a.close;
        a.upgradeExplosive = a.upgrade == kWeaponNapalm;
    }

    auto const c = think(w, slot);
    GINPUT in = {};
    in.forward = c.forward*2;
    in.strafe = -c.right*2;
    in.syncFlags.run = c.forward || c.right;
    in.q16turn = fix16_from_int(c.turn);
    int const delta = c.pitch - fix16_to_int(gPlayer[slot].q16horiz);
    in.q16mlook = fix16_from_int(clamp(delta, -12, 12))/4;
    in.keyFlags.action = c.use;
    in.buttonFlags.jump = c.jump;
    in.buttonFlags.crouch = c.crouch;
    in.buttonFlags.shoot = c.fire;
    in.useFlags.useMedKit = c.heal;
    in.useFlags.useBeastVision = c.item == kPackBeastVision;
    if (c.weapon >= 0) in.newWeapon = c.weapon;
    return in;
}

void netGetInput(GINPUT const &sample, int rows)
{
    if (numplayers > 1)
        netGetPackets();
    netInputForLostPlayers(); // NNBuild: before the test below: by now we are far ahead of a player who is gone
    for (int p = connecthead; p >= 0; p = connectpoint2[p])
        if (gNetFifoHead[myconnectindex]-200 > gNetFifoHead[p])
            return;
    // Async player (glue/nnbasync.h): our input goes into our game at once,
    // where the prediction plays it, and to the host; the host's tick inputs
    // replace it with what the match used. When those are here already for
    // this tick (our clock fell behind the host's), they stay.
    bool const asyncPlayer = netAsync() && myconnectindex != connecthead;
    if (asyncPlayer)
        NNB_AsyncPlayerCatchUp(&s_asyncOwed, NNB_ASYNC_OWED_N, gNetFifoHead[myconnectindex], gNetFifoTail,
                               gNetFifoHead[connecthead], 256,
                               [](int32_t t) -> GINPUT & { return gFifoInput[t & 255][myconnectindex]; },
                               [](int32_t tick, GINPUT const &in) {
                                   s_walkAim.record(tick, in.q16turn);
                                   netSendClientInput(in);
                               }, netOwed{}, NNB_AsyncInitialLead(gNetENetPeer ? (int)gNetENetPeer->joinRoundTripTime : -1, kTicsPerSec),
                               s_asyncClock, { NNB_StreamResumeEpoch(&s_streamPlayer), kNetPktInputResume,
                                               [](uint8_t *msg, int len) { netSendPacket(connecthead, (char *)msg, len); } });
    GINPUT made;
    GINPUT &input = asyncPlayer && gNetFifoHead[myconnectindex] < gNetFifoHead[connecthead] ? made
                    : gFifoInput[gNetFifoHead[myconnectindex]&255][myconnectindex];
    input = sample;
    if (asyncPlayer)
    {
        auto &buttons = input.buttonFlags;
        unsigned const fire = NNB_AsyncTriggers(s_asyncOwed, rows, buttons.shoot | (buttons.shoot2 << 1));
        buttons.shoot = fire & 1;
        buttons.shoot2 = (fire >> 1) & 1;
    }
    if (nnbround::intermission() && !input.keyFlags.quit) input = {};
    // Lag compensation (glue/nnbrewind.h): how many ticks old the view is that
    // this input is made in: its number less the ticks this computer has
    // run. (Not in lockstep, whose inputs are not the host's to bound.)
    input.useFlags.rewind = netAsync() && !g_nnbNoLagComp ? NNB_RewindOwn(gNetFifoHead[myconnectindex], gNetFifoTail) : 0;
    // (The host's own input of the tick carries the match's --zeroping fields
    // as the others' do: netRewindBound.)
    input.syncFlags.zpMatch = netAsync() && numplayers >= 2 && myconnectindex == connecthead ? NNB_ZpMatchStamp() : 0;
    // What goes out is the input as made: what the prediction is owed is this
    // computer's own (glue/nnbasync.h).
    GINPUT sent = input;   // (netPutInput takes it as it is)
    if (asyncPlayer)
    {
        s_walkAim.record(gNetFifoHead[myconnectindex], sent.q16turn);
        NNB_AsyncOwedMade(&s_asyncOwed, NNB_ASYNC_OWED_N, &gFifoInput[gNetFifoHead[myconnectindex]&255][myconnectindex],
                          gNetFifoHead[myconnectindex] < gNetFifoHead[connecthead], sent, netOwed{});
    }
    gNetFifoHead[myconnectindex]++;
    if (gGameOptions.nGameType == kGameTypeSinglePlayer || numplayers == 1)
    {
        for (int p = connecthead; p >= 0; p = connectpoint2[p])
        {
            if (p != myconnectindex)
            {
                GINPUT *pInput1 = &gFifoInput[(gNetFifoHead[p]-1)&255][p];
                GINPUT *pInput2 = &gFifoInput[gNetFifoHead[p]&255][p];
                memcpy(pInput2, pInput1, sizeof(GINPUT));
                gNetFifoHead[p]++;
            }
        }
        return;
    }
    if (gNetMode == NETWORK_SERVER && !BL_DemoWatching())
        for (int p = 1; p <= nnbots::count; ++p)
        {
            int const tick = gNetFifoHead[myconnectindex] - 1;
            gFifoInput[tick&255][p] = nnbround::intermission() ? GINPUT{} : bloodBotInput(p);
            gNetFifoHead[p] = tick+1;
        }
    for (int p = connecthead; p >= 0; p = connectpoint2[p])
        if (p != myconnectindex)
            NNB_LagNote(&gNetLag, p, gNetFifoHead[myconnectindex]-1-gNetFifoHead[p]);
    if (NNB_LagUpdateDue(gNetFifoHead[myconnectindex]-1, 16))
        NNB_LagUpdate(&gNetLag);
    if (gPacketMode == PACKETMODE_2)
    {
        nnb_writer_t w = NNB_Writer(packet, sizeof(packet));
        NNB_Put8(&w, 2);
        if (((gNetFifoHead[myconnectindex]-1)&15) == 0)
        {
            if (myconnectindex == connecthead)
            {
                for (int p = connectpoint2[connecthead]; p >= 0; p = connectpoint2[p])
                    NNB_Put8(&w, NNB_LagReport(&gNetLag, p));
            }
            else
                totalclock -= NNB_LagClockShift(&gNetLag, connecthead) * kTicsPerFrame;
            NNB_LagClearMins(&gNetLag);
        }
        netPutInput(&w, &sent);
        gPlayerActivity[myconnectindex] = netActivity(sent);
        netPutChecksums(&w);
        netSendPacketAll(packet, w.len);
        return;
    }
    if (myconnectindex != connecthead)
    {
        gPlayerActivity[myconnectindex] = netActivity(sent);
        if (NNB_LagUpdateDue(gNetFifoHead[myconnectindex]-1, 16))
        {
            if (!asyncPlayer)
                totalclock -= NNB_LagClockShift(&gNetLag, connecthead) * kTicsPerFrame;
            NNB_LagClearMins(&gNetLag);
        }
        // Async: keep our inputs arriving a little before the host sends
        // their ticks; from when the host's report comes, over a few ticks
        // (timerSlewClock: moved at once, the predicted view jumped).
        if (asyncPlayer)
            timerSlewClock(kTicsPerFrame * NNB_AsyncClockUpdate(&s_asyncClock, timerClockSlewing()));
        netSendClientInput(sent);
        return;
    }
    netMasterUpdate();
}

#ifndef NETCODE_DISABLE
// ===== Joining a match that is already running (NNBuild) ====================
//
// The game is deterministic lockstep: a new player needs the exact state of
// the simulation at a tick, and from that tick on its inputs must be in every
// machine's stream. It goes like this (master/slave packet mode only):
//
// 1. A connection that comes while the host is past its wait for players gets
//    a player number and is told to wait (BLOOD_SERVICE_LATEJOIN). The match
//    goes on while that program loads the game. It then sends kNetPktJoinReady.
// 2. The host picks the tick to stop at: the first one whose inputs it has not
//    sent yet. It tells the players (kNetPktJoinFreeze); they all have the
//    inputs up to there and run up to there, as the host does (netJoinDrain).
//    netWaitForEveryone() then makes sure all have arrived and that no input
//    of the old numbering is still on its way.
// 3. The host says who comes in (kNetPktJoinGo). Every machine adds the player
//    to the list and puts it into the level with the same code
//    (netJoinAddPlayer, playerLateJoin).
// 4. Every machine writes the state as a saved game in memory and loads it
//    again (netJoinReload). This is needed because loading a saved game does
//    not give back exactly what was saved: Blood starts the monsters' thinking
//    again and stops thrown things (actInit). The new player can only load, so
//    the others load too, and all have the same state. Loading also starts the
//    input numbering at 0 on every machine.
// 5. The host sends its saved game to the new player, with the few things the
//    simulation reads that a saved game does not hold, in one container
//    (glue/nnbstate.h) sent in pieces (kNetPktJoinState, glue/nnblatejoin.h).
//    The new player puts them together, opens the container and loads it
//    (netLateJoinClient).
// 6. netWaitForEveryone() again, now with the new player, and the match goes on.
//
// A player whose connection is lost leaves by an input the host makes for it
// (netMasterUpdate), so that it leaves at the same tick everywhere; its number
// is free again after that, also for the same player coming back.

static const char *netByeText(unsigned int nReason)
{
    switch (nReason)
    {
    case kNetByeShutdown:       return ": the server has shut down";
    case kNetByeState:          return ": the server could not send the running match";
    case kNetByeFiles:          return ": the required map or mod could not be transferred";
    case kNetByeFull:           return ": the match is full";
    case kNetByeInProgress:     return ": the match is running and the host does not let players in (it needs --latejoin or --startnow)";
    case kNetByeDifferentBuild: return ": the host runs a different build of the program, or another episode file (its log says which)";
    }
    return "";
}

// How long a peer may be silent. Every machine waits for every player's input,
// so a player who is gone stops the match until the connection is given up.
// This enet gives up when a packet has had no answer for the "maximum" time
// (its "limit" and "minimum" never apply: the wait before sending again does
// not grow here). Its own 30 seconds are long for a match that stands still;
// 5 seconds is what the other games of this program allow. The host also
// keeps its own watch on what it hears from each player (netSilenceCheck), with
// the same patience; enet's timeout stays behind it.
enum { kNetPatience = 5000 };

static void netPeerSetTimeout(ENetPeer *pPeer)
{
    enet_peer_timeout(pPeer, 0, kNetPatience, kNetPatience);
    // NNBuild: enet slows a connection down when its round trip grows, and
    // then it does not send a share of what need not arrive at all. Those are
    // the datagrams of the state stream (BLOOD_ENET_STREAM): on a line whose
    // delay goes up and down, some of the host's states would never leave
    // the host. The game sends little: never slow down, as the other games
    // of this program do (mmulti.cpp, net_peer_setup). The other end is told.
    enet_peer_throttle_configure(pPeer, ENET_PEER_PACKET_THROTTLE_INTERVAL, ENET_PEER_PACKET_THROTTLE_ACCELERATION, 0);
}

// Host: a player whose connection is lost, or who has gone silent. pzHow is
// put after the log line (": no answer"). False: that was the last player and
// the network is shut down (only in broadcast mode); the caller stops there.
static bool netServerPlayerLost(int nPlayer, const char *pzHow)
{
    NNB_ForgetSkin(nPlayer);
    gNetPlayerPeer[nPlayer] = NULL;
    if (s_joinState[nPlayer] != kNetJoinNone) // it never got into the match
    {
        LOG_F(INFO, "Blood net: player %d left before it was in the match", nPlayer);
        s_joinState[nPlayer] = kNetJoinNone;
        return true;
    }
    if (!netPlayerInGame(nPlayer))
        return true;
    LOG_F(INFO, "Blood net: lost the connection to player %d (%s)%s", nPlayer, gProfile[nPlayer].name, pzHow);
    if (gPacketMode == PACKETMODE_1)
    {
        // The other machines must take the player out at the same tick as
        // this one. Tell them that nobody waits for it any more; its last
        // input, with the quit flag, is made in netMasterUpdate().
        s_playerGone[nPlayer] = true;
        netAnnounceLostPlayer(nPlayer);
        return true;
    }
    // TODO: Game most likely will go out of sync here...
    netAnnounceLostPlayer(nPlayer);
    netPlayerQuit(nPlayer);
    netWaitForEveryone(0);
    if (gNetPlayers <= 1)
    {
        netDeinitialize();
        netResetToSinglePlayer();
        return false;
    }
    return true;
}

// Host: when each player was last heard from (glue/nnblatejoin.h). Every
// packet from a player counts (netUpdate).
static nnb_silence_t s_heard;
static uint32_t s_heardCheck;   // ms: when netSilenceCheck last ran

static int netPlayerOfPeer(ENetPeer *pPeer)
{
    for (int p = 0; p < kMaxPlayers; p++)
        if (gNetPlayerPeer[p] == pPeer)
            return p;
    return -1;
}

// Host, every frame of a running match: a player that has said nothing for
// longer than kNetPatience is dropped, as if its connection had ended. While
// the match runs every player sends its input each tick, so silence means it
// is gone (its program stopped, its link died). The waits (a level start, a
// newcomer coming in) are not watched: a player that is ready says so once
// and is silent until the others are.
static void netSilenceCheck(void)
{
    uint32_t const now = timerGetTicks();

    // The host's own stalls (a level load, the waits, a hitch) are not the
    // players' silence: their packets wait unread meanwhile.
    if (s_heardCheck && now - s_heardCheck > 1000)
    {
        LOG_F(INFO, "Blood net: the host stalled for %u ms; not counted as the players' silence", now - s_heardCheck);
        NNB_SilenceExcuse(&s_heard, now - s_heardCheck, now);
    }
    s_heardCheck = now;

    for (int p = 0; p < kMaxPlayers; p++)
    {
        if (p == myconnectindex)
            continue;
        if (!netPlayerInGame(p) || !gNetPlayerPeer[p] || s_playerGone[p] || s_joinState[p] != kNetJoinNone)
        {
            NNB_SilenceForget(&s_heard, p);
            continue;
        }
        if (!s_heard.heard[p])
        {
            NNB_SilenceHeard(&s_heard, p, now);   // watched from now on
            continue;
        }
        uint32_t const nSilent = NNB_SilenceFor(&s_heard, p, now);
        if (nSilent <= kNetPatience)
            continue;
        LOG_F(WARNING, "Blood net: player %d (%s) has said nothing for %u ms; dropping it", p, gProfile[p].name, nSilent);
        NNB_SilenceForget(&s_heard, p);
        enet_peer_disconnect_now(gNetPlayerPeer[p], 0);   // no event of enet's follows
        if (!netServerPlayerLost(p, ": it went silent"))
            return;
    }
}

static void netServerDropJoiner(int nPlayer, int nReason)
{
    if (gNetPlayerPeer[nPlayer])
        enet_peer_disconnect_later(gNetPlayerPeer[nPlayer], nReason);
    NNB_ForgetSkin(nPlayer);
    gNetPlayerPeer[nPlayer] = NULL;
    s_joinState[nPlayer] = kNetJoinNone;
}

// Host: a connection after the wait for players is over.
static void netServerAcceptLate(ENetPeer *pPeer)
{
    if (gNetLateJoin && gPacketMode == PACKETMODE_1)
        for (int i = 1; i < kMaxPlayers; ++i)
        {
            if (NNB_EnetReplaces(pPeer, s_rejoinPeer[i]))
            {
                enet_peer_reset(s_rejoinPeer[i]);
                s_rejoinPeer[i] = pPeer;
                return;
            }
            if (!NNB_EnetReplaces(pPeer, gNetPlayerPeer[i]))
                continue;
            // No disconnect packet to the socket now used by pPeer.
            enet_peer_reset(gNetPlayerPeer[i]);
            NNB_SilenceForget(&s_heard, i);
            s_rejoinPeer[i] = pPeer;
            netServerPlayerLost(i, ": reconnecting");
            return;
        }
    nnb_enetip_t const ipaddr(pPeer);
    int nPlayer = -1, nReason = kNetByeFull;
    if (!gNetLateJoin)
        nReason = kNetByeInProgress;
    else
    {
        int nUsed = 0;
        for (int i = 0; i < kMaxPlayers; i++)
            if (netPlayerInGame(i) || s_admissions.find(i) || s_joinState[i] != kNetJoinNone)
                nUsed++;
        if (nUsed < gNetMaxPlayers)
        {
            for (int i = 1; i < kMaxPlayers; i++)
            {
                if (!netPlayerInGame(i) && !s_admissions.find(i) && s_joinState[i] == kNetJoinNone && gNetPlayerPeer[i] == NULL)
                {
                    nPlayer = i;
                    break;
                }
            }
        }
    }
    if (nPlayer < 0)
    {
        LOG_F(INFO, "Blood net: turned away %s:%u%s", ipaddr.text, pPeer->address.port, netByeText(nReason));
        enet_peer_disconnect_later(pPeer, nReason);
        return;
    }
    LOG_F(INFO, "Client connected: %s:%u; it will join the running match as player %d", ipaddr.text, pPeer->address.port, nPlayer);
    netPeerSetTimeout(pPeer);
    NNB_ForgetSkin(nPlayer);
    gNetPlayerPeer[nPlayer] = pPeer;
    s_joinState[nPlayer] = kNetJoinConnected;
    Net_SendGameFiles(nPlayer);
}

// Run the simulation up to the tick the host stops at. Every machine has the
// inputs up to there. False: the game itself ended what was running (level
// end, new game, quit) and nobody joins now; every machine sees that at the
// same tick.
static bool netJoinDrain(int nFreezeTick)
{
    ready2send = 0;
    while (gNetFifoTail < nFreezeTick)
    {
        for (int p = connecthead; p >= 0; p = connectpoint2[p])
        {
            // Async player: our own input for the tick is the host's, in its
            // tick inputs; ours may have stopped short of the stop.
            if (p == myconnectindex && netAsync() && myconnectindex != connecthead)
                continue;
            if (gNetFifoHead[p] <= gNetFifoTail)
            {
                LOG_F(ERROR, "Blood net: no input of player %d for tick %d, though the host stops at %d", p, gNetFifoTail, nFreezeTick);
                ready2send = 1;
                return false;
            }
        }
        ProcessFrame();
        if (gStartNewGame || gQuitGame || gRestartGame || !gGameStarted || gEndGameMgr.at0 || gNetMode == NETWORK_NONE)
            return false;
    }
    return true;
}

// A player comes into the running match. Every machine in the match runs this
// at the tick the host stopped at.
// <bSpawn> false: the player is in the game already (a state of a tick after it
// came in was taken: netLateJoinBeforeTick); only the list changes.
static void netJoinAddPlayer(int nPlayer, const PROFILE *pProfile, bool bSpawn = true)
{
    int nPrev = connecthead;
    while (connectpoint2[nPrev] >= 0 && connectpoint2[nPrev] < nPlayer)
        nPrev = connectpoint2[nPrev];
    connectpoint2[nPlayer] = connectpoint2[nPrev];
    connectpoint2[nPrev] = nPlayer;
    numplayers++;
    gNetPlayers++;
    s_playerGone[nPlayer] = s_quitInjected[nPlayer] = false;
    gPlayerReady[nPlayer] = gPlayerReady[myconnectindex]; // it has been through as many rounds of waiting as we have: none it would count
    gPlayerActivity[nPlayer] = kActivityNone;
    gProfile[nPlayer] = gProfileNet[nPlayer] = *pProfile;
    gChokeCounter[nPlayer] = 0;
    if (bSpawn)
        playerLateJoin(nPlayer);
}

// A client may still be playing earlier ticks when the level change
// arrives. The ordered game channel has already delivered the first
// inputs for everyone the host admitted. Include them in the level
// waits and let StartLevel spawn them once, on the new map.
static void netFinishJoinRoster()
{
    BlAdmission a;
    while (s_admissions.take(gNetFifoHead[connecthead] - 1, a))
    {
        if (!netPlayerInGame(a.slot))
            netJoinAddPlayer(a.slot, &a.profile, false);
        if (a.disconnected)
            s_playerGone[a.slot] = true;
    }
}

// Write the state as a saved game and load it again (step 4 above). The host
// keeps what it wrote, for the new player.
static void netJoinReload(char **ppData, int *pnSize)
{
    int nSize = 0;
    char *pData = LoadSave::SaveNetSnapshot(&nSize);
    LoadSave::LoadNetSnapshot(pData, nSize);
    memset(s_quitInjected, 0, sizeof(s_quitInjected)); // the input numbering started again
    if (ppData)
    {
        *ppData = pData;
        *pnSize = nSize;
    }
    else
        Xfree(pData);
}

// Host: what a newcomer needs of the match besides its world: who plays, the
// counts every machine keeps, the rules (the state's "JOIN" section).
static void netJoinWriteHead(nnb_statewriter_t *sw, int slot)
{
    uint8_t join[64 + 8*kMaxPlayers + sizeof(PKT_STARTGAME)];
    nnb_writer_t w = NNB_Writer(join, sizeof(join));
    NNB_Put16(&w, slot);                        // the number of the player this is for
    NNB_Put16(&w, connecthead);
    for (int i = 0; i < kMaxPlayers; i++)
        NNB_Put16(&w, connectpoint2[i]);
    NNB_Put16(&w, numplayers);
    NNB_Put32(&w, gPlayerReady[myconnectindex]); // the host's count of netWaitForEveryone() rounds
    NNB_Put32(&w, gLevelStartCount);            // how many levels the host has started (for the test checksums)
    for (int i = 0; i < kMaxPlayers; i++)
        NNB_Put32(&w, gChokeCounter[i]);
    for (int i = 0; i < kMaxPlayers; i++)       // players in the list whose connection is lost: nobody waits for them
        NNB_Put8(&w, s_playerGone[i]);
    NNB_PutBytes(&w, &gPacketStartGame, sizeof(PKT_STARTGAME));
    NNB_StateAdd(sw, "JOIN", join, w.len);
}

// Host: the tick the match stops at for the newcomer, and when it began.
// The tick the match stops at for a newcomer: the freeze record every game
// shares (glue/nnblatejoin.h). The last tick the host sent; the players stop
// there by themselves (no input after it), so none has to answer.
static nnb_freeze_t s_joinFreeze = { NNB_FREEZE_LATER };
static uint32_t s_joinStartTime;
static nnb_joinhost_t s_join = { NNB_ADMIT_IDLE, -1 };   // the newcomer being taken in (glue/nnblatejoin.h)

// Blood's steps of taking a newcomer in, in the order every game shares
// (glue/nnblatejoin.h). The place was offered when it connected
// (BLOOD_SERVICE_LATEJOIN, on enet's reliable channel: it needs no saying
// again) and its files went with it; kNetPktJoinReady is its answer. A
// newcomer that goes quiet is given up by enet (netPeerSetTimeout), so there
// are no limits here.
struct BlJoinHost
{
    // Blood gives a newcomer up only when the level ends while the match is
    // stopped for it; it is taken in at the next chance.
    const char *why() { return "the level ended first"; }

    // The first one that has loaded the game and asked for the state.
    int pick(uint32_t)
    {
        if (s_admissions.count)
            return -1;      // one is on its way in (netLateJoinBeforeTick)
        for (int i = 1; i < kMaxPlayers; i++)
            if (s_joinState[i] == kNetJoinReady && gNetPlayerPeer[i])
                return i;
        return -1;
    }

    void offer(int) { }
    int answered(int, uint32_t) { return 1; }
    void prepare(int) { }
    int prepared(int, uint32_t) { return 1; }
    void keepAlive(int) { }

    // The first tick whose inputs the host has not sent yet.
    void freeze()
    {
        int const nJoiner = s_join.slot;
        s_joinStartTime = timerGetTicks();
        if (netAsyncMatch())
            return;     // the match does not stop (finish)
        LOG_F(INFO, "Blood net: player %d (%s) joins; stopping the match for it", nJoiner, s_joinProfile[nJoiner].name);

        NNB_FreezeStart(&s_joinFreeze, gNetFifoTail, 0);
        if (numplayers > 1)
        {
            char buffer[16];
            netMasterUpdate(); // everything that can be sent is sent; the players stop where this ends
            NNB_FreezeName(&s_joinFreeze, gNetFifoMasterTail);
            nnb_writer_t w = NNB_Writer(buffer, sizeof(buffer));
            NNB_Put8(&w, kNetPktJoinFreeze);
            NNB_Put32(&w, s_joinFreeze.tick);
            netSendPacketAll(buffer, w.len);
        }
    }

    // Every machine runs up to that tick, as the host does here, and all meet.
    int frozen(uint32_t)
    {
        if (netAsyncMatch())
            return 1;
        if (!netJoinDrain(s_joinFreeze.tick))
            return -1;
        netWaitForEveryone(0);
        return NNB_FreezeReached(&s_joinFreeze, gNetFifoTail) && NNB_FreezeAllAnswered(&s_joinFreeze) ? 1 : -1;
    }

    // Keep both forms on the same wire layout. A missing tick field
    // left the first player waiting forever when the second joined.
    static void sendAdmission(int slot, bool join, bool noStop, int tick)
    {
        char buffer[8 + sizeof(PROFILE)];
        nnb_writer_t w = NNB_Writer(buffer, sizeof(buffer));
        NNB_Put8(&w, kNetPktJoinGo);
        NNB_Put8(&w, join);
        NNB_Put8(&w, slot);
        NNB_PutBytes(&w, &s_joinProfile[slot], sizeof(PROFILE));
        NNB_Put8(&w, noStop);
        NNB_Put32(&w, (uint32_t)tick);
        netSendPacketAll(buffer, w.len);
    }

    // Who comes in (or nobody), then the state.
    int finish(int slot)
    {
        if (netAsyncMatch())
            return finishNoStop(slot);

        // The player may have gone while we stopped. The others wait for an answer either way.
        bool bJoin = gNetPlayerPeer[slot] != NULL && s_joinState[slot] == kNetJoinReady;
        sendAdmission(slot, bJoin, false, 0);

        if (bJoin)
        {
            s_joinState[slot] = kNetJoinNone; // a player like the others from here on
            netJoinAddPlayer(slot, &s_joinProfile[slot]);
        }
        char *pData = NULL;
        int nDataSize = 0;
        netJoinReload(&pData, &nDataSize);

        if (bJoin && gNetPlayerPeer[slot])
        {
            nnb_statewriter_t sw;
            NNB_StateBegin(&sw);
            netJoinWriteHead(&sw, slot);
            nnb_writer_t w;

            uint8_t rng[20];
            unsigned int randomizerSeeds[3];            // db.cpp, set when a map is loaded
            dbRandomizerSeeds(randomizerSeeds, false);
            w = NNB_Writer(rng, sizeof(rng));
            NNB_Put32(&w, wrandomseed);
            NNB_Put32(&w, randSeed);
            for (int i = 0; i < 3; i++)
                NNB_Put32(&w, randomizerSeeds[i]);
            NNB_StateAdd(&sw, "RNG ", rng, w.len);

            NNB_StateAdd(&sw, "PLYR", gProfileNet, sizeof(gProfileNet));
            uint8_t *const pPlayerState = NNB_StateAdd(&sw, "PNET", NULL, playerNetStateSize());
            if (pPlayerState)
                playerNetStateWrite((char *)pPlayerState);
            NNB_StateAdd(&sw, "SAVE", pData, nDataSize);

            int32_t nStateSize = 0;
            uint8_t *const pState = NNB_StateFinish(&sw, NNB_GAME_BLOOD, netStateFormat(), s_joinFreeze.tick, true, &nStateSize);
            LOG_F(INFO, "Blood net: sending the state of the match to player %d (%d bytes in %d pieces)", slot,
                  (int)nStateSize, (int)((nStateSize + kNetJoinChunk - 1) / kNetJoinChunk));

            // In pieces (glue/nnblatejoin.h), on the game channel as the packets
            // that follow it, so they stay behind it; never more than a window
            // of them waiting to be acknowledged.
            ENetPeer *const pPeer = gNetPlayerPeer[slot];
            uint8_t const head[2] = { (uint8_t)myconnectindex, (uint8_t)kNetPktJoinState };
            bool const bSent = NNB_EnetQueueJoinState(pPeer, BLOOD_ENET_GAME, head, 2, pState, nStateSize,
                                                      kNetJoinChunk, kNetJoinWindow);
            free(pState);
            if (!bSent)
            {
                // It is in the match on every machine already: it leaves it as
                // a player whose connection ended does.
                LOG_F(WARNING, "Blood net: player %d stopped taking the state of the match", slot);
                bJoin = false;
                NNB_SilenceForget(&s_heard, slot);
                if (gNetPlayerPeer[slot] == pPeer)
                {
                    enet_peer_disconnect_now(pPeer, 0);
                    netServerPlayerLost(slot, ": it stopped taking the state of the match");
                }
            }
        }
        Xfree(pData);

        netWaitForEveryone(0); // goes on being sent while we wait here
        ready2send = 1;
        if (bJoin)
        {
            char message[128];
            sprintf(message, "\r%s\r joined the game", gProfile[slot].name);
            viewSetMessage(message);
            LOG_F(INFO, "Blood net: player %d (%s) is in the match after %d ms. Players now: %d", slot, gProfile[slot].name,
                  (int)(timerGetTicks() - s_joinStartTime), netPlayingCount());
        }
        else
            LOG_F(INFO, "Blood net: player %d left while the match was stopped for it", slot);
        return NNB_FINISH_IN;
    }

    // Async: the match does not stop (since 1.0.60). The newcomer comes in at
    // the next tick the host hands out; the players are told so now, and from
    // that tick on the host's tick inputs carry its input. Right before the
    // tick runs, the host sends it the state of the match, and every machine
    // takes it in (netLateJoinBeforeTick). Up to 1.0.59 the match stopped:
    // every machine ran to the host's last tick, met the others, wrote the
    // match down and loaded it again, and met them again.
    int finishNoStop(int slot)
    {
        if (!gNetPlayerPeer[slot] || s_joinState[slot] != kNetJoinReady)
            return NNB_FINISH_IN;   // it went: nothing was said to anyone
        // (A host alone makes its ticks by itself and hands none out: the
        // first it hands out is the newcomer's first, the next it makes.)
        if (numplayers < 2)
            gNetFifoMasterTail = gNetFifoHead[myconnectindex];
        int const nTick = gNetFifoMasterTail;
        // netSendPacketAll can service disconnects and new connections.
        // Reserve the slot before anyone sees the announcement.
        if (!netScheduleAdmission(slot, nTick, s_joinProfile[slot]))
            return NNB_FINISH_AGAIN;
        s_joinState[slot] = kNetJoinNone;
        sendAdmission(slot, true, true, nTick);
        NNB_SilenceHeard(&s_heard, slot, timerGetTicks());   // (its first input comes once it has loaded the match)
        netStreamHeard(slot, true);                           // (nor is it streamed to before that)
        return NNB_FINISH_IN;
    }

    // It stays ready: its turn comes again with the next level.
    void forget(int slot, const char *)
    {
        LOG_F(INFO, "Blood net: the level ended first; player %d waits for the next one", slot);
    }
};

// Host: stop the match, take the player in, send it the state, go on. All
// steps run in this one call, between two rounds of the simulation, as the
// match must not run on while it is stopped; one newcomer per call.
static void netLateJoinHost(void)
{
    static nnb_joinlimits_t const limits = { 0, 0, 0, 0, 0 };
    BlJoinHost game;
    int nPhase;
    do
    {
        nPhase = s_join.phase;
        NNB_JoinHostService(&s_join, game, limits, timerGetTicks());
    } while (s_join.phase != nPhase && s_join.phase != NNB_ADMIT_IDLE);
}

// A player of the match: the host stops it to let somebody in.
static void netLateJoinPeer(void)
{
    s_freezePending = false;
    s_goState = 0;
    if (!netJoinDrain(s_freezeTick))
        return;
    netWaitForEveryone(0);
    while (!s_goState) // the host's answer: who comes in
    {
        gameHandleEvents();
        faketimerhandler();
        if (gNetMode != NETWORK_CLIENT || gQuitGame || gRestartGame)
            return;
        idle(1);
    }
    bool const bJoin = s_goState == 1 && s_goPlayer > 0 && s_goPlayer < kMaxPlayers && !netPlayerInGame(s_goPlayer);
    s_goState = 0;
    if (bJoin)
        netJoinAddPlayer(s_goPlayer, &s_goProfile);
    netJoinReload(NULL, NULL);
    netWaitForEveryone(0);
    ready2send = 1;
    if (bJoin)
    {
        char message[128];
        sprintf(message, "\r%s\r joined the game", gProfile[s_goPlayer].name);
        viewSetMessage(message);
        LOG_F(INFO, "Blood net: player %d (%s) joined the match. Players now: %d", s_goPlayer, gProfile[s_goPlayer].name, netPlayingCount());
    }
}

static bool netRosterChanging()
{
    // A scheduled spawn names a tick on this map. A quit that went out
    // in an input row has two ready waits of its own. Neither can cross
    // the reset of tick numbers or share the map's waits.
    if (s_admissions.count)
        return true;
    for (int p = connectpoint2[connecthead]; p >= 0; p = connectpoint2[p])
    {
        if (s_playerGone[p])
            return true;
        for (int t = gNetFifoTail; t < gNetFifoMasterTail; ++t)
            if (gFifoInput[t & 255][p].keyFlags.quit)
                return true;

        // Clients through 1.0.92 only add a peer by playing its spawn
        // tick. Don't send them a level change while their input still
        // describes an earlier view. Neutral catch-up rows and clients
        // without lag compensation report zero, so allow the full lead.
        // Bound the wait even if a peer never reports a usable view.
        if (s_lastJoinTick >= 0 && p != s_lastJoinSlot
            && gNetFifoTail - s_lastJoinTick < kNetPatience * kTicsPerSec / 1000)
        {
            int const age = s_asyncInLast[p].useFlags.rewind;
            if (s_asyncIn[p].next - 1 - (age ? age : NNB_REWIND_MAX) <= s_lastJoinTick)
                return true;
        }
    }
    return false;
}

// Called from the main loop, between two rounds of the simulation.
void netLateJoinUpdate(void)
{
    if (!gGameStarted || !ready2send || gStartNewGame || gQuitGame || gRestartGame || gEndGameMgr.at0)
        return;
    if (gNetMode == NETWORK_CLIENT)
    {
        if (s_freezePending)
            netLateJoinPeer();
        return;
    }
    if (gNetMode != NETWORK_SERVER)
        return;
    if (numplayers > 1)
    {
        netSilenceCheck();
        if (gNetMode != NETWORK_SERVER)
            return;
    }
    if (s_newGamePending)
    {
        if (!netRosterChanging())
            netStartRequestedGame();
        return;
    }
    if (!gNetLateJoin)
        return;
    netLateJoinHost();
}

// Every machine, the newcomer as well: <nPlayer> is in the match from the tick
// about to run on. The checks of every tick start again a while on (as after a
// restart), a state of a tick before, one that came late, is of the match
// without it, and a demo being written takes the match whole at this tick.
static void netLateJoinCameIn(int nPlayer)
{
    if (gNetMode == NETWORK_SERVER)
    {
        s_lastJoinTick = gNetFifoTail;
        s_lastJoinSlot = nPlayer;
    }
    NNB_SyncReset(&gBloodSync, gFrame + 256);
    bOutOfSync = 0;
    NNB_StreamPlayerFloor(&s_streamPlayer, gNetFifoTail);
    BL_DemoCut();
    if (nPlayer != myconnectindex)
    {
        char message[128];
        sprintf(message, "\r%s\r joined the game", gProfile[nPlayer].name);
        viewSetMessage(message);
    }
    LOG_F(INFO, "Blood net: player %d (%s) is in the match from tick %d. Players now: %d", nPlayer, gProfile[nPlayer].name,
          gNetFifoTail, netPlayingCount());
}

// Host: the state of the match as it is right before the newcomer comes in:
// the state a demo holds, which the newcomer loads as a demo's (netDemoLoad:
// what the game reads stays as it was written, so its game and ours, which
// load nothing, run on alike). Nobody waits for it: enet keeps the pieces.
static bool netSendJoinStateNow(int nPlayer, PROFILE const &profile)
{
    ENetPeer *const pPeer = gNetPlayerPeer[nPlayer];
    if (!pPeer)
        return false;
    double const t0 = timerGetFractionalTicks();
    int32_t nDemo = 0;
    uint8_t *const pDemo = netDemoState(&nDemo);
    if (!pDemo)
    {
        LOG_F(ERROR, "Blood net: the state of the match could not be written for player %d", nPlayer);
        return false;
    }
    nnb_statewriter_t sw;
    NNB_StateBegin(&sw);
    netJoinWriteHead(&sw, nPlayer);
    uint8_t go[8 + sizeof(PROFILE)];
    nnb_writer_t w = NNB_Writer(go, sizeof(go));
    NNB_Put32(&w, (uint32_t)gNetFifoTail);
    NNB_PutBytes(&w, &profile, sizeof(profile));
    NNB_StateAdd(&sw, "GO  ", go, w.len);
    NNB_StateAdd(&sw, "PLYR", gProfileNet, sizeof(gProfileNet));
    NNB_StateAdd(&sw, "DEMO", pDemo, nDemo);
    free(pDemo);
    int32_t nStateSize = 0;
    uint8_t *const pState = NNB_StateFinish(&sw, NNB_GAME_BLOOD, netStateFormat(), gNetFifoTail, true, &nStateSize);
    uint8_t const head[2] = { (uint8_t)myconnectindex, (uint8_t)kNetPktJoinState };
    bool const bSent = NNB_EnetQueueJoinState(pPeer, BLOOD_ENET_GAME, head, 2, pState, nStateSize, kNetJoinChunk);
    free(pState);
    enet_host_flush(gNetENetServer);
    LOG_F(INFO, "Blood net: sent the state of tick %d to player %d (%d bytes in %d pieces, %.1f ms)%s", gNetFifoTail, nPlayer,
          (int)nStateSize, (int)((nStateSize + kNetJoinChunk - 1) / kNetJoinChunk), timerGetFractionalTicks() - t0,
          bSent ? "" : "; it could not all go");
    return bSent;
}

static void netAdmitPlayer(BlAdmission const &admission)
{
    int const nPlayer = admission.slot;
    // (A player far behind can have taken the host's state of a later tick,
    // which holds the newcomer: it only goes into the list of players.)
    bool const bPast = gNetFifoTail > admission.tick;
    if (bPast)
        LOG_F(WARNING, "Blood net: player %d came in at tick %d, which this game went past (now %d)", nPlayer, admission.tick, gNetFifoTail);
    bool const sent = gNetMode != NETWORK_SERVER || (!bPast && netSendJoinStateNow(nPlayer, admission.profile));
    if (!netPlayerInGame(nPlayer))
        netJoinAddPlayer(nPlayer, &admission.profile, !bPast);
    if (gNetMode == NETWORK_CLIENT && admission.disconnected)
        s_playerGone[nPlayer] = true;
    netLateJoinCameIn(nPlayer);
    if (!sent)
    {
        // The other players have already scheduled this spawn. Simulate it
        // everywhere, then remove the player together on the next input.
        if (gNetPlayerPeer[nPlayer])
            enet_peer_disconnect_later(gNetPlayerPeer[nPlayer], kNetByeState);
        NNB_SilenceForget(&s_heard, nPlayer);
        netServerPlayerLost(nPlayer, ": the join did not finish");
    }
    else if (gNetMode == NETWORK_SERVER)
        NNB_SilenceHeard(&s_heard, nPlayer, timerGetTicks());

    // For the first guest, netGetInput ran while the host was alone. It
    // made the host input but skipped netMasterUpdate. Complete that row
    // after queuing the join snapshot and before ProcessFrame consumes it.
    // Otherwise a disconnect before the next poll puts the quit flag in
    // the already simulated row and leaves the slot occupied indefinitely.
    if (gNetMode == NETWORK_SERVER && gNetFifoMasterTail <= gNetFifoTail)
        netMasterUpdate();
}

// Run each spawn at its announced tick, after queuing the state for
// that player and before ProcessFrame consumes the first input row.
void netLateJoinBeforeTick(void)
{
    BlAdmission admission;
    while (s_admissions.take(gNetFifoTail, admission))
        netAdmitPlayer(admission);
}

// The player who joins a match that did not stop for it: the world is the
// host's state of the tick it comes in at, loaded as a demo's state is; it
// comes in itself right before that tick, as on every other machine
// (netLateJoinBeforeTick). The host's tick inputs from that tick on are in
// the queue of packets already, read once the game runs. No waiting: nobody
// waits for it either.
static bool netLateJoinEnterNoStop(nnb_state_t *st, const uint8_t *pDemo, int32_t nDemo, const uint8_t *pGo,
                                   const uint8_t *pProfiles, const char *playerGone, int nReadyCount, int nLevelStartCount)
{
    nnb_reader_t r = NNB_Reader(pGo, 4 + (int)sizeof(PROFILE));
    int const nTick = (int)NNB_Get32(&r);
    PROFILE profile;
    NNB_GetBytes(&r, &profile, sizeof(profile));
    profile.name[MAXPLAYERNAME-1] = 0;

    const char *const pzWhy = netDemoLoad(pDemo, nDemo, true);
    if (!pzWhy && gNetFifoTail != nTick)
        LOG_F(WARNING, "Blood net: the state of the match is of tick %d, not %d", gNetFifoTail, nTick);
    if (pzWhy)
    {
        LOG_F(ERROR, "Blood net: cannot use the state of the match the host sent: %s", pzWhy);
        NNB_StateFree(st);
        netDeinitialize();
        netResetToSinglePlayer();
        return false;
    }
    memcpy(gProfileNet, pProfiles, sizeof(gProfileNet));
    for (int p = connecthead; p >= 0; p = connectpoint2[p])
        if (gProfileNet[p].name[0])
            Bstrncpyz(gProfile[p].name, gProfileNet[p].name, sizeof(gProfile[p].name));
    for (int i = 0; i < kMaxPlayers; i++)
        if (playerGone[i])
            s_playerGone[i] = true;
    NNB_StateFree(st);

    memset(show2dsector, 0, sizeof(show2dsector));
    memset(show2dwall, 0, sizeof(show2dwall));
    memset(show2dsprite, 0, sizeof(show2dsprite));
    for (int i = 0; i < kMaxPlayers; i++)
        gPlayerReady[i] = nReadyCount;  // as many rounds of waiting behind it as everybody
    gLevelStartCount = nLevelStartCount;
    gStartNewGame = 0;
    gGameMenuMgr.Deactivate();

    netJoinAddPlayer(myconnectindex, &profile);
    SetBitString(show2dsprite, gPlayer[myconnectindex].nSprite);
    gViewIndex = myconnectindex;
    gMe = gView = &gPlayer[myconnectindex];
    viewRestartPrediction(gNetFifoTail);
    netLateJoinCameIn(myconnectindex);
    ready2send = 1;
    LOG_F(INFO, "Blood net: in the match at tick %d without it stopping: level %s, %d players, we are player %d", gNetFifoTail,
          gGameOptions.zLevelName, netPlayingCount(), myconnectindex);
    viewSetMessage("You joined the game");
    return true;
}

// The player who joins, once the state is here: check it and load it. False:
// it cannot be used, and we are not in a match.
static bool netLateJoinEnter(void)
{
    // The pieces, put together (netUpdate), opened: the container checks
    // what was sent, its size and checksum, and unpacks it.
    nnb_state_t st;
    const char *pzError = NULL;
    if (!NNB_StateOpen(&st, s_joinStateIn.data, NNB_ChunkInSize(&s_joinStateIn), NNB_GAME_BLOOD, netStateFormat()))
        pzError = st.error;
    NNB_ChunkInFree(&s_joinStateIn);

    int32_t nJoin = 0, nRng = 0, nProfiles = 0, nPlayerState = 0, nData = 0, nDemo = 0, nGo = 0;
    const uint8_t *pJoin = NULL, *pRng = NULL, *pProfiles = NULL, *pPlayerState = NULL, *pData = NULL, *pDemo = NULL, *pGo = NULL;
    short nPlayer = 0, nConnectHead = 0, nNumPlayers = 0, connectpoint2In[kMaxPlayers];
    int nReadyCount = 0, nLevelStartCount = 0, chokeCounter[kMaxPlayers];
    char playerGone[kMaxPlayers];
    PKT_STARTGAME startGame;
    if (!pzError)
    {
        pJoin = NNB_StateFind(&st, "JOIN", &nJoin);
        pRng = NNB_StateFind(&st, "RNG ", &nRng);
        pProfiles = NNB_StateFind(&st, "PLYR", &nProfiles);
        pPlayerState = NNB_StateFind(&st, "PNET", &nPlayerState);
        pData = NNB_StateFind(&st, "SAVE", &nData);
        pDemo = NNB_StateFind(&st, "DEMO", &nDemo);  // a match that did not stop: the world as a demo's state
        pGo = NNB_StateFind(&st, "GO  ", &nGo);
        nnb_reader_t r = NNB_Reader(pJoin, nJoin);
        nPlayer = (short)NNB_Get16(&r);
        nConnectHead = (short)NNB_Get16(&r);
        for (int i = 0; i < kMaxPlayers; i++)
            connectpoint2In[i] = (short)NNB_Get16(&r);
        nNumPlayers = (short)NNB_Get16(&r);
        nReadyCount = (int)NNB_Get32(&r);
        nLevelStartCount = (int)NNB_Get32(&r);
        for (int i = 0; i < kMaxPlayers; i++)
            chokeCounter[i] = (int)NNB_Get32(&r);
        for (int i = 0; i < kMaxPlayers; i++)
            playerGone[i] = (char)NNB_Get8(&r);
        NNB_GetBytes(&r, &startGame, sizeof(startGame));
        if (!pJoin || !r.ok || nProfiles != (int32_t)sizeof(gProfileNet)
            || (pDemo ? !pGo || nGo != 4 + (int32_t)sizeof(PROFILE)
                      : !pRng || nRng != 20 || !pPlayerState || nPlayerState != playerNetStateSize() || !pData || nData <= 0))
            pzError = "a part of it is missing or of the wrong size";
        else if (nPlayer <= 0 || nPlayer >= kMaxPlayers || nConnectHead != 0)
            pzError = "its player list is wrong";
    }
    if (pzError)
    {
        LOG_F(ERROR, "Blood net: cannot use the state of the match the host sent: %s", pzError);
        NNB_StateFree(&st);
        netDeinitialize();
        netResetToSinglePlayer();
        return false;
    }

    // The players of the match, as every machine in it has them.
    myconnectindex = nPlayer;
    connecthead = nConnectHead;
    for (int i = 0; i < kMaxPlayers; i++)
        connectpoint2[i] = connectpoint2In[i];
    gInitialNetPlayers = gNetPlayers = numplayers = nNumPlayers;
    gViewIndex = myconnectindex;
    gMe = gView = &gPlayer[myconnectindex];
    gPacketStartGame = startGame;
    gGameOptions.nGameType = gPacketStartGame.gameType; // the saved game sets it again; until then this is no single-player game
    VanillaModeUpdate();

    if (pDemo)
        return netLateJoinEnterNoStop(&st, pDemo, nDemo, pGo, pProfiles, playerGone, nReadyCount, nLevelStartCount);

    LoadSave::LoadNetSnapshot((const char *)pData, nData);

    // What the simulation reads and the saved game does not hold.
    nnb_reader_t r = NNB_Reader(pRng, nRng);
    wrandomseed = NNB_Get32(&r);
    randSeed = NNB_Get32(&r);
    unsigned int randomizerSeeds[3];
    for (int i = 0; i < 3; i++)
        randomizerSeeds[i] = NNB_Get32(&r);
    dbRandomizerSeeds(randomizerSeeds, true);
    memcpy(gChokeCounter, chokeCounter, sizeof(gChokeCounter));
    memcpy(gProfileNet, pProfiles, sizeof(gProfileNet));
    for (int i = 0; i < kMaxPlayers; i++) // a player lost just before we came: its last input is on the way, but it will never answer a wait
        if (playerGone[i])                // (the host may have told us of one lost since, with packet 249: keep that)
            s_playerGone[i] = true;
    playerNetStateRead((const char *)pPlayerState);
    NNB_StateFree(&st);

    // The map as far as the host has seen it is not ours to know.
    memset(show2dsector, 0, sizeof(show2dsector));
    memset(show2dwall, 0, sizeof(show2dwall));
    memset(show2dsprite, 0, sizeof(show2dsprite));
    SetBitString(show2dsprite, gPlayer[myconnectindex].nSprite);

    // The others have counted their rounds of netWaitForEveryone() since the
    // match began, and are in a new one now: what came from them while we
    // waited here is on top of the host's count.
    for (int i = 0; i < kMaxPlayers; i++)
        gPlayerReady[i] += nReadyCount;
    gLevelStartCount = nLevelStartCount;

    gStartNewGame = 0;
    gGameMenuMgr.Deactivate();
    LOG_F(INFO, "Blood net: loaded the state of the match (%d bytes): level %s, %d players, we are player %d",
          nData, gGameOptions.zLevelName, netPlayingCount(), myconnectindex);
    gNetJoining = false; // lockstep needs ready packets during this wait
    netWaitForEveryone(0);
    viewSetMessage("You joined the game");
    return true;
}

// The player who joins: the host said its match is running (gNetJoining). Ask
// for the state, wait for it, load it. False: we are not in a match.
bool netLateJoinClient(void)
{
    // Blood's steps of coming into a running match, in the order every game
    // shares (glue/nnblatejoin.h). The host has offered the place already
    // (BLOOD_SERVICE_LATEJOIN made gNetJoining true). A host that stops
    // answering is noticed by enet, which ends the connection (netUpdate), so
    // there are no limits here.
    struct BlJoining
    {
        bool offered() { return true; }
        void answer()
        {
            char buffer[8+sizeof(PKT_JOININFO)+sizeof(PROFILE)];
            PKT_JOININFO info;
            netJoinInfoFill(&info);
            nnb_writer_t w = NNB_Writer(buffer, sizeof(buffer));
            NNB_Put8(&w, kNetPktJoinReady);
            NNB_PutBytes(&w, &info, sizeof(info));
            NNB_PutBytes(&w, &gProfile[myconnectindex], sizeof(PROFILE));
            netSendPacket(connecthead, buffer, w.len);
            LOG_F(INFO, "Blood net: asked the host for the state of its match");
        }
        bool here() { return NNB_ChunkInComplete(&s_joinStateIn); }
        bool enter()
        {
            // Precache pumps the network. Until the joiner's slot is in
            // the roster, a host tick would be decoded one input short,
            // shifting every player after a reused slot.
            bool const in = netLateJoinEnter();
            gNetJoining = false;
            if (in && s_joinKey.data)
                std::swap(s_resyncPlayer, s_joinKey);
            NNB_ResyncPlayerNewCount(&s_joinKey);
            // (The state stream's packets that came before: see BLOOD_ENET_STREAM.)
            for (auto const &d : s_heldStream)
                if (in && netResyncApplies())
                    NNB_StreamPlayerDatagram(&s_streamPlayer, d.data(), (int)d.size());
            s_heldStream.clear();
            return in;
        }
        uint32_t heard() { return timerGetTicks(); }
        void fail(const char *) { }
    } game;
    nnb_joining_t coming;
    NNB_JoiningStart(&coming, timerGetTicks());

    uint32_t nDrawTime = 0;
    while (1)
    {
        int const r = NNB_JoiningService(&coming, game, 0, 0, timerGetTicks());
        if (r <= 0)
            return r == 0;

        gameHandleEvents();
        faketimerhandler();
        if (gNetMode != NETWORK_CLIENT || gQuitGame || gRestartGame) // the connection is gone (netUpdate)
        {
            gNetJoining = false;
            return false;
        }
        if (quitevent || KB_KeyPressed(sc_Escape))
        {
            LOG_F(INFO, "Blood net: gave up joining the match");
            KB_ClearKeyDown(sc_Escape);
            gNetJoining = false;
            netDeinitialize();
            netResetToSinglePlayer();
            return false;
        }
        uint32_t const nTime = timerGetTicks();
        if (nTime - nDrawTime >= 250)
        {
            nDrawTime = nTime;
            viewLoadingScreen(gMenuPicnum, "Network Game", NULL, "Joining the game in progress");
            videoNextPage();
        }
        idle(1);
    }
}

// ===== State sync (NNBuild) ==================================================
//
// The host's state of the match is the true one (glue/nnbresync.h has the
// message, the order of things and the words in the log, for every game).
// When a player's state is not the host's (the check of every eighth frame,
// glue/nnbsynccheck.h), or the player has fallen far behind, the host writes
// its state down between two ticks and sends it to that player alone. The
// player loads it between two frames, makes its tick the next one to run, and
// its tick loop runs the ticks played since again from the inputs it holds,
// without sound. The match does not stop, and nobody else notices. The next
// state a player needs goes as its difference from the last.
//
// Only in a match with a host (not with -broadcast, where no state is the
// true one).
//
// The state is not the one a newcomer gets. That one is loaded by every
// machine at the same tick, so it does not matter that loading makes part of
// it again (the dudes think from their first AI state, their seqs start
// over). This one is loaded by one player while the others play on, so it
// has to be what the host holds, exactly: LoadSave::SaveNetRepair (loadsave.h).
// Its sections:
//   SAVE  LoadSave::SaveNetRepair(), written straight into the container's
//         block (megabytes, not copied on the way)
//   TICK  the tick of the input FIFO it is of (the container's own tick is
//         the frame, the unit of the sync check: the two part while the game
//         is paused), how many levels were started, the player list, and the
//         choke counters
//   RNG   the game's random numbers, as for a newcomer
//   PNET  playerNetStateWrite(), as for a newcomer
// The settings the players sent for their next spawn (gProfileNet) stay the
// player's own: they are what came over the network, not what the match has
// played.
//
// What is tied to a tick and does not come through the input FIFO: nothing in
// this game. A player leaves by an input (the host makes it for one whose
// connection is lost) and the game is paused by one; a newcomer and a new
// level start a new count of ticks (netResyncNewCount). A state from before a
// player left can not be played on from after it, though: every machine waits
// for every other at that tick, once (netBroadcastPlayerLogoff). Such a state
// is refused, and the next one is whole.
//
//   NNB_RESYNC_TEST=<n>   (player) ask for the state every n ticks although
//                         nothing is wrong: every load must leave it in sync
//   NNB_RESYNC_EVERY=<ms> (host) least time between two states for a player
//   NNB_DESYNC_AT / NNB_DESYNC_EVERY  (player) spoil the game on purpose (blood.cpp)
//
// ===== The state stream (NNBuild) ============================================
//
// Unless the host was told --staterate 0, nobody asks and no check value is
// acted on: ten times a second the host writes that same state down, right
// after a tick, and every player gets what changed in it (glue/nnbstream.h
// has all of it). A whole state both ends hold, a key, goes through the
// pieces of a state sync message (kNetPktResyncState) and is answered with
// kNetPktResyncDone; the states themselves go as their difference from a key,
// in datagrams that are sent once (enet's channel BLOOD_ENET_STREAM).
//
// A player takes a state where it runs its ticks, right before the tick the
// state is of (netStreamTick), or goes back to it and runs the ticks since
// again, at once and silently. A rewind must wait for that loop so it
// cannot be drawn before replay. A suspended renderer can still advance
// to a newer confirmed tick in the poll pass (netResyncUpdate).
//
// The host sends a tick's inputs one round before it runs the tick (its
// buffer, gNetLag), so its state of a tick leaves some milliseconds after
// that tick's inputs, not before. A player that has run the tick already
// when the state comes goes back that one tick.
//
//   NNB_STREAMLOG=1       both: a line a second with the counts
//   NNB_STREAM_HZ=<n>     (host) states a second, when --staterate is not given

// The pieces of a state: one datagram each. No more than a window of them
// wait for a player to acknowledge.
enum { kNetResyncChunk = 1024, kNetResyncWindow = 64*1024 };

static bool netResyncApplies(void)
{
    return gNetMode != NETWORK_NONE && gPacketMode == PACKETMODE_1 && numplayers > 1
        && gGameOptions.nGameType != kGameTypeSinglePlayer && gGameStarted && !gNetJoining;
}

// A tick this player runs again after it took a state of the host's (one of
// the ticks between the state's and the one this game had got to) is of the
// past: it starts no sound and says nothing (viewSetMessage). What is playing
// goes on. It is told tick by tick from the record, so the silence ends with
// the last of those ticks, and what the menu or the chat make heard between
// two ticks is never lost. ProcessFrame calls the two around every tick.
void netResyncTickBegin(void)
{
    // (and so does a tick on the way to another moment of a demo: matchdemo.cpp)
    s_resyncTickAgain = BL_DemoQuiet() || (NNB_ResyncPlayerQuiet(&s_resyncPlayer) && gFrame < s_resyncPlayer.catchUpTo);
    if (s_resyncTickAgain)
    {
        s_resyncSavedSound = SoundToggle;
        SoundToggle = 0;
    }
}

void netResyncTickEnd(void)
{
    if (!s_resyncTickAgain)
        return;
    s_resyncTickAgain = false;
    SoundToggle = s_resyncSavedSound;
    // That was the last of them: a sprite made in those ticks is there
    // again, and a sound whose sprite is another one now is stopped before a
    // new tick starts new ones.
    if (s_resyncStraySounds && gFrame >= s_resyncPlayer.catchUpTo)
    {
        sfxResyncStopStray();
        s_resyncStraySounds = false;
    }
}

bool netResyncTickAgain(void) { return s_resyncTickAgain || g_nnbAhead; }   // (and a tick of the match run ahead: glue/nnbahead.h)

// The count of ticks starts again (a level, a newcomer taken in, a loaded
// game): a state on its way is of the old count. What a player holds stays
// the base of its next one; if the two ends do not agree on it any more, the
// player says so and gets a whole one.
void netResyncNewCount(void)
{
    BL_DemoNewCount();
    WeaponAheadReset();
    NNB_ZpReset();
    NNB_ResyncHostNewCount(s_resyncHost, kMaxPlayers);
    NNB_ResyncPlayerNewCount(&s_resyncPlayer);
    if (s_resyncTickAgain) // (from inside such a tick: the new level has its sound)
    {
        s_resyncTickAgain = false;
        SoundToggle = s_resyncSavedSound;
    }
    s_resyncStraySounds = false;
    NNB_StreamHostNewCount(&s_streamHost);
    NNB_StreamPlayerNewCount(&s_streamPlayer);
}

// A test's slow machine (NNB_SLOW_TICK): after each tick a player runs.
void netResyncSlowTick(void)
{
    if (myconnectindex != connecthead && netResyncApplies())
        NNB_ResyncTestSlowTick(gFrame);
}

// The format of the state: the newcomer's (the same program, the same game
// files), and the list of AI states, whose numbers it holds.
static uint32_t netResyncFormat(void)
{
    uint32_t const mine[3] = { netStateFormat(), (uint32_t)aiStateCount(), 2 /* the layout of the sections */ };
    return Bcrc32(mine, sizeof(mine), 0);
}

static void netResyncGotAsk(int nPlayer, nnb_reader_t *r)
{
    int const nWhy = NNB_Get8(r);
    int32_t const nTick = (int32_t)NNB_Get32(r), nBase = (int32_t)NNB_Get32(r);
    if (!r->ok || gNetMode != NETWORK_SERVER || nPlayer == myconnectindex || !netPlayerInGame(nPlayer))
        return;
    NNB_ResyncHostAsked(&s_resyncHost[nPlayer], nWhy, nTick, nBase, timerGetTicks());
}

static void netResyncGotDone(int nPlayer, nnb_reader_t *r)
{
    int32_t const nTick = (int32_t)NNB_Get32(r), nAt = (int32_t)NNB_Get32(r);
    bool const bOk = NNB_Get8(r) != 0;
    if (!r->ok || gNetMode != NETWORK_SERVER || nPlayer == myconnectindex || !netPlayerInGame(nPlayer))
        return;
    if (NNB_StreamHostAck(&s_streamHost, nPlayer, nAt, bOk))   // (the answer to a key of the state stream)
        return;
    char text[256];
    // Its values are compared again from the frame it plays on from.
    if (NNB_ResyncHostAnswered(&s_resyncHost[nPlayer], gProfile[nPlayer].name, nTick, nAt, bOk, timerGetTicks(), text, sizeof(text)))
        NNB_SyncForgive(&gBloodSync, nPlayer, nAt);
    if (text[0])
        LOG_F(INFO, "%s", text);
}

enum { kNetResyncTickBytes = 4 + 4 + 2 + 2*kMaxPlayers + 2 + 4*kMaxPlayers };

// What the simulation reads and the saved game does not hold.
static void netStateRest(const uint8_t *pRng, int32_t nRng, const uint8_t *pPlayerState, const int *pChokeCounter)
{
    nnb_reader_t r = NNB_Reader(pRng, nRng);
    wrandomseed = NNB_Get32(&r);
    randSeed = NNB_Get32(&r);
    unsigned int randomizerSeeds[3];
    for (int i = 0; i < 3; i++)
        randomizerSeeds[i] = NNB_Get32(&r);
    dbRandomizerSeeds(randomizerSeeds, true);
    memcpy(gChokeCounter, pChokeCounter, sizeof(gChokeCounter));
    playerNetStateRead((const char *)pPlayerState);
}

// Host: the state of the match at the tick it has run to (between two ticks),
// as a container that is not packed. malloc()ed; NULL if it can not be written.
// <bStream>: one of the states that go out all the time (the state stream):
// it says nothing.
static uint8_t *netResyncWrite(int32_t *pnSize, int32_t *pnTick, bool bStream = false, int32_t *pnCap = NULL)
{
    if (pnCap)
        *pnCap = 0;
    double const t0 = timerGetFractionalTicks();
    int nSaveSize = 0, nCap = 0;
    char *const pSave = LoadSave::SaveNetRepair(&nSaveSize, NNB_STATE_HEAD + 8, &nCap);
    if (!pSave)
        return NULL;

    // The saved game is the container's first section, where it was written.
    nnb_statewriter_t sw;
    NNB_StateBeginIn(&sw, (uint8_t *)pSave, nCap, "SAVE", nSaveSize);

    uint8_t tick[kNetResyncTickBytes];
    nnb_writer_t w = NNB_Writer(tick, sizeof(tick));
    NNB_Put32(&w, gNetFifoTail);
    NNB_Put32(&w, gLevelStartCount);
    NNB_Put16(&w, connecthead);
    for (int i = 0; i < kMaxPlayers; i++)
        NNB_Put16(&w, connectpoint2[i]);
    NNB_Put16(&w, numplayers);
    for (int i = 0; i < kMaxPlayers; i++)
        NNB_Put32(&w, gChokeCounter[i]);
    NNB_StateAdd(&sw, "TICK", tick, w.len);

    uint8_t rng[20];
    unsigned int randomizerSeeds[3];
    dbRandomizerSeeds(randomizerSeeds, false);
    w = NNB_Writer(rng, sizeof(rng));
    NNB_Put32(&w, wrandomseed);
    NNB_Put32(&w, randSeed);
    for (int i = 0; i < 3; i++)
        NNB_Put32(&w, randomizerSeeds[i]);
    NNB_StateAdd(&sw, "RNG ", rng, w.len);

    uint8_t *const pPlayerState = NNB_StateAdd(&sw, "PNET", NULL, playerNetStateSize());
    if (pPlayerState)
        playerNetStateWrite((char *)pPlayerState);
    NNB_SimLoopsWrite(&sw, &gSfxLoops);   // the loops the game logic has on (glue/nnbsimloops.h)
    if (myconnectindex == connecthead && netAsync() && !g_nnbNoLagComp)
        NNB_RewindWriteHistory(&sw, s_rewind, gNetFifoTail);

    int32_t const nBlockCap = NNB_StateBlockCap(&sw);   // (not packed: the block written in is the state)
    uint8_t *const pState = NNB_StateFinish(&sw, NNB_GAME_BLOOD, netResyncFormat(), (uint32_t)gFrame, false, pnSize);
    if (pnCap && pState)
        *pnCap = nBlockCap;
    *pnTick = gFrame;
    if (pState && !bStream)
        LOG_F(INFO, "State sync: the state of tick %d (%d bytes) written in %.1f ms", (int)gFrame, (int)*pnSize,
              timerGetFractionalTicks() - t0);
    return pState;
}

// Player: takes the host's state (a container that is not packed) in place
// and makes its tick the next one to run. NULL, or why it could not.
// <bStream>: one of the states that come all the time (the state stream),
// taken in the tick loop right before a tick is run: it says nothing, and it
// leaves the picture alone (below).
static const char *netResyncLoad(const uint8_t *pContainer, int32_t nSize, int32_t *pnTick, bool bStream = false)
{
    double const t0 = timerGetFractionalTicks();
    int32_t const nWasFrame = gFrame;
    nnb_state_t st;
    if (!NNB_StateOpenEx(&st, pContainer, nSize, NNB_GAME_BLOOD, netResyncFormat(), true)) // read where it lies
        return st.error;
    int32_t nTick = 0, nRng = 0, nPlayerState = 0, nSave = 0;
    const uint8_t *const pTick = NNB_StateFind(&st, "TICK", &nTick);
    const uint8_t *const pRng = NNB_StateFind(&st, "RNG ", &nRng);
    const uint8_t *const pPlayerState = NNB_StateFind(&st, "PNET", &nPlayerState);
    const uint8_t *const pSave = NNB_StateFind(&st, "SAVE", &nSave);
    int32_t nLoops = 0;
    const uint8_t *const pLoops = NNB_StateFind(&st, "LOOP", &nLoops);
    const char *pzWhy = NULL;
    if (!pTick || nTick != kNetResyncTickBytes || !pRng || nRng != 20 || !pPlayerState || nPlayerState != playerNetStateSize()
        || !pSave || nSave <= 0)
        pzWhy = "it is missing a part";

    int nFifoTick = 0, chokeCounter[kMaxPlayers];
    if (!pzWhy)
    {
        nnb_reader_t r = NNB_Reader(pTick, nTick);
        nFifoTick = (int)NNB_Get32(&r);
        int const nLevelStartCount = (int)NNB_Get32(&r);
        bool bSamePlayers = (int16_t)NNB_Get16(&r) == connecthead;
        for (int i = 0; i < kMaxPlayers; i++)
        {
            int const nNext = (int16_t)NNB_Get16(&r);
            if (netPlayerInGame(i) && nNext != connectpoint2[i])
                bSamePlayers = false;
        }
        if ((int)NNB_Get16(&r) != numplayers)
            bSamePlayers = false;
        for (int i = 0; i < kMaxPlayers; i++)
            chokeCounter[i] = (int)NNB_Get32(&r);

        // The match's inputs from that tick on have to be here still: the
        // ticks since are run again from them. (A state ahead of this
        // computer needs none: the match goes on from it.)
        int nNewest = 0;
        for (int p = connecthead; p >= 0; p = connectpoint2[p])
            nNewest = max(nNewest, gNetFifoHead[p]);
        if (!r.ok)
            pzWhy = "it is missing a part";
        else if (nLevelStartCount != gLevelStartCount)
            pzWhy = "it is of another level";
        else if (!bSamePlayers) // (the state stream's next one is of after that)
            pzWhy = "the players of the match changed since its tick";
        else if (nFifoTick < 0 || nNewest - nFifoTick > (int)ARRAY_SIZE(gFifoInput) - 4)
            pzWhy = "the match's inputs since its tick are not here any more";
    }
    if (pzWhy)
    {
        NNB_StateFree(&st);
        return pzWhy;
    }

    // What this computer hears goes on (a loaded game's sounds are stopped;
    // these are not). The sounds of sprites that are other ones now are
    // stopped when the ticks since have been run again (netResyncUpdate).
    if (!s_resyncStraySounds)
        sfxResyncNote();
    s_resyncStraySounds = true;

    LoadSave::LoadNetRepair((const char *)pSave, nSave);
    WeaponAheadReset();

    netStateRest(pRng, nRng, pPlayerState, chokeCounter);
    if (!NNB_SimLoopsRead(&gSfxLoops, pLoops, nLoops))
        NNB_SimLoopsReset(&gSfxLoops);
    int32_t const nFrame = (int32_t)st.tick;
    if (nFrame > nWasFrame)
        NNB_RewindReadHistory(&st, s_rewind, nFifoTick, numsectors);
    NNB_StateFree(&st);

    // A name counts at once, on the computer that hears of it (netTakeName):
    // the newest this one heard of is not the host's to take back.
    for (int p = connecthead; p >= 0; p = connectpoint2[p])
        if (gProfileNet[p].name[0])
            Bstrncpyz(gProfile[p].name, gProfileNet[p].name, sizeof(gProfile[p].name));

    // Play on from the state's tick: the tick loop runs the ticks since
    // again from the inputs in the FIFO. The picture starts from where the
    // state has everything, without a glide from where it was.
    //
    // Not so for a state of the stream that is of the tick this game is at,
    // or of one gone by. The tick it is taken before, and the ticks run again
    // first, are run at once, and every tick makes again all the picture
    // glides from: where each player's view was (viewBackupView), the copy
    // this player's own view is drawn from and where that was a tick ago
    // (predict and predictOld, the view's angle: viewCorrectPrediction), what
    // moved in the tick (viewClearInterpolations and the game's own notes).
    // So they are left as they are: between the picture before and the one
    // after there is one tick, as always, and where the game is paused and a
    // tick makes none of it, the view stays where it was drawn. A state this
    // game jumps ahead to is the other case: there the picture starts anew.
    gNetFifoTail = nFifoTick;
    if (!bStream || nFrame > nWasFrame)
    {
        viewClearInterpolations();
        for (int p = connecthead; p >= 0; p = connectpoint2[p])
            viewBackupView(p);
        viewRestartPrediction(gNetFifoTail);
    }
    NNB_SyncRewind(&gBloodSync, nFrame);
    if (bOutOfSync) // (said on the screen when three states in a row were of no use: giveUp)
    {
        bOutOfSync = 0;
        viewSetErrorMessage("");
    }

    // No tick is run again after a state of this game's own tick or of one
    // ahead: the sounds of sprites that are other ones now stop here, before
    // the tick to come starts new ones. (After one of a tick gone by:
    // netResyncTickEnd.)
    if (bStream && nFrame >= nWasFrame)
    {
        sfxResyncStopStray();
        s_resyncStraySounds = false;
    }

    if (!bStream)
        LOG_F(INFO, "State sync: the state of tick %d loaded in %.1f ms", (int)nFrame, timerGetFractionalTicks() - t0);
    *pnTick = nFrame;
    return NULL;
}

static void netResyncSay(int nLevel, const char *pzText)
{
    if (nLevel == NNB_RESYNC_SAY_WARN)
        LOG_F(WARNING, "%s", pzText);
    else
        LOG_F(INFO, "%s", pzText);
}

// What the two sequencers (glue/nnbresync.h) need of this game. Their ticks
// are the frames the sync check counts (gFrame).
struct BlResyncHost
{
    bool there(int p) { return p != myconnectindex && netPlayerInGame(p) && gNetPlayerPeer[p] != NULL && !s_playerGone[p]; }
    const char *name(int p) { return gProfile[p].name; }
    bool differs(int p) { return NNB_SyncPlayerDiffers(&gBloodSync, p); }
    int32_t firstTick() { return gBloodSync.firstTick; }
    bool mayWrite() { return !s_admissions.count; }   // (a newcomer is taken in within one call of netLateJoinUpdate, or named and not in yet: netLateJoinBeforeTick)
    uint8_t *write(int32_t *size, int32_t *tick) { return netResyncWrite(size, tick); }
    int chunk() { return kNetResyncChunk; }
    int keyBudget(int p, int bytes) { return NNB_EnetKeyBudget(gNetPlayerPeer[p], BLOOD_ENET_KEYS, bytes); }
    bool room(int p) { return gNetPlayerPeer[p] != NULL && NNB_EnetPeerUnacked(gNetPlayerPeer[p]) < kNetResyncWindow; }
    void send(int p, int id, const uint8_t *piece, int len, bool key = false)
    {
        NNB_EnetSendStatePiece(gNetPlayerPeer[p], BLOOD_ENET_GAME, BLOOD_ENET_KEYS, key, myconnectindex,
                               kNetPktResyncState, id, piece, len);
    }
    void say(int level, const char *text) { netResyncSay(level, text); }
};

struct BlResyncPlayer
{
    int32_t tick() { return gFrame; }
    int32_t hostEnd() { return gFrame + (s_admissions.readyEnd(gNetFifoHead[connecthead]) - gNetFifoTail); }
    bool differs(int32_t *tick)
    {
        if (!NNB_SyncPlayerDiffers(&gBloodSync, connecthead))
            return false;
        *tick = gBloodSync.firstTick;
        return true;
    }
    // (Their own buffers: netSendPacket() runs netUpdate(), and the game's
    // packet buffer may be in use by whoever called us.)
    void ask(int why, int32_t tick, int32_t base)
    {
        char pkt[16];
        nnb_writer_t w = NNB_Writer(pkt, sizeof(pkt));
        NNB_Put8(&w, kNetPktResyncAsk);
        NNB_Put8(&w, why);
        NNB_Put32(&w, (uint32_t)tick);
        NNB_Put32(&w, (uint32_t)base);
        netSendPacket(connecthead, pkt, w.len);
    }
    void done(int32_t tick, int32_t at, bool ok)
    {
        char pkt[16];
        nnb_writer_t w = NNB_Writer(pkt, sizeof(pkt));
        NNB_Put8(&w, kNetPktResyncDone);
        NNB_Put32(&w, (uint32_t)tick);
        NNB_Put32(&w, (uint32_t)at);
        NNB_Put8(&w, ok);
        netSendPacket(connecthead, pkt, w.len);
    }
    const char *load(const uint8_t *container, int32_t size, int32_t *tick) { return netResyncLoad(container, size, tick); }
    const char *take(const uint8_t *container, int32_t size, int32_t *tick) { return netResyncLoad(container, size, tick, true); }
    // The ticks run again make no sound: each is told from the record as it
    // is run (netResyncTickBegin), so there is nothing to switch here.
    void quiet(bool) { }
    // The state is the present's again: the loops played are the game
    // logic's, not those of ticks this computer jumped over (a door's grind).
    void settled() { sfxSettleLoops(); }
    void giveUp(const char *)
    {
        // This game has no other way out of a lost sync than to say so, as
        // it did before. It goes on asking; a state it can use takes the
        // words away again.
        viewSetErrorMessage("OUT OF SYNC");
        bOutOfSync = 1;
    }
    void say(int level, const char *text) { netResyncSay(level, text); }
};

// ===== Demos (NNBuild, matchdemo.cpp) =========================================
//
// The state of state sync, with what it leaves to each computer in front:
// where everybody was (lag compensation), what the last tick's inputs said of
// it, and the name the level has on the screen.
enum { kNetDemoTitle = 64, kNetDemoHead = 4 + (int)sizeof(s_rewind) + kMaxPlayers + kNetDemoTitle };

uint8_t *netDemoState(int32_t *pnSize)
{
    int32_t nLen = 0, nTick = 0;
    uint8_t *const pState = netResyncWrite(&nLen, &nTick, true);
    if (!pState)
        return NULL;
    uint8_t *const pOut = (uint8_t *)malloc((size_t)kNetDemoHead + (size_t)nLen);
    if (pOut)
    {
        nnb_writer_t w = NNB_Writer(pOut, kNetDemoHead);
        NNB_Put32(&w, (uint32_t)sizeof(s_rewind));
        NNB_PutBytes(&w, &s_rewind, (int)sizeof(s_rewind));
        for (int p = 0; p < kMaxPlayers; p++)
            NNB_Put8(&w, gFifoInput[(gNetFifoTail-1)&255][p].useFlags.byte);
        const char *const pzTitle = levelGetTitle();
        NNB_PutText(&w, pzTitle ? pzTitle : "", kNetDemoTitle);
        memcpy(pOut + kNetDemoHead, pState, (size_t)nLen);
        *pnSize = kNetDemoHead + nLen;
    }
    Xfree(pState);
    return pOut;
}

// The world becomes the state's; <bNewLevel>: the level it is of is not the
// one this game is in. NULL, or why it could not.
const char *netDemoLoad(const uint8_t *pData, int32_t nSize, bool bNewLevel)
{
    nnb_reader_t head = NNB_Reader(pData, nSize);
    if (nSize < kNetDemoHead || NNB_Get32(&head) != sizeof(s_rewind))
        return "its states are of another version of NNBuild";
    nnb_state_t st;
    if (!NNB_StateOpenEx(&st, pData + kNetDemoHead, nSize - kNetDemoHead, NNB_GAME_BLOOD, netResyncFormat(), true))
        return st.error;
    int32_t nTick = 0, nRng = 0, nPlayerState = 0, nSave = 0;
    const uint8_t *const pTick = NNB_StateFind(&st, "TICK", &nTick);
    const uint8_t *const pRng = NNB_StateFind(&st, "RNG ", &nRng);
    const uint8_t *const pPlayerState = NNB_StateFind(&st, "PNET", &nPlayerState);
    const uint8_t *const pSave = NNB_StateFind(&st, "SAVE", &nSave);
    if (!pTick || nTick != kNetResyncTickBytes || !pRng || nRng != 20 || !pPlayerState || nPlayerState != playerNetStateSize()
        || !pSave || nSave <= 0)
    {
        NNB_StateFree(&st);
        return "a state in it is missing a part";
    }

    if (bNewLevel)
        EndLevel();
    LoadSave::LoadNetRepair((const char *)pSave, nSave, bNewLevel);

    nnb_reader_t r = NNB_Reader(pTick, nTick);
    gNetFifoTail = (int)NNB_Get32(&r);
    gLevelStartCount = (int)NNB_Get32(&r);
    for (int i = 0; i < 2 + kMaxPlayers; i++)   // (who plays is in the demo itself)
        NNB_Get16(&r);
    int chokeCounter[kMaxPlayers];
    for (int i = 0; i < kMaxPlayers; i++)
        chokeCounter[i] = (int)NNB_Get32(&r);
    netStateRest(pRng, nRng, pPlayerState, chokeCounter);
    NNB_StateFree(&st);

    NNB_GetBytes(&head, &s_rewind, (int)sizeof(s_rewind));
    s_rewindLastTick = false;
    for (int p = 0; p < kMaxPlayers; p++)
    {
        gFifoInput[(gNetFifoTail-1)&255][p].useFlags.byte = NNB_Get8(&head);
        gNetFifoHead[p] = gNetFifoTail;
    }
    char zTitle[kNetDemoTitle];
    NNB_GetText(&head, zTitle, sizeof(zTitle));
    gStartNewGame = 0;
    netSyncReset();
    NNB_ZpReset();

    if (bNewLevel)
    {
        // What a level's start and a loaded game make of it (LoadSave::LoadGame).
        // A user map has the place behind the episode's own levels there.
        int const nEpisode = gGameOptions.nEpisode, nLevel = gGameOptions.nLevel;
        if (nEpisode < 0 || nEpisode >= kMaxEpisodes || nLevel < 0 || nLevel >= kMaxLevels)
            return "a state in it is of a level that cannot be";
        gEpisodeCount = max(gEpisodeCount, nEpisode + 1);
        gEpisodeInfo[nEpisode].nLevels = max(gEpisodeInfo[nEpisode].nLevels, nLevel + 1);
        LEVELINFO *const pLevel = &gEpisodeInfo[nEpisode].levelsInfo[nLevel];
        if (Bstrcasecmp(pLevel->Filename, gGameOptions.zLevelName) != 0)    // (a user map: this game does not know it)
        {
            Bstrncpyz(pLevel->Filename, gGameOptions.zLevelName, sizeof(pLevel->Filename));
            Bstrncpyz(pLevel->Song, gGameOptions.zLevelSong, sizeof(pLevel->Song));
            pLevel->Author[0] = 0;
        }
        Bstrncpyz(pLevel->Title, zTitle, sizeof(pLevel->Title));
        VanillaModeUpdate();
        scrLoadPLUs();
        InitSectorFX();
        char zMapHack[BMAX_PATH];
        G_LoadMapHack(zMapHack, gGameOptions.zLevelName);
        PreloadCache();
#ifdef YAX_ENABLE
        yax_update(numyaxbunches > 0 ? 2 : 1);
#endif
        calc_sector_reachability();
        gWeather.Restart();
        gWeather.LoadPreset(gGameOptions.uMapCRC);
#ifdef USE_OPENGL
        Polymost_prepare_loadboard();
#endif
        if (gMusicPrevLoadedEpisode != gGameOptions.nEpisode || gMusicPrevLoadedLevel != gGameOptions.nLevel || !MusicToggle)
            levelTryPlayMusicOrNothing(gGameOptions.nEpisode, gGameOptions.nLevel);
        gMusicPrevLoadedEpisode = gGameOptions.nEpisode;
        gMusicPrevLoadedLevel = gGameOptions.nLevel;
        viewResizeView(gViewSize);
        ambInit();
    }
    return NULL;
}

// The check value of the world: the random numbers, all of every player, and
// what every player and monster is and where. (Not the checksum of the match's
// own check, netRecordChecksum: that one takes a random number.)
uint32_t netDemoCheck(void)
{
    uint32_t n = Bcrc32(&wrandomseed, sizeof(wrandomseed), (uint32_t)gFrame);
    for (int p = connecthead; p >= 0; p = connectpoint2[p])
        if (gPlayer[p].pSprite)
            n = Bcrc32((char *)&gPlayer[p] + offsetof(PLAYER, input), LoadSave::NetPlayerSize(), n);
    for (int nSprite = headspritestat[kStatDude]; nSprite >= 0; nSprite = nextspritestat[nSprite])
    {
        spritetype const &s = sprite[nSprite];
        int const nXSprite = s.extra;
        int32_t const what[10] = { nSprite, s.x, s.y, s.z, s.ang, s.sectnum, s.type,
                                   xspriRangeIsFine(nXSprite) ? (int32_t)xsprite[nXSprite].health : -1,
                                   xvel[nSprite], yvel[nSprite] };
        n = Bcrc32(what, sizeof(what), n);
    }
    return n;
}

// The state stream's host (glue/nnbstream.h): as state sync's, and the lane
// that may lose some.
struct BlStreamHost : BlResyncHost
{
    uint8_t *write(int32_t *size, int32_t *tick) { return netResyncWrite(size, tick, true); }
    void stream(int p, const uint8_t *datagram, int len)
    {
        if (gNetPlayerPeer[p] == NULL || len <= 0 || len > kNetStreamMax)
            return;
        // Sent once, in no order with the others. (More than enet puts in
        // one datagram it would send as a message that has to arrive: none
        // is that long, see kNetStreamMax.)
        ENetPacket *const pNetPacket = enet_packet_create(NULL, len, ENET_PACKET_FLAG_UNSEQUENCED);
        if (!pNetPacket)
            return;
        memcpy(pNetPacket->data, datagram, len);
        if (enet_peer_send(gNetPlayerPeer[p], BLOOD_ENET_STREAM, pNetPacket) < 0)
            enet_packet_destroy(pNetPacket);
    }
};

// Whether the match is running its ticks: state sync and the state stream do
// nothing at any other time (a level that starts or ends, the statistics).
static bool netResyncRuns(void)
{
    return netResyncApplies() && ready2send && !gStartNewGame && !gQuitGame && !gRestartGame && !gEndGameMgr.at0;
}

// A player, in the tick loop, right before a tick is run (the datagrams that
// came are with the stream already: netUpdate): the host's state of that
// tick, if it is here, replaces what this game worked out. One of a tick gone
// by is taken too, and one far ahead when this game is far behind. True: a
// state was taken, and the tick to run next is the state's.
bool netStreamTick(void)
{
    if (gNetMode != NETWORK_CLIENT || myconnectindex == connecthead || !netResyncRuns())
        return false;
    BlResyncPlayer game;
    return NNB_StreamPlayerTick(&s_streamPlayer, &s_resyncPlayer, game, timerGetTicks(),
                                nnb_streampass_t::beforeTick, &gBloodSync, &NNB_Zp().effects);
}

// The host, in the tick loop, right after a tick it has run: the state of the
// match goes to the players when one is due.
void netStreamAfterTick(void)
{
    if (gNetMode != NETWORK_SERVER || myconnectindex != connecthead || !netResyncRuns())
        return;
    s_streamHost.hz = g_nnbStateRate;
    s_streamHost.kb = g_nnbStateKb;
    BlStreamHost game;
    if (NNB_StreamHostState(&s_streamHost, kMaxPlayers, game, timerGetTicks(), &gBloodSync))
        enet_host_flush(gNetENetServer);   // on their way now
}

// The host: a player left the match. What the stream kept for it goes: the
// next player with that number holds no key.
static void netStreamForget(int nPlayer)
{
    if (nPlayer >= 0 && nPlayer < NNB_RESYNC_MAXPLAYERS)
        NNB_StreamPeerReset(&s_streamHost.peer[nPlayer]);
}

// This computer left the match, or the match is over: the keys were its.
static void netStreamForgetAll(void)
{
    NNB_StreamHostReset(&s_streamHost);
    NNB_StreamPlayerReset(&s_streamPlayer);
    gBloodSync.streamMask = 0;
}

// Called from the main loop, between two rounds of the simulation.
void netResyncUpdate(void)
{
    if (!netResyncRuns())
        return;
    uint32_t const nNow = timerGetTicks();
    if (gNetMode == NETWORK_SERVER && myconnectindex == connecthead)
    {
        s_streamHost.hz = g_nnbStateRate;
        s_streamHost.kb = g_nnbStateKb;
        if (NNB_StreamHz(&s_streamHost) > 0)
        {
            // The state goes to every player all the time: nothing is asked
            // for and no check value is acted on. Here the players that came
            // and went and the pieces of the keys; the states themselves
            // after a tick (netStreamAfterTick).
            BlStreamHost game;
            NNB_StreamHostPump(&s_streamHost, kMaxPlayers, game, nNow);
            gBloodSync.streamMask = ~(1u << myconnectindex);
        }
        else
        {
            BlResyncHost game;
            NNB_ResyncHostRun(s_resyncHost, kMaxPlayers, game, nNow);
            gBloodSync.streamMask = 0;
        }
    }
    else if (gNetMode == NETWORK_CLIENT && myconnectindex != connecthead)
    {
        // The pieces are put together as they come (netUpdate), ahead of the
        // packets that wait to be read: read those first, so that the inputs
        // the host sent before the state are in the FIFO when it is taken.
        if (s_resyncPlayer.total > 0 && s_resyncPlayer.got == s_resyncPlayer.total)
            netGetPackets();
        if (!netResyncRuns())
            return;
        BlResyncPlayer game;
        // A key of the stream comes in the same pieces as a state: it is
        // taken out first.
        NNB_StreamPlayerRun(&s_streamPlayer, &s_resyncPlayer, game, nNow, NNB_CatchUpKey);
        NNB_ResyncPlayerRun(&s_resyncPlayer, game, nNow);
        // A hidden window may not publish input for minutes. Keep up
        // with confirmed states without asking for repeated repairs.
        // The poll pass never rewinds. Leave normal play to netStreamTick.
        if (game.hostEnd() - game.tick() >= NNB_STREAM_JUMP_TICKS)
            NNB_StreamPlayerTick(&s_streamPlayer, &s_resyncPlayer, game, nNow,
                                 nnb_streampass_t::poll, &gBloodSync, &NNB_Zp().effects);
        gBloodSync.streamMask = s_streamPlayer.key.have ? 1u << connecthead : 0;
        if (s_resyncStraySounds && !NNB_ResyncPlayerQuiet(&s_resyncPlayer))
        {
            sfxResyncStopStray();
            s_resyncStraySounds = false;
        }
    }
}

// ---------------------------------------------------------------------------
// The match run ahead (zero ping: glue/nnbahead.h, which says how it works;
// this game's callbacks are in net_ahead.cpp). A run starts from the match's
// state, written as for the state stream and taken back in place; its ticks
// are ProcessFrame's, with the others' inputs as far as the host's ticks have
// come and none after that, and this player's own when it is the run with
// them. Nothing of the match's records (the lag compensation's places, the
// sync check, the demo, the ledger) is touched by it (ProcessFrame).
// ---------------------------------------------------------------------------
static uint8_t *s_pAheadImage;
static int32_t s_nAheadBytes, s_nAheadCap;
static int s_nAheadTail;
static int s_nAheadFrame;
// What the ticks change that is in no state: the inputs of the FIFO (a run
// writes those it plays), what this player's view adds to its next input,
// its speed on the screen, the sprites its map has seen (a missile is seen as
// it is made), and the words on the screen about who killed whom.
static GINPUT s_aheadFifo[ARRAY_SIZE(gFifoInput)][ARRAY_SIZE(gFifoInput[0])];
extern int gPlayerSpeed;   // player.cpp
static struct
{
    float fAngleAdjust, fLookAdjust;
    int nLookRecenter, nSpeed;
    char seen[sizeof(show2dsprite)];
    int nLastKiller, nLastVictim, nSpreePlayer;
    ClockTicks nKillMsgTicks, nSpreeTicks;
} s_aheadKeep;

bool netAheadSave(void)
{
    // The last state's block is written over (LoadSave::GiveNetRepairMemory).
    if (s_pAheadImage && s_nAheadCap)
        LoadSave::GiveNetRepairMemory(s_pAheadImage, s_nAheadCap);
    else
        Xfree(s_pAheadImage);
    int32_t nTick = 0;
    s_pAheadImage = netResyncWrite(&s_nAheadBytes, &nTick, true, &s_nAheadCap);
    if (!s_pAheadImage)
        return false;
    s_nAheadTail = gNetFifoTail;
    s_nAheadFrame = gFrame;
    memcpy(s_aheadFifo, gFifoInput, sizeof(s_aheadFifo));
    s_aheadKeep.fAngleAdjust = gViewAngleAdjust, s_aheadKeep.fLookAdjust = gViewLookAdjust;
    s_aheadKeep.nLookRecenter = gViewLookRecenter, s_aheadKeep.nSpeed = gPlayerSpeed;
    memcpy(s_aheadKeep.seen, show2dsprite, sizeof(show2dsprite));
    s_aheadKeep.nLastKiller = gPlayerLastKiller, s_aheadKeep.nLastVictim = gPlayerLastVictim, s_aheadKeep.nSpreePlayer = gAnnounceKillingSpreePlayer;
    s_aheadKeep.nKillMsgTicks = gPlayerKillMsgTicks, s_aheadKeep.nSpreeTicks = gAnnounceKillingSpreeTicks;
    return true;
}

bool netAheadRestore(void)
{
    const char *pzWhy = s_pAheadImage ? NULL : "nothing was kept";
    nnb_state_t st;
    if (!pzWhy && !NNB_StateOpenEx(&st, s_pAheadImage, s_nAheadBytes, NNB_GAME_BLOOD, netResyncFormat(), true))
        pzWhy = st.error;
    if (!pzWhy)
    {
        int32_t nTick = 0, nRng = 0, nPlayerState = 0, nSave = 0;
        const uint8_t *const pTick = NNB_StateFind(&st, "TICK", &nTick);
        const uint8_t *const pRng = NNB_StateFind(&st, "RNG ", &nRng);
        const uint8_t *const pPlayerState = NNB_StateFind(&st, "PNET", &nPlayerState);
        const uint8_t *const pSave = NNB_StateFind(&st, "SAVE", &nSave);
        if (!pTick || nTick != kNetResyncTickBytes || !pRng || nRng != 20 || !pPlayerState || nPlayerState != playerNetStateSize() || !pSave || nSave <= 0)
            pzWhy = "it is missing a part";
        else
        {
            int chokeCounter[kMaxPlayers];
            nnb_reader_t r = NNB_Reader(pTick, nTick);
            uint8_t skip[4 + 4 + 2 + 2 * kMaxPlayers + 2];   // (its tick, level and players: this computer's own)
            NNB_GetBytes(&r, skip, sizeof(skip));
            for (int i = 0; i < kMaxPlayers; i++)
                chokeCounter[i] = (int)NNB_Get32(&r);
            LoadSave::LoadNetRepair((const char *)pSave, nSave);
            netStateRest(pRng, nRng, pPlayerState, chokeCounter);
        }
        NNB_StateFree(&st);
    }
    memcpy(gFifoInput, s_aheadFifo, sizeof(s_aheadFifo));
    gNetFifoTail = s_nAheadTail;
    gViewAngleAdjust = s_aheadKeep.fAngleAdjust, gViewLookAdjust = s_aheadKeep.fLookAdjust;
    gViewLookRecenter = s_aheadKeep.nLookRecenter, gPlayerSpeed = s_aheadKeep.nSpeed;
    memcpy(show2dsprite, s_aheadKeep.seen, sizeof(show2dsprite));
    gPlayerLastKiller = s_aheadKeep.nLastKiller, gPlayerLastVictim = s_aheadKeep.nLastVictim, gAnnounceKillingSpreePlayer = s_aheadKeep.nSpreePlayer;
    gPlayerKillMsgTicks = s_aheadKeep.nKillMsgTicks, gAnnounceKillingSpreeTicks = s_aheadKeep.nSpreeTicks;
    if (pzWhy)
        LOG_F(ERROR, "Zero ping: the match's state could not be taken back (%s)", pzWhy);
    else if (gFrame != s_nAheadFrame)
    {
        LOG_F(ERROR, "Zero ping: the match's state taken back is of tick %d, not %d", (int)gFrame, s_nAheadFrame);
        pzWhy = "another tick";
    }
    return pzWhy == NULL;
}

// One tick of a run: this player's input when <bMine> and it has one, the
// others' as far as they came, none after that (standing, looking the way
// they looked); nothing in them that is not the game's (pausing, quitting).
bool netAheadTick(bool bMine)
{
    int const t = gNetFifoTail;
    for (int p = connecthead; p >= 0; p = connectpoint2[p])
    {
        GINPUT &in = gFifoInput[t & 255][p];
        bool const bHave = t < gNetFifoHead[p] && (p != myconnectindex || bMine) && !s_playerGone[p];
        if (!bHave)
            in = {};
        in.keyFlags.quit = in.keyFlags.restart = in.keyFlags.pause = 0;
        if (p == myconnectindex)
            in.useFlags.rewind = 0;   // (played the moment it is made)
    }
    ProcessFrame();
    return gNetFifoTail == t + 1 && !(gGameOptions.uGameFlags & kGameFlagContinuing) && !gQuitGame && !gRestartGame && !gStartNewGame;
}

int netAheadTickNow(void) { return gNetFifoTail; }
int netAheadInputEnd(void) { return gNetFifoHead[myconnectindex]; }

int netAheadIntent(int nFrom, int nTo)
{
    bool moving = false;
    for (int t = nFrom; t < nTo && t < gNetFifoHead[myconnectindex]; t++)
    {
        GINPUT const &in = gFifoInput[t & 255][myconnectindex];
        if (in.buttonFlags.shoot || in.buttonFlags.shoot2 || in.keyFlags.action || in.keyFlags.useItem || ctrlUseKeys(in.useFlags) || in.newWeapon)
            return NNB_AHEAD_WHY_KEYS;
        if (in.forward || in.strafe || in.buttonFlags.jump || in.buttonFlags.crouch)
            moving = true;
    }
    return moving ? NNB_AHEAD_WHY_MOVE : 0;
}

// No run now: not a player of an async match with a host, or the match is
// not going on as ticks (paused, between levels, a state being taken).
bool netAheadNotNow(void)
{
    return gNetMode != NETWORK_CLIENT || numplayers < 2 || myconnectindex == connecthead || !netAsync() || gGameOptions.nGameType == kGameTypeSinglePlayer
           || gEndGameMgr.at0 || gDemo.bRecording || gDemo.bPlaying || BL_DemoWatching() || gQuitGame || gRestartGame || gStartNewGame
           || (gGameOptions.uGameFlags & kGameFlagContinuing) || !gMe || !gMe->pSprite || !gMe->pXSprite || g_forceHeadless;
}

// Not for a moment: what the last run showed stays (NNB_AheadHold).
bool netAheadHold(void) { return NNB_ResyncPlayerQuiet(&s_resyncPlayer) || s_resyncStraySounds; }

#else
bool netAheadSave(void) { return false; }
bool netAheadRestore(void) { return false; }
bool netAheadTick(bool) { return false; }
int netAheadTickNow(void) { return gNetFifoTail; }
int netAheadInputEnd(void) { return gNetFifoHead[myconnectindex]; }
int netAheadIntent(int, int) { return 0; }
bool netAheadNotNow(void) { return true; }
bool netAheadHold(void) { return false; }
void netLateJoinUpdate(void) { }
bool netLateJoinClient(void) { return false; }
void netResyncUpdate(void) { }
void netResyncSlowTick(void) { }
void netResyncNewCount(void) { }
void netResyncTickBegin(void) { }
void netResyncTickEnd(void) { }
bool netResyncTickAgain(void) { return false; }
bool netStreamTick(void) { return false; }
void netStreamAfterTick(void) { }
static void netStreamForget(int) { }
static void netStreamForgetAll(void) { }
#endif

#ifndef NETCODE_DISABLE
static void netPostEPacket(ENetPacket *pEPacket);
#endif

void netInitialize(bool bConsole)
{
    s_scorePing = {};
    NNB_ResetSkins();
    netDeinitialize();
    // The state of the match a newcomer receives is the same bytes from a
    // 32-bit and a 64-bit program, so the web build joins a host of either
    // kind as it is (mmulti.cpp, webclient_read).
    mmulti_portablesnapshot = 1;
    memset(gPlayerReady, 0, sizeof(gPlayerReady));
    netResetState();
#ifndef NETCODE_DISABLE
    char buffer[128];
    gNetENetServer = gNetENetClient = NULL;
    //gNetServerPacketHead = gNetServerPacketTail = 0;
    gNetPacketHead = gNetPacketTail = 0;
    if (gNetMode == NETWORK_NONE)
    {
        netResetToSinglePlayer();
        return;
    }
    if (enet_initialize() != 0)
    {
        LOG_F(ERROR, "An error occurred while initializing ENet.");
        netResetToSinglePlayer();
        return;
    }
#ifdef __EMSCRIPTEN__
    if (gNetMode == NETWORK_SERVER && !nnbots::local)
    {
        // A web page cannot take connections: the web build only joins.
        LOG_F(ERROR, "The web build cannot host a match; it can join one (?join=<address>).");
        netDeinitialize();
        netResetToSinglePlayer();
        return;
    }
#endif
    if (gNetMode == NETWORK_SERVER)
    {
        memset(gNetPlayerPeer, 0, sizeof(gNetPlayerPeer));
        ENetEvent event;
        gNetENetAddress = {};
        gNetENetAddress.host = ENET_HOST_ANY;
        gNetENetAddress.port = gNetPort;
        gNetENetServer = enet_host_create(nnbots::local ? nullptr : &gNetENetAddress, 2 * kMaxPlayers + 2, BLOOD_ENET_CHANNEL_MAX, 0, 0);
        if (!gNetENetServer)
        {
            LOG_F(ERROR, "An error occurred while trying to create an ENet server host.");
            netDeinitialize();
            netResetToSinglePlayer();
            return;
        }
        if (!nnbots::local)
        {
            NNB_SpectatorListen(gNetENetServer);
            enet_webnet_attach(gNetENetServer);
        }

        numplayers = 1;
        // NNBuild: -server gives the player slots. A host that lets players into a
        // running match does not wait until they are all taken: --startnow waits
        // for nobody, --latejoin for one other player.
        gNetPlayers = min(gNetPlayers, kMaxHumanPlayers + (g_forceHeadless != 0));
        nnbots::limit(gNetPlayers);
        numplayers += nnbots::count;
        if (nnbots::count) gPacketMode = PACKETMODE_1;
        gNetMaxPlayers = gNetPlayers;
        memset(&s_heard, 0, sizeof(s_heard));
        s_heardCheck = 0;
        if (gNetLateJoin && gPacketMode != PACKETMODE_1)
        {
            LOG_F(WARNING, "Blood net: players cannot join a running match in broadcast mode; --latejoin and --startnow are ignored");
            gNetLateJoin = gNetStartNow = false;
        }
        int const nWaitPlayers = gNetStartNow ? 1 : (gNetLateJoin ? min(2, gNetPlayers) : gNetPlayers);
        if (gNetLateJoin)
            LOG_F(INFO, "Blood net: hosting %d player slots on port %d; players can join while the match runs%s",
                  NNB_PlayableSlots(gNetMaxPlayers, g_forceHeadless), gNetPort,
                  gNetStartNow ? ", and it starts without waiting for them" : "");
        // Wait for clients
        if (!bConsole)
        {
            char buffer[128];
            sprintf(buffer, "Waiting for players (%i\\%i)", numplayers, nWaitPlayers);
            viewLoadingScreen(gMenuPicnum, "Network Game", NULL, buffer);
            videoNextPage();
        }
        while (numplayers < nWaitPlayers || s_blFiles.pending(gNetENetServer))
        {
            handleevents();
            if (g_forceHeadless)
                OSD_PollStdin(true);
            Net_HostAdvertise();  // NNBuild: advertise to the masterserver while waiting for joiners
            if (quitevent)
            {
                netServerDisconnect();
                QuitGame();
            }
            if (!bConsole && KB_KeyPressed(sc_Escape))
            {
                netServerDisconnect();
                netDeinitialize();
                netResetToSinglePlayer();
                return;
            }
            enet_host_service(gNetENetServer, NULL, 0);
            enet_poll_server_idle(gNetENetServer);
            s_blFiles.poll(gNetENetServer, kNetByeFiles);
            if (enet_host_check_events(gNetENetServer, &event) > 0)
            {
                if (NNB_SpectatorEvent(event, NNB_PlayableSlots(gNetMaxPlayers, g_forceHeadless)) || s_blFiles.handle(event, netFilesSent))
                    continue;
                switch (event.type)
                {
                case ENET_EVENT_TYPE_CONNECT:
                {
                    nnb_enetip_t const ipaddr(event.peer);
                    LOG_F(INFO, "Client connected: %s:%u", ipaddr.text, event.peer->address.port);
                    netPeerSetTimeout(event.peer);
                    for (int i = 1; i < kMaxPlayers; i++)
                    {
                        if (!nnbots::controls(i) && gNetPlayerPeer[i] == NULL)
                        {
                            gNetPlayerPeer[i] = event.peer;
                            numplayers++;
                            NNB_ForgetSkin(i);
                            Net_SendGameFiles(i);  // NNBuild: stream joiner-needed files (reliable, arrives before level load)
                            break;
                        }
                    }
                    if (!bConsole)
                    {
                        char buffer[128];
                        sprintf(buffer, "Waiting for players (%i\\%i)", numplayers, nWaitPlayers);
                        viewLoadingScreen(gMenuPicnum, "Network Game", NULL, buffer);
                        videoNextPage();
                    }
                    break;
                }
                case ENET_EVENT_TYPE_DISCONNECT:
                case ENET_EVENT_TYPE_DISCONNECT_TIMEOUT: // NNBuild: this enet reports a silent peer with an event of its own
                {
                    nnb_enetip_t const ipaddr(event.peer);
                    LOG_F(INFO, "Client disconnected: %s:%u", ipaddr.text, event.peer->address.port);
                    for (int i = 1; i < kMaxPlayers; i++)
                    {
                        if (gNetPlayerPeer[i] == event.peer)
                        {
                            numplayers--;
                            gNetPlayerPeer[i] = NULL;
                            for (int j = kMaxPlayers-1; j > i; j--)
                            {
                                if (gNetPlayerPeer[j])
                                {
                                    gNetPlayerPeer[i] = gNetPlayerPeer[j];
                                    gNetPlayerPeer[j] = NULL;
                                    break;
                                }
                            }
                            break;
                        }
                    }
                    if (!bConsole)
                    {
                        char buffer[128];
                        sprintf(buffer, "Waiting for players (%i\\%i)", numplayers, nWaitPlayers);
                        viewLoadingScreen(gMenuPicnum, "Network Game", NULL, buffer);
                        videoNextPage();
                    }
                    break;
                }
                default:
                    break;
                }
            }
            enet_host_service(gNetENetServer, NULL, 0);
        }
        if (nWaitPlayers == gNetMaxPlayers)
            LOG_F(INFO, "All clients connected");
        else
            LOG_F(INFO, "Blood net: starting with %d of %d players", netPlayingCount(),
                  NNB_PlayableSlots(gNetMaxPlayers, g_forceHeadless));

        dassert(numplayers >= 1);

        gInitialNetPlayers = gNetPlayers = numplayers;
        connecthead = 0;
        for (int i = 0; i < numplayers-1; i++)
            connectpoint2[i] = i+1;
        connectpoint2[numplayers-1] = -1;

        enet_host_service(gNetENetServer, NULL, 0);

        // Send connect info
        nnb_writer_t w = NNB_Writer(packet, sizeof(packet));
        NNB_Put8(&w, BLOOD_SERVICE_CONNECTINFO);
        NNB_Put16(&w, numplayers);
        NNB_Put16(&w, connecthead);
        for (int i = 0; i < kMaxPlayers; i++)
            NNB_Put16(&w, i < numplayers ? connectpoint2[i] : 0);
        // Optional suffix. Older peers read only the original roster.
        NNB_Put8(&w, gPacketMode);
        ENetPacket *pEPacket = enet_packet_create(packet, w.len, ENET_PACKET_FLAG_RELIABLE);
        NNB_BroadcastPlayers(gNetENetServer, BLOOD_ENET_SERVICE, pEPacket);
        //enet_packet_destroy(pEPacket);
        
        enet_host_service(gNetENetServer, NULL, 0);

        // Send id
        myconnectindex = 0;
        for (int i = 1; i < numplayers; i++)
        {
            if (!gNetPlayerPeer[i])
                continue;
            nnb_writer_t w = NNB_Writer(packet, sizeof(packet));
            NNB_Put8(&w, BLOOD_SERVICE_CONNECTID);
            NNB_Put8(&w, i);
            ENetPacket *pEPacket = enet_packet_create(packet, w.len, ENET_PACKET_FLAG_RELIABLE);
            enet_peer_send(gNetPlayerPeer[i], BLOOD_ENET_SERVICE, pEPacket);

            enet_host_service(gNetENetServer, NULL, 0);
        }
        
        enet_host_service(gNetENetServer, NULL, 0);
        // NNBuild: from now on a player from a web browser joins a running match,
        // which needs a program of the host's kind (32-bit or 64-bit).
        enet_webnet_set_running(1);
    }
    else if (gNetMode == NETWORK_CLIENT)
    {
        ENetEvent event;
        sprintf(buffer, "Connecting to %s:%u", gNetAddress, gNetPort);
        LOG_F(INFO, "%s", buffer);
        if (!bConsole)
        {
            viewLoadingScreen(gMenuPicnum, "Network Game", NULL, buffer);
            videoNextPage();
        }
        if (enet_address_set_host(&gNetENetAddress, gNetAddress) < 0)
        {
            LOG_F(ERROR, "Could not resolve the server address.");
            netDeinitialize();
            netResetToSinglePlayer();
            return;
        }
        if (gNetPortLocal != -1)
        {
            gNetENetAddressLocal.host = ENET_HOST_ANY;
            gNetENetAddressLocal.port = gNetPortLocal;
            gNetENetClient = enet_host_create(&gNetENetAddressLocal, 1, BLOOD_ENET_CHANNEL_MAX, 0, 0);
        }
        else
            gNetENetClient = enet_host_create(NULL, 1, BLOOD_ENET_CHANNEL_MAX, 0, 0);
        if (!gNetENetClient)
        {
            LOG_F(ERROR, "Could not open the client socket.");
            netDeinitialize();
            netResetToSinglePlayer();
            return;
        }
        gNetENetAddress.port = gNetPort;
        gNetENetPeer = enet_host_connect(gNetENetClient, &gNetENetAddress, BLOOD_ENET_CHANNEL_MAX, 0);
        if (!gNetENetPeer)
        {
            LOG_F(ERROR, "No available peers for initiating an ENet connection.");
            netDeinitialize();
            netResetToSinglePlayer();
            return;
        }
        // NNBuild: punch a NAT hole toward the server (via the masterserver) while
        // waiting for the connect, instead of one blocking 5s wait - so a NAT'd server
        // opens its hole toward us and the enet handshake gets through.
        bool bConnected = false;
        for (int waited = 0; waited < 5000 && !bConnected; waited += 100)
        {
            Net_ClientPunch();
            if (enet_host_service(gNetENetClient, &event, 100) > 0 && event.type == ENET_EVENT_TYPE_CONNECT)
                bConnected = true;
        }
        if (bConnected)
        {
            LOG_F(INFO, "Connected to %s:%i", gNetAddress, gNetPort);
            netPeerSetTimeout(gNetENetPeer);
        }
        else
        {
            LOG_F(ERROR, "Could not connect to %s:%i", gNetAddress, gNetPort);
#ifdef __EMSCRIPTEN__
            netWebBackToMenu("Could not connect to the server.");
#endif
            netDeinitialize();
            netResetToSinglePlayer();
            videoNextPage();
            handleevents();
            if (gNetRetry && !KB_KeyPressed(sc_Escape))
            {
                gNetMode = NETWORK_CLIENT;
                return netInitialize(bConsole);
            }
            return;
        }
        bool bWaitServer = true;
        if (!bConsole)
        {
            viewLoadingScreen(gMenuPicnum, "Network Game", NULL, "Waiting for server response");
            videoNextPage();
        }
        while (bWaitServer)
        {
            handleevents();
            if (quitevent)
            {
                netClientDisconnect();
                QuitGame();
            }
            if (!bConsole && KB_KeyPressed(sc_Escape))
            {
                netClientDisconnect();
                netDeinitialize();
                netResetToSinglePlayer();
                return;
            }
            enet_host_service(gNetENetClient, NULL, 0);
            NNB_RecvFilePoll(&s_blRecv, "Blood");
            if (!s_blRecv.holdPush() && enet_host_check_events(gNetENetClient, &event) > 0)
            {
                switch (event.type)
                {
                case ENET_EVENT_TYPE_DISCONNECT:
                case ENET_EVENT_TYPE_DISCONNECT_TIMEOUT:
                    LOG_F(ERROR, "Lost connection to server%s", netByeText(event.type == ENET_EVENT_TYPE_DISCONNECT ? event.data : 0));
#ifdef __EMSCRIPTEN__
                    {
                        char why[128];
                        Bsnprintf(why, sizeof(why), "Lost the connection to the server%s.", netByeText(event.type == ENET_EVENT_TYPE_DISCONNECT ? event.data : 0));
                        netWebBackToMenu(why);
                    }
#endif
                    netDeinitialize();
                    netResetToSinglePlayer();
                    return;
                case ENET_EVENT_TYPE_RECEIVE:
                    //LOG_F(INFO, "NETEVENT");
                    if (event.channelID == BLOOD_ENET_SERVICE)
                    {
                        nnb_reader_t r = NNB_Reader(event.packet->data, (int)event.packet->dataLength);
                        switch (NNB_Get8(&r))
                        {
                        case BLOOD_SERVICE_CONNECTINFO:
                        {
                            short nPlayers = (short)NNB_Get16(&r), nHead = (short)NNB_Get16(&r), next[kMaxPlayers];
                            for (int i = 0; i < kMaxPlayers; i++)
                                next[i] = (short)NNB_Get16(&r);
                            int const mode = NNB_ReadLeft(&r) ? NNB_Get8(&r) : (int)gPacketMode;
                            if (!r.ok || nPlayers < 2 || nPlayers > kMaxPlayers || nHead != 0 ||
                                (mode != PACKETMODE_1 && mode != PACKETMODE_2))
                                break;
                            bool valid = true;
                            for (int i = 0; i < nPlayers; ++i)
                                if (next[i] != (i + 1 == nPlayers ? -1 : i + 1))
                                    valid = false;
                            if (!valid)
                                break;
                            netUseHostPacketMode((PACKETMODE)mode);
                            gInitialNetPlayers = gNetPlayers = numplayers = nPlayers;
                            connecthead = nHead;
                            for (int i = 0; i < numplayers; i++)
                                connectpoint2[i] = next[i];
                            //LOG_F(INFO, "BLOOD_SERVICE_CONNECTINFO");
                            break;
                        }
                        case BLOOD_SERVICE_CONNECTID:
                        {
                            int const id = NNB_Get8(&r);
                            if (!r.ok || id <= 0 || id >= numplayers)
                                break;
                            myconnectindex = id;
                            bWaitServer = false;
                            break;
                        }
                        case BLOOD_SERVICE_LATEJOIN:
                        {
                            // NNBuild: the host's match is running. Until its state comes
                            // (netLateJoinClient) the host is the only player we talk to.
                            int const id = NNB_Get8(&r);
                            if (!r.ok || id <= 0 || id >= kMaxPlayers)
                                break;
                            // Only master/slave matches allow late join, also on older hosts.
                            netUseHostPacketMode(PACKETMODE_1);
                            myconnectindex = id;
                            connecthead = 0;
                            connectpoint2[0] = myconnectindex;
                            connectpoint2[myconnectindex] = -1;
                            gInitialNetPlayers = gNetPlayers = numplayers = 2;
                            gNetJoining = true;
                            NNB_ChunkInFree(&s_joinStateIn);
                            bWaitServer = false;
                            LOG_F(INFO, "Blood net: the host's match is running; we will join it as player %d", myconnectindex);
                            break;
                        }
                        }
                    }
                    else if (event.channelID == BLOOD_ENET_GAME)
                    {
                        const uint8_t *pkt = (const uint8_t *)event.packet->data + 1;  // skip prepended sender index
                        int const len = (int)event.packet->dataLength - 1;
                        if (len >= 1)
                        {
                            if (event.packet->data[0] == connecthead && pkt[0] == NNB_FILE_HEADER)
                                netFileHeader(pkt, len);
                            else if (event.packet->data[0] == connecthead && pkt[0] == NNB_FILE_CHUNK)
                                NNB_RecvFileChunk(&s_blRecv, pkt, len, "Blood");
                            else
                            {
                                // The game and roster travel on separate
                                // reliable channels. A ready or start can
                                // arrive before the assigned player number.
                                netPostEPacket(event.packet);
                                break;
                            }
                        }
                    }
                    enet_packet_destroy(event.packet);
                    break;
                default:
                    break;
                }
            }
        }
        enet_host_service(gNetENetClient, NULL, 0);
        LOG_F(INFO, "Successfully connected to server");
    }
    gNetENetInit = true;
    gGameOptions.nGameType = kGameTypeBloodBath;
#else
    netResetToSinglePlayer();
#endif
}

void netDeinitialize(void)
{
    s_blRecv.reset();
#ifndef NETCODE_DISABLE
    s_admissions.count = 0;
    s_newGamePending = false;
    s_join = { NNB_ADMIT_IDLE, -1 };
    s_freezePending = false;
    s_goState = 0;
    memset(s_joinState, 0, sizeof(s_joinState));
    memset(s_rejoinPeer, 0, sizeof(s_rejoinPeer));
    memset(s_playerGone, 0, sizeof(s_playerGone));
    memset(s_quitInjected, 0, sizeof(s_quitInjected));
    gNetJoining = false;
    NNB_ChunkInFree(&s_joinStateIn);
#endif
    if (s_localPacketMode != PACKETMODE_0)
    {
        gPacketMode = s_localPacketMode;
        s_localPacketMode = PACKETMODE_0;
    }
    NNB_ResyncPlayerNewCount(&s_joinKey);
    s_heldStream.clear();
    netStreamForgetAll();   // NNBuild: the state stream
#ifndef NETCODE_DISABLE
    gNetENetInit = false;
    while (gNetPacketTail != gNetPacketHead)
    {
        enet_packet_destroy(gNetPacketFifo[gNetPacketTail]);
        gNetPacketTail = (gNetPacketTail + 1) % kENetFifoSize;
    }
    if (gNetMode != NETWORK_NONE)
    {
        if (gNetENetServer)
        {
            netServerDisconnect();
            NNB_SpectatorReset();
            enet_webnet_detach();
            enet_host_destroy(gNetENetServer);
            nnbots::leave();
        }
        else if (gNetENetClient)
        {
            netClientDisconnect();
            enet_host_destroy(gNetENetClient);
        }
        enet_deinitialize();
    }
    gNetENetServer = gNetENetClient = NULL;
#endif
}

#ifndef NETCODE_DISABLE
static void netPostEPacket(ENetPacket *pEPacket)
{
    int const next = (gNetPacketHead + 1) % kENetFifoSize;
    if (next == gNetPacketTail)
    {
        enet_packet_destroy(pEPacket);
        return;
    }
    gNetPacketFifo[gNetPacketHead] = pEPacket;
    gNetPacketHead = next;
}
#endif

// --- NNBuild masterserver/lobby features, ported onto Blood ---------------
// Transport-independent (own UDP sockets), so they work with Blood's native enet
// netcode. The shared masterserver-client API + record + crc/byte helpers live in
// netshared.h; only Blood's thin glue is below. See source/sw for the SW port.
static char s_blMasterAddr[128];

void Net_SetMasterAddr(const char *addr)
{
    if (addr != s_blMasterAddr)
        Bstrncpyz(s_blMasterAddr, addr, sizeof(s_blMasterAddr));
}

const char *Net_GetMasterAddr(void)
{
    return s_blMasterAddr[0] ? s_blMasterAddr : NNB_DEFAULT_MASTERSERVER;
}

void Net_SetAdvertise(const char *addr) { NNB_SetAdvertise(addr); }  // -advertise <masteraddr> (shared)

// --servername: the name the lobby shows. Empty: the host's player name. A
// headless host is usually named "spectator" (that name makes it watch with
// -mp_spectating), which says nothing about the server.
char gNetServerName[48];

// What this match says about itself in the lobby's list, besides its name, map
// and player counts (the keys are listed in masterserver.h; the other games set
// the same). Set before every report: what changed goes out with the next one.
static void Net_SetLobbyInfo(void)
{
    nnb_matchinfo_t m = {};
    m.edition = gBloodShareware ? "Blood Shareware" : "Blood";

    // One of the game's own levels has a title in BLOOD.INI; a map file has none.
    m.mapTitle = levelGetTitle();
    m.userMap = m.mapTitle == NULL;

    static char const *const modes[] = { "Single Player", "Cooperative", "BloodBath", "Teams" };
    m.mode = (unsigned)gGameOptions.nGameType < ARRAY_SIZE(modes) ? modes[(unsigned)gGameOptions.nGameType] : "";

    m.monsters = gGameOptions.nMonsterSettings != 0;
    if ((unsigned)gGameOptions.nDifficulty < 5)
    {
        m.skill = gGameOptions.nDifficulty + 1;
        m.skillName = zDiffStrings[(unsigned)gGameOptions.nDifficulty];
    }

    m.web = mmulti_webplayersallowed();
    NNB_SetMatchInfo(NNB_SetInfo, &m);
}

void Net_HostAdvertise(void)  // pulse this server to the masterserver (host only)
{
    NNB_SetLobbyGame("blood");
    Net_SetLobbyInfo();
    if (gNetMode == NETWORK_SERVER)
        NNB_SetLobbyRoster(NNB_SetInfo, connecthead, connectpoint2, g_forceHeadless,
                           [](int i) { return gProfile[i].name; });
    char map[24];
    Bstrncpyz(map, gGameOptions.zLevelName[0] ? gGameOptions.zLevelName : "Blood", sizeof(map));
    NNB_HostAdvertisePulse(gNetMode == NETWORK_SERVER,
                          gNetServerName[0] ? gNetServerName : szPlayerName[0] ? szPlayerName : "NNBuild Blood server",
                          gNetPort, numplayers, max(gNetMaxPlayers, gNetPlayers), map, g_forceHeadless);
}

int Net_QueryLobby(const char *masterAddr) { NNB_SetLobbyGame("blood"); return NNB_QueryLobby(masterAddr, "Blood"); }  // -lobbylist (shared)

// -joinlobby <masteraddr>: query the masterserver, pick the first advertised
// server, split its ip:port into Blood's gNetAddress/gNetPort, and become a client.
// Client NAT hole-punch: ask the masterserver to punch a hole toward the server
// we are joining. The request must go out our GAME socket (enet's) so the master
// learns our real game endpoint - fire it via enet_socket_send on the client host.
void Net_ClientPunch(void)
{
#ifndef __EMSCRIPTEN__
    // The browser transport uses the game socket for the selected host.
    if (!s_blMasterAddr[0] || gNetMode != NETWORK_CLIENT || !gNetENetClient)
        return;
    char target[64]; Bsnprintf(target, sizeof(target), "%s:%d", gNetAddress, gNetPort);
    NNB_SendPunch(s_blMasterAddr, target, gNetENetClient->socket, "Blood");
#endif
}

int Net_JoinLobby(const char *masterAddr)
{
    Net_SetMasterAddr(masterAddr);
    NNB_SetLobbyGame("blood");   // the first listed server has to be a Blood one
    char ep[48], name[32];
    if (!NNB_QueryFirstServer(masterAddr, ep, sizeof(ep), name, sizeof(name))) return 0;
    char host[48]; Bstrncpyz(host, ep, sizeof(host));
    char *colon = strrchr(host, ':');   // "a.b.c.d:port" -> split on the last ':'
    if (colon) { *colon = 0; gNetPort = atoi(colon + 1); }
    Bstrncpyz(gNetAddress, host, sizeof(gNetAddress));
    gNetMode = NETWORK_CLIENT;
    LOG_F(INFO, "joinlobby: joining \"%s\" at %s:%d (via masterserver %s)", name, gNetAddress, gNetPort, masterAddr);
    return 1;
}

void netUpdate(void)
{
    Net_HostAdvertise();  // NNBuild: masterserver/lobby heartbeat (host only)
#ifndef NETCODE_DISABLE
    ENetEvent event;
    if (gNetMode == NETWORK_NONE)
        return;

    if (gNetENetServer)
    {
        enet_host_service(gNetENetServer, NULL, 0);
        enet_poll_server_idle(gNetENetServer);
        s_blFiles.poll(gNetENetServer, kNetByeFiles);
        for (int i = 1; i < kMaxPlayers; ++i)
        {
            ENetPeer *const waiting = s_rejoinPeer[i];
            if (!waiting || netPlayerInGame(i) || s_admissions.find(i) || s_joinState[i] != kNetJoinNone)
                continue;
            s_rejoinPeer[i] = nullptr;
            if (waiting->state == ENET_PEER_STATE_CONNECTED)
                netServerAcceptLate(waiting);
        }
        while (enet_host_check_events(gNetENetServer, &event) > 0)
        {
            if (NNB_SpectatorEvent(event, NNB_PlayableSlots(gNetMaxPlayers, g_forceHeadless)) || s_blFiles.handle(event, netFilesSent))
                continue;
            switch (event.type)
            {
            case ENET_EVENT_TYPE_CONNECT: // NNBuild: somebody connects after the host has stopped waiting for players
                netServerAcceptLate(event.peer);
                break;
            case ENET_EVENT_TYPE_DISCONNECT:
            case ENET_EVENT_TYPE_DISCONNECT_TIMEOUT: // NNBuild: this enet reports a silent peer with an event of its own
            {
                for (int i = 1; i < kMaxPlayers; ++i)
                    if (s_rejoinPeer[i] == event.peer)
                        s_rejoinPeer[i] = nullptr;
                int const nPlayer = netPlayerOfPeer(event.peer);
                if (nPlayer <= 0) // a connection that was turned away, or a player who left through the game
                    break;
                NNB_SilenceForget(&s_heard, nPlayer);
                if (!netServerPlayerLost(nPlayer, event.type == ENET_EVENT_TYPE_DISCONNECT_TIMEOUT ? ": no answer" : ""))
                    return;
                break;
            }
            case ENET_EVENT_TYPE_RECEIVE:
            {
                int const nFrom = netPlayerOfPeer(event.peer);   // NNBuild: heard from (netSilenceCheck)
                if (nFrom <= 0 || event.packet->dataLength < 2)
                {
                    enet_packet_destroy(event.packet);
                    break;
                }
                NNB_SilenceHeard(&s_heard, nFrom, timerGetTicks());
                if (event.channelID == BLOOD_ENET_GAME)
                {
                    // The connection owns the slot. Consume the appearance
                    // echo here, before a queued packet could outlive a slot.
                    event.packet->data[0] = (uint8_t)nFrom;
                    if (event.packet->data[1] == kNetPktScorePing)
                    {
                        NNB_PingSkinEcho(event.packet->data + 1, (int)event.packet->dataLength - 1, nFrom);
                        enet_packet_destroy(event.packet);
                        break;
                    }
                }
                switch (event.channelID)
                {
                case BLOOD_ENET_SERVICE:
                {
                    nnb_reader_t r = NNB_Reader(event.packet->data, (int)event.packet->dataLength);
                    if (NNB_Get8(&r) != BLOOD_SERVICE_SENDTOID)
                    {
                        enet_packet_destroy(event.packet);
                        break;
                    }
                    int nDest = NNB_Get8(&r);
                    NNB_Get8(&r); // original sender byte, replaced by the connection slot
                    int const nSource = nFrom;
                    int nSize = 0;
                    const uint8_t *pPayload = NNB_GetRest(&r, &nSize);
                    if (r.ok && nSize > 0 && nDest < kMaxPlayers && gNetPlayerPeer[nDest] != NULL)
                    {
                        ENetPacket *pNetPacket = enet_packet_create(NULL, nSize + 1, ENET_PACKET_FLAG_RELIABLE);
                        nnb_writer_t w = NNB_Writer(pNetPacket->data, nSize + 1);
                        NNB_Put8(&w, nSource);
                        NNB_PutBytes(&w, pPayload, nSize);
                        enet_peer_send(gNetPlayerPeer[nDest], BLOOD_ENET_GAME, pNetPacket);
                        enet_host_service(gNetENetServer, NULL, 0);
                    }
                    enet_packet_destroy(event.packet);
                    break;
                }
                case BLOOD_ENET_GAME:
                    netPostEPacket(event.packet);
                    break;
                default: // NNBuild: (nothing comes to a host on the state stream's lane)
                    enet_packet_destroy(event.packet);
                    break;
                }
                break;
            }
            default:
                break;
            }
            enet_host_service(gNetENetServer, NULL, 0);
        }
        enet_host_service(gNetENetServer, NULL, 0);
    }
    else if (gNetENetClient)
    {
        enet_host_service(gNetENetClient, NULL, 0);
        NNB_RecvFilePoll(&s_blRecv, "Blood");
        while (!s_blRecv.holdPush() && enet_host_check_events(gNetENetClient, &event) > 0)
        {
            switch (event.type)
            {
            case ENET_EVENT_TYPE_DISCONNECT:
            case ENET_EVENT_TYPE_DISCONNECT_TIMEOUT: // NNBuild: this enet reports a silent host with an event of its own
                LOG_F(ERROR, "Lost connection to server%s", netByeText(event.type == ENET_EVENT_TYPE_DISCONNECT ? event.data : 0));
#ifdef __EMSCRIPTEN__
                netWebBackToMenu(event.type == ENET_EVENT_TYPE_DISCONNECT && event.data == kNetByeShutdown
                                    ? "The server has shut down." : "Lost the connection to the server.");
#endif
                netDeinitialize();
                netResetToSinglePlayer();
                gQuitGame = gRestartGame = true;
                return;
            case ENET_EVENT_TYPE_RECEIVE:
                switch (event.channelID)
                {
                case BLOOD_ENET_SERVICE:
                {
                    ThrowError("Packet error\n");
                    break;
                }
                case BLOOD_ENET_KEYS:
                    if (event.packet->dataLength < 2 || event.packet->data[1] != kNetPktResyncState)
                    {
                        enet_packet_destroy(event.packet);
                        break;
                    }
                    fallthrough__;
                case BLOOD_ENET_GAME:
                {
                    // NNBuild: dispatch mid-game file-transfer packets immediately
                    // (they arrive during the join/sync wait, before netGetPackets runs).
                    // Skip the sender-index byte netSendPacket prepends; our command is next.
                    const uint8_t *pkt = (const uint8_t *)event.packet->data + 1;
                    if (event.packet->dataLength < 2)   enet_packet_destroy(event.packet);
                    else if (event.packet->data[0] == connecthead && pkt[0] == NNB_FILE_HEADER) { netFileHeader(pkt, (int)event.packet->dataLength - 1); enet_packet_destroy(event.packet); }
                    else if (event.packet->data[0] == connecthead && pkt[0] == NNB_FILE_CHUNK)  { NNB_RecvFileChunk(&s_blRecv, pkt, (int)event.packet->dataLength - 1, "Blood"); enet_packet_destroy(event.packet); }
                    else if (pkt[0] == kNetPktJoinState) // a piece of the state of the running match: put together here
                    {
                        if (gNetJoining)
                            NNB_ChunkIn(&s_joinStateIn, pkt + 1, (int)event.packet->dataLength - 2, kNetJoinChunk,
                                        kNetJoinMaxBytes / kNetJoinChunk);
                        enet_packet_destroy(event.packet);
                    }
                    else if (pkt[0] == kNetPktResyncState) // state sync: a piece of the host's state, too large for the game's packet buffer: put together here
                    {
                        // (Also while this computer is still on its way into
                        // the match's first level: the host is through its
                        // wait first, and a key of the state stream whose
                        // piece was dropped here would not come again for a
                        // long time. What is put together is used once the
                        // match runs: netResyncUpdate.)
                        NNB_ResyncPlayerPiece(gNetJoining ? &s_joinKey : &s_resyncPlayer, pkt + 1,
                                              (int)event.packet->dataLength - 2);
                        enet_packet_destroy(event.packet);
                    }
                    else netPostEPacket(event.packet);
                    break;
                }
                case BLOOD_ENET_STREAM:
                    // NNBuild: the state stream: a datagram of one of the
                    // host's snapshots. The stream keeps it until the tick
                    // loop gets to its tick (netStreamTick).
                    // (A newcomer to a match that did not stop: what comes
                    // before it is in, its first key among it, is kept for
                    // then. Its state and the stream go on two channels, and
                    // a key it threw away was sent again only seconds later.)
                    if (gNetJoining && gNetMode == NETWORK_CLIENT)
                        s_heldStream.emplace_back(event.packet->data, event.packet->data + event.packet->dataLength);
                    else if (netResyncApplies())
                        NNB_StreamPlayerDatagram(&s_streamPlayer, event.packet->data, (int)event.packet->dataLength);
                    enet_packet_destroy(event.packet);
                    break;
                default:
                    enet_packet_destroy(event.packet);
                    break;
                }
            default:
                break;
            }
            enet_host_service(gNetENetClient, NULL, 0);
        }
        enet_host_service(gNetENetClient, NULL, 0);
    }
#endif
}

void Blood_faketimerhandler(void)
{
#ifndef NETCODE_DISABLE
    if (gNetMode != NETWORK_NONE && gNetENetInit)
        netUpdate();
#endif
    //if (gNetMode != NETWORK_NONE && gNetENetInit)
    //    enet_host_service(gNetMode == NETWORK_SERVER ? gNetENetServer : gNetENetClient, NULL, 0);
}

void netPlayerQuit(int nPlayer)
{
    if (s_lastJoinSlot == nPlayer)
        s_lastJoinTick = s_lastJoinSlot = -1;
    // Losing the host ends the session below, but a dedicated server
    // has no player (or frags) to announce.
    if (nPlayer != connecthead || !netScoreHostHeadless())
    {
        char buffer[128];
        sprintf(buffer, "\r%s\r left the game with %d frags.", gProfile[nPlayer].name, gPlayer[nPlayer].fragCount);
        int nPalette = gColorMsg && !VanillaMode() ? playerColorPalMessage(gPlayer[nPlayer].teamId) : 0;
        viewSetMessageColor(buffer, 0, MESSAGE_PRIORITY_NORMAL, nPalette, 0);
    }
    if (gGameStarted)
    {
        if (gPlayer[nPlayer].pSprite)
        {
            seqKill(3, gPlayer[nPlayer].pSprite->extra);
            actPostSprite(gPlayer[nPlayer].nSprite, kStatFree);
        }
        if (nPlayer == gViewIndex)
            gViewIndex = myconnectindex;
        gView = &gPlayer[gViewIndex];
    }
    if (nPlayer == connecthead)
    {
        connecthead = connectpoint2[connecthead];
        if (!BL_DemoWatching())
        //if (gPacketMode == PACKETMODE_1)
        {
            //byte_27B2CC = 1;
            gQuitGame = true;
            gRestartGame = true;
            gNetPlayers = 1;
            gQuitRequest = gNetMode == NETWORK_SERVER ? gQuitRequest : 2;
        }
    }
    else
    {
        for (int p = connecthead; p >= 0; p = connectpoint2[p])
        {
            if (connectpoint2[p] == nPlayer)
                connectpoint2[p] = connectpoint2[nPlayer];
        }
#ifndef NETCODE_DISABLE
        gNetPlayerPeer[nPlayer] = NULL;
#endif
    }
    gNetPlayers--;
    numplayers = ClipLow(numplayers-1, 1);
    s_playerGone[nPlayer] = s_quitInjected[nPlayer] = false;
    netStreamForget(nPlayer);   // NNBuild: the state stream
    if (BL_DemoWatching())      // (what else becomes of the match, the demo says)
        return;
    LOG_F(INFO, "Blood net: player %d (%s) left the game. Players now: %d", nPlayer, gProfile[nPlayer].name, netPlayingCount());
    // A dedicated host that waited for all slots must not turn into a
    // single-player game and stop polling stdin when the last player leaves.
    if (g_forceHeadless && gNetMode == NETWORK_SERVER && nPlayer != myconnectindex &&
        gNetPlayers <= 1 && gPacketMode == PACKETMODE_1)
        gNetLateJoin = true;
    // NNBuild: a host that lets players into a running match stays a host when
    // it is alone, and goes on with the level until somebody comes.
    if (gNetPlayers <= 1 && !(gNetMode == NETWORK_SERVER && gNetLateJoin && nPlayer != myconnectindex))
    {
        netDeinitialize();
        netResetToSinglePlayer();
    }
}
