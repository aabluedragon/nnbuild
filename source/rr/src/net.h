//-------------------------------------------------------------------------
/*
Copyright (C) 2010 EDuke32 developers and contributors

This file is part of EDuke32.

EDuke32 is free software; you can redistribute it and/or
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

#ifndef netplay_h_
#define netplay_h_

#ifdef _WIN32
// include this before enet does
# define NEED_WINSOCK2_H
# include "windows_inc.h"
#endif

#include "enet.h"
#include "enet_webnet.h"   // players in web browsers join through the same socket
#include "nnbslots.h"
#include "nnbpacket.h"     // NNBuild: every message is written and read with this (glue/nnbpacket.h)

// net packet specification/compatibility version
// 2: NNBuild, joining a running match (larger sync records, the players of a
//    new game named in its packet, a player's settings in the first packet)
// 13 uses 32-bit rosters and allows all sixteen places on a headless server.
#define NETVERSION   13   // 3: the shared file transfer (glue/nnbxfer.h); 4: the state of a running match in pieces;
                          // 5: that state in the container every game shares (glue/nnbstate.h), messages by glue/nnbpacket.h
                          // 6: whether the host only watches, in the new game and in that state (g_netHostSpectates)
                          // 7: async netplay (glue/nnbasync.h): the host's choice in the new game and that state
                          // 8: state sync (glue/nnbresync.h): three packets, and section MORE in that state
                          // 9: the state stream (glue/nnbstream.h): the host sends that state all the time, its keys in
                          //    the pieces of a state sync message and the rest on a channel of its own (CHAN_STREAM)
                          // 10: lag compensation (glue/nnbrewind.h): an input says how old the view was it was made in,
                          //    one more part of an input as it travels (Net_InputChanges, flag 512)
                          // 11: dedicated hosts have a network slot without a player sprite
                          // 12: --zeroping's projectiles and environment (glue/nnbzpfields.h): the host's choice in
                          //    every input (the high half of the byte of lag compensation), and a projectile moved
                          //    on by the shooter's lag on every machine

extern ENetHost       *g_netClient;
extern ENetHost       *g_netServer;
extern ENetPeer       *g_netClientPeer;
extern char           g_netPassword[32];
extern int32_t        g_netDisconnect;
extern int32_t        g_netPlayersWaiting;
extern int32_t        g_netStartNow;         // dedicated: auto-launch when lobby is full enough (default on for headless)
extern int32_t        g_netStartNowPlayers;  // players to wait for before auto-start (default 2)
extern int32_t        g_netWait;             // -wait: hold a dedicated server in the lobby instead of auto-starting
extern int32_t        g_netLateJoin;         // --latejoin: players can join while the match is running
extern int32_t        g_netMatchRunning;     // a match was started and this machine has not left it
extern enet_uint16    g_netPort;
#ifndef NETCODE_DISABLE
extern int32_t        g_networkMode;
#else
#define g_networkMode 0
#endif
extern int32_t        g_netIndex;
// NNBuild: for the player list (Show_Scoreboard): each player's ping as the
// host measures it (-1 if not known), and whether the host plays.
int32_t RR_ScorePing(int32_t playerNum);
int32_t RR_ScoreHostHeadless(void);
// NNBuild: the host has no window (--headless, a dedicated server) and only
// watches. The host says so in the new game (newgame_t.hostspectates), and a
// player who joins a running match finds it in the state of the match, so
// every machine has the same value. Its player is then not in the world
// (P_Spectates, player.cpp).
extern int32_t        g_netHostSpectates;
extern int32_t        lastsectupdate[MAXSECTORS];
extern int32_t        lastupdate[MAXSPRITES];
extern int32_t        lastwallupdate[MAXWALLS];
extern int16_t		  g_netStatnums[];

#define NET_REVISIONS 64

enum netchan_t
{
    CHAN_REROUTE,
    CHAN_GAME,
    //CHAN_MOVE,      // unreliable movement packets
    CHAN_GAMESTATE, // gamestate changes... frags, respawns, player names, etc
    CHAN_CHAT,      // chat and RTS
    //CHAN_MISC,      // whatever else
    // NNBuild: the state stream (glue/nnbstream.h), host to player only: what
    // changed in the state of the match, in packets that go once and may get
    // lost (ENET_PACKET_FLAG_UNSEQUENCED). Not kept in order and not held
    // back by a packet of another channel that waits to be acknowledged.
    CHAN_STREAM,
    CHAN_KEYS,     // Reliable stream baselines independent of tick inputs.
    CHAN_FILES,    // Negotiated client replies to content offers.
    CHAN_MAX
};

enum ServicePacket_t
{
    SERVICEPACKET_TYPE_SENDTOID,
};

enum DukePacket_t
{
    PACKET_TYPE_MASTER_TO_SLAVE,
    PACKET_TYPE_SLAVE_TO_MASTER,
    PACKET_TYPE_BROADCAST,
    SERVER_GENERATED_BROADCAST,
    //PACKET_TYPE_VERSION,

    /* don't change anything above this line */

    //PACKET_TYPE_MESSAGE,
    //
    //PACKET_TYPE_NEW_GAME,
    //PACKET_TYPE_RTS,
    //PACKET_TYPE_MENU_LEVEL_QUIT,
    //PACKET_TYPE_WEAPON_CHOICE,
    //PACKET_TYPE_PLAYER_OPTIONS,
    //PACKET_TYPE_PLAYER_NAME,
    //PACKET_TYPE_INIT_SETTINGS,
    //
    //PACKET_TYPE_USER_MAP,
    //
    //PACKET_TYPE_MAP_VOTE,
    //PACKET_TYPE_MAP_VOTE_INITIATE,
    //PACKET_TYPE_MAP_VOTE_CANCEL,
    //
    //PACKET_TYPE_LOAD_GAME,
    PACKET_TYPE_NULL_PACKET,
    PACKET_TYPE_PLAYER_READY,
    //PACKET_TYPE_FRAGLIMIT_CHANGED,
    //PACKET_TYPE_EOL,
    //PACKET_TYPE_QUIT = 255, // should match mmulti I think


    //PACKET_MASTER_TO_SLAVE,
    //PACKET_SLAVE_TO_MASTER,

    PACKET_NUM_PLAYERS,
    PACKET_PLAYER_INDEX,
    PACKET_PLAYER_DISCONNECTED,
    //PACKET_PLAYER_SPAWN,
    //PACKET_FRAG,
    PACKET_ACK,
    PACKET_AUTH,
    //PACKET_PLAYER_PING,
    //PACKET_PLAYER_READY,
    //PACKET_MAP_STREAM,

    // any packet with an ID higher than PACKET_BROADCAST is rebroadcast by server
    // so hacked clients can't create fake server packets and get the server to
    // send them to everyone
    // newer versions of the netcode also make this determination based on which
    // channel the packet was broadcast on

    PACKET_BROADCAST,
    PACKET_NEW_GAME,
    PACKET_RTS,
    PACKET_CLIENT_INFO,
    PACKET_MESSAGE,
    PACKET_USER_MAP,

    PACKET_MAP_VOTE,
    PACKET_MAP_VOTE_INITIATE,
    PACKET_MAP_VOTE_CANCEL,

    // NNBuild: joining a running match. Only the host sends these.
    PACKET_LATEJOIN_WAIT,   // to the joining player: a match is running, wait for its state
    PACKET_LATEJOIN_STATE,  // to the joining player: the state of the match, a saved game
    PACKET_LATEJOIN_GO,     // to everyone: the player enters the match now

    // NNBuild: server scripts (--js; scripting.cpp). Never passed on by the host.
    PACKET_SERVER_COMMAND,  // player -> host: a "!command" for the host's script
    PACKET_SERVER_MESSAGE,  // host -> player: a line of the host's script, shown as "Server: ..."
    PACKET_SCORE_PING,      // NNBuild: host -> everyone: the players' pings, for the player list (not game state)

    // NNBuild: state sync (glue/nnbresync.h). On the channel of the inputs,
    // between one player and the host; never passed on.
    PACKET_RESYNC_ASK,      // player -> host: send me the state of the match
    PACKET_RESYNC_STATE,    // host -> player: a piece of the state it takes in place
    PACKET_RESYNC_DONE,     // player -> host: took it (or could not), and the tick it plays on from
    PACKET_INPUT_RESUME,    // player -> host: input gap after a suspension
};

