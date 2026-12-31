#ifndef OLDNET_H
#define OLDNET_H

#include "build.h"
#include "player.h"
#include "sync.h"
#include "../../glue/nnbdefaults.h"

#ifdef OLDNET_CPP_
#define OLDNET_EXTERN
#else
#define OLDNET_EXTERN extern
#endif

#define INPUTFIFO_CURTICK (movefifoplc & (MOVEFIFOSIZ - 1))
#define INPUTFIFO_LASTTICK ((movefifoplc - 1) & (MOVEFIFOSIZ - 1))

struct votedata_t
{
    int32_t dmflags;
    int8_t starter = -1, level = -1, episode = -1;
    int8_t yes_votes;
    int8_t gametype, skill;
};
OLDNET_EXTERN votedata_t vote;

extern int quittimer;
extern int lastpackettime;
#include "nnblockstep.h"
extern nnb_lag_t g_lag;

extern int movefifosendplc;
extern int movefifoplc;

OLDNET_EXTERN input_t netInput;

OLDNET_EXTERN bool oldnet_gotinitialsettings; // True if we got PACKET_TYPE_INIT_SETTINGS from the host.

//OLDNET_EXTERN PredictBackup_t predictBackup[MOVEFIFOSIZ];

enum DukePacket_t
{
    PACKET_TYPE_MASTER_TO_SLAVE,
    PACKET_TYPE_SLAVE_TO_MASTER,
    PACKET_TYPE_BROADCAST,
    SERVER_GENERATED_BROADCAST,
    PACKET_TYPE_VERSION,

    /* don't change anything above this line */

    PACKET_TYPE_MESSAGE,

    PACKET_TYPE_NEW_GAME,
    PACKET_TYPE_RTS,
    PACKET_TYPE_MENU_LEVEL_QUIT,
    PACKET_TYPE_WEAPON_CHOICE,
    PACKET_TYPE_PLAYER_OPTIONS,
    PACKET_TYPE_PLAYER_NAME,
    PACKET_TYPE_INIT_SETTINGS,

    PACKET_TYPE_USER_MAP,

    PACKET_TYPE_MAP_VOTE,
    PACKET_TYPE_MAP_VOTE_INITIATE,
    PACKET_TYPE_MAP_VOTE_CANCEL,

    PACKET_TYPE_LOAD_GAME,
    PACKET_TYPE_NULL_PACKET,
    PACKET_TYPE_PLAYER_READY,
    PACKET_TYPE_FRAGLIMIT_CHANGED,
    PACKET_TYPE_EOL,
    PACKET_TYPE_PING,

    PACKET_TYPE_LATEJOIN_ANNOUNCE, // Master -> late joiner: game in progress, snapshot follows.
    PACKET_TYPE_SNAPSHOT_CHUNK,    // Master -> late joiner: piece of the state snapshot.
    PACKET_TYPE_LATEJOIN_GO,       // Master -> everyone: integrate player [1] with roster mask [2..3].

    PACKET_TYPE_LAG_NOTIFY,        // Master -> everyone: laggards mask + seconds left + votes mask.
    PACKET_TYPE_LAG_CLEAR,         // Master -> everyone: stall resolved, resume.
    PACKET_TYPE_LAG_VOTE,          // Slave -> master: I vote to drop the current laggard(s).
    PACKET_TYPE_DROP_PLAYER,       // Master -> everyone: remove player [1], roster mask [2..3].

    PACKET_TYPE_FILE_HEADER,       // Host -> client: begin transfer (name, size, crc).
    PACKET_TYPE_FILE_CHUNK,        // Host -> client: a piece of the file being sent.

    PACKET_TYPE_RESTORE_SCORE,     // Master -> everyone: set slot's score (reconnect by GUID).

    PACKET_TYPE_LATEJOIN_READY,    // Late joiner -> master: I'm in my main loop, start streaming.

    PACKET_TYPE_PLAYER_LEAVING,    // Client -> master: dropping out now (desync reconnect); free my slot.

    PACKET_TYPE_HOST_EVENT,        // Master -> everyone: apply a world change (spawn / monster control) at a scheduled tick.
    PACKET_TYPE_FILE_REPLY,
    PACKET_TYPE_CONTENT_READY,
    PACKET_TYPE_CONTENT_RECONNECT,
    PACKET_TYPE_ROTATION_MODE,
    PACKET_TYPE_SERVER_COMMAND,
    PACKET_TYPE_SERVER_MESSAGE,

