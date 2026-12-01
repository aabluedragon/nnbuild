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
#include "netshared.h"       // NNBuild: shared masterserver-client + file-transfer glue
#include "netshared_enet.h"  // shared enet-transport glue (NAT punch)
#include "nnbscore.h"        // NNBuild: scoreboard ping
#include "nnbsynccheck.h"    // NNBuild: the desync check every game uses
#include "nnblockstep.h"     // NNBuild: the lockstep loop every game shares
#include "nnblatejoin.h"     // NNBuild: taking players into a running match, the waits (every game)
#include "blood.h"
#include "endgame.h"
#include "levels.h"
#include "loadsave.h"
#include "menu.h"
#include "player.h"
#include "db.h"
#include "seq.h"
#include "sfx.h"
#include "sound.h"
#include "view.h"

char packet[576];
bool gStartNewGame = 0;
PACKETMODE gPacketMode = PACKETMODE_1;
ClockTicks gNetFifoClock = 0;
int gNetFifoTail = 0;
int gNetFifoHead[8];
int gNetFifoMasterTail = 0;
GINPUT gFifoInput[256][8];
nnb_lag_t gNetLag = { 1 };   // NNBuild: the buffer and clock of the lockstep loop every game shares (glue/nnblockstep.h)
unsigned int gChecksum[4];
nnb_synccheck_t gBloodSync;   // glue/nnbsynccheck.h
int gInitialNetPlayers = 0;
int gPlayerTyping[8];
int gPlayerReady[8];
bool bNoResend = true;
bool gRobust = false;
bool bOutOfSync = false;
bool ready2send = false;
bool gNetNotifyProfileUpdate = false; // inform the user that their gProfile settings will update upon next respawn (needed to keep game in sync)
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

const short kNetVersion = 0x248;   // 0x247: the shared file transfer (glue/nnbxfer.h); 0x248: the state of the match in pieces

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

// Packets of the game channel that belong to joining a running match.
enum {
    kNetPktJoinReady  = 242,    // joining player -> host: send me the state
    kNetPktJoinFreeze = 243,    // host -> players: stop at this tick
    kNetPktJoinGo     = 244,    // host -> players: add this player (or nobody) and go on
    kNetPktJoinState  = 245,    // host -> joining player: a piece of the state (glue/nnblatejoin.h)
    kNetPktServerCommand = 246, // player -> host: a "!command" for the host's script (scripting.cpp)
    kNetPktServerMessage = 247, // host -> player: a line of the host's script, shown as "Server: ..."
    kNetPktScorePing  = 239,    // host -> players: the players' pings, for the player list (not game state)
};

// Why the host turned a connection away (the number that comes with the disconnect).
enum {
    kNetByeFull = 1,
    kNetByeInProgress,
    kNetByeDifferentBuild,
};

// The state of the match is a saved game, and a saved game is made of the
// program's own structures. Host and joining player must have them alike.
struct PKT_JOININFO {
    short netVersion, byteVersion;
    int ptrSize;
    int sizePlayer, sizeXSprite, sizeSprite, sizeXSector, sizeXWall, sizeGameOptions, sizeProfile;
    char zIniName[32];  // the episode file, without its folder, in capitals: it names the levels, and the game looks at it
};

static void netJoinInfoFill(PKT_JOININFO *pInfo)
{
    memset(pInfo, 0, sizeof(*pInfo));
    pInfo->netVersion = kNetVersion;
    pInfo->byteVersion = BYTEVERSION;
    pInfo->ptrSize = (int)sizeof(void *);
    pInfo->sizePlayer = (int)sizeof(PLAYER);
    pInfo->sizeXSprite = (int)sizeof(XSPRITE);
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
                  "%d and %d bit, player data of %d and %d bytes)", pTheirs->netVersion, pMine->netVersion, pTheirs->byteVersion,
                  pMine->byteVersion, pTheirs->ptrSize*8, pMine->ptrSize*8, pTheirs->sizePlayer, pMine->sizePlayer);
}

// What comes before the saved game in the state of the match (kNetPktJoinState).
struct PKT_JOINSTATE {
    PKT_JOININFO info;
    short nPlayer;                      // the number of the player this is for
    short connecthead;
    short connectpoint2[kMaxPlayers];
    short numplayers;
    int nReadyCount;                    // the host's count of netWaitForEveryone() rounds
    int nLevelStartCount;               // how many levels the host has started (for the test checksums)
    unsigned int wrandomseed;           // the game's random numbers: a saved game does not hold their seed
    unsigned int qrandSeed;
    unsigned int randomizerSeeds[3];    // db.cpp, set when a map is loaded
    int chokeCounter[kMaxPlayers];
    char playerGone[kMaxPlayers];       // players in the list whose connection is lost: nobody waits for them
    PROFILE profileNet[kMaxPlayers];    // settings the players changed, to be used when they next enter the level
    PKT_STARTGAME startGame;
    int nPlayerStateSize;               // playerNetStateSize() bytes follow this header
    int nDataSize;                      // then the saved game
    unsigned int nDataCRC;
};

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
bool gNetENetInit = false;

#define kENetFifoSize 2048

//ENetPacket *gNetServerPacketFifo[kENetFifoSize];
//int gNetServerPacketHead, gNetServerPacketTail;
ENetPacket *gNetPacketFifo[kENetFifoSize];
int gNetPacketHead, gNetPacketTail;

enum BLOOD_ENET_CHANNEL {
    BLOOD_ENET_SERVICE = 0,
    BLOOD_ENET_GAME,
    BLOOD_ENET_CHANNEL_MAX
};

enum BLOOD_SERVICE {
    BLOOD_SERVICE_CONNECTINFO = 0,
    BLOOD_SERVICE_CONNECTID,
    BLOOD_SERVICE_SENDTOID,
    BLOOD_SERVICE_LATEJOIN,     // NNBuild: host -> new connection: the match is running, this is your number, wait
};

static nnb_chunkin_t s_joinStateIn;   // joining player: the pieces of the state (kNetPktJoinState), put together (glue/nnblatejoin.h)

// The state of the match goes in pieces of this size, and no more than
// kNetJoinWindow bytes of them wait to be acknowledged at a time.
enum { kNetJoinChunk = 4096, kNetJoinWindow = 128*1024, kNetJoinMaxBytes = 64<<20 };

struct PKT_CONNECTINFO {
    short numplayers;
    short connecthead;
    short connectpoint2[kMaxPlayers];
};

void netServerDisconnect(void)
{
    ENetEvent event;
    if (gNetMode != NETWORK_SERVER)
        return;
    for (int p = 0; p < kMaxPlayers; p++)
        if (gNetPlayerPeer[p])
        {
            bool bDisconnectStatus = false;
            enet_peer_disconnect_later(gNetPlayerPeer[p], 0);
            if (enet_host_service(gNetENetServer, &event, 3000) > 0)
            {
                switch (event.type)
                {
                case ENET_EVENT_TYPE_DISCONNECT:
                    bDisconnectStatus = true;
                    break;
                default:
                    break;
                }
            }
            if (!bDisconnectStatus)
                enet_peer_reset(gNetPlayerPeer[p]);
            gNetPlayerPeer[p] = NULL;
        }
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

void netSendPacket(int nDest, char *pBuffer, int nSize)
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
            char *pPBuffer = (char*)pNetPacket->data;
            PutPacketByte(pPBuffer, myconnectindex);
            PutPacketBuffer(pPBuffer, pBuffer, nSize);
            enet_peer_send(gNetPlayerPeer[nDest], BLOOD_ENET_GAME, pNetPacket);
            enet_host_service(gNetENetServer, NULL, 0);
        }
    }
    else
    {
        if (nDest == 0)
        {
            ENetPacket *pNetPacket = enet_packet_create(NULL, nSize + 1, ENET_PACKET_FLAG_RELIABLE);
            char *pPBuffer = (char*)pNetPacket->data;
            PutPacketByte(pPBuffer, myconnectindex);
            PutPacketBuffer(pPBuffer, pBuffer, nSize);
            enet_peer_send(gNetENetPeer, BLOOD_ENET_GAME, pNetPacket);
        }
        else
        {
            ENetPacket *pNetPacket = enet_packet_create(NULL, nSize + 3, ENET_PACKET_FLAG_RELIABLE);
            char *pPBuffer = (char*)pNetPacket->data;
            PutPacketByte(pPBuffer, BLOOD_SERVICE_SENDTOID);
            PutPacketByte(pPBuffer, nDest);
            PutPacketByte(pPBuffer, myconnectindex);
            PutPacketBuffer(pPBuffer, pBuffer, nSize);
            enet_peer_send(gNetENetPeer, BLOOD_ENET_SERVICE, pNetPacket);
        }
        enet_host_service(gNetENetClient, NULL, 0);
    }

    netUpdate();