enum netdisconnect_t
{
    DISC_BAD_PASSWORD = 1,
    DISC_GAME_STARTED,
    DISC_VERSION_MISMATCH,
    DISC_INVALID,
    DISC_SERVER_QUIT,
    DISC_SERVER_FULL,
    DISC_KICKED,
    DISC_BANNED,
    DISC_STATE_FAILED,
    DISC_FILES_FAILED
};

enum netmode_t
{
    NET_CLIENT = 0,
    NET_SERVER,
    //NET_DEDICATED_CLIENT, // client on dedicated server
    //NET_DEDICATED_SERVER
};

#define MAXSYNCBYTES 16
#define SYNCFIFOSIZ 1024

// TENSW: on really bad network connections, the sync FIFO queue can overflow if it is the
// same size as the move fifo.
#if MOVEFIFOSIZ >= SYNCFIFOSIZ
#error "MOVEFIFOSIZ is greater than or equal to SYNCFIFOSIZ!"
#endif

#include "nnbsynccheck.h"
#include "nnbpredict.h"
#include "nnbasync.h"       // NNBuild: async netplay, the host never waits (every game)
#include "nnblockstep.h"
extern nnb_synccheck_t g_rrSync;
extern nnb_predict_t g_rrPredict;
extern nnb_lag_t g_lag;
extern char g_szfirstSyncMsg[MAXSYNCBYTES][60];

