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

#define PACKET_TYPE_MASTER_TO_SLAVE                 0
#define PACKET_TYPE_SLAVE_TO_MASTER                 1
//#define PACKET_TYPE_PLAYER_NAME                     3
#define PACKET_TYPE_MESSAGE                         4
//#define PACKET_TYPE_GAME_INFO                       8
#define PACKET_TYPE_BROADCAST                       17
#define SERVER_GENERATED_BROADCAST                  18
#define PACKET_TYPE_PROXY                           19

#define PACKET_TYPE_NEW_GAME                        30
//#define PACKET_TYPE_NEW_LEVEL                       31
#define PACKET_TYPE_PLAYER_OPTIONS                  32
#define PACKET_TYPE_RTS                             33
#define PACKET_TYPE_DUMMY                           34
#define PACKET_TYPE_MENU_LEVEL_QUIT                 35
#define PACKET_TYPE_NAME_CHANGE                     36
#define PACKET_TYPE_VERSION                         38
#define PACKET_TYPE_FILE_HEADER                     40  // mid-game file transfer: begin (name/size/crc)
#define PACKET_TYPE_FILE_CHUNK                      41  // mid-game file transfer: a chunk
#define PACKET_TYPE_USER_MAP                        42  // host -> joiner: the user map the match is played on (or none)
#define PACKET_TYPE_LATEJOIN                        43  // entering a running match; second byte says what (latejoin.h)
#define PACKET_TYPE_SERVER_COMMAND                  44  // player -> host: a "!command" for the host's script (scripting.cpp)
#define PACKET_TYPE_SERVER_MESSAGE                  45  // host -> player: a line from the host's script, shown as "Server: ..."
#define PACKET_TYPE_PLAYER_SKIN                     46  // a player's display skin
#define PACKET_TYPE_RESYNC_ASK                      47  // state sync, player -> host: send me the state of the match (latejoin.cpp)
#define PACKET_TYPE_RESYNC_PIECE                    48  // state sync, host -> player: a piece of the state it takes in place
#define PACKET_TYPE_RESYNC_DONE                     49  // state sync, player -> host: took it (or could not)
#define PACKET_TYPE_SCORE_PING                      60  // scoreboard ping probe/echo (glue/nnbscore.h); not game state
#define PACKET_TYPE_SKIN_POLICY                     50  // host's custom player skin policy
#define PACKET_TYPE_RESUME                          51  // player -> host: input gap after a suspension

#define PACKET_TYPE_NULL_PACKET                     127
#define PACKET_TYPE_PLAYER_READY                    250
#define PACKET_TYPE_DONT_USE                        255  // old logoff

#define BIT_CODEC TRUE
#define SYNC_TEST TRUE
#define MAXSYNCBYTES 16

// The messages below are written with nnb_writer_t and read with
// nnb_reader_t (glue/nnbpacket.h), numbers little-endian, one after the other:
//
//   PROXY        [type][player 1] then the packet passed on. Slave->Master:
//                the player to send it to (255 = all); Master->Slave: the
//                player who sent it.
//   NEW_GAME     [type][startup ready barrier 1 (was unused)][auto aim 1][level 1][episode 1 (0)]
//                [skill 1][game type 1][hurt teammate 1][spawn markers 1]
//                [team play 1][kill limit 1][time limit 1][nuke 1]
//                [host spectates 1 (NNBuild: gNET.HostSpectates)]
//                [async 1 (NNBuild: gNET.Async)]
//   PLAYER_OPTIONS [type][auto run 1][colour 1][name 32]
//   NAME_CHANGE  [type][name 32]
//   RTS          [type][sound 1]
//   VERSION      [type][version 4]
//   MESSAGE      [type][text][0]
//   RESYNC_ASK   [type][why 1][tick 4][base 4]        (glue/nnbresync.h)
//   RESYNC_PIECE [type][id 1][piece 2][pieces 2][bytes 2][data]
//   RESYNC_DONE  [type][tick 4][at 4][ok 1]
#include "nnbpacket.h"
#define PACKET_PROXY_HEAD 2
#define PACKET_NAME_LEN   32

#include "nnblockstep.h"
#include "nnbasync.h"   // NNBuild: async netplay, the host never waits (every game)
extern nnb_lag_t g_lag;     // network.cpp: the lockstep loop's buffer and clock
extern SWBOOL PredictionOn;
extern PLAYER PredictPlayer;
extern PLAYERp ppp;
extern short predictangpos[MOVEFIFOSIZ];
extern SWBOOL Prediction;
extern short NumSyncBytes;

