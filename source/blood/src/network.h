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
#include "compat.h"
#include "build.h"
#include "mmulti.h"
#include "controls.h"

// The game has eight player types. A dedicated server also needs an
// addressable slot for the coordinator, which has no sprite.
constexpr int kMaxHumanPlayers = 8;
constexpr int kMaxPlayers = kMaxHumanPlayers + 1;

enum PACKETMODE {
    PACKETMODE_0 = 0,
    PACKETMODE_1,
    PACKETMODE_2,
    PACKETMODE_3,
};

enum NETWORKMODE {
    NETWORK_NONE = 0,
    NETWORK_SERVER,
    NETWORK_CLIENT
};

#define kNetDefaultPort 23513

extern char packet[576];
extern bool gStartNewGame;
extern PACKETMODE gPacketMode;
extern ClockTicks gNetFifoClock;
extern int gNetFifoTail;
extern int gNetFifoHead[kMaxPlayers];
extern int gNetFifoMasterTail;
extern GINPUT gFifoInput[256][kMaxPlayers];
#include "nnblockstep.h"
#include "nnbasync.h"   // NNBuild: async netplay, the host never waits (every game)
extern nnb_lag_t gNetLag;
extern unsigned int gChecksum[4];
extern int gInitialNetPlayers;
enum PlayerActivity : uint8_t { kActivityNone, kActivityTyping, kActivityMenu };
extern PlayerActivity gPlayerActivity[kMaxPlayers];
extern int gPlayerReady[kMaxPlayers];
extern bool bNoResend;
extern bool gRobust;
extern bool bOutOfSync;
extern bool ready2send;
extern bool gNetNotifyProfileUpdate;
extern bool gNetNotifySpectating;
extern NETWORKMODE gNetMode;
extern char gNetAddress[48];
extern int gNetPort;
extern int gNetPortLocal;

// NNBuild: joining a match that is already running (see the notes above
// netLateJoinUpdate in network.cpp).
extern bool gNetLateJoin;       // host: players may come into the running match (--latejoin, --startnow)
extern bool gNetStartNow;       // host: do not wait for players, start the match alone (--startnow)
extern int gNetMaxPlayers;      // host: the player slots given with -server; gNetPlayers counts who is in
extern bool gNetJoining;        // player: the host's match is running, and we wait for its state
extern int gNetAsyncChoice;     // host: async netplay (the default; 0 with --lockstep), sent in PKT_STARTGAME.bAsync
void netCaptureAim(struct nnb_poseaim_t &pose, int32_t tick, int32_t from = -1);
int32_t netWalkHeading(int32_t tick, int32_t predicted);
bool netAsync(void);            // the match is async: the host never waits for a player (glue/nnbasync.h)
void netAsyncReset(void);       // async: inputs are numbered from 0 again, with the count of ticks


struct PKT_STARTGAME {
    short version;
    char gameType, difficulty, monsterSettings, weaponSettings, itemSettings, respawnSettings, keySettings, itemWeaponSettings, randomizerMode;
    char episodeId, levelId;
    unsigned int uNetGameFlags;
    char userMap, userMapName[BMAX_PATH];
    char monsterQuantity, monsterHealth, monsterSpeed;
    char bQuadDamagePowerup;
    char nBeastVision;
    int nDamageInvul;
    int nProjectileBehavior;
    bool bNapalmFalloff;
    int nEnemyBehavior;
    bool bEnemyRandomTNT;
    short nWeaponsVer;
    short nAmmoScale;
    bool bSectorBehavior;
    int nHitscanProjectiles;
    char nGoreBehavior;
    char nPlayerSpeed;
    bool bFriendlyFire;
    bool bAutoTeams;
    char nSpawnProtection;
    char nSpawnWeapon;
    char szRandomizerSeed[9];
    unsigned int uSpriteBannedFlags;
    bool bAsync;   // NNBuild: async netplay, the host's choice (gNetAsyncChoice, glue/nnbasync.h)
};

extern PKT_STARTGAME gPacketStartGame;


// Messages are written and read with glue/nnbpacket.h (nnb_writer_t, nnb_reader_t).

// Is a player with this number in the game? The numbers of the players are not
// 0..n-1 once somebody has left, so "nPlayer < gNetPlayers" is no test for it.
inline bool netPlayerInGame(int nPlayer)
{
    for (int p = connecthead; p >= 0; p = connectpoint2[p])
        if (p == nPlayer)
            return true;
    return false;
}