extern int g_numSyncBytes;
extern int g_foundSyncError;

#pragma pack(push,1)
typedef struct
{
    int8_t header;
    int8_t connection;
    int8_t level_number;
    int8_t volume_number;
    int8_t player_skill;
    int8_t monsters_off;
    int8_t respawn_monsters;
    int8_t respawn_items;
    int8_t respawn_inventory;
    int8_t marker;
    int8_t ffire;
    int8_t noexits;
    int8_t coop;
    uint32_t roster;     // NNBuild: the slots of the players in this game, one bit each
    int8_t hostspectates;  // NNBuild: the host has no window and only watches (g_netHostSpectates)
    int8_t async;          // NNBuild: async netplay (g_netAsyncMode, glue/nnbasync.h)
} newgame_t;
#pragma pack(pop)

extern newgame_t pendingnewgame;

// NNBuild: async netplay (glue/nnbasync.h), the default; --lockstep turns it
// off on the host, and the players take the host's choice (newgame_t.async).
extern int32_t g_netAsyncMode;

#ifndef NETCODE_DISABLE

// Sync
void initsynccrc(void);
char Net_PlayerSync(void);
char Net_PlayerSync2(void);
char Net_ActorSync(void);
char Net_WeaponSync(void);
char Net_MapSync(void);
char Net_RandomSync(void);
void Net_GetSyncStat(void);
void Net_DisplaySyncMsg(void);


// Connect/Disconnect
void Net_MenuRefresh();
int Net_MenuPoll(bool &failed);
const char *Net_MenuServer(int row, bool address);
bool    Net_OpenListenServer();
void    Net_Connect(const char *srvaddr);
void    Net_Disconnect(void);
void    Net_ReceiveDisconnect(ENetEvent *event);

// NNBuild masterserver/lobby features (see net.cpp)
void    Net_SetAdvertise(const char *addr);
void    Net_HostAdvertise(void);
int     Net_QueryLobby(const char *masterAddr);
void    Net_ClientPunch(void);
int     Net_JoinLobby(const char *masterAddr);

// NNBuild lobby and late-join file transfer
void    Net_AddNetFile(const char *path);
void    Net_SendGameFiles(ENetPeer *peer);
bool    Net_LobbyFilesPending();

// NNBuild: connecting after start-up, leaving and joining a running match
void    Net_ConnectLater(const char *srvaddr);
bool    Net_HasPendingConnection(void);
void    Net_StartupDone(void);
void    Net_CheckLateJoin(void);
void    Net_LateJoinBeforeTick(void);  // right before every tick: a newcomer the match takes in without stopping
int     Net_PlayerLeaves(int playerNum);
void    Net_SetPatience(int loading);