void InitPrediction(PLAYERp pp);
void PredictAdvance(void);
void PredictReset(void);
void PredictRestart(int tick);
void PredictStartAt(int tick);
void PredictKeep(int tick, SWBOOL ahead);   // the same when a state of the state stream was taken: the prediction goes on
unsigned int PredictCursor(void);
void CorrectPrediction(int actualfifoplc);
SWBOOL PredictionCanFollow(PLAYERp pp);
int PredictViewRatio(int ratio);
int32_t SW_LiveTurn(int32_t q16angvel);
void PredictMouseTurn(int32_t yaw, int32_t pitch);
struct nnb_contact_t SW_PlayerViewContact(int index);
void PredictViewGap(int &x, int &y, int &z, fix16_t &ang, fix16_t &horiz, int16_t &sect, int fromX, int fromY);
void PredictSmoothView(PLAYERp camerapp, int predratio, int gameratio, int *x, int *y, int *z);
void SimTickRan(void);
int SimSmoothRatio(void);
void PredictWeaponFrame(PLAYERp pp);
void PredictWeaponBob(struct PANEL_SPRITEstruct *psp, int *x, int *y);
// Around a load that takes the place of the game's state (latejoin.cpp):
// where each weapon on screen was drawn last stays with it.
void PredictWeaponsKeep(void);
void PredictWeaponsPut(void);
short PredictInventoryNum(PLAYERp pp, bool *browsing = nullptr);
int Net_PendingInventory(int &end, bool &scroll);
int PredictWeaponTraceId(struct PANEL_SPRITEstruct *psp);

// State sync (latejoin.cpp): the tick being run was run before and is run
// again from the host's state. It plays no sound and says nothing twice.
int SW_NetResyncRerun(void);

// Lag compensation (glue/nnbrewind.h, network.cpp): for the length of a
// player's shot that hits at once, the other players' sprites stand where
// that player saw them.
typedef struct { short spr, sect; int x, y, z; } sw_rewound_t;
void Net_RewindRecord(void);
int  Net_RewindOthers(PLAYERp pp, sw_rewound_t *out);
int  Net_RewindOthersAt(PLAYERp pp, int32_t tick, sw_rewound_t *out);   // ... where they were at the start of a tick

// The match run ahead (glue/nnbahead.h, net_ahead.cpp).
void SW_NetAheadInput(int pnum, SW_PACKET *out);
bool SW_AheadMoveThings(void);      // player.cpp: a tick of a run
extern int g_swSimDepth;            // player.cpp: inside a tick of the match or of a run
void Net_RewindBack(const sw_rewound_t *list, int n);
int  Net_RewindAge(PLAYERp pp);

//TENSW: safe packet senders
void netsendpacket(int ind, uint8_t* buf, int len);
void netbroadcastpacket(uint8_t* buf, int len);
int netgetpacket(int *ind, uint8_t* buf);

// NNBuild: ping of each slot and whether the host plays, for the scoreboard
// (glue/nnbscore.h). Kept apart from the game state.
int SW_ScorePing(int pnum);        // milliseconds, or -1 if unknown, -2 for a bot
SWBOOL SW_ScoreHostHeadless(void);
// Whether <pp> is a host that only watches (gNET.HostSpectates).
SWBOOL PlayerSpectates(struct PLAYERstruct *pp);


enum MultiGameTypes
{
    MULTI_GAME_NONE,
    MULTI_GAME_COMMBAT,
    MULTI_GAME_COMMBAT_NO_RESPAWN, // JUST a place holder for menus. DO NOT USE!!!
    MULTI_GAME_COOPERATIVE,
    MULTI_GAME_AI_BOTS
};

//extern int16_t MultiGameType;    // defaults to NONE

// global net vars
// not saved in .CFG file
// used for current game
typedef struct
{
    int32_t KillLimit;
    int32_t TimeLimit;
    int32_t TimeLimitClock;
    int16_t MultiGameType; // used to be a stand alone global
    SWBOOL TeamPlay;
    SWBOOL HurtTeammate;
    SWBOOL SpawnMarkers;
    SWBOOL AutoAim;
    SWBOOL NoRespawn; // for commbat type games
    SWBOOL Nuke;
    // NNBuild: the host only watches (a server with no window, --headless): its
    // player is in no one's way, can not be hurt and is not listed. Part of the
    // match's settings, so every machine knows it at the same time.
    SWBOOL HostSpectates;
    // NNBuild: async netplay (glue/nnbasync.h): the host never waits for a
    // player. The host's choice (g_swNetAsync, --lockstep turns it off), sent
    // with the rules; master/slave only.
    SWBOOL Async;
} gNET,*gNETp;

extern gNET gNet;
extern int g_swNetAsync;   // this computer's choice as a host (1 unless --lockstep)

typedef struct
{
    int Rules,
        Level,
        Enemy,
        Markers,
        Team,
        HurtTeam,
        Kill,
        Time,
        Color,
        Nuke;
} AUTO_NET, *AUTO_NETp;