#endif
}

void netSendPacketAll(char *pBuffer, int nSize)
{
    for (int p = connecthead; p >= 0; p = connectpoint2[p])
        if (p != myconnectindex)
            netSendPacket(p, pBuffer, nSize);
}

void netResetState(void)
{
    gNetFifoClock = gFrameClock = totalclock = 0;
    gNetFifoMasterTail = 0;
    viewResetPrediction();
    gNetFifoTail = 0;
    memset(gNetFifoHead, 0, sizeof(gNetFifoHead));
    NNB_LagReset(&gNetLag);
    netSyncReset();
    memset(gPlayerTyping, 0, sizeof(gPlayerTyping));
    memset(s_quitInjected, 0, sizeof(s_quitInjected)); // the input that removes a lost player went with the old inputs
}

void CalcGameChecksum(void)
{
    memset(gChecksum, 0, sizeof(gChecksum));
    gChecksum[0] = wrand();
    for (int p = connecthead; p >= 0; p = connectpoint2[p])
    {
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

// A loss of sync: on the screen, and in the log, where a host without a screen
// and the tests can see it.
static void netSyncReport(nnb_synccheck_t *sc, int nCheck, int nPlayer, int32_t nFrame, uint32_t, uint32_t)
{
    char buffer[80];
    snprintf(buffer, sizeof(buffer), "OUT OF SYNC (%d) %d", nPlayer, nCheck);
    viewSetErrorMessage(buffer);
    LOG_F(ERROR, "Game out of sync: player %d (%s) differs from this machine (player %d) at frame %d: %s",
          nPlayer, (unsigned)nPlayer < 8 ? gProfile[nPlayer].name : "?", myconnectindex, nFrame, sc->names[nCheck]);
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
    if (!gBloodSync.count)
        netSyncReset();
    CalcGameChecksum();
    NNB_SyncRecord(&gBloodSync, nFrame, gChecksum, netSyncReport);
}

// The rest of a packet from <nPlayer>: its checksums (glue/nnbsynccheck.h).
static void netGetChecksums(int nPlayer, char *&pPacket, char *pEnd)
{
    if (!gBloodSync.count)
        netSyncReset();
    bool const bCompare = gGameOptions.nGameType != kGameTypeSinglePlayer && numplayers > 1;
    int const n = NNB_SyncUnpack(&gBloodSync, nPlayer, (const uint8_t *)pPacket, (int)(pEnd - pPacket), bCompare, netSyncReport);
    pPacket = n > 0 ? pPacket + n : pEnd;
}

static void netPutChecksums(char *&pPacket)
{
    if (!gBloodSync.count)
        netSyncReset();
    pPacket += NNB_SyncPack(&gBloodSync, (uint8_t *)pPacket);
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
        char *pPacket = (char*)pEPacket->data;
        int nSize = (int)pEPacket->dataLength-1;
        if (nSize <= 0 || nSize > (int)sizeof(packet)) // NNBuild: nothing the game sends this way is larger than its buffer
        {
            enet_packet_destroy(pEPacket);
            continue;
        }
        *pSource = GetPacketByte(pPacket);
        memcpy(pMessage, pPacket, nSize);
        enet_packet_destroy(pEPacket);
        netUpdate();
        return nSize;
    }
    netUpdate();
#endif
    return 0;
}

// ===== Mid-game file transfer (ported from the SW/Duke version) ==============
// Host streams joiner-needed files (extra files via -netfile) over Blood's own
// netSendPacket, in two commands; the client dedups by size+CRC, writes missing
// files, and mounts group files. Commands 240/241 (NNB_FILE_HEADER/CHUNK) unused by
// Blood. Wire constants + crc/byte helpers are shared in netshared.h (NNB_*).
static nnb_netfiles_t s_blNetFiles;   // --netfile (netshared.h)
static nnb_filerecv_t s_blRecv;   // incoming file reassembly (shared receiver, netshared.h)

void Net_AddNetFile(const char *path) { NNB_NetFilesAdd(&s_blNetFiles, path); }

// Blood transport callback for the shared NNB_SendFile: reliable send to one player.
static void Net_SendCbBlood(void *ctx, const void *buf, int len)
{
    netSendPacket((int)(intptr_t)ctx, (char *)buf, len);
}
static void Net_SendFileBlood(int nDest, const char *name, int fileIndex, int fileTotal)
{
    NNB_SendFile(Net_SendCbBlood, (void *)(intptr_t)nDest, name, fileIndex, fileTotal, NNB_FILE_HEADER, NNB_FILE_CHUNK, "Blood");
}

void Net_SendGameFiles(int nDest)  // host: send offered files to a joiner
{
    if (gNetMode != NETWORK_SERVER || s_blNetFiles.count == 0) return;
    for (int i = 0; i < s_blNetFiles.count; i++)
        Net_SendFileBlood(nDest, s_blNetFiles.path[i], i + 1, s_blNetFiles.count);
}

// The file receiver (NNB_RecvFileHeader/Chunk) + dedup check live in netshared.h.

#ifndef NETCODE_DISABLE
static void netServerDropJoiner(int nPlayer, int nReason);
#else
static void netServerDropJoiner(int, int) { }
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
    return NNB_PingHostHeadless(&s_scorePing, gNetMode == NETWORK_SERVER, g_forceHeadless);
}