    PACKET_TYPE_LATEJOIN_INPUTS,   // Master -> late joiner: every player's input for ticks since the state, to catch up.
    PACKET_TYPE_LATEJOIN_CAUGHTUP, // Late joiner -> master: the tick it has simulated up to.

    PACKET_TYPE_RESYNC_ASK,        // Player -> master: send me the state of the match (state sync, glue/nnbresync.h).
    PACKET_TYPE_RESYNC_CHUNK,      // Master -> player: a piece of the state it takes in place.
    PACKET_TYPE_RESYNC_DONE,       // Player -> master: took it (or could not), and the tick it plays on from.
    PACKET_TYPE_RESUME,            // Player -> master: acknowledge a gap in input after a suspension.

    PACKET_END, // Should remain last in list.
};

enum NetMode_t
{
    NETMODE_MASTERSLAVE,
    NETMODE_P2P,
    NETMODE_OFFLINE = 255
};

void faketimerhandler(void);
void Net_HandleInput(int rows = 1);
bool Net_InputBacklogged(void);
void Net_GetPackets(void);
void Net_ParsePackets(void);
void Net_SendQuit(void);
void Net_SendWeaponChoice(void);
void Net_SendVersion(void);
void Net_SendLateJoinReady(void);
void Net_SendPlayerOptions(void);
void Net_SendFragLimit(void);
void Net_SendPlayerName(void);
void Net_SendUserMapName(void);
void Net_SendInitialSettings(void);
void Net_SendNewGame(uint32_t flags);
void Net_EndOfLevel(bool secret);
void Net_EnterMessage(void);

void Net_InitiateVote();
void Net_CancelVote();

// Late joining (see Net_MasterCheckLateJoin in oldnet.cpp).
#define LATEJOIN_SAVE_SPOT 100
extern int32_t g_netAsyncMode;          // Host: async (the default; glue/nnbasync.h), 0 with --lockstep. Players take the host's.
void Net_CaptureAim(struct nnb_poseaim_t &pose, int32_t tick);
// Lag compensation (glue/nnbrewind.h, oldnet.cpp).
struct net_rewound_t { int16_t spr, sect; vec3_t pos; int player; int32_t eyeZ; };
void Net_RewindRecord(void);
int  Net_RewindOthers(int playerNum, net_rewound_t *out, bool guidance = false);
int  Net_RewindOthersAt(int playerNum, int32_t tick, net_rewound_t *out, bool guidance = false);
int  Net_RewindPredictedMissile(int i, net_rewound_t *out, bool moving);
int  Net_ZpMatchOf(input_t const &in);
void Net_RewindBack(net_rewound_t const *list, int n);