extern AUTO_NET Auto;
extern SWBOOL AutoNet;
extern bool g_netWaitForNewGame;

bool getinput(SW_PACKET *loc, SWBOOL tied, int rows = 1);
void UpdateInputs(int rows);
void getpackets(void);
// Whose input the host's packets hold (see network.cpp).
void Net_StreamReset(void);
int  Net_InStream(int pnum);
void Net_MasterSendInputs(void);
void Net_SetAdvertise(const char *addr);  // NNBuild masterserver/lobby advertise
void Net_HostAdvertise(void);
void Net_SetPunchTarget(const char *addr);  // client NAT-punch: server to reach
void Net_SetMasterAddr(const char *addr);   // client NAT-punch: masterserver addr
void Net_ClientPunchAttempt(void);
int  Net_QueryLobby(const char *masterAddr); // client: fetch+log masterserver server list

// In-menu server browser (menus.cpp) support.
// addr is the server's IPv4 address and addr6 its IPv6 address; either may be "".
struct sw_lobby_server { char addr[128]; char addr6[128]; char name[32]; char map[24]; int players, maxplayers; char info[480]; };
// A listed server's ping in ms (-1 while it is asked, -2 no answer), and its
// details in words (masterserver.h, Masterserver_DescribeMatch and _Info).
int   Net_LobbyPing(const struct sw_lobby_server *server);
const char *Net_LobbyDescribe(const struct sw_lobby_server *server, int line, char *out, int outsize);
const char *Net_LobbyInfo(const struct sw_lobby_server *server, const char *key, char *out, int outsize);
int   Net_QueryLobbyList(const char *masterAddr, struct sw_lobby_server *out, int maxout);
// The same without waiting: Begin starts asking (0 when that is not possible),
// Poll returns 1 once *count holds the number of servers written to out (-1: no answer).
int   Net_QueryLobbyListBegin(const char *masterAddr);
int   Net_QueryLobbyListPoll(struct sw_lobby_server *out, int maxout, int *count);
const char *Net_GetMasterAddr(void);          // masterserver for the browser (-masteraddr, else default)
bool SW_DownloadProgress(char *out, size_t capacity);
char const *SW_DrawNetworkMapStatus(int level, int y = 170, const char *status = nullptr);
void SW_ClearNetworkUserMap();
void SW_StartHostLevel(int level);
void SW_JoinFailed(char const *reason);
bool Net_JoinServerBrowser(const char *serverAddr);
bool SW_HostFromMenu(int port);
void SW_CaptureMenuLaunch(int argc, char const * const *argv);

// Reaching a server picked in the browser. Its IPv4 and IPv6 address are asked
// at the same time and the one that works is joined, IPv6 preferred; nothing
// here waits. See Masterserver_JoinBegin in masterserver.h, whose msjoin_t this
// mirrors field for field.
enum { SWJOIN_IDLE = 0, SWJOIN_TRYING, SWJOIN_CONNECTED, SWJOIN_FAILED, SWJOIN_FULL };
struct sw_join_status
{
    int32_t state;
    int32_t have4, have6;
    int32_t ok4, ok6;
    int32_t ms4, ms6;
    int32_t elapsedMs;
    int32_t graceLeftMs;
    int32_t lobbyRequests;
    char    addr4[128], addr6[128];
    char    chosen[128];
};
int   Net_BrowserJoinBegin(const struct sw_lobby_server *server);  // 0: cannot ask first here
int   Net_BrowserJoinPoll(struct sw_join_status *status);          // returns SWJOIN_*
void  Net_BrowserJoinCancel(void);
void Net_SetAutoJoin(const char *masterAddr); // -joinlobby: query+join first server
int  Net_ResolveAutoJoin(void);               // returns 1 + fills s_autoJoinServer if a server was picked
void Net_AddNetFile(const char *path);        // host: offer this file to joiners (-netfile)
void SW_WaitForGameFiles();
bool SW_SendingGameFiles(int slot);
void Net_SendGameFiles(int slot);             // host: stream all offered files + usermap to joiners
bool SW_SetPlayerName(const char *name);
void InitNetVars(void);
void InitTimingVars(void);
void PauseAction(void);
void ResumeAction(void);
void ErrorCorrectionQuit(void);
void Connect(void);
void waitforeverybody(bool endOfRound = false);
SWBOOL MenuCommPlayerQuit(short quit_player);
void SendVersion(int version);
void InitNetPlayerOptions(void);
void SW_SendPlayerOptions(void);
void CheckVersion(int GameVersion);
void SW_SendMessage(short pnum,const char *text);
void PauseGame(void);
void ResumeGame(void);