// NNBuild: state sync (glue/nnbresync.h): the host's state of the match is the truth.
void    Net_ResyncService(void);     // between two ticks, every frame of a match (a player: before every tick too): the host's and the player's steps
void    Net_ResyncBeforeTick(void);  // before every tick
bool    Net_StreamTick(void);        // a player, before every tick: takes the host's state of that tick (the state stream); true: one was taken
void    Net_StreamAfterTick(void);   // the host, after every tick: the state goes to the players when one is due
// NNBuild: lag compensation (glue/nnbrewind.h, net.cpp): a shot that hits at once is tried against what the shooter saw.
struct net_rewound_t { int16_t spr, sect; vec3_t pos; };
void    Net_RewindRecord(void);      // at the start of every tick: where everybody is
int     Net_RewindAge(int playerNum);   // how many ticks old the view was that the player's input of this tick was made in
int     Net_RewindOthers(int playerNum, net_rewound_t *out);   // the player shoots: the others go where it saw them
int     Net_RewindOthersAt(int playerNum, int32_t tick, net_rewound_t *out);   // ... where they were at the start of a tick
// NNBuild: the match run ahead (zero ping, glue/nnbahead.h, net_ahead.cpp).
extern int g_nnbAhead;          // 1: a run with this player's inputs, 2: one without (mmulti.cpp)
bool    Net_AheadSave(void);         // the match's state kept
bool    Net_AheadRestore(void);      // ... and taken back in place
void    Net_AheadFrame(bool beforeDraw = false);
void    Net_AheadAfterPicture(void); // right after it
void    Net_AheadQuoteOver(int32_t *fta, int32_t *ftq);   // the message the display shows
int Net_AheadCamera(int match);   // net_ahead.cpp: the camera this player's view is drawn from (zero ping)
bool Net_AheadDoorPosition(vec3_t &pos, int16_t &sect);
bool    G_AheadTick(void);           // one of the game's ticks, as a run has it (game.cpp)
extern int g_nnbSimDepth;            // >0 while a tick of the match runs (game.cpp)
#define NET_ZPMATCH_SHIFT 4                  // (where in its byte of lag compensation)
void    Net_RewindBack(net_rewound_t const *list, int n);      // and back, right after the shot
void    Net_ResyncTestSlowTick(void);   // after every tick a player runs: a test's computer too slow for the match
bool    Net_AsyncPlayer(void);       // a player of an async match (not its host)
bool    Net_JoiningView(void);
bool    Net_ResyncQuiet(void);       // player: a tick is run again after a state was taken (no sound, nothing said)
bool    Net_ResyncApplies(void);     // the match has a host whose state repairs a player's

// Packet Handlers
#endif
void    Net_ClearFIFO(void);
void    Net_GetInput(int rows);
void    Net_GetPackets(void);
#ifndef NETCODE_DISABLE
void    Net_SendPacket(int32_t dest, uint8_t* pbuf, int32_t packbufleng);
// NNBuild: server scripts (scripting.cpp).
#define NET_SCRIPT_TEXT_MAX 200
void    Net_SendServerText(int32_t dest, int32_t command, const char *text);  // a "!command" to the host, or the host's answer
void Net_ServerChangeUserMap(const char *filename);
void    Net_ListServerPlayers();
void    Net_ServerChangeLevel(int32_t volume, int32_t level);                 // host: every player starts this level
void    RR_ScriptPacket(int32_t from, int32_t command, const char *text);     // scripting.cpp: one of those arrived
int     RR_ScriptChatCommand(const char *text);                               // scripting.cpp: a typed line for the script?
void    RR_ScriptInit(void);
void    Net_HandleServerPackets(void);
void    Net_HandleClientPackets(void);
void    Net_ParseClientPacket(ENetEvent *event);
void    Net_ParseServerPacket(ENetEvent *event);
void    Net_ParsePacketCommon(uint8_t *pbuf, int32_t packbufleng, int32_t serverpacketp);

void    Net_SendAcknowledge(ENetPeer *client);
void    Net_ReceiveAcknowledge(uint8_t *pbuf, int32_t packbufleng);

void    Net_SendChallenge();
void    Net_ReceiveChallenge(uint8_t *pbuf, int32_t packbufleng, ENetEvent *event);

void    Net_SendNewPlayer(int32_t newplayerindex);
void    Net_ReceiveNewPlayer(uint8_t *pbuf, int32_t packbufleng);

void    Net_SendPlayerIndex(int32_t index, ENetPeer *peer);
void    Net_ReceivePlayerIndex(uint8_t *pbuf, int32_t packbufleng);

void    Net_SendClientInfo(void);
void    Net_ReceiveClientInfo(uint8_t *pbuf, int32_t packbufleng, int32_t fromserver);

void    Net_SendUserMapName(void);
void    Net_ReceiveUserMapName(uint8_t *pbuf, int32_t packbufleng);