void netLateJoinUpdate(void);   // main loop: let a waiting player in (host), or stop for one (players)
void netLateJoinBeforeTick(void); // right before every tick: a newcomer the match takes in without stopping
// NNBuild: state sync, the host's state repairs a player's in place (network.cpp, glue/nnbresync.h).
void netResyncUpdate(void);     // main loop: write and send the state (host), take it (player)
void netResyncSlowTick(void);   // after a tick: a test's slow machine (NNB_SLOW_TICK)
void netResyncNewCount(void);   // the count of ticks starts again: a state on its way is of the old one
void netResyncTickBegin(void);  // player, around every tick (ProcessFrame): one run again after a state was taken makes no sound ...
void netResyncTickEnd(void);
bool netResyncTickAgain(void);  // ... and says nothing: the tick being run is one of those
bool netAheadHold(void);        // still replaying the world or settling its sounds
// NNBuild: the state stream, the host's state goes to every player all the time (network.cpp, glue/nnbstream.h).
bool netStreamTick(void);       // a player, before a tick: takes the host's state of it; true: the tick to run is the state's now
void netStreamAfterTick(void);  // the host, after a tick: the state goes to the players when one is due
// NNBuild: lag compensation, a shot that hits at once is tried against what the shooter saw (network.cpp, glue/nnbrewind.h).
struct NETREWOUND { short nSprite, nSector, nNext; int x, y, z; };   // a player's sprite put back, and where it belongs
void netRewindRecord(void);     // the start of a tick: where every player's sprite is
void netRewindAimOfLastTick(bool bLastTick);   // WeaponProcess: what is fired now was aimed in the tick before
int netRewindOthers(int nPlayer, NETREWOUND *pOut, bool bAim = false, int *pnAge = NULL);   // the others go where the player saw them ...
void netRewindBack(NETREWOUND const *pList, int nCount);                                    // ... and back
int netRewindOthersAt(int nPlayer, int nAt, NETREWOUND *pOut);
extern int gBloodSimDepth;      // in a tick of the match (ProcessFrame, blood.cpp) or of a run of it ahead
// The match run ahead (zero ping: glue/nnbahead.h; net_ahead.cpp).
bool netAheadSave(void);
bool netAheadRestore(void);
bool netAheadTick(bool bMine);
int netAheadTickNow(void);
int netAheadInputEnd(void);
int netAheadIntent(int nFrom, int nTo);
void netAheadFrame(bool beforeDraw = false);
void netAheadAfterPicture(void);
bool netAheadNotNow(void);   // the others go where they stood at tick <nAt>
int netRewindAge(int nTick, int p);    // how old player <p>'s view was in its input of tick <nTick> (0 in lockstep)
bool netLateJoinClient(void);   // a joining player: wait for the state of the match and load it
void netResetState(void);
void netResetToSinglePlayer(void);
void netBroadcastUserMapPath(const char* pzMapFilename);
void netBroadcastMessage(int nPlayer, const char *pzMessage, const char bTeamMessage);
void netBroadcastNotifySpectating(int nPlayer);
// NNBuild: server scripts (--js; scripting.cpp).
enum { kScriptTextMax = 200 };
void netSendServerText(int nDest, bool bCommand, const char *pzText);  // a "!command" to the host, or the host's answer
void bloodScriptPacket(int nFrom, bool bCommand, const char *pzText);   // one of those arrived
bool bloodScriptChatCommand(const char *pzText);                         // this player typed a chat line: one for the script?
void bloodScriptInit(void);                                              // game services and the runtime
void netWaitForEveryone(char a1, char const *destination = nullptr, bool loaded = false);
void netBroadcastFrag(const char *pzString);
void netGetPackets(void);
// NNBuild: for the player list (Show_Scoreboard): each player's ping as the
// host measures it (-1 if not known), and whether the host plays.
int netScorePing(int nPlayer);
bool netScoreHostHeadless(void);
void netBroadcastTaunt(int nPlayer, int nTaunt);
void netBroadcastTauntRandom(int nPlayer);
void CalcGameChecksum(void);
void netBroadcastPlayerLogoff(int nPlayer);
void netBroadcastMyLogoff(bool bRestart);
void netInitialize(bool bConsole);
void netBroadcastPlayerInfo(int nPlayer);
void netBroadcastPlayerInfoUpdate(int nPlayer);
void netSyncReset(void);
void netRecordChecksum(int nFrame);
void netMasterUpdate(void);
void netGetInput(GINPUT const &sample, int rows = 1);
void netPlayerQuit(int nPlayer);
void netUpdate(void);
void Net_SetAdvertise(const char *addr);  // NNBuild masterserver/lobby advertise
void Net_HostAdvertise(void);
extern char gNetServerName[48];   // NNBuild: --servername, the name the lobby shows
void Net_SetMasterAddr(const char *addr);
const char *Net_GetMasterAddr(void);
int  Net_QueryLobby(const char *masterAddr);
int  Net_JoinLobby(const char *masterAddr);   // query+join first advertised server
void Net_AddNetFile(const char *path);        // host: offer this file to joiners (-netfile)
void Net_SendGameFiles(int nDest);            // host: stream offered files to a joiner
void Net_ClientPunch(void);                   // client: NAT hole-punch toward the server
void netDeinitialize(void);
void netSendUserMap(int nDest);
void netRequestNewGame(PKT_STARTGAME const &request);
void netChangeLevel(int episode, int level, char const *userMap);
void netCheckRound();