OLDNET_EXTERN int32_t g_netLagActive;   // Everyone: a lockstep lag dialog is open right now.
OLDNET_EXTERN uint16_t g_netLagMask;    // Everyone: which slots are lagging.
OLDNET_EXTERN int32_t g_netLagSecsLeft; // Everyone: countdown shown in the dialog.
OLDNET_EXTERN uint16_t g_netLagVoteMask;// Everyone: which slots have been voted to drop.
OLDNET_EXTERN int32_t g_netLateJoin;    // Host: started with -latejoin, open slots may join mid-game.
OLDNET_EXTERN int32_t g_netStartNow;    // Host: begin immediately with whoever is present; rest join anytime.
OLDNET_EXTERN int32_t g_netLateJoiner;  // This client is joining a game already in progress.
OLDNET_EXTERN char g_lateJoinStatus[64]; // Joiner: current phase text for the loading screen.
OLDNET_EXTERN int32_t g_lateJoinPercent; // Joiner: 0..100 progress of the current phase.
OLDNET_EXTERN int32_t g_netLateJoinerReady; // Joiner reached the main loop; safe to load the snapshot.
OLDNET_EXTERN int32_t g_lateJoinFreeze; // Master: input flow paused for a state transfer.
OLDNET_EXTERN int32_t g_netReconnectPending; // Client: desynced, reconnect from a fresh process.
OLDNET_EXTERN int32_t g_netResyncLoading;    // Player: taking the host's state in place (G_LoadPlayer keeps the match's counts).
OLDNET_EXTERN const uint8_t *g_netLoadMem;   // Player: G_LoadPlayer(LATEJOIN_SAVE_SPOT) reads these bytes, not the file.
OLDNET_EXTERN int32_t g_netLoadMemSize;
OLDNET_EXTERN int32_t g_netSaveMemHead;      // Host: G_SavePlayer(LATEJOIN_SAVE_SPOT) writes to memory, behind this many free bytes (0: to the file).
OLDNET_EXTERN int32_t g_netStateWhole;       // With g_dfStore: a newcomer's state (scripts, every variable), not one for a player in the match.
uint8_t *G_TakeSaveMemory(int32_t *size, int32_t *cap);   // ... and this is that block (free()); NULL if there is none
void G_GiveSaveMemory(uint8_t *block, int32_t cap);   // a block of that kind for the next one (it is no longer the caller's)
// Unpacked dfwrite blocks in a live state. The views can be unaligned and
// last until the next write or the end of the load, respectively.
uint8_t *G_ReserveSaveBlock(int32_t bytes);
uint8_t const *G_ReadSaveBlock(int fil, int32_t bytes);
OLDNET_EXTERN char g_netDesyncReason[64];    // Client: which sync stream first diverged.
void Net_StoreProcessArgs(int32_t argc, char const * const *argv);
void Net_RestartForUpdate(const char *exe);
void Net_ClientReconnect(void);
void Net_LaunchAddress(const char *hostport);   // relaunch as a client joining hostport
void Net_LaunchHost(int32_t advertise);         // relaunch as a listen host (optionally advertised)
void Net_LaunchMenu(const char *errmsg);        // relaunch back to the menu (optional join-error banner)
char const *Net_ProcessExecutable(void);
char const *Net_LaunchDirectory(void);
#ifdef _WIN32
intptr_t Net_StartContentProcess(const char *const *args, const char *workingDirectory = nullptr, bool inheritHandles = true);
#endif
void Net_RestartForContent(const char *statePath);
bool Net_PollContentReconnect(void);

// Masterserver the in-game lobby queries (settable via cl_masterserver).
extern char g_masterServerAddr[128];
// Client's join target ("host:port") for NAT-punch; empty if not a lobby join.
extern char g_punchTargetAddr[128];
// Reason a previous join failed, shown once in the JOIN GAME menu; empty if none.
extern char g_joinErrorMsg[128];
// The name the lobby knows this game by ("duke", "duke13", "nam", ...).
const char *Net_LobbyGameName(void);

// cl_preferipv6: joining a listed server uses IPv6 when it answers (see oldnet.cpp).
extern int32_t g_netPreferIPv6;

// The UDP port a match is hosted on unless another is given, and the port
// HOST GAME in the menu uses (console setting sv_hostport).
#define NET_DEFAULT_PORT 23513
#define NET_PORT_MIN 1025
#define NET_PORT_MAX 65534
extern int32_t g_netHostPort;

// The UDP port a player's game uses after joining from the menu: distinct from
// the usual host port, so a host and a player can share one machine. The JOIN
// GAME screen asks the server from this same port before the match starts.
#define NET_JOIN_PORT NNB_JOIN_PORT
uint16_t Net_ConnectedMask(void);
void Net_ApplyConnectedMask(uint16_t mask);
void Net_RebuildConnectList(void);
void Net_MasterCheckLateJoin(void);
bool Net_MapChangeWaitingForJoin(void);
void Net_PeerCheckLateJoin(void);
void Net_LateJoinCatchUp(void);   // joiner: simulate the ticks since the state, come in at the GO
// State sync (glue/nnbresync.h): the host's state of the match is the truth.
void Net_ResyncService(void);     // every frame of a match, between two ticks: the host's and the player's steps
void Net_StreamTick(void);        // a player, before every tick: takes the host's state of that tick (the state stream)
void Net_StreamAfterTick(void);   // the host, after every tick: the state goes to the players when one is due
void Net_ResyncTestSlowTick(void);   // a test: this computer is too slow for the match
bool Net_ResyncQuiet(void);       // player: running those ticks again (no sound, nothing said)
bool Net_ResyncApplies(void);     // the match has a host whose state repairs a player's (not peer-to-peer)
int G_LateJoinSimTick(void);      // game.cpp: one game tick, for the joiner catching up
// The match run ahead of itself to show what this player does to the world at
// once (zero ping, glue/nnbahead.h, net_ahead.cpp).
bool Net_AheadSave(void);         // the match's state, kept to be taken back
bool Net_AheadRestore(void);      // ... taken back in place, all of this computer's own as before the save
void Net_AheadInput(int playerNum, input_t *out);   // a player's input of the tick run (movefifoplc)
void Net_AheadFrame(bool beforeDraw = false);
void Net_AheadAfterPicture(void);   // right after a picture (net_ahead.cpp)
double Net_AheadTotalMs(void);      // all the time runs took (testing aid)
void Net_AheadQuoteOver(int32_t *fta, int32_t *ftq);        // net_ahead.cpp: once a picture, before it is drawn
int Net_AheadQuoteForList(void);                            // net_ahead.cpp: Ion Fury, a run's message for its list
void Net_AheadMatchQuote(int q);                            // net_ahead.cpp: the match gives this player a message
bool Net_AheadMatchQuoteEarly(int num);                     // net_ahead.cpp: ...which a run gave first
int Net_AheadCamera(int match);   // net_ahead.cpp: the camera this player's view is drawn from (zero ping)
bool Net_AheadDoorPosition(vec3_t &pos, int16_t &sect);
bool G_AheadTick(void);           // game.cpp: one tick of the run
void G_PumpMatchDuringTransfer(void); // game.cpp: host keeps the match going while it waits on a transfer
OLDNET_EXTERN bool g_pumpMatchDuringTransfer;  // set around the host's join transfers that may pump the match
void Net_MasterCheckDrop(void);
void Net_PeerCheckDrop(void);
void Net_MasterCheckTimeouts(void);
void Net_HostAdvertise(void);
void Net_MasterCheckRestore(void);