//netmapstate_t *Net_GetRevision(uint8_t revision, uint8_t cancreate);

//void    Net_SendMapUpdate(void);
//void    Net_ReceiveMapUpdate(ENetEvent *event);

//void    Net_FillMapDiff(uint32_t fromRevision, uint32_t toRevision);
//void	Net_SaveMapState(netmapstate_t *save);
//void    Net_RestoreMapState();

//void    Net_CopyToNet(int32_t i, netactor_t *netactor);
//void    Net_CopyFromNet(int32_t i, netactor_t *netactor);
//int32_t Net_ActorsAreDifferent(netactor_t *actor1, netactor_t *actor2);
//int32_t Net_IsRelevantSprite(int32_t i);
//int32_t Net_IsRelevantStat(int32_t stat);
//int32_t Net_InsertSprite(int32_t sect, int32_t stat);
//void    Net_DeleteSprite(int32_t spritenum);

//void    Net_FillPlayerUpdate(playerupdate_t *update, int32_t player);
//void    Net_ExtractPlayerUpdate(playerupdate_t *update, int32_t type);

void    Net_SendServerUpdates(void);
void    Net_ReceiveServerUpdate(ENetEvent *event);

void    Net_SendClientUpdate(void);
void    Net_ReceiveClientUpdate(ENetEvent *event);

void    Net_BeginMessage(void);
void    Net_SendMessage(void);
void    Net_ReceiveMessage(uint8_t *pbuf, int32_t packbufleng);

void    Net_StartNewGame();
void    Net_NotifyNewGame();
void    Net_SendNewGame(int32_t frommenu, ENetPeer *peer);
void    Net_ReceiveNewGame(ENetEvent* event);

void    Net_FillNewGame(newgame_t *newgame, int32_t frommenu);
void    Net_ExtractNewGame(newgame_t *newgame, int32_t menuonly);

void    Net_SendMapVoteInitiate(void);
void    Net_ReceiveMapVoteInitiate(uint8_t *pbuf, int32_t packbufleng);

void    Net_SendMapVote(int32_t votefor);
void    Net_ReceiveMapVote(uint8_t *pbuf, int32_t packbufleng);
void    Net_CheckForEnoughVotes();

void    Net_SendMapVoteCancel(int32_t failed);
void    Net_ReceiveMapVoteCancel(uint8_t *pbuf, int32_t packbufleng);

//////////

void    Net_ResetPrediction(void);
void    Net_DoPrediction(void);
void    Net_CorrectPrediction(void);
fix16_t Net_InputHeading(void);
int Net_CameraRatio(int ratio);
struct nnb_contact_t G_RRPlayerViewContact(int index);
void Net_EaseCamera(vec3_t *pos, int ratio, fix16_t &ang, fix16_t &horiz, int16_t &sect);
int     Net_PredictedWalkBob(int player, int ratio);
int     Net_PredictedWeaponSway(int player);
void    Net_SpawnPlayer(int32_t player);
void    Net_SyncPlayer(ENetEvent *event);
void    Net_WaitForEverybody(bool changingLevel = false);
void    Net_Update(void);
void    Net_PostPacket(ENetPacket *packet);
void    faketimerhandler(void);

#else

/* NETCODE_ENABLE is not defined */

// Connect/Disconnect
#define Net_MenuRefresh() ((void)0)
#define Net_MenuPoll(failed) (-1)
#define Net_MenuServer(...) ""
#define Net_ServerChangeUserMap(...) ((void)0)
#define Net_OpenListenServer() false
#define Net_Connect(...) ((void)0)
#define Net_Disconnect(...) ((void)0)
#define Net_ReceiveDisconnect(...) ((void)0)

// Packet Handlers
#define Net_HandleServerPackets(...) ((void)0)
#define Net_HandleClientPackets(...) ((void)0)
#define Net_ParseClientPacket(...) ((void)0)
#define Net_ParseServerPacket(...) ((void)0)
#define Net_ParsePacketCommon(...) ((void)0)

#define Net_SendAcknowledge(...) ((void)0)
#define Net_ReceiveAcknowledge(...) ((void)0)

#define Net_SendChallenge(...) ((void)0)
#define Net_ReceiveChallenge(...) ((void)0)

#define Net_SendNewPlayer(...) ((void)0)
#define Net_ReceiveNewPlayer(...) ((void)0)