static void netScorePingPulse(void)
{
#ifndef NETCODE_DISABLE
    if (gNetMode != NETWORK_SERVER || numplayers < 2)
        return;
    for (int p = 0; p < kMaxPlayers && p < NNB_SCORE_MAXSLOTS; p++)
        s_scorePing.ms[p] = (p != myconnectindex && gNetPlayerPeer[p]) ? (uint16_t)(gNetPlayerPeer[p]->roundTripTime > 9999 ? 9999 : gNetPlayerPeer[p]->roundTripTime) : 0;
    uint8_t buf[16 + 2 * NNB_SCORE_MAXSLOTS];
    int const nLen = NNB_PingMakeProbe(&s_scorePing, kNetPktScorePing, kMaxPlayers, g_forceHeadless, buf);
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
    while ((nSize = netGetPacket(&nPlayer, packet)) > 0)
    {
        if (nPlayer < 0 || nPlayer >= kMaxPlayers) // NNBuild: the sender's number indexes the player arrays below
            continue;
        char *pPacket = packet;
        switch (GetPacketByte(pPacket))
        {
        case 0: // From master
            for (int p = connecthead; p >= 0; p = connectpoint2[p])
            {
                if (p != myconnectindex)
                {
                    GINPUT *pInput = &gFifoInput[gNetFifoHead[p]&255][p];
                    memset(pInput, 0, sizeof(GINPUT));
                    pInput->syncFlags.byte = GetPacketByte(pPacket);
                    pInput->forward = GetPacketWord(pPacket);
                    pInput->q16turn = GetPacketDWord(pPacket);
                    pInput->strafe = GetPacketWord(pPacket);
                    if (pInput->syncFlags.buttonChange)
                        pInput->buttonFlags.byte = GetPacketByte(pPacket);
                    if (pInput->syncFlags.keyChange)
                        pInput->keyFlags.word = GetPacketWord(pPacket);
                    if (pInput->syncFlags.useChange)
                        pInput->useFlags.byte = GetPacketByte(pPacket);
                    if (pInput->syncFlags.weaponChange)
                        pInput->newWeapon = GetPacketByte(pPacket);
                    if (pInput->syncFlags.mlookChange)
                        pInput->q16mlook = GetPacketDWord(pPacket);
                    gPlayerTyping[p] = pInput->keyFlags.isTyping;
                    gNetFifoHead[p]++;
                }
                else
                {
                    SYNCFLAGS syncFlags;
                    syncFlags.byte = GetPacketByte(pPacket);
                    pPacket += 2+4+2;
                    if (syncFlags.buttonChange)
                        pPacket++;
                    if (syncFlags.keyChange)
                        pPacket+=2;
                    if (syncFlags.useChange)
                        pPacket++;
                    if (syncFlags.weaponChange)
                        pPacket++;
                    if (syncFlags.mlookChange)
                        pPacket+=4;
                }
            }
            if (((gNetFifoHead[connecthead]-1)&15)==0)
            {
                for (int p = connectpoint2[connecthead]; p >= 0; p = connectpoint2[p])
                {
                    int nLag = (signed char)GetPacketByte(pPacket);
                    if (p == myconnectindex)
                        gNetLag.hostminlag = nLag;
                }
            }
            netGetChecksums(nPlayer, pPacket, packet+nSize);
            break;
        case 1: // From slave
        {
            GINPUT *pInput = &gFifoInput[gNetFifoHead[nPlayer]&255][nPlayer];
            memset(pInput, 0, sizeof(GINPUT));
            pInput->syncFlags.byte = GetPacketByte(pPacket);
            pInput->forward = GetPacketWord(pPacket);
            pInput->q16turn = GetPacketDWord(pPacket);
            pInput->strafe = GetPacketWord(pPacket);
            if (pInput->syncFlags.buttonChange)
                pInput->buttonFlags.byte = GetPacketByte(pPacket);
            if (pInput->syncFlags.keyChange)
                pInput->keyFlags.word = GetPacketWord(pPacket);
            if (pInput->syncFlags.useChange)
                pInput->useFlags.byte = GetPacketByte(pPacket);
            if (pInput->syncFlags.weaponChange)
                pInput->newWeapon = GetPacketByte(pPacket);
            if (pInput->syncFlags.mlookChange)
                pInput->q16mlook = GetPacketDWord(pPacket);
            gPlayerTyping[nPlayer] = pInput->keyFlags.isTyping;
            gNetFifoHead[nPlayer]++;
            netGetChecksums(nPlayer, pPacket, packet+nSize);
            break;
        }
        case 2:
        {
            if (nPlayer == connecthead && (gNetFifoHead[nPlayer]&15) == 0)
            {
                for (int p = connectpoint2[connecthead]; p >= 0; p = connectpoint2[p])
                {
                    int nLag = (signed char)GetPacketByte(pPacket);
                    if (p == myconnectindex)
                        gNetLag.hostminlag = nLag;
                }
            }
            GINPUT *pInput = &gFifoInput[gNetFifoHead[nPlayer]&255][nPlayer];
            memset(pInput, 0, sizeof(GINPUT));
            pInput->syncFlags.byte = GetPacketByte(pPacket);
            pInput->forward = GetPacketWord(pPacket);
            pInput->q16turn = GetPacketDWord(pPacket);
            pInput->strafe = GetPacketWord(pPacket);
            if (pInput->syncFlags.buttonChange)
                pInput->buttonFlags.byte = GetPacketByte(pPacket);
            if (pInput->syncFlags.keyChange)
                pInput->keyFlags.word = GetPacketWord(pPacket);
            if (pInput->syncFlags.useChange)
                pInput->useFlags.byte = GetPacketByte(pPacket);
            if (pInput->syncFlags.weaponChange)
                pInput->newWeapon = GetPacketByte(pPacket);
            if (pInput->syncFlags.mlookChange)
                pInput->q16mlook = GetPacketDWord(pPacket);
            gPlayerTyping[nPlayer] = pInput->keyFlags.isTyping;
            gNetFifoHead[nPlayer]++;
            netGetChecksums(nPlayer, pPacket, packet+nSize);
            break;
        }
        case 8: // team message
            pPacket += 4;
            if (pPacket[0] != '/' || (pPacket[0] == '/' && (!pPacket[1] || (pPacket[1] >= '1' && pPacket[1] <= '8' && pPacket[1] - '1' == myconnectindex))))
            {
                sprintf(buffer, !VanillaMode() ? "%s (TEAM): %s" : "%s (TEAM) : %s", gProfile[nPlayer].name, pPacket);
                viewSetMessage(buffer, gColorMsg && !VanillaMode() ? playerColorPalMessage(gPlayer[nPlayer].teamId) : 0);
                if (gChatSnd) // trigger message beep
                    sndStartSample("DMRADIO", 128, -1);
            }
            break;
        case 3:
            pPacket += 4;
            if (pPacket[0] != '/' || (pPacket[0] == '/' && (!pPacket[1] || (pPacket[1] >= '1' && pPacket[1] <= '8' && pPacket[1] - '1' == myconnectindex))))
            {
                sprintf(buffer, !VanillaMode() ? "%s: %s" : "%s : %s", gProfile[nPlayer].name, pPacket);
                viewSetMessage(buffer, gColorMsg && !VanillaMode() ? playerColorPalMessage(gPlayer[nPlayer].teamId) : 0);
                if (gChatSnd) // trigger message beep
                    sndStartSample("DMRADIO", 128, -1);
            }
            break;
        case 4:
        {
            if (gPlayer[nPlayer].pXSprite && (gPlayer[nPlayer].pXSprite->health == 0) && !VanillaMode()) // if player is dead, don't play taunt
                break;
            int nTaunt = GetPacketByte(pPacket);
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
                sndStartSample(4400+nTaunt, 128, 1, 0);
            break;
        }
        case 6:
            sprintf(buffer, "%s is now spectating", gProfile[nPlayer].name);
            viewSetMessage(buffer, gColorMsg && !VanillaMode() ? playerColorPalMessage(gPlayer[nPlayer].teamId) : 0);
            break;
        case 7:
            nPlayer = GetPacketDWord(pPacket);
            dassert(nPlayer != myconnectindex);
            netWaitForEveryone(0);
            netPlayerQuit(nPlayer);
            netWaitForEveryone(0);
            break;
        case 248:
        {
            char szMapPath[BMAX_PATH];
            memcpy(szMapPath, pPacket, sizeof(szMapPath));
            szMapPath[BMAX_PATH-1] = '\0';
            NetAlertMissingMap(!testkopen(szMapPath, 0));
            break;
        }
        case 249:
            nPlayer = GetPacketDWord(pPacket);
            dassert(nPlayer != myconnectindex);
            if (gPacketMode == PACKETMODE_1)
            {
                // NNBuild: the host lost this player. Taking it out here, at whatever tick
                // this machine happens to be on, put the machines out of sync. Its last
                // input, made by the host, has the quit flag: every machine takes it out
                // at that tick (ProcessFrame). Until then nobody waits for it.
                if (nPlayer >= 0 && nPlayer < kMaxPlayers)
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
            memcpy(&gProfile[nPlayer], pPacket, sizeof(PROFILE));
            if (gPlayerMsg.IsWhitespaceOnly(gProfile[nPlayer].name))
                Bstrncpyz(gProfile[nPlayer].name, gPlayerNames[nPlayer], MAXPLAYERNAME);
            gProfileNet[nPlayer] = gProfile[nPlayer];
            break;
        case 253:
            memcpy(&gProfileNet[nPlayer], pPacket, sizeof(PROFILE));
            if (gPlayerMsg.IsWhitespaceOnly(gProfileNet[nPlayer].name))
                Bstrncpyz(gProfileNet[nPlayer].name, gPlayerNames[nPlayer], MAXPLAYERNAME);
            break;
        case 252:
            pPacket += 4;
            memcpy(&gPacketStartGame, pPacket, sizeof(PKT_STARTGAME));
            if (gPacketStartGame.version != kNetVersion)
                ThrowError("\nThese versions of Blood cannot play together.\n");
            gStartNewGame = 1;
            SetGameVanillaMode(0); // turn off vanilla mode for multiplayer so menus don't get bugged
            gPlayerRoundEnding = 0;
            break;
        case 255:
            keystatus[1] = 1;
            break;
        case kNetPktServerCommand: // NNBuild: server scripts (scripting.cpp)
        case kNetPktServerMessage:
        {
            char zText[kScriptTextMax + 1];
            int const nLength = ClipRange(nSize - 2, 0, kScriptTextMax);
            memcpy(zText, pPacket, nLength);
            zText[nLength] = 0;
            bloodScriptPacket(nPlayer, packet[0] == kNetPktServerCommand, zText);
            break;
        }
        case kNetPktJoinReady:  // NNBuild: a player who connected while the match runs has loaded the game
        {
            if (gNetMode != NETWORK_SERVER || nPlayer <= 0 || nPlayer >= kMaxPlayers || s_joinState[nPlayer] != kNetJoinConnected
                || nSize < 1 + (int)sizeof(PKT_JOININFO) + (int)sizeof(PROFILE))
                break;
            PKT_JOININFO theirs, mine;
            GetPacketBuffer(pPacket, &theirs, sizeof(theirs));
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
            GetPacketBuffer(pPacket, &s_joinProfile[nPlayer], sizeof(PROFILE));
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
                s_freezeTick = GetPacketDWord(pPacket);
                s_freezePending = true;
            }
            break;
        case kNetPktJoinGo:     // NNBuild: the host's answer once every machine has stopped
            if (gNetMode == NETWORK_CLIENT && nPlayer == connecthead)
            {
                s_goState = GetPacketByte(pPacket) ? 1 : 2;
                s_goPlayer = (unsigned char)GetPacketByte(pPacket);
                GetPacketBuffer(pPacket, &s_goProfile, sizeof(PROFILE));
                s_goProfile.name[MAXPLAYERNAME-1] = 0;
            }
            break;
        case kNetPktScorePing:  // NNBuild: the players' pings, for the player list
            if (nPlayer == connecthead && gNetMode == NETWORK_CLIENT)
            {
                uint8_t reply[8];   // enet measures the round trip itself: no answer is sent
                NNB_PingReceive(&s_scorePing, (const uint8_t *)packet, nSize, nPlayer, 0, reply);
            }
            break;
        case NNB_FILE_HEADER:   // NNBuild mid-game file transfer (host -> joiner)
            NNB_RecvFileHeader(&s_blRecv, (const uint8_t *)packet, nSize, "Blood");
            break;
        case NNB_FILE_CHUNK:
            NNB_RecvFileChunk(&s_blRecv, (const uint8_t *)packet, nSize, "Blood");
            break;
        }
    }
}

void netBroadcastPlayerLogoff(int nPlayer)
{
    if (numplayers < 2)
        return;
    netWaitForEveryone(0);
    netPlayerQuit(nPlayer);
    if (nPlayer != myconnectindex)
        netWaitForEveryone(0);
}

void netBroadcastMyLogoff(bool bRestart)
{
    if (numplayers < 2)
        return;
    char *pPacket = packet;
    PutPacketByte(pPacket, 7);
    PutPacketDWord(pPacket, myconnectindex);
    netSendPacketAll(packet, pPacket - packet);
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
    char *pPacket = packet;
    PutPacketByte(pPacket, 251);
    PutPacketBuffer(pPacket, pProfile, sizeof(PROFILE));
    netSendPacketAll(packet, pPacket-packet);
}

void netBroadcastPlayerInfoUpdate(int nPlayer)
{
    PROFILE *pProfile = &gProfileNet[nPlayer];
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
    if (numplayers < 2)
        return;
    pProfile->skill = gSkill; // only update skill if in multiplayer
    char *pPacket = packet;
    PutPacketByte(pPacket, 253);
    PutPacketBuffer(pPacket, pProfile, sizeof(PROFILE));
    netSendPacketAll(packet, pPacket-packet);
    gNetNotifyProfileUpdate = true;
}

void netBroadcastNewGame(void)
{
    if (numplayers < 2)
        return;
    gPacketStartGame.version = kNetVersion;
    char *pPacket = packet;
    PutPacketByte(pPacket, 252);
    PutPacketDWord(pPacket, myconnectindex);
    PutPacketBuffer(pPacket, &gPacketStartGame, sizeof(PKT_STARTGAME));
    netSendPacketAll(packet, pPacket-packet);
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
        char *pPacket = packet;
        PutPacketByte(pPacket, 4);
        PutPacketByte(pPacket, nTaunt);
        netSendPacketAll(packet, pPacket-packet);
    }
    sndStartSample(4400+nTaunt, 128, 1, 0);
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
        char *pPacket = packet;
        PutPacketByte(pPacket, 4);
        PutPacketByte(pPacket, 10+nTaunt);
        netSendPacketAll(packet, pPacket-packet);
    }
    sndStartSample(1008+nTaunt, 2, 1, 0);
}