void Net_LagUpdate(void);
void Net_LagVote(void);
void Net_DisplayLagDialog(void);

// Host administration (kick/ban/banlist).
#define MAXBANS 256
OLDNET_EXTERN int32_t g_netServerConsole; // Read admin commands from stdin (dedicated/headless host).
OLDNET_EXTERN int32_t g_netServerDedicated; // The host's slot carries network state without a player sprite.
void Net_AdminInit(void);
void Net_DrawServerScreen(void);
int32_t Net_KickPlayer(const char *ref);
int32_t Net_BanPlayer(const char *ref);
int32_t Net_Unban(const char *ref);
void Net_ListBans(void);
void Net_ListPlayers(void);

// Map rotation (host-authoritative).
OLDNET_EXTERN int32_t g_mapRotationMode; // 0 off, 1 sequential, 2 random
int32_t Net_RotateNextMap(void);
void Net_ListMapRotation(void);
void Net_CheckMapRotation(void);
void Net_RequestMapRotation(void);
void Net_BroadcastRotationMode(void);

// Score persistence across reconnects (host, keyed by client GUID). Cleared at
// the start of a new match so a rejoin after the match ended starts fresh.
void Net_ClearScoreArchive(void);

// Host -> client file transfer.
#define MAXNETMODFILES 8
OLDNET_EXTERN char g_netModFiles[MAXNETMODFILES][BMAX_PATH]; // Mods (-g grp/zip) the host loaded.
OLDNET_EXTERN int32_t g_netModFileCount;
bool Net_DrainReliableWindow(int limit = 480);
void Net_ServerMessage(int slot, const char *text); // -1 broadcasts, otherwise only that recipient.
uint32_t Net_PlayerConnection(int slot);
void Net_PollPrivateCommands(void);
void Net_SendServerCommand(const char *text);

void Net_ClearFIFO(void);
uint8_t *Net_DemoState(int32_t *size);
const char *Net_DemoLoad(const uint8_t *bytes, int32_t size, bool newLevel);
void Net_CheckPlayerQuit(int i);
void Net_Disconnect(bool showScores);
void Net_WaitForPlayers(bool changingLevel = false, char const *destination = nullptr, bool loaded = false);
void Net_WaitForHostStart();   // a player waits for the level its host starts

// Host-authoritative, deterministic world changes (spawn actors / monster
// control) driven from the server console. The host schedules the change for a
// near-future sim tick and broadcasts it; every machine applies it when its
// movefifoplc reaches that tick, so the mutation is bit-identical everywhere and
// can't desync. Net_RunHostEvents() is pumped once per simulated tick.
void Net_RunHostEvents(void);
void Net_HostMonsters(int32_t on, int32_t skill);       // skill < 0 = keep current
int32_t Net_HostSpawn(int32_t picnum, int32_t x, int32_t y, int32_t z, int32_t sectnum, int32_t ang);
int32_t Net_ResolvePlayer(const char *ref);             // name/slot -> connected slot, or -1

#endif