#define Net_SendPlayerIndex(...) ((void)0)
#define Net_ReceivePlayerIndex(...) ((void)0)

#define Net_SendClientInfo(...) ((void)0)
#define Net_ReceiveClientInfo(...) ((void)0)

#define Net_SendUserMapName(...) ((void)0)
#define Net_LobbyFilesPending() false
#define Net_ReceiveUserMapName(...) ((void)0)

#define Net_SendClientSync(...) ((void)0)
#define Net_ReceiveClientSync(...) ((void)0)

#define Net_SendMapUpdate(...) ((void)0)
#define Net_ReceiveMapUpdate(...) ((void)0)

#define Net_FillPlayerUpdate(...) ((void)0)
#define Net_ExtractPlayerUpdate(...) ((void)0)

#define Net_SendServerUpdates(...) ((void)0)
#define Net_ReceiveServerUpdate(...) ((void)0)

#define Net_SendClientUpdate(...) ((void)0)
#define Net_ReceiveClientUpdate(...) ((void)0)

#define Net_BeginMessage(...) ((void)0)
#define Net_SendMessage(...) ((void)0)
#define Net_ReceiveMessage(...) ((void)0)

#define Net_StartNewGame(...) ((void)0)
#define Net_SendNewGame(...) ((void)0)
#define Net_ReceiveNewGame(...) ((void)0)

#define Net_FillNewGame(...) ((void)0)
#define Net_ExtractNewGame(...) ((void)0)

#define Net_SendMapVoteInitiate(...) ((void)0)
#define Net_ReceiveMapVoteInitiate(...) ((void)0)

#define Net_SendMapVote(...) ((void)0)
#define Net_ReceiveMapVote(...) ((void)0)
#define Net_CheckForEnoughVotes(...) ((void)0)

#define Net_SendMapVoteCancel(...) ((void)0)
#define Net_ReceiveMapVoteCancel(...) ((void)0)

//////////

#define Net_ResetPrediction(...) ((void)0)
#define Net_DoPrediction(...) ((void)0)
#define Net_CorrectPrediction(...) ((void)0)
#define Net_InputHeading() (myang)
#define Net_CameraRatio(r) (r)
#define Net_EaseCamera(...) ((void)0)
#define Net_PredictedWalkBob(player, ratio) (g_player[player].ps->opyoff + mulscale16(g_player[player].ps->pyoff - g_player[player].ps->opyoff, ratio))
#define Net_PredictedWeaponSway(player) (g_player[player].ps->weapon_sway)
#define Net_RestoreMapState(...) ((void)0)
#define Net_SyncPlayer(...) ((void)0)
#define Net_WaitForServer(...) ((void)0)

#define Net_ActorsAreDifferent(...) 0
#define Net_IsRelevantSprite(...) 0
#define Net_IsRelevantStat(...) 0
#define Net_InsertSprite(...) 0
#define Net_DeleteSprite(...) ((void)0)

#define Net_NotifyNewGame(...) ((void)0)

#define Net_WaitForEverybody(...) ((void)0)
#define Net_ConnectLater(...) ((void)0)
#define Net_HasPendingConnection() false
#define Net_StartupDone(...) ((void)0)
#define Net_CheckLateJoin(...) ((void)0)
#define Net_LateJoinBeforeTick(...) ((void)0)
#define Net_PlayerLeaves(...) 0
#define Net_SetPatience(...) ((void)0)
#define Net_ResyncService(...) ((void)0)
#define Net_ResyncBeforeTick(...) ((void)0)
#define Net_StreamTick(...) false
#define Net_StreamAfterTick(...) ((void)0)
struct net_rewound_t { int16_t spr, sect; vec3_t pos; };
#define Net_RewindRecord(...) ((void)0)
#define Net_RewindAge(...) 0
#define Net_RewindOthers(...) 0
#define Net_RewindBack(...) ((void)0)
#define Net_ResyncTestSlowTick(...) ((void)0)
#define Net_ResyncQuiet(...) false
#define Net_AsyncPlayer(...) false
#define Net_JoiningView(...) false
#define Net_ResyncApplies(...) false
#define initsynccrc(...) ((void)0)
#define Net_GetSyncStat(...) ((void)0)
#define Net_DisplaySyncMsg(...) ((void)0)
#define Net_ClearFIFO(...) ((void)0)
#define Net_GetInput(...) ((void)0)

#endif

#endif // netplay_h_
