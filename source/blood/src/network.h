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
extern int gNetFifoHead[8];
extern int gPredictTail;
extern int gNetFifoMasterTail;
extern GINPUT gFifoInput[256][8];
extern int myMinLag[8];
extern int otherMinLag;
extern int myMaxLag;
extern unsigned int gChecksum[4];
extern unsigned int gCheckFifo[256][8][4];
extern int gCheckHead[8];
extern int gSendCheckTail;
extern int gCheckTail;
extern int gInitialNetPlayers;
extern int gBufferJitter;
extern int gPlayerTyping[8];
extern int gPlayerReady[8];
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
};

extern PKT_STARTGAME gPacketStartGame;


inline void PutPacketByte(char *&p, int a2)
{
    //dassert(p - packet + 1 < sizeof(packet));
    *p++ = a2;
}

inline void PutPacketWord(char *&p, int a2)
{
    //dassert(p - packet + 2 < sizeof(packet));
    *(short*)p = a2;
    p += 2;
}

inline void PutPacketDWord(char *&p, int a2)
{
    //dassert(p - packet + 4 < sizeof(packet));
    *(int*)p = a2;
    p += 4;
}

inline void PutPacketBuffer(char *&p, const void *pBuffer, int size)
{
    //dassert(p + size < packet + sizeof(packet));
    memcpy(p, pBuffer, size);
    p += size;
}

inline char GetPacketByte(char *&p)
{
    return *p++;
}

inline short GetPacketWord(char *&p)
{
    short t = *(short*)p;
    p += 2;
    return t;
}

inline int GetPacketDWord(char *&p)
{
    int t = *(int*)p;
    p += 4;
    return t;
}

inline void GetPacketBuffer(char *&p, void *pBuffer, int size)
{
    //dassert(p + size < packet + sizeof(packet));
    memcpy(pBuffer, p, size);
    p += size;
}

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
void netWaitForEveryone(char a1);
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
void netCheckSync(void);
void netMasterUpdate(void);
void netGetInput(void);
void netPlayerQuit(int nPlayer);
void netUpdate(void);
void Net_SetAdvertise(const char *addr);  // NNBuild masterserver/lobby advertise
void Net_HostAdvertise(void);
extern char gNetServerName[48];   // NNBuild: --servername, the name the lobby shows
int  Net_QueryLobby(const char *masterAddr);
int  Net_JoinLobby(const char *masterAddr);   // query+join first advertised server
void Net_AddNetFile(const char *path);        // host: offer this file to joiners (-netfile)
void Net_SendGameFiles(int nDest);            // host: stream offered files to a joiner
void Net_ClientPunch(void);                   // client: NAT hole-punch toward the server
void netDeinitialize(void);
void netBroadcastNewGame(void);