void netBroadcastUserMapPath(const char *pzMapFilename)
{
    if (numplayers > 1)
    {
        int nSize = strlen(pzMapFilename);
        char *pPacket = packet;
        PutPacketByte(pPacket, 248);
        PutPacketBuffer(pPacket, pzMapFilename, nSize+1);
        netSendPacketAll(packet, pPacket-packet);
    }
}

void netBroadcastMessage(int nPlayer, const char *pzMessage, const char bTeamMessage)
{
    if (numplayers > 1)
    {
        int nSize = strlen(pzMessage);
        char *pPacket = packet;
        PutPacketByte(pPacket, !bTeamMessage ? 3 : 8);
        PutPacketDWord(pPacket, nPlayer);
        PutPacketBuffer(pPacket, pzMessage, nSize+1);
        if (!bTeamMessage)
        {
            netSendPacketAll(packet, pPacket-packet);
        }
        else
        {
            for (int p = connecthead; p >= 0; p = connectpoint2[p])
            {
                if ((p != myconnectindex) && (gPlayer[p].teamId == gPlayer[myconnectindex].teamId))
                    netSendPacket(p, packet, pPacket-packet);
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
    char *pPacket = buffer;
    int const nSize = ClipHigh((int)strlen(pzText), kScriptTextMax);
    PutPacketByte(pPacket, bCommand ? kNetPktServerCommand : kNetPktServerMessage);
    PutPacketBuffer(pPacket, pzText, nSize);
    PutPacketByte(pPacket, 0);
    netSendPacket(nDest, buffer, pPacket-buffer);
}

void netBroadcastNotifySpectating(int nPlayer)
{
    if (gNetNotifySpectating)
        return;
    gNetNotifySpectating = true;
    if (numplayers > 1)
    {
        char *pPacket = packet;
        PutPacketByte(pPacket, 6);
        PutPacketDWord(pPacket, nPlayer);
        netSendPacketAll(packet, pPacket-packet);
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
        return mask;
    }

    void send(int, int32_t)
    {
        char *pPacket = packet;
        PutPacketByte(pPacket, 250);
        netSendPacketAll(packet, pPacket-packet);
    }

    bool giveUp(int p, uint32_t) { return s_playerGone[p] != 0; }   // a lost player will never answer
};

void netWaitForEveryone(char a1)
{
    if (numplayers < 2)
        return;
    BloodBarrier game;
    nnb_barrier_t barrier;
    NNB_BarrierEnter(&barrier, game, myconnectindex, connecthead, true, timerGetTicks());
    do
    {
        if (keystatus[sc_Escape] && a1)
            exit(0);
        gameHandleEvents();
        faketimerhandler();
        if (g_forceHeadless) // NNBuild: a host without a window gives the processor to others while it waits
            idle(1);
        if (gRestartGame || gNetPlayers <= 1)
            break;
    } while (NNB_BarrierPoll(&barrier, game, timerGetTicks()) != NNB_BARRIER_DONE);
}

void netBroadcastFrag(const char *pzString)
{
    if (numplayers < 2)
        return;
    if (pzString)
    {
        int nLength = strlen(pzString);
        if (nLength > 0)
        {
            char *pPacket = packet;
            PutPacketByte(pPacket, 5);
            PutPacketBuffer(pPacket, pzString, nLength+1);
            netSendPacketAll(packet, pPacket-packet);
        }
    }
}

void netSendEmptyPackets(void)
{
    ClockTicks nClock = totalclock;
    char *pPacket = packet;
    PutPacketByte(pPacket, 254);
    for (int i = 0; i < 8; i++)
    {
        if (nClock <= totalclock)
        {
            nClock = totalclock+kTicsPerFrame;
            netSendPacketAll(packet, pPacket-packet);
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
        for (int p = connecthead; p >= 0; p = connectpoint2[p])
            if (gNetFifoMasterTail >= gNetFifoHead[p])
            {
                if (v4)
                    return;
                char *pPacket = packet;
                PutPacketByte(pPacket, 254);
                for (; p >= 0; p = connectpoint2[p])
                    netSendPacket(p, packet, pPacket-packet);
                return;
            }
        v4 = 1;
        char *pPacket = packet;
        PutPacketByte(pPacket, 0);
        for (int p = connecthead; p >= 0; p = connectpoint2[p])
        {
            GINPUT *pInput = &gFifoInput[gNetFifoMasterTail&255][p];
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
            PutPacketByte(pPacket, pInput->syncFlags.byte);
            PutPacketWord(pPacket, pInput->forward);
            PutPacketDWord(pPacket, pInput->q16turn);
            PutPacketWord(pPacket, pInput->strafe);
            if (pInput->syncFlags.buttonChange)
                PutPacketByte(pPacket, pInput->buttonFlags.byte);
            if (pInput->syncFlags.keyChange)
                PutPacketWord(pPacket, pInput->keyFlags.word);
            if (pInput->syncFlags.useChange)
                PutPacketByte(pPacket, pInput->useFlags.byte);
            if (pInput->syncFlags.weaponChange)
                PutPacketByte(pPacket, pInput->newWeapon);
            if (pInput->syncFlags.mlookChange)
                PutPacketDWord(pPacket, pInput->q16mlook);
            gPlayerTyping[p] = pInput->keyFlags.isTyping;
        }
        if (NNB_LagUpdateDue(gNetFifoMasterTail, 16))
        {
            for (int p = connectpoint2[connecthead]; p >= 0; p = connectpoint2[p])
                PutPacketByte(pPacket, NNB_LagReport(&gNetLag, p));
            NNB_LagClearMins(&gNetLag);
        }
        netPutChecksums(pPacket);
        for (int p = connectpoint2[connecthead]; p >= 0; p = connectpoint2[p])
            netSendPacket(p, packet, pPacket-packet);
        gNetFifoMasterTail++;
    } while (1);
}

void netGetInput(void)
{
    if (numplayers > 1)
        netGetPackets();
    netInputForLostPlayers(); // NNBuild: before the test below: by now we are far ahead of a player who is gone
    for (int p = connecthead; p >= 0; p = connectpoint2[p])
        if (gNetFifoHead[myconnectindex]-200 > gNetFifoHead[p])
            return;
    GINPUT &input = gFifoInput[gNetFifoHead[myconnectindex]&255][myconnectindex];
    input = gNetInput;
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
    for (int p = connecthead; p >= 0; p = connectpoint2[p])
        if (p != myconnectindex)
            NNB_LagNote(&gNetLag, p, gNetFifoHead[myconnectindex]-1-gNetFifoHead[p]);
    if (NNB_LagUpdateDue(gNetFifoHead[myconnectindex]-1, 16))
        NNB_LagUpdate(&gNetLag);
    if (gPacketMode == PACKETMODE_2)
    {
        char *pPacket = packet;
        PutPacketByte(pPacket, 2);
        if (((gNetFifoHead[myconnectindex]-1)&15) == 0)
        {
            if (myconnectindex == connecthead)
            {
                for (int p = connectpoint2[connecthead]; p >= 0; p = connectpoint2[p])
                    PutPacketByte(pPacket, NNB_LagReport(&gNetLag, p));
            }
            else
                totalclock -= NNB_LagClockShift(&gNetLag, connecthead) * kTicsPerFrame;
            NNB_LagClearMins(&gNetLag);
        }
        if (input.buttonFlags.byte)
            input.syncFlags.buttonChange = 1;
        if (input.keyFlags.word)
            input.syncFlags.keyChange = 1;
        if (input.useFlags.byte)
            input.syncFlags.useChange = 1;
        if (input.newWeapon)
            input.syncFlags.weaponChange = 1;
        if (input.q16mlook)
            input.syncFlags.mlookChange = 1;
        PutPacketByte(pPacket, input.syncFlags.byte);
        PutPacketWord(pPacket, input.forward);
        PutPacketDWord(pPacket, input.q16turn);
        PutPacketWord(pPacket, input.strafe);
        if (input.syncFlags.buttonChange)
            PutPacketByte(pPacket, input.buttonFlags.byte);
        if (input.syncFlags.keyChange)
            PutPacketWord(pPacket, input.keyFlags.word);
        if (input.syncFlags.useChange)
            PutPacketByte(pPacket, input.useFlags.byte);
        if (input.syncFlags.weaponChange)
            PutPacketByte(pPacket, input.newWeapon);
        if (input.syncFlags.mlookChange)
            PutPacketDWord(pPacket, input.q16mlook);
        gPlayerTyping[myconnectindex] = input.keyFlags.isTyping;
        netPutChecksums(pPacket);
        netSendPacketAll(packet, pPacket-packet);
        return;
    }
    if (myconnectindex != connecthead)
    {
        char *pPacket = packet;
        PutPacketByte(pPacket, 1);
        if (input.buttonFlags.byte)
            input.syncFlags.buttonChange = 1;
        if (input.keyFlags.word)
            input.syncFlags.keyChange = 1;
        if (input.useFlags.byte)
            input.syncFlags.useChange = 1;
        if (input.newWeapon)
            input.syncFlags.weaponChange = 1;
        if (input.q16mlook)
            input.syncFlags.mlookChange = 1;
        PutPacketByte(pPacket, input.syncFlags.byte);
        PutPacketWord(pPacket, input.forward);
        PutPacketDWord(pPacket, input.q16turn);
        PutPacketWord(pPacket, input.strafe);
        if (input.syncFlags.buttonChange)
            PutPacketByte(pPacket, input.buttonFlags.byte);
        if (input.syncFlags.keyChange)
            PutPacketWord(pPacket, input.keyFlags.word);
        if (input.syncFlags.useChange)
            PutPacketByte(pPacket, input.useFlags.byte);
        if (input.syncFlags.weaponChange)
            PutPacketByte(pPacket, input.newWeapon);
        if (input.syncFlags.mlookChange)
            PutPacketDWord(pPacket, input.q16mlook);
        gPlayerTyping[myconnectindex] = input.keyFlags.isTyping;
        if (NNB_LagUpdateDue(gNetFifoHead[myconnectindex]-1, 16))
        {
            totalclock -= NNB_LagClockShift(&gNetLag, connecthead) * kTicsPerFrame;
            NNB_LagClearMins(&gNetLag);
        }
        netPutChecksums(pPacket);
        netSendPacket(connecthead, packet, pPacket-packet);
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
//    simulation reads that a saved game does not hold (PKT_JOINSTATE), in pieces
//    (kNetPktJoinState, glue/nnblatejoin.h). The new player puts them together
//    and loads it (netLateJoinClient).
// 6. netWaitForEveryone() again, now with the new player, and the match goes on.
//
// A player whose connection is lost leaves by an input the host makes for it
// (netMasterUpdate), so that it leaves at the same tick everywhere; its number
// is free again after that, also for the same player coming back.

static const char *netByeText(unsigned int nReason)
{
    switch (nReason)
    {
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
}

// Host: a player whose connection is lost, or who has gone silent. pzHow is
// put after the log line (": no answer"). False: that was the last player and
// the network is shut down (only in broadcast mode); the caller stops there.
static bool netServerPlayerLost(int nPlayer, const char *pzHow)
{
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
    // This runs inside netSendPacket() too, whose caller may be using the
    // shared packet buffer: build the message elsewhere.
    char quitPacket[8];
    char *pPacket = quitPacket;
    PutPacketByte(pPacket, 249);
    PutPacketDWord(pPacket, nPlayer);
    if (gPacketMode == PACKETMODE_1)
    {
        // The other machines must take the player out at the same tick as
        // this one. Tell them that nobody waits for it any more; its last
        // input, with the quit flag, is made in netMasterUpdate().
        s_playerGone[nPlayer] = true;
        netSendPacketAll(quitPacket, pPacket - quitPacket);
        return true;
    }
    // TODO: Game most likely will go out of sync here...
    netSendPacketAll(quitPacket, pPacket - quitPacket);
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
    gNetPlayerPeer[nPlayer] = NULL;
    s_joinState[nPlayer] = kNetJoinNone;
}

// Host: a connection after the wait for players is over.
static void netServerAcceptLate(ENetPeer *pPeer)
{
    char ipaddr[64];
    enet_address_get_host_ip(&pPeer->address, ipaddr, sizeof(ipaddr));
    int nPlayer = -1, nReason = kNetByeFull;
    if (!gNetLateJoin)
        nReason = kNetByeInProgress;
    else
    {
        int nUsed = 0;
        for (int i = 0; i < kMaxPlayers; i++)
            if (netPlayerInGame(i) || s_joinState[i] != kNetJoinNone)
                nUsed++;
        if (nUsed < gNetMaxPlayers)
        {
            for (int i = 1; i < kMaxPlayers; i++)
            {
                if (!netPlayerInGame(i) && s_joinState[i] == kNetJoinNone && gNetPlayerPeer[i] == NULL)
                {
                    nPlayer = i;
                    break;
                }
            }
        }
    }
    if (nPlayer < 0)
    {
        LOG_F(INFO, "Blood net: turned away %s:%u%s", ipaddr, pPeer->address.port, netByeText(nReason));
        enet_peer_disconnect_later(pPeer, nReason);
        return;
    }
    LOG_F(INFO, "Client connected: %s:%u; it will join the running match as player %d", ipaddr, pPeer->address.port, nPlayer);
    netPeerSetTimeout(pPeer);
    gNetPlayerPeer[nPlayer] = pPeer;
    s_joinState[nPlayer] = kNetJoinConnected;
    Net_SendGameFiles(nPlayer);
    char buffer[2];
    buffer[0] = BLOOD_SERVICE_LATEJOIN;
    buffer[1] = nPlayer;
    ENetPacket *pEPacket = enet_packet_create(buffer, sizeof(buffer), ENET_PACKET_FLAG_RELIABLE);
    enet_peer_send(pPeer, BLOOD_ENET_SERVICE, pEPacket);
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
static void netJoinAddPlayer(int nPlayer, const PROFILE *pProfile)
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
    gPlayerTyping[nPlayer] = 0;
    gProfile[nPlayer] = gProfileNet[nPlayer] = *pProfile;
    gChokeCounter[nPlayer] = 0;
    playerLateJoin(nPlayer);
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
        LOG_F(INFO, "Blood net: player %d (%s) joins; stopping the match for it", nJoiner, s_joinProfile[nJoiner].name);

        NNB_FreezeStart(&s_joinFreeze, gNetFifoTail, 0);
        if (numplayers > 1)
        {
            char buffer[16];
            netMasterUpdate(); // everything that can be sent is sent; the players stop where this ends
            NNB_FreezeName(&s_joinFreeze, gNetFifoMasterTail);
            char *pPacket = buffer;
            PutPacketByte(pPacket, kNetPktJoinFreeze);
            PutPacketDWord(pPacket, s_joinFreeze.tick);
            netSendPacketAll(buffer, pPacket-buffer);
        }
    }

    // Every machine runs up to that tick, as the host does here, and all meet.
    int frozen(uint32_t)
    {
        if (!netJoinDrain(s_joinFreeze.tick))
            return -1;
        netWaitForEveryone(0);
        return NNB_FreezeReached(&s_joinFreeze, gNetFifoTail) && NNB_FreezeAllAnswered(&s_joinFreeze) ? 1 : -1;
    }

    // Who comes in (or nobody), then the state.
    int finish(int slot)
    {
        char buffer[16+sizeof(PROFILE)];

        // The player may have gone while we stopped. The others wait for an answer either way.
        bool bJoin = gNetPlayerPeer[slot] != NULL && s_joinState[slot] == kNetJoinReady;
        char *pPacket = buffer;
        PutPacketByte(pPacket, kNetPktJoinGo);
        PutPacketByte(pPacket, bJoin);
        PutPacketByte(pPacket, slot);
        PutPacketBuffer(pPacket, &s_joinProfile[slot], sizeof(PROFILE));
        netSendPacketAll(buffer, pPacket-buffer);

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
            PKT_JOINSTATE state;
            memset(&state, 0, sizeof(state));
            netJoinInfoFill(&state.info);
            state.nPlayer = slot;
            state.connecthead = connecthead;
            for (int i = 0; i < kMaxPlayers; i++)
                state.connectpoint2[i] = connectpoint2[i];
            state.numplayers = numplayers;
            state.nReadyCount = gPlayerReady[myconnectindex];
            state.nLevelStartCount = gLevelStartCount;
            state.wrandomseed = wrandomseed;
            state.qrandSeed = randSeed;
            dbRandomizerSeeds(state.randomizerSeeds, false);
            memcpy(state.chokeCounter, gChokeCounter, sizeof(state.chokeCounter));
            for (int i = 0; i < kMaxPlayers; i++)
                state.playerGone[i] = s_playerGone[i];
            memcpy(state.profileNet, gProfileNet, sizeof(state.profileNet));
            state.startGame = gPacketStartGame;
            state.nPlayerStateSize = playerNetStateSize();
            state.nDataSize = nDataSize;
            state.nDataCRC = Bcrc32(pData, nDataSize, 0);

            int32_t const nStateSize = sizeof(state) + state.nPlayerStateSize + nDataSize;
            char *const pState = (char *)Xmalloc(nStateSize);
            char *pOut = pState;
            memcpy(pOut, &state, sizeof(state));
            pOut += sizeof(state);
            playerNetStateWrite(pOut);
            pOut += state.nPlayerStateSize;
            memcpy(pOut, pData, nDataSize);
            LOG_F(INFO, "Blood net: sending the state of the match to player %d (%d bytes in %d pieces)", slot,
                  (int)nStateSize, (int)((nStateSize + kNetJoinChunk - 1) / kNetJoinChunk));

            // In pieces (glue/nnblatejoin.h), on the game channel as the packets
            // that follow it, so they stay behind it; never more than a window
            // of them waiting to be acknowledged.
            ENetPeer *const pPeer = gNetPlayerPeer[slot];
            uint8_t const head[2] = { (uint8_t)myconnectindex, (uint8_t)kNetPktJoinState };
            bool const bSent = NNB_ChunkSend(head, 2, pState, nStateSize, kNetJoinChunk,
                [pPeer](const uint8_t *pkt, int len) {
                    enet_peer_send(pPeer, BLOOD_ENET_GAME, enet_packet_create(const_cast<uint8_t *>(pkt), len, ENET_PACKET_FLAG_RELIABLE));
                },
                [pPeer] { return NNB_EnetDrainPeer(gNetENetServer, pPeer, kNetJoinWindow); });
            Xfree(pState);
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
            LOG_F(INFO, "Blood net: player %d (%s) is in the match after %d ms; %d players now", slot, gProfile[slot].name,
                  (int)(timerGetTicks() - s_joinStartTime), numplayers);
        }
        else
            LOG_F(INFO, "Blood net: player %d left while the match was stopped for it", slot);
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
        LOG_F(INFO, "Blood net: player %d (%s) joined the match; %d players now", s_goPlayer, gProfile[s_goPlayer].name, numplayers);
    }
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
    if (!gNetLateJoin)
        return;
    netLateJoinHost();
}

// The player who joins, once the state is here: check it and load it. False:
// it cannot be used, and we are not in a match.
static bool netLateJoinEnter(void)
{
    PKT_JOININFO info;
    netJoinInfoFill(&info);

    // The pieces, put together (netUpdate).
    const char *pIn = (const char *)s_joinStateIn.data;
    size_t const nLength = NNB_ChunkInSize(&s_joinStateIn);
    PKT_JOINSTATE state;
    const char *pzError = NULL;
    if (nLength < sizeof(state))
        pzError = "it is too short";
    else
    {
        memcpy(&state, pIn, sizeof(state));
        pIn += sizeof(state);
        state.info.zIniName[sizeof(state.info.zIniName)-1] = 0;
        if (memcmp(&state.info, &info, sizeof(info)))
            pzError = "the host runs a different build of the program, or another episode file";
        else if (state.nPlayerStateSize != playerNetStateSize() || state.nDataSize <= 0
                 || nLength != sizeof(state) + state.nPlayerStateSize + state.nDataSize)
            pzError = "its size is wrong";
        else if (state.nDataCRC != Bcrc32(pIn + state.nPlayerStateSize, state.nDataSize, 0))
            pzError = "its checksum is wrong";
        else if (state.nPlayer <= 0 || state.nPlayer >= kMaxPlayers || state.connecthead != 0)
            pzError = "its player list is wrong";
    }
    if (pzError)
    {
        LOG_F(ERROR, "Blood net: cannot use the state of the match the host sent: %s", pzError);
        NNB_ChunkInFree(&s_joinStateIn);
        netDeinitialize();
        netResetToSinglePlayer();
        return false;
    }

    // The players of the match, as every machine in it has them.
    myconnectindex = state.nPlayer;
    connecthead = state.connecthead;
    for (int i = 0; i < kMaxPlayers; i++)
        connectpoint2[i] = state.connectpoint2[i];
    gInitialNetPlayers = gNetPlayers = numplayers = state.numplayers;
    gViewIndex = myconnectindex;
    gMe = gView = &gPlayer[myconnectindex];
    gPacketStartGame = state.startGame;
    gGameOptions.nGameType = gPacketStartGame.gameType; // the saved game sets it again; until then this is no single-player game
    VanillaModeUpdate();

    LoadSave::LoadNetSnapshot(pIn + state.nPlayerStateSize, state.nDataSize);

    // What the simulation reads and the saved game does not hold.
    wrandomseed = state.wrandomseed;
    randSeed = state.qrandSeed;
    dbRandomizerSeeds(state.randomizerSeeds, true);
    memcpy(gChokeCounter, state.chokeCounter, sizeof(state.chokeCounter));
    memcpy(gProfileNet, state.profileNet, sizeof(state.profileNet));
    for (int i = 0; i < kMaxPlayers; i++) // a player lost just before we came: its last input is on the way, but it will never answer a wait
        if (state.playerGone[i])          // (the host may have told us of one lost since, with packet 249: keep that)
            s_playerGone[i] = true;
    playerNetStateRead(pIn);
    NNB_ChunkInFree(&s_joinStateIn);

    // The map as far as the host has seen it is not ours to know.
    memset(show2dsector, 0, sizeof(show2dsector));
    memset(show2dwall, 0, sizeof(show2dwall));
    memset(show2dsprite, 0, sizeof(show2dsprite));
    SetBitString(show2dsprite, gPlayer[myconnectindex].nSprite);

    // The others have counted their rounds of netWaitForEveryone() since the
    // match began, and are in a new one now: what came from them while we
    // waited here is on top of the host's count.
    for (int i = 0; i < kMaxPlayers; i++)
        gPlayerReady[i] += state.nReadyCount;
    gLevelStartCount = state.nLevelStartCount;

    gStartNewGame = 0;
    gGameMenuMgr.Deactivate();
    LOG_F(INFO, "Blood net: loaded the state of the match (%d bytes): level %s, %d players, we are player %d",
          state.nDataSize, gGameOptions.zLevelName, numplayers, myconnectindex);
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
            char *pPacket = buffer;
            PKT_JOININFO info;
            netJoinInfoFill(&info);
            PutPacketByte(pPacket, kNetPktJoinReady);
            PutPacketBuffer(pPacket, &info, sizeof(info));
            PutPacketBuffer(pPacket, &gProfile[myconnectindex], sizeof(PROFILE));
            netSendPacket(connecthead, buffer, pPacket-buffer);
            LOG_F(INFO, "Blood net: asked the host for the state of its match");
        }
        bool here() { return NNB_ChunkInComplete(&s_joinStateIn); }
        bool enter()
        {
            gNetJoining = false;
            return netLateJoinEnter();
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

#else
void netLateJoinUpdate(void) { }
bool netLateJoinClient(void) { return false; }
#endif

void netInitialize(bool bConsole)
{
    netDeinitialize();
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
    if (gNetMode == NETWORK_SERVER)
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
        gNetENetAddress.host = ENET_HOST_ANY;
        gNetENetAddress.port = gNetPort;
        gNetENetServer = enet_host_create(&gNetENetAddress, 8, BLOOD_ENET_CHANNEL_MAX, 0, 0);
        if (!gNetENetServer)
        {
            LOG_F(ERROR, "An error occurred while trying to create an ENet server host.");
            netDeinitialize();
            netResetToSinglePlayer();
            return;
        }
        enet_webnet_attach(gNetENetServer);   // NNBuild: players in web browsers (NETCODE.md §7d)

        numplayers = 1;
        // NNBuild: -server gives the player slots. A host that lets players into a
        // running match does not wait until they are all taken: --startnow waits
        // for nobody, --latejoin for one other player.
        gNetMaxPlayers = gNetPlayers;
        memset(s_joinState, 0, sizeof(s_joinState));
        memset(s_playerGone, 0, sizeof(s_playerGone));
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
                  gNetMaxPlayers, gNetPort, gNetStartNow ? ", and it starts without waiting for them" : "");
        // Wait for clients
        if (!bConsole)
        {
            char buffer[128];
            sprintf(buffer, "Waiting for players (%i\\%i)", numplayers, nWaitPlayers);
            viewLoadingScreen(gMenuPicnum, "Network Game", NULL, buffer);
            videoNextPage();
        }
        while (numplayers < nWaitPlayers)
        {
            handleevents();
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
            if (enet_host_check_events(gNetENetServer, &event) > 0)
            {
                switch (event.type)
                {
                case ENET_EVENT_TYPE_CONNECT:
                {
                    char ipaddr[32];

                    enet_address_get_host_ip(&event.peer->address, ipaddr, sizeof(ipaddr));
                    LOG_F(INFO, "Client connected: %s:%u", ipaddr, event.peer->address.port);
                    numplayers++;
                    netPeerSetTimeout(event.peer);
                    for (int i = 1; i < kMaxPlayers; i++)
                    {
                        if (gNetPlayerPeer[i] == NULL)
                        {
                            gNetPlayerPeer[i] = event.peer;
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
                    char ipaddr[32];

                    enet_address_get_host_ip(&event.peer->address, ipaddr, sizeof(ipaddr));
                    LOG_F(INFO, "Client disconnected: %s:%u", ipaddr, event.peer->address.port);
                    numplayers--;
                    for (int i = 1; i < kMaxPlayers; i++)
                    {
                        if (gNetPlayerPeer[i] == event.peer)
                        {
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
            LOG_F(INFO, "Blood net: starting with %d of %d players", numplayers, gNetMaxPlayers);

        dassert(numplayers >= 1);

        gInitialNetPlayers = gNetPlayers = numplayers;
        connecthead = 0;
        for (int i = 0; i < numplayers-1; i++)
            connectpoint2[i] = i+1;
        connectpoint2[numplayers-1] = -1;

        enet_host_service(gNetENetServer, NULL, 0);

        // Send connect info
        char *pPacket = packet;
        PutPacketByte(pPacket, BLOOD_SERVICE_CONNECTINFO);
        PKT_CONNECTINFO connectinfo;
        connectinfo.numplayers = numplayers;
        connectinfo.connecthead = connecthead;
        for (int i = 0; i < numplayers; i++)
            connectinfo.connectpoint2[i] = connectpoint2[i];
        PutPacketBuffer(pPacket, &connectinfo, sizeof(connectinfo));
        ENetPacket *pEPacket = enet_packet_create(packet, pPacket-packet, ENET_PACKET_FLAG_RELIABLE);
        enet_host_broadcast(gNetENetServer, BLOOD_ENET_SERVICE, pEPacket);
        //enet_packet_destroy(pEPacket);
        
        enet_host_service(gNetENetServer, NULL, 0);

        // Send id
        myconnectindex = 0;
        for (int i = 1; i < numplayers; i++)
        {
            if (!gNetPlayerPeer[i])
                continue;
            char *pPacket = packet;
            PutPacketByte(pPacket, BLOOD_SERVICE_CONNECTID);
            PutPacketByte(pPacket, i);
            ENetPacket *pEPacket = enet_packet_create(packet, pPacket-packet, ENET_PACKET_FLAG_RELIABLE);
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
        if (gNetPortLocal != -1)
        {
            gNetENetAddressLocal.host = ENET_HOST_ANY;
            gNetENetAddressLocal.port = gNetPortLocal;
            gNetENetClient = enet_host_create(&gNetENetAddressLocal, 1, BLOOD_ENET_CHANNEL_MAX, 0, 0);
        }
        else
            gNetENetClient = enet_host_create(NULL, 1, BLOOD_ENET_CHANNEL_MAX, 0, 0);
        enet_address_set_host(&gNetENetAddress, gNetAddress);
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
            if (enet_host_check_events(gNetENetClient, &event) > 0)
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
                        char *pPacket = (char*)event.packet->data;
                        switch (GetPacketByte(pPacket))
                        {
                        case BLOOD_SERVICE_CONNECTINFO:
                        {
                            PKT_CONNECTINFO *connectinfo = (PKT_CONNECTINFO*)pPacket;
                            gInitialNetPlayers = gNetPlayers = numplayers = connectinfo->numplayers;
                            connecthead = connectinfo->connecthead;
                            for (int i = 0; i < numplayers; i++)
                                connectpoint2[i] = connectinfo->connectpoint2[i];
                            //LOG_F(INFO, "BLOOD_SERVICE_CONNECTINFO");
                            break;
                        }
                        case BLOOD_SERVICE_CONNECTID:
                            dassert(numplayers > 1);
                            myconnectindex = GetPacketByte(pPacket);
                            bWaitServer = false;
                            //LOG_F(INFO, "BLOOD_SERVICE_CONNECTID");
                            break;
                        case BLOOD_SERVICE_LATEJOIN:
                            // NNBuild: the host's match is running. Until its state comes
                            // (netLateJoinClient) the host is the only player we talk to.
                            myconnectindex = ClipRange(GetPacketByte(pPacket), 1, kMaxPlayers-1);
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
                    else  // NNBuild: mid-game file transfer arrives on the GAME channel during join
                    {
                        const uint8_t *pkt = (const uint8_t *)event.packet->data + 1;  // skip prepended sender index
                        int const len = (int)event.packet->dataLength - 1;
                        if (len < 1) {}
                        else if (pkt[0] == NNB_FILE_HEADER) NNB_RecvFileHeader(&s_blRecv, pkt, len, "Blood");
                        else if (pkt[0] == NNB_FILE_CHUNK)  NNB_RecvFileChunk(&s_blRecv, pkt, len, "Blood");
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
#ifndef NETCODE_DISABLE
    gNetENetInit = false;
    if (gNetMode != NETWORK_NONE)
    {
        if (gNetENetServer)
        {
            netServerDisconnect();
            enet_webnet_detach();
            enet_host_destroy(gNetENetServer);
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
void netPostEPacket(ENetPacket *pEPacket)
{
    //static int number;
    //LOG_F(INFO, "netPostEPacket %i", number++);
    gNetPacketFifo[gNetPacketHead] = pEPacket;
    gNetPacketHead = (gNetPacketHead+1)%kENetFifoSize;
}
#endif

// --- NNBuild masterserver/lobby features, ported onto Blood ---------------
// Transport-independent (own UDP sockets), so they work with Blood's native enet
// netcode. The shared masterserver-client API + record + crc/byte helpers live in
// netshared.h; only Blood's thin glue is below. See source/sw for the SW port.
static char s_blMasterAddr[128] = "";  // masterserver used for -joinlobby / NAT punch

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
    // The shareware version names its art SHARE000.ART (tile.cpp); the full
    // game has TILES000.ART. Looked up once.
    static int shareware = -1;
    if (shareware < 0)
        shareware = !testkopen("TILES000.ART", 0) && testkopen("SHARE000.ART", 0);
    nnb_matchinfo_t m = {};
    m.edition = shareware ? "Blood Shareware" : "Blood";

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
    char map[24];
    Bstrncpyz(map, gGameOptions.zLevelName[0] ? gGameOptions.zLevelName : "Blood", sizeof(map));
    NNB_HostAdvertisePulse(gNetMode == NETWORK_SERVER,
                          gNetServerName[0] ? gNetServerName : szPlayerName[0] ? szPlayerName : "NNBuild Blood server",
                          gNetPort, numplayers, max(gNetMaxPlayers, gNetPlayers), map);
}

int Net_QueryLobby(const char *masterAddr) { NNB_SetLobbyGame("blood"); return NNB_QueryLobby(masterAddr, "Blood"); }  // -lobbylist (shared)

// -joinlobby <masteraddr>: query the masterserver, pick the first advertised
// server, split its ip:port into Blood's gNetAddress/gNetPort, and become a client.
// Client NAT hole-punch: ask the masterserver to punch a hole toward the server
// we are joining. The request must go out our GAME socket (enet's) so the master
// learns our real game endpoint - fire it via enet_socket_send on the client host.
void Net_ClientPunch(void)
{
    if (!s_blMasterAddr[0] || gNetMode != NETWORK_CLIENT || !gNetENetClient)
        return;
    char target[64]; Bsnprintf(target, sizeof(target), "%s:%d", gNetAddress, gNetPort);
    NNB_SendPunch(s_blMasterAddr, target, gNetENetClient->socket, "Blood");
}

int Net_JoinLobby(const char *masterAddr)
{
    Bstrncpyz(s_blMasterAddr, masterAddr, sizeof(s_blMasterAddr));  // remember for NAT punch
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
        while (enet_host_check_events(gNetENetServer, &event) > 0)
        {
            switch (event.type)
            {
            case ENET_EVENT_TYPE_CONNECT: // NNBuild: somebody connects after the host has stopped waiting for players
                netServerAcceptLate(event.peer);
                break;
            case ENET_EVENT_TYPE_DISCONNECT:
            case ENET_EVENT_TYPE_DISCONNECT_TIMEOUT: // NNBuild: this enet reports a silent peer with an event of its own
            {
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
                if (nFrom > 0)
                    NNB_SilenceHeard(&s_heard, nFrom, timerGetTicks());
            }
                switch (event.channelID)
                {
                case BLOOD_ENET_SERVICE:
                {
                    char *pPacket = (char*)event.packet->data;
                    if (GetPacketByte(pPacket) != BLOOD_SERVICE_SENDTOID)
                        ThrowError("Packet error\n");
                    int nDest = GetPacketByte(pPacket);
                    int nSource = GetPacketByte(pPacket);
                    int nSize = event.packet->dataLength-3;
                    if (gNetPlayerPeer[nDest] != NULL)
                    {
                        ENetPacket *pNetPacket = enet_packet_create(NULL, nSize + 1, ENET_PACKET_FLAG_RELIABLE);
                        char *pPBuffer = (char*)pNetPacket->data;
                        PutPacketByte(pPBuffer, nSource);
                        PutPacketBuffer(pPBuffer, pPacket, nSize);
                        enet_peer_send(gNetPlayerPeer[nDest], BLOOD_ENET_GAME, pNetPacket);
                        enet_host_service(gNetENetServer, NULL, 0);
                    }
                    enet_packet_destroy(event.packet);
                    break;
                }
                case BLOOD_ENET_GAME:
                    netPostEPacket(event.packet);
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
        while (enet_host_check_events(gNetENetClient, &event) > 0)
        {
            switch (event.type)
            {
            case ENET_EVENT_TYPE_DISCONNECT:
            case ENET_EVENT_TYPE_DISCONNECT_TIMEOUT: // NNBuild: this enet reports a silent host with an event of its own
                LOG_F(ERROR, "Lost connection to server%s", netByeText(event.type == ENET_EVENT_TYPE_DISCONNECT ? event.data : 0));
#ifdef __EMSCRIPTEN__
                netWebBackToMenu("Lost the connection to the server.");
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
                case BLOOD_ENET_GAME:
                {
                    // NNBuild: dispatch mid-game file-transfer packets immediately
                    // (they arrive during the join/sync wait, before netGetPackets runs).
                    // Skip the sender-index byte netSendPacket prepends; our command is next.
                    const uint8_t *pkt = (const uint8_t *)event.packet->data + 1;
                    if (event.packet->dataLength < 2)   enet_packet_destroy(event.packet);
                    else if (pkt[0] == NNB_FILE_HEADER) { NNB_RecvFileHeader(&s_blRecv, pkt, (int)event.packet->dataLength - 1, "Blood"); enet_packet_destroy(event.packet); }
                    else if (pkt[0] == NNB_FILE_CHUNK)  { NNB_RecvFileChunk(&s_blRecv, pkt, (int)event.packet->dataLength - 1, "Blood"); enet_packet_destroy(event.packet); }
                    else if (pkt[0] == kNetPktJoinState) // a piece of the state of the running match: put together here
                    {
                        if (gNetJoining)
                            NNB_ChunkIn(&s_joinStateIn, pkt + 1, (int)event.packet->dataLength - 2, kNetJoinChunk,
                                        kNetJoinMaxBytes / kNetJoinChunk);
                        enet_packet_destroy(event.packet);
                    }
                    else netPostEPacket(event.packet);
                    break;
                }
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
    char buffer[128];
    sprintf(buffer, "\r%s\r left the game with %d frags.", gProfile[nPlayer].name, gPlayer[nPlayer].fragCount);
    int nPalette = gColorMsg && !VanillaMode() ? playerColorPalMessage(gPlayer[nPlayer].teamId) : 0;
    viewSetMessageColor(buffer, 0, MESSAGE_PRIORITY_NORMAL, nPalette, 0);
    if (gGameStarted)
    {
        seqKill(3, gPlayer[nPlayer].pSprite->extra);
        actPostSprite(gPlayer[nPlayer].nSprite, kStatFree);
        if (nPlayer == gViewIndex)
            gViewIndex = myconnectindex;
        gView = &gPlayer[gViewIndex];
    }
    if (nPlayer == connecthead)
    {
        connecthead = connectpoint2[connecthead];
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
    LOG_F(INFO, "Blood net: player %d (%s) left the game; %d player(s) now", nPlayer, gProfile[nPlayer].name, numplayers);
    // NNBuild: a host that lets players into a running match stays a host when
    // it is alone, and goes on with the level until somebody comes.
    if (gNetPlayers <= 1 && !(gNetMode == NETWORK_SERVER && gNetLateJoin && nPlayer != myconnectindex))
    {
        netDeinitialize();
        netResetToSinglePlayer();
    }
}
