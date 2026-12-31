//-------------------------------------------------------------------------
//
// NNBuild multiplayer for Powerslave / Exhumed.  See nnbnet.h for the
// overview; source/nnbuild/NETCODE.md for the determinism rules this file
// has to honour.
//
// Why this is written from scratch rather than ported: PCExhumed's network.cpp
// is a set of empty function bodies.  Nothing of the original PowerSlave
// serial/IPX code survived, so there was no netcode to graft the NNBuild
// stack onto -- only the *game-side* multiplayer scaffolding, which is intact
// and is what makes this tractable: nNetStartSprite[] (map lotag 62) already
// gives deathmatch starts, RestartPlayer() already spawns at them and paints
// the per-player floor marker, PlayerList[]/nPlayerScore[]/playerNames[] are
// per-player already, and LogoffPlayer() already tears a player down.
//
// The transport is mmulti (source/build/src/mmulti.cpp), the same reliable,
// ordered, dual-stack IPv4+IPv6 UDP channel Duke and SW use, so -net peer
// specs, the masterserver, the NAT hole-punch and the file transfer all behave
// exactly as they do in the other games.
//
//-------------------------------------------------------------------------

#include "build.h"
#include "baselayer.h"
#include "compat.h"
#include "mmulti.h"
#include "osd.h"

#include "exhumed.h"
#include "engine.h"
#include "init.h"
#include "input.h"
#include "gun.h"
#include "player.h"
#include "network.h"
#include "config.h"
#include "random.h"
#include "sound.h"
#include "status.h"
#include "keyboard.h"
#include "control.h"
#include "names.h"
#include "nnbnet.h"
#include "nnbbots.h"
#include "nnbrotation.h"
#include "items.h"
#include "switch.h"
#include "matchdemo.h"
#include "save.h"
#include "kexinv.h"
#include "kexbreak.h"

#include "netshared.h"   // NNBuild: shared masterserver client + file transfer
#include "nnbmultifiles.h"
#include "nnbjs.h"       // NNBuild: server scripts (--js)
#include "config.h"      // KeyboardKeys, gamefunc_SendMessage
#include "nnbscore.h"    // NNBuild: scoreboard ping
#include "nnbsynccheck.h" // NNBuild: the desync check every game uses
#include "nnblatejoin.h"  // NNBuild: taking players into a running match, the waits (every game)
#include "nnblockstep.h"  // NNBuild: the lockstep loop's timing (every game)
#include "nnbstate.h"     // NNBuild: the state of the match for a newcomer, one container for every game
#include "nnbpacket.h"    // NNBuild: writing and reading the bytes of a message (every game)
#include "nnbasync.h"     // NNBuild: async netplay, the host never waits (every game)
#include "nnbresume.h"
#include "nnbtickinput.h"
#include "nnbpredict.h"   // NNBuild: easing a correction of the predicted view (every game)
#include "nnbcontact.h"
#include "viewtrace.h"    // NNBuild: the view drawn, for tests (NNB_VIEWTRACE)
#include "nnbzeroping.h"   // NNBuild: this player's own shots are shown at once (every game)
#include "nnbresync.h"    // NNBuild: state sync, the host's state repairs a player's (every game)
#include "nnbstream.h"    // NNBuild: the state stream, the host's state goes to every player all the time (every game)
#include "nnbrewindstate.h"
#include <deque>
#include <vector>
extern int g_nnbStateRate; // mmulti.cpp: --staterate (glue/netargs.h)
extern int g_nnbStateKb;        // mmulti.cpp: --statekb
#include "nnbrewind.h"    // NNBuild: lag compensation, a shot hits what the shooter saw (every game)
extern int g_nnbNoLagComp;      // mmulti.cpp: --nolagcomp
#include "move.h"         // GetSpriteHeight (our own walking, run on ahead: ExNet_PredictView)
#include "view.h"         // nVertPan (our look, ExNet_PredictView)

#include <stdio.h>

#if defined __APPLE__
# include <mach-o/dyld.h>
#endif
#ifndef _WIN32
# include <unistd.h>
#endif

// ---------------------------------------------------------------------------
// Wire protocol.  Every packet's first byte is one of these.
// ---------------------------------------------------------------------------
enum
{
    EXNET_PT_PROXY = 1,   // master/slave relay wrapper (mmulti MS mode)
    EXNET_PT_INPUT,       // one player's PlayerInput for one tick
    EXNET_PT_READY,       // level-start barrier
    EXNET_PT_SYNC,        // periodic state CRC for desync detection
    EXNET_PT_OPTIONS,     // player name + colour
    EXNET_PT_QUIT,        // clean leave, effective from a named tick
    EXNET_PT_CHAT,        // typed message, HUD only -- never touches the sim
    EXNET_PT_DROP,        // master evicts a silent player, effective from a named tick
    EXNET_PT_FILE_HEADER,
    EXNET_PT_FILE_CHUNK,
    EXNET_PT_FILES_DONE,  // host has finished streaming --netfile/usermap files
    EXNET_PT_ROSTER,      // host-authoritative active slots at session start
    EXNET_PT_LATE_ANNOUNCE, // host -> staged client: this game is already running
    EXNET_PT_LATE_READY,    // staged client -> host: asset/snapshot phase ready
    EXNET_PT_LATE_FREEZE,   // host -> active roster: stop at the named tick
    EXNET_PT_LATE_FROZEN,   // active roster -> host: reached the freeze tick
    EXNET_PT_LATE_SNAPSHOT, // host -> staged client: one EXSN chunk
    EXNET_PT_LATE_GO,       // host -> all: atomically promote staged slot
    EXNET_PT_LEVEL,         // host -> all: go to this level before the named tick (changelevel)
    EXNET_PT_SERVER_COMMAND, // player -> host: a "!command" for the host's script (chat only)
    EXNET_PT_SERVER_MESSAGE, // host -> player: a line of the host's script, "Server: ..."
    EXNET_PT_SCORE_PING,    // player list ping probe/echo (glue/nnbscore.h); never touches the sim
    EXNET_PT_TICK,          // async, host -> all: every player's input for one tick (ExNet_AsyncSendTick)
    EXNET_PT_RESYNC_ASK,    // state sync, player -> host: [why 1][tick 4][base tick 4] (glue/nnbresync.h)
    EXNET_PT_RESYNC_PIECE,  // state sync, host -> player: [id 1][piece 2][pieces 2][bytes 2][data], a piece of the state
    EXNET_PT_RESYNC_DONE,   // state sync, player -> host: [tick 4][at 4][ok 1]
    EXNET_PT_INPUT_RESUME,  // player -> host: input gap after a suspension
};

// How far ahead of the simulated tick a machine publishes its own input.  This
// is the lockstep latency hider: at 30 Hz, 3 ticks buys 100 ms of round trip
// before anybody stalls.  It costs the local player the same 100 ms of input
// lag, which is why it is small.
#define EXNET_INPUT_DELAY   3

// Input ring.  Must comfortably exceed EXNET_INPUT_DELAY plus any jitter; 256
// ticks is ~8.5 s at 30 Hz, far more than the reliable transport will ever be
// behind before the connection is dead anyway.
#define EXNET_RINGSIZ       256
#define EXNET_RINGMASK      (EXNET_RINGSIZ - 1)

// Send a state CRC this often (in ticks).  Every tick would be pure overhead;
// a desync never heals, so catching it within a quarter second is plenty.
#define EXNET_SYNC_INTERVAL 8

// A player whose input has not arrived for this long is gone (crashed, killed,
// unplugged) rather than merely lagging.  Only the master decides this, and it
// announces the eviction so every machine applies it at the same tick -- a
// timeout each machine judged for itself would drop the player on different
// ticks and desync the survivors.
#define EXNET_INPUT_TIMEOUT_MS 12000

// Mid-level admission deliberately has its own state machine rather than
// pretending a newly connected transport slot was present from tick zero. The
// host first waits for the client to mount any streamed assets, freezes the
// existing deterministic roster at an agreed tick, sends an EXSN world image,
// then all processes create the new player and restart the input pipeline.
#define EXNET_LATE_FREEZE_LEAD 60
#define EXNET_LATE_CHUNK_SIZE  1024
#define EXNET_LATE_MAX_BYTES   (32 * 1024 * 1024)

static uint8_t s_packbuf[1400];

// ---- lockstep state --------------------------------------------------------
static PlayerInput s_ring[kMaxPlayers][EXNET_RINGSIZ];
static uint8_t     s_ringHave[kMaxPlayers][EXNET_RINGSIZ];
static nnb_drawfraction_t s_cameraFraction;
static nnb_drawgap_t s_cameraGap;
// A correction of the view fading out (glue/nnbpredict.h), and the view as
// the last frame had it. The walk is worked out again from the match's last
// tick for each frame: when the match's tick put us elsewhere than the view
// had us, the places of the same ticks differ from the last frame's, and the
// view slides over instead of leaping.
static nnb_predictease_t s_viewEase;
static nnb_predictview_t s_viewLast;
static vec3_t s_lastBodyPosition;
static int16_t s_lastBodySector;
static bool s_viewLastValid;
// The shared prediction window advances even on idle ticks, when no
// simulation ran. Only use impulses the simulation actually recorded.
static int32_t s_pushThrough = -1;

static uint32_t    s_netTick;        // next tick to simulate
static uint32_t    s_sendTick;       // next tick to publish local input for
static uint32_t    s_goneTick[kMaxPlayers];  // tick a quitter stops being required
static uint8_t     s_gone[kMaxPlayers];
static int         s_enabled;
static int         s_broadcastMode;  // mmulti P2P (everyone talks to everyone)
static nnb_synccheck_t s_sync;   // glue/nnbsynccheck.h
// Level-start barrier. A machine can reach the barrier AFTER a peer's READY has
// already been pumped in (the joiner drains the host's game-file stream first,
// and the host announces READY while the joiner is still loading ART), so a
// plain "have we seen READY" flag that the barrier cleared on entry lost the
// packet and waited there forever. Count level starts instead -- every machine
// runs the same number of them -- and treat a peer as ready for this level once
// the generation it announced has caught up. That also makes a straggler's
// re-announce for the level we just left harmless.
static int32_t     s_levelGen;
static int32_t     s_readyGen[kMaxPlayers];
// On the host, the number of level starts each player missed by joining
// a match in progress. A late join loads a snapshot, bypassing LevelStart.
static int32_t     s_joinLevel[kMaxPlayers];
// The buffer of the lockstep loop every game shares (glue/nnblockstep.h).
// Exhumed publishes its input ahead of the tick being run; how far ahead is
// that buffer: never less than EXNET_INPUT_DELAY, more when the others' input
// comes in late or unevenly. Only how far ahead this machine's own input goes
// changes: every tick still gets exactly one input from every player, tagged
// with its tick, so every machine runs the same.
static nnb_lag_t   s_lag = { 1 };
static uint32_t    s_heardEnd[kMaxPlayers];     // one past the newest tick of input from each player

static uint32_t ExNet_InputDelay(void)
{
    return s_lag.jitter > EXNET_INPUT_DELAY ? (uint32_t)s_lag.jitter : EXNET_INPUT_DELAY;
}

// The tick counts start again at <sendTick> (a level, a late join).
static void ExNet_LagReset(uint32_t sendTick)
{
    NNB_LagReset(&s_lag);
    for (auto &end : s_heardEnd)
        end = sendTick;
}

// Lockstep: the first EXNET_INPUT_DELAY ticks of a count have nobody's input
// (each machine publishes that far ahead of the tick it runs): player <slot>
// stands idle in them, on every machine alike. Idle uses no item (nItem -1):
// up to 1.0.38 these inputs were all zeros, which is "use the first item",
// and every player used a heart it did not have in each of the three ticks.
static void ExNet_SeedIdleTicks(int slot)
{
    for (uint32_t t = 0; t < EXNET_INPUT_DELAY; t++)
    {
        PlayerInput &in = s_ring[slot][t & EXNET_RINGMASK];
        in = {};
        in.nItem = -1;
        s_ringHave[slot][t & EXNET_RINGMASK] = 1;
    }
}

// ---- async netplay (glue/nnbasync.h) ----------------------------------------
// The host never waits for a player. Each player sends its input to the host
// alone, numbered from the start of the count of ticks (an input's number is
// the tick it is meant for), at the pace of its own clock, which the host's
// reports keep its inputs arriving a tick or two before the host needs them.
// The host makes every tick at its own pace, with each player's input when it
// came in time and a stand-in when not, and sends every player all of the
// tick's inputs (EXNET_PT_TICK); every machine runs those, and nothing else.
// A player's own input goes into its view at once (ExNet_PredictView): its
// turning, its looking up and down, and its walking, run on from the match's
// last tick.
static int         s_asyncChoice = 1;   // host: async (the default), 0 with --lockstep
static int         s_respawnChoice;     // host: --respawn, items come back on every level (g_exItemsRespawn)
static int         s_async;             // this match is async: the host's choice (roster, state of the match)
static uint32_t    s_tickEnd;           // async: every input of the ticks before this one is here
static int32_t     s_inputAt;           // async: the totalclock our next input is due at
static int         s_inputTaken;        // async: ExNet_WantsInput said yes; the input is taken this pass
static nnb_velocityhistory_t s_velocity;
// Host, for each player: its numbering and lead, its newest input (what a
// stand-in repeats), what its late inputs did that no tick took yet, and the
// next tick its input fills.
static nnb_asyncin_t s_asyncIn[kMaxPlayers];
static PlayerInput s_asyncLast[kMaxPlayers], s_asyncCarry[kMaxPlayers];
static nnb_asyncbase_t s_asyncBase[kMaxPlayers];   // what each tick's stand-in had (glue/nnbasync.h)
static uint32_t    s_asyncEnd[kMaxPlayers];
// Player: the host's reports of how early our inputs arrive, and our own
// inputs by number, for the view.
static nnb_asyncclock_t s_asyncClock;
static PlayerInput s_mine[EXNET_RINGSIZ];
// Player: its turning and walking the match has yet to use
// (glue/nnbasync.h). The look is not carried: it is what the input holds.
static nnb_asyncowed_t s_asyncOwed;
// What a late input carries (glue/nnbasync.h): its turning and its way for
// the tick (xVel, yVel: how far it walks, as the world goes).
enum { EXNET_OWED_N = 3 };
struct ExNet_Owed
{
    enum { aimAxes = 1 };
    static int32_t get(PlayerInput const &in, int k) { return k == 0 ? in.nAngle : k == 1 ? in.xVel : in.yVel; }
    static void set(PlayerInput &in, int k, int32_t v)
    {
        if (k == 0) in.nAngle = v;
        else if (k == 1) in.xVel = v;
        else in.yVel = v;
    }
};
// Player, async: the inputs of the ticks before this one are not in the ring
// any more. This machine stood still for so long that newer ticks took their
// places; it runs no tick until the host's state brings it to the ticks it
// holds (state sync, ExNet_ResyncLoad). 0: all are here.
static uint32_t    s_ringFrom;

// ---- state sync (glue/nnbresync.h) -------------------------------------------
// The host's state of the match is the truth: a player whose state differs,
// or who is far behind, gets it and takes it in place (the code is below, at
// ExNet_ResyncService).
static nnb_resynchost_t   s_resyncHost[kMaxPlayers];   // host: one for each transport slot
static nnb_resyncplayer_t s_resyncPlayer;
static int32_t            s_resyncSavedSound;
// Testing aid (NNB_EXNET_RESYNC_HOLD=<ticks>): the last piece of a state is
// kept back for that many ticks, as a slow connection would keep it, so that
// the player has that many ticks to run again.
static uint8_t            s_resyncHeld[2 + NNB_RESYNC_PIECE_HEAD + NNB_RESYNC_PIECE_MAX];
static int                s_resyncHeldLen;
static uint32_t           s_resyncHeldUntil;
static int ExNet_ResyncApplies(void);
static void ExNet_ResyncNewCount(bool keepKey = false);

// ---- the state stream (glue/nnbstream.h) -------------------------------------
// The host sends its state of the match to every player all the time, and a
// player's game takes each one at the tick it is of: nobody asks and no check
// value is acted on (the code is below, at ExNet_StreamTick). State sync is
// what a host told --staterate=0 does.
static nnb_streamhost_t   s_streamHost;
static nnb_streamplayer_t s_streamPlayer;
// Player: a state was taken that lies before the tick this game had run to.
// Which sounds it leaves without their sprite is looked at once the ticks
// since have been run again (ExNet_StreamSoundsCheck).
static int                s_streamSoundsDue;
// Player: when this pass of the game loop began and how many ticks it has
// run. A pass of slow ticks is cut short while the states come
// (ExNet_StreamTick).
static uint32_t           s_passMs;
static int                s_passTicks;

// The bits of the buttons that are a press, not a key held: the cheats.
#define EXNET_ONESHOT_BUTTONS (kButtonCheatGuns | kButtonCheatGodMode | kButtonCheatKeys | kButtonCheatItems)


static nnb_silence_t s_heard;                   // master only: when each player's input last came (glue/nnblatejoin.h)
// The host's console "changelevel": every machine runs the ticks before
// s_levelTick and then goes to level s_levelTo, so all leave the level at the
// same tick (ExNet_ChangeLevel).
static uint32_t    s_levelTick = UINT32_MAX;
static int         s_levelTo;
// mmulti reserves every slot named by the -net declaration.  A --startnow
// game must distinguish a slot that is merely reserved for a future joiner
// from one whose player is already part of this deterministic simulation.
// Game-side player indices stay compact; packets and transport bookkeeping use
// the stable mmulti slot number.
static uint8_t     s_activeSlot[kMaxPlayers];
static int         s_slotToPlayer[kMaxPlayers];
static int         s_activePlayers;
static int         s_rosterReady;
// The host has no window and only watches (ExNet_PlayerSpectates). The host
// decides it and sends it with the roster at the start, and in the state of
// the match to a newcomer, so every machine has the same value.
static int         s_hostSpectates;

// ---- late-join staging -----------------------------------------------------
static int         s_lateJoinEnabled;
static int         s_lateJoiner;
static int         s_latePendingSlot = -1; // host-only, transport slot outside the roster
static int         s_latePendingRejoin;
static int         s_lateAssetsReady;
static int         s_lateAssetsSent;
static int         s_lateSnapshotReady;
// The tick the match stops at for a newcomer, and who has stopped there: the
// freeze record every game shares (glue/nnblatejoin.h). The host names a tick
// a little ahead (EXNET_LATE_FREEZE_LEAD); every player answers when it is there.
static nnb_freeze_t s_freeze = { NNB_FREEZE_LATER };
struct ExAdmission
{
    int slot = -1;
    uint32_t tick;
    int rejoin, color, noStop;
    char name[11];
    uint8_t slots[kMaxPlayers], gone[kMaxPlayers];
};
static ExAdmission s_lateGo;
static nnb_pendingjoins_t<ExAdmission, kMaxPlayers> s_peerJoins;
static int         s_lateGoReady;
// A GO has been taken in and this machine has not acted on it yet. Every
// packet behind the GO belongs to the rebased lockstep (ticks counted from 0
// again), so none may be read before the rebase: an input for new tick 3
// read while the old tick is 124 is thrown away as already run, and the
// rebase would wipe it anyway, leaving every machine waiting for it.
static int         s_lateGoHold;
// Async: the match does not stop for a newcomer. The GO names the tick it
// comes in at (the next one the host makes); it is in the tick inputs from
// that tick on, and every machine takes it in right before running it
// (ExNet_NoStopAdmit). The newcomer keeps the tick inputs that come before
// the state does, and runs them once it is in (s_heldTicks).
static std::deque<std::vector<uint8_t>> s_heldTicks;
static nnb_chunkin_t s_lateSnapshot;   // the pieces of the EXSN image, put together (glue/nnblatejoin.h)

// ---- configuration ---------------------------------------------------------
static char s_punchTarget[128];
static char s_masterAddr[128];
static char s_autoJoinMaster[128];
char        ExNet_autoJoinServer[128];
static char s_playerName[11];
static int  s_playerColor;
static int  s_startNowPlayers = 2;
static int  s_startNow;
static int  s_wait;
static nnb_netfiles_t s_netFiles;   // --netfile (netshared.h)
static int  s_filesDone = 0;   // host said it has finished streaming (joiner side)
static int s_initialLevel = -1;
static nnb_xferoffer_t s_initialMap;
static uint32_t s_lastFileMs;
static nnb_multifiles_t s_hostFiles;
static nnb_filerecv_t s_recv;

// ---- chat ------------------------------------------------------------------
// Chat is deliberately outside the tick stream: it is delivered on the same
// reliable channel but never reaches sPlayerInput or any simulated state, so a
// message can arrive on different ticks on different machines without costing
// a single bit of determinism.
static int  s_chatOpen;
static char s_chatBuf[72];

static int ExNet_OSDCmd_Say(osdcmdptr_t parm);   // defined with the rest of the chat code
static int ExNet_OSDCmd_Name(osdcmdptr_t parm);  // (with it)

// ---- player list (Show_Scoreboard) -----------------------------------------
// The host probes every player once a second and passes on the round trips it
// measured, with whether it plays (glue/nnbscore.h). Indexed by transport slot.
// Like chat, this never reaches the simulation.
static nnb_ping_t s_scorePing;

void ExNet_SetPunchTarget(const char *addr) { Bstrncpyz(s_punchTarget, addr, sizeof(s_punchTarget)); }
void ExNet_SetMasterAddr(const char *addr)  { Bstrncpyz(s_masterAddr,  addr, sizeof(s_masterAddr)); }
void ExNet_SetAutoJoin(const char *addr)    { Bstrncpyz(s_autoJoinMaster, addr, sizeof(s_autoJoinMaster)); }
void ExNet_SetAdvertise(const char *addr)   { NNB_SetAdvertise(addr); }
static const char *ExNet_LobbyGame()
{
    return ISDEMOVER ? (EXHUMED ? "exhumed-demo" : "powerslave-demo") : "exhumed";
}

int  ExNet_QueryLobby(const char *addr)     { NNB_SetLobbyGame(ExNet_LobbyGame()); return NNB_QueryLobby(addr, "Exhumed"); }
void ExNet_SetPlayerName(const char *name)  { Bstrncpyz(s_playerName, name, sizeof(s_playerName)); }
const char *ExNet_PlayerName() { return s_playerName; }
void ExNet_SetPlayerColor(int color)        { s_playerColor = clamp(color, 0, 7); }
void ExNet_SetStartNowPlayers(int n)        { s_startNowPlayers = clamp(n, 2, kMaxPlayers); }
void ExNet_SetStartNow(int on)              { s_startNow = on; }
void ExNet_SetWait(int on)                  { s_wait = on; }
void ExNet_SetLateJoin(int on)               { s_lateJoinEnabled = on; }
void ExNet_AddNetFile(const char *path)
{
    NNB_NetFilesAdd(&s_netFiles, path);
}

int ExNet_Enabled(void)  { return s_enabled; }
bool ExNet_Coop()  { return (s_enabled || nTotalPlayers > 1) && nnbots::mode == nnbots::Cooperative; }
bool ExNet_Teams() { return (s_enabled || nTotalPlayers > 1) && nnbots::mode == nnbots::TeamDeathmatch; }
bool ExNet_Allies(int a, int b)
{
    return ExNet_Coop() || (ExNet_Teams() && PlayerColourIndex(a) == PlayerColourIndex(b));
}
int ExNet_IsServer(void) { return myconnectindex == connecthead; }
int ExNet_IsLateJoiner(void) { return s_lateJoiner; }

static int ExNet_SlotActive(int slot)
{
    return (unsigned)slot < kMaxPlayers && s_activeSlot[slot];
}

static int ExNet_PresentSlots()
{
    int present = 0;
    for (int p = 0; p < numplayers; ++p)
        present += ExNet_SlotActive(p) && !s_gone[p];
    return present;
}

// The newcomer a match that does not stop has named and not taken in yet
// (-1: none), on the host and on the players.
static int ExNet_AdmitSlot(void)
{
    return s_lateGoReady && s_lateGo.noStop && !s_lateJoiner ? s_lateGo.slot : -1;
}

// Whether a player's input is in the host's inputs of tick <t>: the players
// of the match, and a newcomer from the tick it comes in at.
static bool ExNet_InTick(int p, uint32_t t)
{
    if (ExNet_SlotActive(p) || (p == ExNet_AdmitSlot() && t >= s_lateGo.tick))
        return true;
    auto const *go = s_peerJoins.find(p);
    return go && t >= go->tick;
}

// A player gone by tick <t> (a player coming back is not, from its tick).
static bool ExNet_GoneAt(int p, uint32_t t)
{
    return s_gone[p] && !(p == ExNet_AdmitSlot() && t >= s_lateGo.tick);
}

static int ExNet_PlayerForSlot(int slot)
{
    return ExNet_SlotActive(slot) ? s_slotToPlayer[slot] : -1;
}

int ExNet_PlayerSpectates(int player)
{
    return s_enabled && s_hostSpectates && player >= 0 && player == ExNet_PlayerForSlot(connecthead);
}

static int ExNet_ApplyRoster(uint8_t const *slots)
{
    Bmemset(s_activeSlot, 0, sizeof(s_activeSlot));
    for (int i = 0; i < kMaxPlayers; i++)
        s_slotToPlayer[i] = -1;

    s_activePlayers = 0;
    for (int slot = 0; slot < numplayers; slot++)
    {
        if (slots[slot] != 1)
            continue;
        s_activeSlot[slot] = 1;
        s_slotToPlayer[slot] = s_activePlayers;
        s_activePlayers++;
    }

    s_rosterReady = s_activePlayers > 1 && ExNet_SlotActive(myconnectindex);
    return s_rosterReady;
}

static void ExNet_ClearLateSnapshot(void)
{
    NNB_ChunkInFree(&s_lateSnapshot);
}

// ---------------------------------------------------------------------------
// Packet routing.
//
// In mmulti's master/slave mode a slave only has a link to the master, so a
// slave-to-slave packet has to be relayed.  Same wrapper SW uses: prefix the
// payload with a proxy header naming the intended recipient (255 = broadcast),
// and let the master fan it out.  In P2P mode every peer is directly connected
// and the wrapper is skipped entirely.
// ---------------------------------------------------------------------------
static void ExNet_Broadcast(void *buf, int len)
{
    if (!s_broadcastMode && myconnectindex != connecthead)
    {
        uint8_t relay[sizeof(s_packbuf) + 2];
        if (len > (int)sizeof(s_packbuf)) len = sizeof(s_packbuf);
        nnb_writer_t w = NNB_Writer(relay, sizeof(relay));
        NNB_Put8(&w, EXNET_PT_PROXY);
        NNB_Put8(&w, 255);
        NNB_PutBytes(&w, buf, len);
        mmulti_sendpacket(connecthead, relay, w.len);
        return;
    }
    int const admit = ExNet_AdmitSlot();   // (the newcomer named: what the match does from its tick on)
    bool admitSent = admit < 0 || admit == myconnectindex;
    for (int i = connecthead; i >= 0; i = connectpoint2[i])
        if (i != myconnectindex && !nnbots::controls(i) && ((ExNet_SlotActive(i) && !s_gone[i]) || i == admit))
        {
            mmulti_sendpacket(i, (unsigned char *)buf, len);
            admitSent |= i == admit;
        }
    if (!admitSent && mmulti_slotconnected(admit))
        mmulti_sendpacket(admit, (unsigned char *)buf, len);
}

// Keep the slot reserved until ExNet_LoadTickInputs reaches this
// tick on every machine. Releasing it while still loading could evict
// the next player in the queue when the old departure takes effect.
static void ExNet_HostDrop(int slot, uint32_t tick)
{
    s_gone[slot] = 1;
    s_goneTick[slot] = tick;
    uint8_t pkt[6];
    nnb_writer_t w = NNB_Writer(pkt, sizeof(pkt));
    NNB_Put8(&w, EXNET_PT_DROP);
    NNB_Put8(&w, slot);
    NNB_Put32(&w, tick);
    ExNet_Broadcast(pkt, w.len);
}

// Unlike a normal game packet, the staged late-join slot is not in the active
// roster yet. It still needs a direct reliable path to the host for the
// announce, file stream, snapshot and GO packet.
static void ExNet_SendDirect(int slot, void *buf, int len)
{
    if ((unsigned)slot < (unsigned)numplayers && slot != myconnectindex && mmulti_slotconnected(slot))
        mmulti_sendpacket(slot, (unsigned char *)buf, len);
}

// READY counts levels since this process joined. Relay in each recipient's
// numbering so existing clients can also wait for the correct level after
// multiple rotations, including a player returning to a reused slot.
static void ExNet_HostSendReady(int from, int32_t generation)
{
    for (int i = 0; i < numplayers; ++i)
    {
        if (i == myconnectindex || i == from || !ExNet_SlotActive(i) || s_gone[i] || generation <= s_joinLevel[i])
            continue;
        uint8_t pkt[7];
        nnb_writer_t w = NNB_Writer(pkt, sizeof(pkt));
        if (from != connecthead)
        {
            NNB_Put8(&w, EXNET_PT_PROXY);
            NNB_Put8(&w, from);
        }
        NNB_Put8(&w, EXNET_PT_READY);
        NNB_Put32(&w, generation - s_joinLevel[i]);
        ExNet_SendDirect(i, pkt, w.len);
    }
}

// Returns the payload length, with *from rewritten to the *originating* player
// when the packet arrived via the master's relay.  Returns 0 for a packet this
// machine only had to forward.
static int ExNet_Recv(int *from, uint8_t *buf)
{
    int len = mmulti_getpacket(from, buf);

    nnb_reader_t r = NNB_Reader(buf, len);
    int const type = NNB_Get8(&r);
    int const dest = NNB_Get8(&r);
    if (!r.ok || type != EXNET_PT_PROXY)
        return len;

    if (myconnectindex == connecthead)
    {
        nnb_writer_t sender = NNB_WriterAt(buf, len, 1);
        NNB_Put8(&sender, *from);   // rewrite to the sender so the recipient knows who spoke

        if (dest == 255)
        {
            // READY is relayed after translating its generation below.
            if (len > 2 && buf[2] != EXNET_PT_READY)
                for (int i = connecthead; i >= 0; i = connectpoint2[i])
                    if (i != myconnectindex && i != *from && ExNet_SlotActive(i) && !s_gone[i])
                        mmulti_sendpacket(i, buf, len);
            Bmemmove(buf, buf + 2, len - 2);
            return len - 2;
        }
        if (dest == myconnectindex)
        {
            Bmemmove(buf, buf + 2, len - 2);
            return len - 2;
        }
        if (ExNet_SlotActive(dest) && !s_gone[dest])
            mmulti_sendpacket(dest, buf, len);
        return 0;
    }

    if (*from == connecthead)
    {
        *from = dest;              // the master rewrote this to the true sender
        Bmemmove(buf, buf + 2, len - 2);
        return len - 2;
    }

    LOG_F(ERROR, "Exhumed net: relayed packet from %d, expected master %d", *from, connecthead);
    return 0;
}

// ---------------------------------------------------------------------------
// Input (de)serialisation.  Only the six fields the game loop actually fills
// travel; .h and .i are never written by GetLocalInput() so sending them would
// just be noise on the wire.
// ---------------------------------------------------------------------------
#define EXNET_INPUT_BYTES 22

static void ExNet_PackInput(nnb_writer_t *w, const PlayerInput *in)
{
    NNB_Put32(w, (uint32_t)in->xVel);
    NNB_Put32(w, (uint32_t)in->yVel);
    NNB_Put32(w, (uint32_t)in->nAngle);
    NNB_Put32(w, (uint32_t)in->horizon);
    NNB_Put16(w, in->buttons);
    NNB_Put16(w, (uint16_t)in->nTarget);
    NNB_Put8(w, (uint8_t)in->nItem);
    NNB_Put8(w, (uint8_t)in->i);    // NNBuild: the match's --zeroping fields
}

static void ExNet_UnpackInput(nnb_reader_t *r, PlayerInput *in)
{
    Bmemset(in, 0, sizeof(*in));
    in->xVel    = (int32_t)NNB_Get32(r);
    in->yVel    = (int32_t)NNB_Get32(r);
    in->nAngle  = (fix16_t)NNB_Get32(r);
    in->horizon = (fix16_t)NNB_Get32(r);
    in->buttons = NNB_Get16(r);
    in->nTarget = (int16_t)NNB_Get16(r);
    in->nItem   = (int8_t)NNB_Get8(r);
    in->i       = (char)NNB_Get8(r);
}

// ---------------------------------------------------------------------------
// Async netplay: the host's side and the player's (the state is above).
// ---------------------------------------------------------------------------
void ExNet_SetAsync(int on) { s_asyncChoice = on; }
void ExNet_SetRespawn(int on) { s_respawnChoice = on; }

// A picked up item comes back after a while on every level, not only on the
// multiplayer levels (PlayerCheckItemRespawnOrDelete): the host's choice
// (--respawn), the same on every machine (the roster, the state a newcomer
// gets, a demo's roster). 0 outside a network game.
int g_exItemsRespawn;

// The count of ticks starts again at 0 (a level, a player taken in).
static void ExNet_AsyncReset(void)
{
    s_pushThrough = -1;
    s_viewLastValid = false;
    NNB_PredictEaseStop(&s_viewEase);
    s_cameraGap = {};
    s_cameraFraction = {};
    s_tickEnd = 0;
    s_ringFrom = 0;
    s_inputAt = (int32_t)totalclock;
    s_inputTaken = 0;
    s_velocity = {};
    for (int p = 0; p < kMaxPlayers; p++)
    {
        NNB_AsyncInReset(&s_asyncIn[p]);
        s_asyncLast[p] = s_asyncCarry[p] = {};
        s_asyncLast[p].nItem = s_asyncCarry[p].nItem = -1;
        NNB_AsyncBaseReset(&s_asyncBase[p]);
        s_asyncEnd[p] = 0;
    }
    NNB_AsyncClockReset(&s_asyncClock);
    timerSlewClockStop();   // and a move of the input clock still being made
    NNB_AsyncOwedReset(&s_asyncOwed);
}

// ---------------------------------------------------------------------------
// Lag compensation (glue/nnbrewind.h). A player sees the others where they
// were some ticks ago: the newest tick its machine has run, while the input
// it makes now is played by the match later. So every input says, in four
// bits of its buttons no key uses (kButtonRewindMask), how many ticks old the
// view was that it was made in; every machine keeps where each player's body
// was at the start of the last ticks (ExNet_RewindRecord, once a tick); and
// for the length of a trace a player's weapon makes, the other players stand
// where that player saw them (ExNet_RewindOthers: the sword in gun.cpp, the
// pistol's and the M-60's bullet in bullet.cpp).
// The places kept are not part of a state: a machine that takes one keeps its
// own, which are the host's when it was in step, and after a few ticks in any
// case.
// ---------------------------------------------------------------------------
#define EXNET_TICKS_A_SECOND 30
static nnb_rewind_t s_rewind;                   // by player number
static int32_t      s_rewindLead[kMaxPlayers];  // host, by slot: how far ahead of its tick each player's last input came
// By player number: how old its view was in its input of each of the last
// ticks (a tick's inputs are gone from sPlayerInput once the game has changed
// them, and the pistol's bullet is traced a tick after the input fired it).
static uint8_t      s_rewindAge[NNB_REWIND_TICKS][kMaxPlayers];
static int32_t      s_rewindAgeTick[NNB_REWIND_TICKS];

static inline uint32_t ExNet_RewindBits(PlayerInput const &in) { return (in.buttons & kButtonRewindMask) >> kButtonRewindShift; }

int ExNet_RewindBitsOf(PlayerInput const &in) { return (int)ExNet_RewindBits(in); }

static inline void ExNet_RewindSetBits(PlayerInput &in, uint32_t age)
{
    in.buttons = (uint16_t)((in.buttons & ~kButtonRewindMask) | (age << kButtonRewindShift));
}

// A new count of ticks (a level, a newcomer taken in): nothing kept, on every
// machine at the same tick.
static void ExNet_RewindNewCount(void)
{
    NNB_RewindReset(&s_rewind);
    Bmemset(s_rewindLead, 0, sizeof(s_rewindLead));
    Bmemset(s_rewindAge, 0, sizeof(s_rewindAge));
    for (auto &tick : s_rewindAgeTick)
        tick = -1;
}

// The host: what the input of the player in slot <p> may claim (its round
// trip time bounds it, and nothing at all with --nolagcomp).
static void ExNet_RewindBound(int p, PlayerInput &in)
{
    ExNet_RewindSetBits(in, NNB_RewindAllowed(ExNet_RewindBits(in), mmulti_slotrtt(p), EXNET_TICKS_A_SECOND, s_rewindLead[p],
                                              g_nnbNoLagComp != 0));
    in.i = (char)NNB_ZpMatchStamp();    // and the match's --zeroping fields (glue/nnbzpfields.h)
}

// The match's --zeroping fields an input says (glue/nnbzpfields.h): what the
// host stamped on it, the same on every machine.
int ExNet_ZpMatchOf(PlayerInput const &in) { return NNB_ZpMatchOf((uint8_t)in.i); }

// At the start of tick <t>, before it runs, with its inputs in sPlayerInput:
// where everybody is, and how old everybody's view was. Where: the body, the
// sprite the others are drawn from and a shot is tried against.
static void ExNet_RewindRecord(uint32_t t, bool inputsOnly = false)
{
    uint8_t *const ages = s_rewindAge[t & (NNB_REWIND_TICKS - 1)];
    Bmemset(ages, 0, sizeof(s_rewindAge[0]));
    s_rewindAgeTick[t & (NNB_REWIND_TICKS - 1)] = (int32_t)t;
    for (int p = 0; p < numplayers && p < kMaxPlayers; p++)
    {
        if (!ExNet_SlotActive(p))
            continue;
        int const player = ExNet_PlayerForSlot(p);
        if ((unsigned)player >= kMaxPlayers)
            continue;
        // A player who left is out of the match from its tick on, the same
        // tick on every machine (s_gone alone is set when the news came,
        // which is not the same moment everywhere).
        bool const gone = s_gone[p] && t >= s_goneTick[p];
        // (Not in lockstep, whose inputs are not the host's to bound.)
        if (s_async && !gone)
            ages[player] = (uint8_t)ExNet_RewindBits(inputsOnly ? s_ring[p][t & EXNET_RINGMASK] : sPlayerInput[player]);
        if (inputsOnly)
            continue;
        int const i = PlayerList[player].nSprite;
        if ((unsigned)i >= kMaxSprites)
            continue;
        spritetype const &spr = sprite[i];
        bool const alive = !gone && !ExNet_PlayerSpectates(player) && PlayerList[player].nHealth > 0
                           && spr.statnum == 100 && (unsigned)spr.sectnum < (unsigned)numsectors;
        NNB_RewindRecord(&s_rewind, player, (int32_t)t, spr.x, spr.y, spr.z, spr.sectnum, alive, 1024);
    }
}

// How old player <nPlayer>'s view was in its input of the tick <since> ticks
// before the one being run (0: this tick's).
int ExNet_RewindAge(int nPlayer, int since)
{
    int32_t const tick = (int32_t)s_netTick - since;
    if (!s_enabled || (unsigned)nPlayer >= kMaxPlayers || tick < 0 || s_rewindAgeTick[tick & (NNB_REWIND_TICKS - 1)] != tick)
        return 0;
    return s_rewindAge[tick & (NNB_REWIND_TICKS - 1)][nPlayer];
}

// Player <nPlayer> makes a trace for a shot its input of <since> ticks ago
// fired (0: this tick's): the others go where it saw them then. Returns how
// many sprites were moved, listed in <out> for ExNet_RewindBack; *players:
// how many players that is.
// A player under water has a double in the sector above, which is what is hit
// from there (FuncPlayer keeps it at the body's place): it goes with the body,
// by the same rule.
static int ExNet_RewindOthersTo(int nPlayer, int32_t tick, exnet_rewound_t *out, int *players);

int ExNet_RewindOthers(int nPlayer, int since, exnet_rewound_t *out, int *players)
{
    if (players)
        *players = 0;
    // (Or our own weapon is run ahead of the match, gun.cpp: the tick and the
    // input are those.)
    uint32_t const age = g_gunAhead ? ExNet_RewindBits(sPlayerInput[nPlayer]) : (uint32_t)ExNet_RewindAge(nPlayer, since);
    if (!age || !s_async || numplayers < 2)
        return 0;
    // (Not older than what is kept, NNB_REWIND_TICKS of them: more than the
    // oldest view an input can name and the tick a bullet is traced after
    // its input, so this does not cut anything short.)
    int32_t const tick = max((g_gunAhead ? Gun_AheadNow() : (int32_t)s_netTick) - since - (int32_t)age, (int32_t)s_netTick - (NNB_REWIND_TICKS - 1));
    if (g_gunAhead && tick >= (int32_t)s_netTick)
        return 0;
    return ExNet_RewindOthersTo(nPlayer, tick, out, players);
}

// ... where they were at the start of tick <tick> (a projectile moved on by its
// shooter's lag, --zeroping projectiles: bullet.cpp).
int ExNet_RewindOthersAt(int nPlayer, int32_t tick, exnet_rewound_t *out)
{
    if (g_nnbAhead || !s_async || numplayers < 2)
        return 0;
    return ExNet_RewindOthersTo(nPlayer, max(tick, (int32_t)s_netTick - (NNB_REWIND_TICKS - 1)), out, NULL);
}

static int ExNet_RewindOthersTo(int nPlayer, int32_t tick, exnet_rewound_t *out, int *players)
{
    int n = 0;
    for (int p = 0; p < numplayers && p < kMaxPlayers; p++)
    {
        if (!ExNet_SlotActive(p) || (s_gone[p] && s_netTick >= s_goneTick[p]))    // (out of the match as of this tick)
            continue;
        int const q = ExNet_PlayerForSlot(p);
        if (q == nPlayer || (unsigned)q >= kMaxPlayers || ExNet_PlayerSpectates(q) || PlayerList[q].nHealth <= 0)
            continue;
        int const i = PlayerList[q].nSprite;
        auto const at = NNB_RewindAt(&s_rewind, q, tick);
        if (!at || (unsigned)i >= kMaxSprites || sprite[i].statnum != 100 || (unsigned)sprite[i].sectnum >= (unsigned)numsectors
            || (unsigned)at->sect >= (unsigned)numsectors)
            continue;
        out[n].spr = (int16_t)i;
        out[n].sect = sprite[i].sectnum;
        out[n].cstat = sprite[i].cstat;
        out[n].pos = sprite[i].xyz;
        n++;
        if (players)
            ++*players;
        sprite[i].x = at->x;
        sprite[i].y = at->y;
        sprite[i].z = at->z;
        if (at->sect != sprite[i].sectnum)
            changespritesect(i, at->sect);

        int const d = nDoppleSprite[q];
        if ((unsigned)d >= kMaxSprites || sprite[d].statnum != 100 || (unsigned)sprite[d].sectnum >= (unsigned)numsectors)
            continue;
        out[n].spr = (int16_t)d;
        out[n].sect = sprite[d].sectnum;
        out[n].cstat = sprite[d].cstat;
        out[n].pos = sprite[d].xyz;
        n++;
        sprite[d].x = at->x;
        sprite[d].y = at->y;
        sprite[d].z = at->z;
        int const above = SectAbove[at->sect];
        if (above > -1 && above < numsectors)
        {
            if (above != sprite[d].sectnum)
                changespritesect(d, above);
            sprite[d].cstat = 0x101;
        }
        else
            sprite[d].cstat = 0x8000;
    }
    return n;
}

void ExNet_RewindBack(exnet_rewound_t const *list, int n)
{
    for (int k = n - 1; k >= 0; k--)
    {
        int const i = list[k].spr;
        sprite[i].xyz = list[k].pos;
        sprite[i].cstat = list[k].cstat;
        if (sprite[i].sectnum != list[k].sect)
            changespritesect(i, list[k].sect);
    }
}

// A trace of player <nPlayer>'s weapon, from <x>, <y>, <z> in sector <sect>
// towards <ang>: ExNet_RewindShotBegin right before it (the others go where
// the player saw them), ExNet_RewindShotBack right after it (they return,
// before anybody is hurt: a death acts on where the body is), and
// ExNet_RewindShotEnd when the shot is over.
// Testing aid: NNB_REWINDLOG=1 says of every such shot whether it hurt another
// player, how far the nearest one was and whether it could be seen (as they
// stand now, not as they were put back), and how far beside that player the
// shot went, as it stands now and as it was tried. <what>: the weapon (0 the
// sword, 1 the pistol, 2 the M-60).
void ExNet_RewindShotBegin(exnet_rewindshot_t *shot, int nPlayer, int since, int what, int32_t x, int32_t y, int32_t z, int sect,
                           int ang)
{
    bool const rewindLog = NNB_LogMatchShot();
    shot->n = 0;
    shot->log = 0;
    if (!s_enabled || numplayers < 2 || (unsigned)nPlayer >= kMaxPlayers)
        return;
    if (g_gunAhead)
    {
        shot->n = ExNet_RewindOthers(nPlayer, since, shot->list, NULL);
        return;
    }
    int nearSprite = -1;
    auto const aimOff = [&](int i) {   // how far beside sprite i the shot goes, in units at that sprite
        int d = (getangle(sprite[i].x - x, sprite[i].y - y) - ang) & 2047;
        if (d > 1023)
            d -= 2048;
        double const dx = sprite[i].x - x, dy = sprite[i].y - y;
        return (int)(d * 3.14159265 / 1024.0 * sqrt(dx * dx + dy * dy));
    };
    if (rewindLog)
    {
        shot->log = 1;
        shot->player = nPlayer;
        shot->what = what;
        shot->age = ExNet_RewindAge(nPlayer, since);
        shot->nearDist = -1;
        shot->nearSeen = shot->offNow = shot->offBack = 0;
        for (int q = 0; q < kMaxPlayers; q++)
        {
            int const i = PlayerList[q].nSprite;
            shot->health[q] = -1;
            if (q >= nTotalPlayers || (unsigned)i >= kMaxSprites || sprite[i].statnum != 100)
                continue;
            shot->health[q] = PlayerList[q].nHealth;
            if (q == nPlayer || PlayerList[q].nHealth <= 0 || ExNet_PlayerSpectates(q) || (sprite[i].cstat & 0x8000)
                || (unsigned)sprite[i].sectnum >= (unsigned)numsectors)
                continue;
            double const dx = sprite[i].x - x, dy = sprite[i].y - y;
            int const d = (int)sqrt(dx * dx + dy * dy);
            if (shot->nearDist < 0 || d < shot->nearDist)
            {
                shot->nearDist = d;
                nearSprite = i;
                shot->offNow = aimOff(i);
                shot->nearSeen = (unsigned)sect < (unsigned)numsectors
                                 && cansee(sprite[i].x, sprite[i].y, sprite[i].z - (GetSpriteHeight(i) >> 1), sprite[i].sectnum, x, y, z, sect);
            }
        }
    }
    shot->n = ExNet_RewindOthers(nPlayer, since, shot->list, &shot->players);
    if (rewindLog && nearSprite >= 0)
        shot->offBack = aimOff(nearSprite);
}

void ExNet_RewindShotBack(exnet_rewindshot_t *shot)
{
    ExNet_RewindBack(shot->list, shot->n);
    shot->n = 0;
}

void ExNet_RewindShotEnd(exnet_rewindshot_t *shot)
{
    ExNet_RewindShotBack(shot);     // (if the trace was never made)
    if (!shot->log)
        return;
    shot->log = 0;
    int hurt = -1;
    for (int q = 0; q < kMaxPlayers; q++)
        if (q != shot->player && shot->health[q] > 0 && PlayerList[q].nHealth < shot->health[q])
            hurt = q;
    LOG_F(INFO, "Lag compensation: tick %d player %d shot tile %d, view %d ticks old, %d players put back, nearest %d away %s, aimed %d beside where it is and %d beside where it was tried: %s",
          (int)s_netTick, shot->player, shot->what, shot->age, shot->players, shot->nearDist,
          shot->nearSeen ? "in sight" : "hidden", shot->offNow, shot->offBack, hurt >= 0 ? "hit" : "miss");
}

// Host: what a late input did that its tick's stand-in did not, kept for the
// player's next tick: its turning adds up, and a cheat or an item used happens
// then. A late fire press is carried even if the next input is its release.
static void ExNet_AsyncCarry(int p, PlayerInput &carry, PlayerInput const &late, int32_t tick)
{
    NNB_AsyncCarryLate(&s_asyncBase[p], tick, EXNET_OWED_N, late, ExNet_Owed{});   // (its way less its stand-in's)
    carry.buttons |= late.buttons & EXNET_ONESHOT_BUTTONS;
    if (late.nItem > -1)
        carry.nItem = late.nItem;
}

static void ExNet_AsyncTakeCarry(int p, PlayerInput &in, PlayerInput &carry)
{
    NNB_AsyncTakeCarry(&s_asyncBase[p], EXNET_OWED_N, in, ExNet_Owed{});
    in.buttons |= carry.buttons;
    if (in.nItem < 0)
        in.nItem = carry.nItem;
    carry = {};
    carry.nItem = -1;
}

// Missing input retains the game's held movement and buttons. The shared
// stand-in records any extrapolated turn before late input is applied.
static void ExNet_AsyncStandIn(int p, PlayerInput &in, int32_t tick)
{
    PlayerInput const &last = s_asyncLast[p];
    in = last;
    in.nAngle = 0;
    in.buttons &= ~EXNET_ONESHOT_BUTTONS;
    in.nItem = -1;
    if (!NNB_AsyncStandInHolds(&s_asyncIn[p]))
    {
        in.xVel = in.yVel = 0;
        in.buttons = 0;
    }
    else
        in.buttons &= ~NNB_AsyncUnheldFire(s_asyncBase[p], s_asyncIn[p].missing);
    NNB_AsyncStandInMade(&s_asyncBase[p], tick, EXNET_OWED_N, in, ExNet_Owed{}, 1, s_asyncIn[p].missing);
    ExNet_AsyncTakeCarry(p, in, s_asyncCarry[p]);
    ExNet_RewindBound(p, in);
}

// Host: a player's input <n> came. It fills its own tick if that is still to
// be made (inputs come in order: the player's next one), and is otherwise
// carried into the next. An input not numbered as the next expected is one of
// before the count started again (a level, a player taken in), still on its
// way then: not this count's.
static void ExNet_AsyncReceive(int p, uint32_t n, PlayerInput const &in)
{
    if ((s_gone[p] && p != ExNet_AdmitSlot()) || n != (uint32_t)s_asyncIn[p].next)
        return;
    NNB_SilenceHeard(&s_heard, p, timerGetTicks());
    NNB_StreamHostHeard(&s_streamHost, p);   // (the state stream: a newcomer is in)
    NNB_AsyncObserveInput(&s_asyncBase[p], s_asyncIn[p].next, in, ExNet_Owed{}, in.buttons & kButtonFire);
    s_asyncLast[p] = in;
    int32_t const k = NNB_AsyncArrived(&s_asyncIn[p], (int32_t)s_tickEnd);
    s_rewindLead[p] = k - (int32_t)s_tickEnd;
    if ((uint32_t)k < s_asyncEnd[p])
    {
        s_asyncIn[p].late++;
        s_asyncCarry[p].buttons |= s_asyncBase[p].pressedFire;
        ExNet_AsyncCarry(p, s_asyncCarry[p], in, k);
        return;
    }
    if (s_asyncEnd[p] - s_netTick >= EXNET_RINGSIZ - 8)
        return;     // absurdly early; the ring has no room for it
    PlayerInput &row = s_ring[p][s_asyncEnd[p] & EXNET_RINGMASK];
    row = in;
    ExNet_AsyncTakeCarry(p, row, s_asyncCarry[p]);
    ExNet_RewindBound(p, row);
    s_asyncEnd[p]++;
}

// Host: tick <t> is made (our own input for it is in the ring): every other
// player's input for it, its own or a stand-in, and all of them to everybody.
// Every EXNET_ASYNC_REPORT ticks (and once early: NNB_AsyncReportDue) it also
// tells each player how early its inputs came (its lead), for its clock.
// PowerSlave samples acceleration at 120 Hz, four times per simulation
// tick. Preserve that inertia in each bot's own input, including coasting.
static vec2_t s_botVelocity[kMaxPlayers];

static nnbots::Interest ExNet_Interest(int n)
{
    auto const &s = sprite[n];
    if (s.cstat & 32768) return nnbots::Ignore;
    switch (s.statnum)
    {
        case 99: case 101: case 102: case 103: case 104: case 105: case 107:
        case 118: case 119: case 120: case 121: case 122:
            return (s.cstat & 0x101) ? nnbots::Enemy : nnbots::Ignore;
        case 200: case 202: return nnbots::Projectile;
        case 201: return nnbots::Blast; // grenade, visible only after release
        case 906: case 907: case 908: case 937: case 938: return nnbots::Ammo;
        case 912: case 913: return nnbots::Health; // 914 is poison
        case 918: case 919: case 920: case 921: case 923: return nnbots::Powerup;
        case 949: case 950: return nnbots::Charge; // Magical Essence
        case 909: case 927: case 928: case 929: case 930: case 932: case 933:
        case 952: case 953: case 954: case 955: case 956: case 957: return nnbots::Weapon;
        case 945: case 946: case 947: case 948: return nnbots::Key;
        default: return nnbots::Ignore;
    }
}

static PlayerInput ExNet_NeutralInput()
{
    PlayerInput input{};
    input.nItem = -1;
    return input;
}

static PlayerInput ExNet_LocalInput()
{
    return nnbround::intermission() ? ExNet_NeutralInput() : sPlayerInput[nLocalPlayer];
}

static PlayerInput ExNet_BotInput(int slot)
{
    if (nnbround::intermission()) return ExNet_NeutralInput();
    nnbots::World w{};
    w.rules = nnbots::mode;
    w.hz = 30;
    w.height = 14080;
    w.interest = ExNet_Interest;
    w.card = [](int n) {
        int const key = sprite[n].statnum - 945;
        return (unsigned)key < 4 ? 0x1000 << key : 0;
    };
    w.requiredKeys = PressSectorKeys;
    w.underwater = [](int s) { return !!(SectFlag[s] & kSectUnderwater); };
    w.danger = [](int s) { return SectDamage[s] > 0; };
    w.lift = [](int s) {
        // init.cpp moves the original effect tag to hitag. These
        // floors cycle on their own or move when stepped on.
        switch (sector[s].hitag % 1000)
        {
            case 7: case 10: case 13: return nnbots::AutomaticLift;
            default: return nnbots::NoLift;
        }
    };
    for (int i = 0; i < numplayers; ++i)
    {
        int const j = ExNet_PlayerForSlot(i);
        if (j < 0 || s_gone[i] || ExNet_PlayerSpectates(j)) continue;
        auto const &p = PlayerList[j];
        int const n = p.nSprite;
        if ((unsigned)n >= MAXSPRITES || (unsigned)sprite[n].sectnum >= (unsigned)numsectors ||
            p.nHealth <= 0) continue;
        auto &a = w.players[i];
        a.sprite = n;
        a.human = !nnbots::controls(i);
        a.firing = p.bIsFiring != 0;
        a.eyeZ = sprite[n].z + eyelevel[j];
        a.angle = fix16_to_int(p.q16angle);
        a.health = max(1, p.nHealth * 100 / KexInv_MaxHealth(j));
        a.team = PlayerColourIndex(j);
        if (slot != i) continue;
        a.swimming = !!(SectFlag[sprite[n].sectnum] & kSectUnderwater);
        a.keys = (uint16_t)p.keys;
        auto available = [&](int item) { return p.items[item] > 0 && p.nMagic >= nItemMagic[item]; };
        a.healing = available(kItemHeart);
        for (int item : {kItemHeart, kItemInvisibility, kItemInvincibility, kItemDoubleDamage})
            if (p.items[item] > 0 && !available(item)) a.needsCharge = true;
        // Keep enough magic for a heart if already wounded. A second
        // defensive item would be wasted while the first is running.
        if (a.health >= 60 || !a.healing)
        {
            if (!p.invincibility && !nPlayerInvisible[j] && available(kItemInvincibility))
                a.combatItem = kItemInvincibility;
            else if (!p.invincibility && !nPlayerInvisible[j] && available(kItemInvisibility))
                a.combatItem = kItemInvisibility;
            else if (!nPlayerDouble[j] && available(kItemDoubleDamage))
                a.combatItem = kItemDoubleDamage;
        }
        switch (p.nCurrentWeapon)
        {
            case kWeaponSword: a.style = nnbots::Melee; a.range = 860; break;
            case kWeaponFlamer: a.style = nnbots::Automatic; a.speed = 400; break;
            case kWeaponM60: a.style = nnbots::Automatic; break;
            case kWeaponGrenade: a.style = nnbots::Explosive; a.speed = 300; break;
            case kWeaponStaff: a.style = nnbots::Explosive; a.speed = 600; break;
            case kWeaponRing: a.style = nnbots::Missile; break;
        }
        if (p.nCurrentWeapon >= kWeaponMummified) continue;
        for (int weapon : { kWeaponM60, kWeaponStaff, kWeaponRing, kWeaponFlamer, kWeaponPistol, kWeaponGrenade, kWeaponSword })
        {
            if (!(nPlayerWeapons[j] & (1 << weapon)) || (weapon && p.nAmmo[weapon] <= 0)) continue;
            if (a.swimming && (weapon == kWeaponPistol || weapon == kWeaponM60 || weapon == kWeaponFlamer))
                continue;
            if (a.upgrade < 0) a.upgrade = weapon;
            if (weapon != kWeaponGrenade && weapon != kWeaponStaff && a.close < 0) a.close = weapon;
            if (weapon == kWeaponM60 && weapon != p.nCurrentWeapon) a.shortWeapon = weapon;
            if (weapon == kWeaponStaff && weapon != p.nCurrentWeapon)
            {
                a.longWeapon = weapon;
                a.longExplosive = true;
            }
        }
        if (a.upgrade == p.nCurrentWeapon || (p.nCurrentWeapon == kWeaponStaff && p.nAmmo[kWeaponStaff] > 0))
            a.upgrade = -1;
        a.upgradeExplosive = a.upgrade == kWeaponStaff || a.upgrade == kWeaponGrenade;
    }

    auto const &a = w.players[slot];
    auto const cmd = nnbots::think(w, slot);
    PlayerInput in{};
    in.nTarget = cmd.target;
    in.nItem = cmd.heal ? kItemHeart : cmd.item;
    in.nAngle = fix16_from_int(cmd.turn);
    in.horizon = fix16_from_int(clamp(92 + cmd.pitch, 0, 184));
    if (cmd.jump) in.buttons |= kButtonJump;
    if (cmd.crouch) in.buttons |= kButtonCrouch;
    if (cmd.fire) in.buttons |= kButtonFire;
    if (cmd.use) in.buttons |= kButtonOpen;
    if ((unsigned)cmd.weapon <= kWeaponRing) in.buttons |= (cmd.weapon + 1) << 13;
    auto &v = s_botVelocity[slot];
    if (a.health <= 0) v = {};
    int dx, dy;
    nnbots::movement(cmd, a.angle, 12 * 16384, dx, dy);
    for (int i = 0; i < 4; ++i)
    {
        v.x += dx;
        v.y += dy;
        v.x -= (v.x >> 5) + (v.x >> 6);
        v.y -= (v.y >> 5) + (v.y >> 6);
    }
    in.xVel = v.x;
    in.yVel = v.y;
    return in;
}


#define EXNET_ASYNC_REPORT 16
static void ExNet_AsyncSendTick(uint32_t t)
{
    uint16_t mask = 0;
    for (int p = 0; p < numplayers && p < kMaxPlayers; p++)
        if (ExNet_InTick(p, t))
            mask |= 1u << p;

    for (int p = 0; p < kMaxPlayers; p++)
    {
        if (!(mask & (1u << p)) || p == myconnectindex)
            continue;
        while (s_asyncEnd[p] <= t)
        {
            PlayerInput &row = s_ring[p][s_asyncEnd[p] & EXNET_RINGMASK];
            if (ExNet_GoneAt(p, s_asyncEnd[p]))
            {
                row = {};
                row.nItem = -1;
            }
            else if (nnbots::controls(p))
                row = ExNet_BotInput(p);
            else
                ExNet_AsyncStandIn(p, row, (int32_t)s_asyncEnd[p]);
            s_asyncEnd[p]++;
        }
    }

    uint8_t pkt[1 + 4 + 2 + kMaxPlayers + kMaxPlayers * EXNET_INPUT_BYTES];
    nnb_writer_t w = NNB_Writer(pkt, sizeof(pkt));
    NNB_Put8(&w, EXNET_PT_TICK);
    NNB_Put32(&w, t);
    NNB_Put16(&w, mask);
    if (NNB_AsyncReportDue((int32_t)t, EXNET_ASYNC_REPORT, 1))
    {
        static int const asyncLog = Bgetenv("NNB_ASYNCLOG") ? 1 : 0;   // testing aid
        for (int p = 0; p < kMaxPlayers; p++)
        {
            if (!(mask & (1u << p)) || p == connecthead)
                continue;
            if (asyncLog)
                LOG_F(INFO, "async: tick %u player %d lead %d late %d stand-ins %d", t, p,
                      (int)NNB_AsyncLeadByte(&s_asyncIn[p]), (int)s_asyncIn[p].late, (int)s_asyncIn[p].standins);
            NNB_Put8(&w, (uint8_t)NNB_AsyncLeadByte(&s_asyncIn[p]));
            NNB_AsyncNewReport(&s_asyncIn[p]);
        }
    }
    for (int p = 0; p < kMaxPlayers; p++)
        if (mask & (1u << p))
        {
            ExNet_PackInput(&w, &s_ring[p][t & EXNET_RINGMASK]);
            s_ringHave[p][t & EXNET_RINGMASK] = 1;
        }
    ExNet_Broadcast(pkt, w.len);
    s_tickEnd = t + 1;
}

// Player: the host's inputs of tick <t>.
static void ExNet_AsyncGetTick(nnb_reader_t *r)
{
    uint32_t const t = NNB_Get32(r);
    uint16_t const mask = NNB_Get16(r);
    if (!r->ok || t != s_tickEnd)
        return;     // one of before the count started again
    if (t - s_netTick >= EXNET_RINGSIZ)
    {
        // This machine has not run a tick for seconds and the ring is full.
        // Up to 1.0.38 the tick was thrown away, and with it every later one:
        // the player stood there for good. With a host whose state can be
        // taken (state sync) the newest ticks are kept instead, and the state
        // brings this machine to them.
        if (!ExNet_ResyncApplies())
            return;
        if (!s_ringFrom)
            LOG_F(WARNING, "Exhumed net: more than %d ticks behind the match; waiting for the host's state", EXNET_RINGSIZ);
        s_ringFrom = t - (EXNET_RINGSIZ - 1);
    }
    if (NNB_AsyncReportDue((int32_t)t, EXNET_ASYNC_REPORT, 1))
        for (int p = 0; p < kMaxPlayers; p++)
        {
            if (!(mask & (1u << p)) || p == connecthead)
                continue;
            int const lead = (int8_t)NNB_Get8(r);
            if (p == myconnectindex && r->ok)
                NNB_AsyncClockReport(&s_asyncClock, lead);   // how early our inputs arrive
        }
    PlayerInput in[kMaxPlayers];
    for (int p = 0; p < kMaxPlayers; p++)
        if (mask & (1u << p))
            ExNet_UnpackInput(r, &in[p]);
    if (!r->ok)
        return;
    for (int p = 0; p < kMaxPlayers; p++)
        if ((mask & (1u << p)) && ExNet_InTick(p, t))
        {
            // Ours: what the match runs takes the place of what we predicted
            // with (the prediction adds up our rows from the match's tick on),
            // and what it lacks of our turning (a stand-in) goes into our
            // next input, as the host puts it into our next tick.
            if (p == myconnectindex && !ExNet_IsServer())
            {
                bool const made = (int32_t)(s_sendTick - t) > 0, nextMade = (int32_t)(s_sendTick - (t + 1)) > 0;
                if (made && (s_mine[t & EXNET_RINGMASK].buttons & ~in[p].buttons & kButtonFire))
                    NNB_AheadDelayedTrigger(t);
                NNB_AsyncOwedHostRow(&s_asyncOwed, EXNET_OWED_N, made ? &s_mine[t & EXNET_RINGMASK] : nullptr, in[p],
                                     nextMade ? &s_mine[(t + 1) & EXNET_RINGMASK] : nullptr, ExNet_Owed{});
                if (made)
                    s_mine[t & EXNET_RINGMASK] = in[p];
            }
            Bmemcpy(&s_ring[p][t & EXNET_RINGMASK], &in[p], sizeof(in[p]));
            s_ringHave[p][t & EXNET_RINGMASK] = 1;
        }
    s_tickEnd = t + 1;
}

// ---------------------------------------------------------------------------
// Async player: our own input in our view at once (the prediction). The
// match's last tick has our inputs up to s_netTick; ours from there to
// s_sendTick are on their way to the host and back. Run on from the match's
// state with them: the turning adds up, the look is the newest, and the
// walking is tried against the walls the way the game moves the player. None
// of this touches the match: the view is drawn from it, nothing else.
// ---------------------------------------------------------------------------
static int ExNet_Predicting(void)
{
    return s_enabled && s_async && !ExNet_IsServer() && !s_lateJoiner
        && PlayerList[nLocalPlayer].nHealth > 0 && !nFreeze && nSnakeCam < 0;
}

// The turning in our inputs the match has not run yet.
static fix16_t ExNet_PendingTurn(void)
{
    fix16_t turn = 0;
    if ((int32_t)(s_sendTick - s_netTick) > 0 && s_sendTick - s_netTick < EXNET_RINGSIZ)
        for (uint32_t n = s_netTick; n != s_sendTick; n++)
            turn += s_mine[n & EXNET_RINGMASK].nAngle;
    return turn;
}

static fix16_t ExNet_PredictedAngle(void)
{
    uint32_t const tick = max(s_sendTick, s_netTick);
    auto const aim = NNB_AsyncAimAt(s_asyncOwed, tick, s_sendTick, s_tickEnd, EXNET_RINGSIZ,
                                    [](int t) -> PlayerInput const & { return s_ring[myconnectindex][t & EXNET_RINGMASK]; },
                                    ExNet_Owed{});
    return aim.heading((uint32_t)PlayerList[nLocalPlayer].q16angle + ExNet_PendingTurn() + nPlayerDAng);
}

// The direction our walking goes (PlayerInterruptKeys): the way we look in
// our view, not the way the match's last tick has us look.
int ExNet_MoveAngle(int ang)
{
    if (!ExNet_Predicting())
        return ang;
    return fix16_to_int(ExNet_PredictedAngle()) & kAngleMask;
}

bool ExNet_AsyncPlayer(void)
{
    return s_enabled && s_async && !ExNet_IsServer() && s_activePlayers > 1;
}

struct ExNetPlace
{
    int32_t x, y, z;
    int16_t sect;
    int32_t eye;    // the eyes' height above the feet (eyelevel; crouching lowers it)
};
extern short nActionEyeLevel[];

// Where the view's walking put us after each of our inputs the match has not
// run (ExNet_PredictWalk), for our weapon run ahead of the match.
static ExNetPlace s_ownPlace[EXNET_RINGSIZ];
// Impulse at the start of each tick already run with our local inputs.
// The staff fires during MoveWeapons, after the player moved that tick.
static vec2_t s_aheadPush[EXNET_RINGSIZ];
static uint32_t s_ownPlaceFrom, s_ownPlaceEnd;

// Testing aid (NNB_ASYNCLOG): where the view put us after each of our inputs,
// to compare with where the match's tick for it put us (ExNet_PredictCheck).
static int32_t s_predX[EXNET_RINGSIZ], s_predY[EXNET_RINGSIZ];
static uint8_t s_predHave[EXNET_RINGSIZ];
static int const s_predLog = Bgetenv("NNB_ASYNCLOG") ? 1 : 0;

// Where our walking takes us from the match's last tick: after all of our
// inputs the match has not run yet (*cur) and after all but the newest
// (*prev). As the game moves a player (FuncPlayer, movesprite): halved in
// water, doubled for the dolphin, halved for a mummy; the walls stop it, a
// step it can climb does not. Our own body does not stand in the way.
static int32_t s_ownStep;   // how far the newest input moved us (as totalvel)
static int ExNet_PredictWalk(ExNetPlace *prev, ExNetPlace *cur)
{
    s_ownPlaceFrom = s_ownPlaceEnd = s_netTick;
    s_ownStep = (unsigned)nLocalPlayer < kMaxPlayers ? totalvel[nLocalPlayer] : 0;
    int32_t const pending = (int32_t)(s_sendTick - s_netTick);
    if (pending > 64 || bSlipMode)
        return 0;
    int const nPlayer = nLocalPlayer;
    int const nSprite = PlayerList[nPlayer].nSprite;
    if ((unsigned)nSprite >= (unsigned)kMaxSprites)
        return 0;
    spritetype *const pSprite = &sprite[nSprite];
    if ((unsigned)pSprite->sectnum >= (unsigned)numsectors)
        return 0;
    // The host can catch up to (or pass) our newest input after a
    // suspension. Keep drawing this player's walk on the input clock.
    // Switching to the delayed world fraction here and back on the next
    // input used to compress most of a step into one picture.
    if (pending <= 0)
    {
        auto const &old = PlayerList[nPlayer].opos;
        *prev = { old.x, old.y, old.z, pSprite->sectnum, oeyelevel[nPlayer] };
        *cur = { pSprite->x, pSprite->y, pSprite->z, pSprite->sectnum, eyelevel[nPlayer] };
        return 1;
    }
    // Tracked fields use their address in the game's sprite array.
    uspritetype p;
    Bmemcpy(&p, pSprite, sizeof(p));
    int32_t const clipDist = (int8_t)pSprite->clipdist << 2;
    int32_t const height = GetSpriteHeight(nSprite);
    int32_t const step = -Kex_PlayerStep();
    int const nDopple = nDoppleSprite[nPlayer];
    uint16_t const cstat = pSprite->cstat;
    uint16_t const dcstat = (unsigned)nDopple < kMaxSprites ? sprite[nDopple].cstat : 0;
    pSprite->cstat &= ~(CSTAT_SPRITE_BLOCK | CSTAT_SPRITE_BLOCK_HITSCAN);
    if ((unsigned)nDopple < kMaxSprites)
        sprite[nDopple].cstat &= ~(CSTAT_SPRITE_BLOCK | CSTAT_SPRITE_BLOCK_HITSCAN);

    int const action = PlayerList[nPlayer].nAction;
    bool crouched = action >= 6 && action <= 8;
    // The eyes' height, as FuncPlayer moves it: half the way down to a
    // crouch's a tick while crouch is held, half the way back to the height of
    // what the player was doing (nActionEyeLevel) once it is let go. The view
    // was at the match's height, so crouching and standing up came the round
    // trip late.
    int32_t eye = eyelevel[nPlayer];
    int32_t eyeAim = nActionEyeLevel[clamp(action, 0, 20)];
    bool const alive = PlayerList[nPlayer].nHealth > 0;
    vec2_t push = { nXDamage[nPlayer], nYDamage[nPlayer] };
    for (int32_t k = 0; k < pending; k++)
    {
        if (k == pending - 1)
            *prev = { p.x, p.y, p.z, p.sectnum, eye };
        PlayerInput const &in = s_mine[(s_netTick + k) & EXNET_RINGMASK];
        int32_t dx = in.xVel, dy = in.yVel;
        if (g_kexMode && (SectFlag[p.sectnum] & kSectUnderwater) && KexInv_DollCount(nPlayer) >= KEX_DOLLS_DOLPHIN)
            dx *= 2, dy *= 2;
        if (PlayerList[nPlayer].bIsMummified)
            dx /= 2, dy /= 2;
        if ((SectFlag[p.sectnum] & kSectUnderwater) || sector[p.sectnum].floorz < p.z)
            dx >>= 1, dy >>= 1;
        bool const grounded = PredictMoveSpriteZ(nSprite, p, height);
        // movesprite adds recoil after the water slowdown. The weapon's
        // kick and any knockback decay only on landing or in water.
        int32_t const tick = (int32_t)(s_netTick + k);
        if (k && tick <= s_pushThrough && g_nnbAheadState && g_nnbAheadState->runFrom >= 0
            && tick > g_nnbAheadState->runFrom && tick <= g_nnbAheadState->runTo)
            push = s_aheadPush[tick & EXNET_RINGMASK];
        dx += push.x;
        dy += push.y;
        uspritetype const beforeWalk = p;
        KexWall_ClipBegin(nSprite, CLIPMASK0);
        clipmove_old(&p.x, &p.y, &p.z, &p.sectnum, dx, dy, clipDist, height, step, CLIPMASK0);
        KexWall_ClipEnd();
        if (p.sectnum >= 0)
            pushmove_old(&p.x, &p.y, &p.z, &p.sectnum, clipDist, 5120, step, CLIPMASK0);
        if (p.sectnum < 0 || inside(p.x, p.y, p.sectnum) != 1)
            p = beforeWalk; // Keep the vertical step when horizontal movement is rejected.

        if (!PlayerList[nPlayer].bIsMummified)
        {
            bool const underwater = SectFlag[p.sectnum] & kSectUnderwater;
            int const decay = (int)underwater + (int)grounded;
            push.x /= 1 << decay;
            push.y /= 1 << decay;
            if (in.buttons & kButtonJump)
            {
                p.zvel = PlayerJumpVelocity(nPlayer, p.zvel, underwater, grounded, crouched);
                if (underwater)
                    eyeAim = nActionEyeLevel[10];
                else if (grounded && !crouched)
                    eyeAim = nActionEyeLevel[3];
            }
            else
            {
                bool const lowCeiling = height > sector[p.sectnum].floorz - sector[p.sectnum].ceilingz;
                crouched = !underwater && ((in.buttons & kButtonCrouch) || lowCeiling);
                if (underwater && (in.buttons & kButtonCrouch))
                    p.zvel = 2048, eyeAim = nActionEyeLevel[10];
                else if (in.buttons & kButtonCrouch)
                {
                    if (eye < nActionEyeLevel[6])
                        eye += (nActionEyeLevel[6] - eye) >> 1;
                    eyeAim = nActionEyeLevel[6];
                }
                else if (alive)
                {
                    eye += (eyeAim - eye) >> 1;
                    eyeAim = nActionEyeLevel[underwater ? 9 : lowCeiling ? 6 : 0];
                }
            }
        }
        s_ownPlace[(s_netTick + k) & EXNET_RINGMASK] = { p.x, p.y, p.z, p.sectnum, eye };
        s_ownPlaceEnd = s_netTick + k + 1;
        if (s_predLog)
        {
            uint32_t const n = (s_netTick + k) & EXNET_RINGMASK;
            s_predX[n] = p.x, s_predY[n] = p.y, s_predHave[n] = 1;
        }
    }

    pSprite->cstat = cstat;
    if ((unsigned)nDopple < kMaxSprites)
        sprite[nDopple].cstat = dcstat;
    *cur = { p.x, p.y, p.z, p.sectnum, eye };
    {
        uint32_t const dx = cur->x - prev->x, dy = cur->y - prev->y;
        s_ownStep = ksqrt(min<uint32_t>(dx * dx + dy * dy, INT_MAX));
    }
    return 1;
}

// The weapon's sway (DrawWeapons) of this player: as the match moves it
// (bobangle a step on in each tick the player moves, totalvel its size), but on
// this player's own inputs and walking, which come evenly on this computer's
// clock. The match's came a round trip later and in steps as its ticks came,
// unevenly over a network: the weapon jerked.
static struct
{
    bool valid;
    uint32_t tick;
    int phase, ophase;
} s_ownBob;

int ExNet_OwnBob(int *vel, int *angle)
{
    if (!ExNet_Predicting())
    {
        s_ownBob.valid = false;
        return 0;
    }
    if (!s_ownBob.valid)
        s_ownBob = { true, s_sendTick, bobangle, obobangle };
    int32_t n = (int32_t)(s_sendTick - s_ownBob.tick);
    if (n < 0 || n > 64)
        n = 1;
    for (; n > 0; n--)
    {
        s_ownBob.ophase = s_ownBob.phase;
        s_ownBob.phase = s_ownStep ? (s_ownBob.phase + PlayerBobStep()) & kAngleMask : 0;
    }
    s_ownBob.tick = s_sendTick;
    *vel = s_ownStep;
    *angle = angle_interpolate16(s_ownBob.ophase, s_ownBob.phase, ExNet_OwnSmooth(65536));
    return 1;
}

void ExNet_OwnBobSet(int angle)
{
    s_ownBob.phase = s_ownBob.ophase = angle;
}

// --zeroping: our weapon with the inputs the match has not played yet, from
// where the match has it (gun.cpp).
void ExNet_RunWeaponAhead(void)
{
    if (ExNet_ResyncQuiet())    // ticks are run again up to where the match was: what was drawn last stays
        return;
    int32_t const pending = (int32_t)(s_sendTick - s_netTick);
    int const nSprite = PlayerList[nLocalPlayer].nSprite;
    bool const run = g_nnbZeroPing && ExNet_Predicting() && s_activePlayers > 1 && pending >= 0 && pending <= 64
                     && (unsigned)nSprite < (unsigned)kMaxSprites && (unsigned)sprite[nSprite].sectnum < (unsigned)numsectors;
    Gun_AheadBegin();
    if (run)
    {
        NNB_ZpBegin((int32_t)s_netTick);
        fix16_t ang = PlayerList[nLocalPlayer].q16angle;
        for (int32_t k = 0; k < pending; k++)
        {
            uint32_t const n = s_netTick + k;
            PlayerInput const &in = s_mine[n & EXNET_RINGMASK];
            bool const walked = s_ownPlaceFrom == s_netTick && n < s_ownPlaceEnd;
            ExNetPlace const &at = s_ownPlace[n & EXNET_RINGMASK];
            vec3_t const pos = walked ? vec3_t{ at.x, at.y, at.z } : vec3_t(sprite[nSprite].xyz);
            ang = (ang + in.nAngle) & 0x7FFFFFF;
            Gun_AheadTick((int32_t)n, totalmoves + k, in, pos, walked ? at.sect : sprite[nSprite].sectnum, fix16_to_int(ang));
        }
    }
    Gun_AheadEnd(run);
}

// How far the time since this player's newest input was made is through a
// tick (0..65536; an input a tick): the view, and what the match run ahead
// shows, are between the input before the newest and the newest by that.
// (smoothRatio counts the match's ticks, which come a round trip later.)
int ExNet_OwnSmooth(int smoothRatio)
{
    if (!ExNet_Predicting())
        return smoothRatio;
    // (With the clock's fraction: whole units of it moved the view in
    // quarters of a tick.)
    int64_t const since = totalclock.toScale16() - ((int64_t)(s_inputAt - 4) << 16);
    return (int)clamp<int64_t>(since >> 2, 0, 65536);
}

int ExNet_PredictView(int32_t *x, int32_t *y, int32_t *z, int32_t &eyeHeight,
                      int16_t *viewSect, int16_t *feetSect, fix16_t *ang, fix16_t *horiz, bool *onFloor)
{
    if (onFloor)
        *onFloor = false;
    if (!ExNet_Predicting())
    {
        s_viewLastValid = false;
        s_cameraGap = {};
        NNB_PredictEaseStop(&s_viewEase);
        return 0;
    }
    *ang = ExNet_PredictedAngle();
    *horiz = nVertPan[nLocalPlayer];
    PlayerPreviewAim(*ang, *horiz);
    ExNetPlace prev{}, cur{};
    if (!ExNet_PredictWalk(&prev, &cur))
    {
        s_viewLastValid = false;
        NNB_PredictDrawGap(s_cameraGap, (int32_t)s_netTick, 1000. / 30.,
                           *x, *y, *z, *ang, *horiz, *viewSect, false, 0, { (int32_t)s_netTick });
        return 1;
    }
    int32_t const viewTick = (int32_t)max(s_netTick, s_sendTick);
    // Between where the input before the newest and the newest took us, as
    // far as the time since the newest was made (an input a tick), so the
    // view moves on smoothly and is where the match will be as its ticks come.
    int32_t const frac = NNB_PredictDrawRatio(s_cameraFraction, viewTick, s_inputAt, ExNet_OwnSmooth(65536));
    *x = prev.x + mulscale16(cur.x - prev.x, frac);
    *y = prev.y + mulscale16(cur.y - prev.y, frac);
    eyeHeight = prev.eye + mulscale16(cur.eye - prev.eye, frac);
    *z = prev.z + mulscale16(cur.z - prev.z, frac) + eyeHeight;
    int16_t sect = frac >= 32768 ? cur.sect : prev.sect;
    *feetSect = sect;
    if (onFloor && sect == cur.sect && (unsigned)sect < (unsigned)numsectors && !(SectFlag[sect] & kSectUnderwater))
        *onFloor = cur.z == getflorzofslope(sect, cur.x, cur.y);
    nnb_predictview_t const now = { viewTick, { prev.x, prev.y, prev.z + prev.eye }, { cur.x, cur.y, cur.z + cur.eye } };
    double const ms = timerGetClockSampleMs();
    auto const &body = sprite[PlayerList[nLocalPlayer].nSprite];
    int32_t delta[3];
    int recoveryTicks = 0;
    bool const sameInput = s_cameraFraction.sameInput((int32_t)s_netTick);
    if (s_viewLastValid && NNB_PredictViewDelta(&s_viewLast, &now, frac, delta, sameInput))
    {
        // A blocker can move away while several local walking inputs are
        // pending. Replaying all of them from the same body in a single frame
        // moved the view across the room. Keep real teleports instantaneous.
        int const distance = max(klabs(delta[0]), klabs(delta[1]));
        if (distance >= 512 && distance <= 4096 && body.sectnum == s_lastBodySector &&
            klabs(body.x - s_lastBodyPosition.x) <= 512 && klabs(body.y - s_lastBodyPosition.y) <= 512 &&
            klabs(body.z - s_lastBodyPosition.z) < (64 << 8) && klabs(delta[2]) < (64 << 8))
        {
            recoveryTicks = max(2, (int32_t)(s_sendTick - s_netTick));
            NNB_PredictEaseStop(&s_viewEase);
            viewtrace_correction(now.tick);
        }
        else if (NNB_PredictEaseChange(&s_viewEase, ms, &s_viewLast, &now, frac, 1024, 64 << 8, sameInput))
            viewtrace_correction(now.tick);
    }
    else
        NNB_PredictEaseStop(&s_viewEase);

    s_lastBodyPosition = { body.x, body.y, body.z };
    s_lastBodySector = body.sectnum;
    s_viewLast = now;
    s_viewLastValid = true;
    nnb_viewpath_t const path{*x, *y};
    NNB_PredictEaseCamera(&s_viewEase, ms, x, y, z, &sect);
    NNB_PredictDrawGap(s_cameraGap, now.tick, 1000. / 30., *x, *y, *z, *ang, *horiz, sect, false,
                       recoveryTicks, { (int32_t)s_netTick, PlayerList[nLocalPlayer].nSprite, body.x, body.y, body.z },
                       { cur.x - (double)prev.x, cur.y - (double)prev.y, frac });
    path.clip(s_cameraGap, *x, *y, *z, sect, [&](auto block) {
        for (int p = 0; p < nTotalPlayers; ++p)
        {
            int const i = PlayerList[p].nSprite;
            if (p != nLocalPlayer && (unsigned)i < kMaxSprites && PlayerList[p].nHealth > 0 && !ExNet_PlayerSpectates(p))
                block(ExNet_PlayerViewContact(i));
        }
    });
    updatesectorz(*x, *y, *z, &sect);
    *viewSect = sect >= 0 ? sect : *feetSect;
    return 1;
}

// ---------------------------------------------------------------------------
// Desync detection.  A CRC over exactly the state the shared input stream is
// supposed to determine: where every player is, how they are facing, whether
// they are alive, and the RNG cursor.  If two machines disagree on that, the
// sims have already parted company.
//
// Since state sync two sums over the rest of the world go with it
// (ExNet_SpriteSum, ExNet_SectorSum), so that a difference which has not
// reached a player or the random numbers yet is found, and repaired, too.
// They hold only what the match's ticks decide. What a machine sets for its
// own view is left out: shades and palettes (the torch of the other players
// lights the walls, not one's own: AddFlash), what a sprite looks like, the
// map as far as seen.
// ---------------------------------------------------------------------------
#define EXNET_SYNC_CHECKS 3

static inline uint32_t ExNet_Mix(uint32_t h, uint32_t v)
{
    return (h ^ v) * 16777619u;
}

// Every sprite in the world: where it is, where it is going, what it belongs
// to; and which sprite the next new one takes.
static uint32_t ExNet_SpriteSum(void)
{
    uint32_t h = 2166136261u;
    for (int i = 0; i < kMaxSprites; i++)
    {
        spritetype const &spr = sprite[i];
        if (spr.statnum >= MAXSTATUS)
            continue;
        h = ExNet_Mix(h, (uint32_t)i);
        h = ExNet_Mix(h, (uint32_t)spr.x);
        h = ExNet_Mix(h, (uint32_t)spr.y);
        h = ExNet_Mix(h, (uint32_t)spr.z);
        h = ExNet_Mix(h, (uint16_t)spr.ang | ((uint32_t)(uint16_t)spr.sectnum << 16));
        h = ExNet_Mix(h, (uint16_t)spr.statnum | ((uint32_t)(uint16_t)spr.owner << 16));
        h = ExNet_Mix(h, (uint16_t)spr.xvel | ((uint32_t)(uint16_t)spr.yvel << 16));
        h = ExNet_Mix(h, (uint16_t)spr.zvel | ((uint32_t)(uint16_t)spr.extra << 16));
        h = ExNet_Mix(h, (uint16_t)spr.lotag | ((uint32_t)(uint16_t)spr.hitag << 16));
    }
    return ExNet_Mix(h, (uint32_t)(uint16_t)headspritestat[MAXSTATUS]);
}

// The level itself: how high every floor and ceiling is (lifts, doors,
// crushers) and where every wall stands (sliding doors, moving sectors).
static uint32_t ExNet_SectorSum(void)
{
    uint32_t h = 2166136261u;
    for (int i = 0; i < numsectors; i++)
    {
        h = ExNet_Mix(h, (uint32_t)sector[i].floorz);
        h = ExNet_Mix(h, (uint32_t)sector[i].ceilingz);
    }
    for (int i = 0; i < numwalls; i++)
    {
        h = ExNet_Mix(h, (uint32_t)wall[i].x);
        h = ExNet_Mix(h, (uint32_t)wall[i].y);
    }
    return h;
}

static uint32_t ExNet_StateCrc(void)
{
    uint32_t h = 2166136261u;
    auto mix = [&h](uint32_t v) {
        for (int b = 0; b < 4; b++) h = (h ^ ((v >> (b * 8)) & 0xff)) * 16777619u;
    };

    for (int p = 0; p < PlayerCount; p++)
    {
        int const nSprite = PlayerList[p].nSprite;
        if ((unsigned)nSprite >= MAXSPRITES)
            continue;
        mix((uint32_t)sprite[nSprite].x);
        mix((uint32_t)sprite[nSprite].y);
        mix((uint32_t)sprite[nSprite].z);
        mix((uint32_t)sprite[nSprite].ang);
        mix((uint32_t)PlayerList[p].nHealth);
    }
    mix((uint32_t)RandomGetSeed());
    mix((uint32_t)totalmoves);
    return h;
}

// A snapshot transfer has to restore the full game-side roster, not just the
// host's player. This opt-in probe runs between two lockstep ticks on the host:
// it captures EXSN, damages every active player record in memory, reloads it,
// and verifies all the player-facing state came back byte-for-byte. The next
// simulation tick therefore starts from exactly the same state the client has.
static uint32_t ExNet_SnapshotPlayerHash(void)
{
    uint32_t h = 2166136261u;
    auto mix = [&h](void const *data, size_t bytes) {
        uint8_t const *p = (uint8_t const *)data;
        while (bytes--)
            h = (h ^ *p++) * 16777619u;
    };
    mix(PlayerList, sizeof(PlayerList[0]) * kMaxPlayers);
    mix(nPlayerScore, sizeof(nPlayerScore[0]) * kMaxPlayers);
    mix(nPlayerColor, sizeof(nPlayerColor[0]) * kMaxPlayers);
    mix(playerNames, sizeof(playerNames));
    mix(nPlayerWeapons, sizeof(nPlayerWeapons[0]) * kMaxPlayers);
    mix(nPistolClip, sizeof(nPistolClip[0]) * kMaxPlayers);
    mix(nPlayerClip, sizeof(nPlayerClip[0]) * kMaxPlayers);
    mix(nPlayerDouble, sizeof(nPlayerDouble[0]) * kMaxPlayers);
    mix(nPlayerFloorSprite, sizeof(nPlayerFloorSprite[0]) * kMaxPlayers);
    mix(nPlayerGrenade, sizeof(nPlayerGrenade));
    mix(KexInvList, sizeof(KexInvList[0]) * kMaxPlayers);
    return h;
}

static void ExNet_NetworkSnapshotSelftest(void)
{
    static int state = -1;
    if (state < 0)
    {
        char const *const path = Bgetenv("NNB_EXNET_SNAPSHOT_FILE");
        state = ExNet_IsServer() && path && path[0] ? 1 : 0;
    }
    if (state != 1 || s_netTick < 120)
        return;
    state = 2;

    char const *const path = Bgetenv("NNB_EXNET_SNAPSHOT_FILE");
    uint32_t const expected = ExNet_SnapshotPlayerHash();
    LoadSave::SaveNetworkSnapshot(path);

    for (int player = 0; player < nTotalPlayers; player++)
    {
        PlayerList[player].nHealth = (short)(-100 - player);
        nPlayerScore[player] ^= 0x5a5a;
        nPlayerWeapons[player] ^= 0x55;
        KexInvList[player].artifacts ^= UINT32_C(0x55aa55aa);
    }

    LoadSave::LoadNetworkSnapshot(path);
    int const localSpriteOkay = (unsigned)nLocalPlayer < (unsigned)kMaxPlayers
        && nLocalSpr == PlayerList[nLocalPlayer].nSprite;
    int const okay = expected == ExNet_SnapshotPlayerHash() && localSpriteOkay;
    if (okay)
        LOG_F(INFO, "EXNET snapshot test: PASS (all-player EXSN, local sprite OK)");
    else
        LOG_F(ERROR, "EXNET snapshot test: FAIL (all-player EXSN, local sprite %s)",
              localSpriteOkay ? "OK" : "MISMATCH");
}

static const char *const s_syncNames[EXNET_SYNC_CHECKS] = { "players", "sprites", "level" };

// Called the first time a check differs. With a host its state puts this
// right within moments (state sync, ExNet_ResyncService): the difference goes
// in the log and the match plays on. Without one (peer-to-peer) nothing can,
// and the players are told, as they were up to 1.0.38.
static void ExNet_ReportDesync(nnb_synccheck_t *, int check, int who, int32_t tick, uint32_t mine, uint32_t theirs)
{
    const char *const what = (unsigned)check < EXNET_SYNC_CHECKS ? s_syncNames[check] : "?";
    if (ExNet_ResyncApplies())
    {
        LOG_F(WARNING, "Exhumed net: Out Of Sync at tick %d (%s) -- local crc %08x, player %d crc %08x; the host's state repairs it",
              tick, what, mine, who, theirs);
        return;
    }
    LOG_F(ERROR, "Exhumed net: Out Of Sync at tick %d (%s) -- local crc %08x, player %d crc %08x",
          tick, what, mine, who, theirs);
    StatusMessage(300, "OUT OF SYNC");
}

// Every check forgotten: a new level or a late join.
static void ExNet_SyncReset(void)
{
    // Three 32-bit sums every EXNET_SYNC_INTERVAL ticks, at most four ticks a packet.
    NNB_SyncSetup(&s_sync, EXNET_SYNC_CHECKS, 4, 4, EXNET_SYNC_INTERVAL, s_syncNames);
}

// ---------------------------------------------------------------------------
// Incoming packets.
// ---------------------------------------------------------------------------
static void ExNet_HandlePacket(int from, const uint8_t *pkt, int len)
{
    nnb_reader_t r = NNB_ReaderAt(pkt, len, 1);   // the fields, after the type byte
    switch (pkt[0])
    {
        case EXNET_PT_ROSTER:
        {
            // Only the master may define the initial session roster. A later
            // roster change uses LATE_GO and an EXSN image, never this startup
            // packet, so it cannot be mistaken for an ordinary connection.
            uint8_t slots[kMaxPlayers];
            NNB_GetBytes(&r, slots, sizeof(slots));
            int const hostSpectates = NNB_Get8(&r);
            // Async netplay, the host's choice (a host before 1.0.38 says nothing: lockstep).
            int const async = NNB_ReadLeft(&r) ? NNB_Get8(&r) : 0;
            int const respawn = NNB_ReadLeft(&r) ? NNB_Get8(&r) : 0;   // items come back on every level (--respawn)
            int const mode = NNB_ReadLeft(&r) ? NNB_Get8(&r) : int(nnbots::Deathmatch);
            if (!r.ok || NNB_ReadLeft(&r) || from != connecthead || ExNet_IsServer() || s_rosterReady || hostSpectates > 1
                || mode > nnbots::Cooperative
                || async > 1 || respawn > 1)
                break;
            for (int slot = 0; slot < kMaxPlayers; slot++)
                if (slots[slot] > 1)
                    return;
            s_hostSpectates = hostSpectates;
            s_async = async;
            nnbots::mode = nnbots::Mode(mode);
            g_exItemsRespawn = respawn;
            if (g_exItemsRespawn)
                LOG_F(INFO, "Exhumed net: picked up items come back on every level");
            if (ExNet_ApplyRoster(slots))
                LOG_F(INFO, "Exhumed net: received initial roster (%d active player(s))%s; %s netplay",
                      NNB_PlayableSlots(s_activePlayers, s_hostSpectates),
                      s_hostSpectates ? "; the host has no window and only watches" : "",
                      s_async ? "async" : "lockstep");
            break;
        }

        case EXNET_PT_INPUT_RESUME:
            if (s_async && ExNet_IsServer() && ExNet_SlotActive(from) && from != myconnectindex &&
                (!s_gone[from] || from == ExNet_AdmitSlot()) &&
                NNB_AsyncAcceptResume(s_asyncIn[from], s_asyncBase[from], (int32_t)s_tickEnd, s_streamHost.epoch, r))
                NNB_SilenceHeard(&s_heard, from, timerGetTicks());
            break;
        case EXNET_PT_INPUT:
        {
            uint32_t const tick = NNB_Get32(&r);
            PlayerInput input;
            ExNet_UnpackInput(&r, &input);
            if (!r.ok || !ExNet_SlotActive(from))
                break;
            // Async: a player's input goes to the host alone, numbered.
            if (s_async)
            {
                if (ExNet_IsServer() && from != myconnectindex)
                    ExNet_AsyncReceive(from, tick, input);
                break;
            }
            // A tick we have already run, or one absurdly far ahead, can only be
            // a duplicate or a corrupt packet; either way it must not scribble
            // over a live ring slot.
            if (tick < s_netTick || tick - s_netTick >= EXNET_RINGSIZ)
                break;
            Bmemcpy(&s_ring[from][tick & EXNET_RINGMASK], &input, sizeof(input));   // padding and all, as before
            s_ringHave[from][tick & EXNET_RINGMASK] = 1;
            if (tick + 1 > s_heardEnd[from])
                s_heardEnd[from] = tick + 1;
            NNB_SilenceHeard(&s_heard, from, timerGetTicks());
            break;
        }

        case EXNET_PT_TICK:
            // (A newcomer to a match that does not stop: they are of the
            // match it is about to be in, run once it is.)
            if (s_lateJoiner && s_lateGo.noStop && from == connecthead)
                s_heldTicks.emplace_back(pkt, pkt + len);
            else if (s_async && from == connecthead && !ExNet_IsServer())
                ExNet_AsyncGetTick(&r);
            break;

        case EXNET_PT_READY:
        {
            int32_t gen = (int32_t)NNB_Get32(&r);
            if (!r.ok || gen <= 0 || !ExNet_SlotActive(from) || s_gone[from])
                break;
            if (ExNet_IsServer() && !s_broadcastMode)
            {
                if (gen > INT32_MAX - s_joinLevel[from])
                    break;
                gen += s_joinLevel[from];
                ExNet_HostSendReady(from, gen);
            }
            if (gen > s_readyGen[from])
                s_readyGen[from] = gen;
            break;
        }

        case EXNET_PT_SYNC:
        {
            if (!s_sync.count)
                ExNet_SyncReset();
            int n = 0;
            const uint8_t *const values = NNB_GetRest(&r, &n);
            // With a host the host's state is the truth: the host compares
            // every player with itself, and a player compares itself with
            // the host alone (two players that both differ from it do not
            // settle anything between them).
            bool const compare = ExNet_SlotActive(from) && (s_broadcastMode || ExNet_IsServer() || from == connecthead);
            if (n > 0)
                NNB_SyncUnpack(&s_sync, from, values, n, compare, ExNet_ReportDesync);
            break;
        }

        case EXNET_PT_RESYNC_ASK:
        {
            // A player asks for the state of the match (state sync).
            int const why = NNB_Get8(&r);
            int32_t const tick = (int32_t)NNB_Get32(&r);
            int32_t const base = (int32_t)NNB_Get32(&r);
            if (r.ok && ExNet_IsServer() && from != myconnectindex && ExNet_SlotActive(from) && !s_gone[from])
                NNB_ResyncHostAsked(&s_resyncHost[from], why, tick, base, timerGetTicks());
            break;
        }

        case EXNET_PT_RESYNC_PIECE:
            // A piece of the state this player takes in place. It is only
            // kept here: the state is loaded between two ticks
            // (ExNet_ResyncService), never from inside the reading of packets.
            if (from == connecthead && !ExNet_IsServer() && len > 2)
            {
                static int hold = -1;
                if (hold < 0)
                    hold = NNB_ResyncEnvInt("NNB_EXNET_RESYNC_HOLD", 0);
                if (hold > 0 && len >= 2 + NNB_RESYNC_PIECE_HEAD && len <= (int)sizeof(s_resyncHeld)
                    && NNB_StateGet16(pkt + 2) + 1 == NNB_StateGet16(pkt + 4))
                {
                    Bmemcpy(s_resyncHeld, pkt, len);
                    s_resyncHeldLen = len;
                    s_resyncHeldUntil = s_netTick + (uint32_t)hold;
                    break;
                }
                NNB_ResyncPlayerPiece(&s_resyncPlayer, pkt + 1, len - 1);
            }
            break;

        case EXNET_PT_RESYNC_DONE:
        {
            int32_t const tick = (int32_t)NNB_Get32(&r);
            int32_t const at = (int32_t)NNB_Get32(&r);
            int const ok = NNB_Get8(&r);
            if (!r.ok || !ExNet_IsServer() || from == myconnectindex || !ExNet_SlotActive(from))
                break;
            if (NNB_StreamHostAck(&s_streamHost, from, at, ok != 0))   // (the answer to a key of the state stream)
                break;
            char text[256];
            int const player = ExNet_PlayerForSlot(from);
            // Its values are compared again from the tick it plays on from.
            if (NNB_ResyncHostAnswered(&s_resyncHost[from], playerNames[player], tick, at, ok != 0, timerGetTicks(), text,
                                       sizeof(text)))
                NNB_SyncForgive(&s_sync, from, at);
            if (text[0])
                LOG_F(INFO, "%s", text);
            break;
        }

        case EXNET_PT_OPTIONS:
        {
            int const color = NNB_Get8(&r);
            char name[11];
            NNB_GetText(&r, name, sizeof(name));
            if (r.ok && ExNet_SlotActive(from))
            {
                int const player = ExNet_PlayerForSlot(from);
                nPlayerColor[player] = clamp(color, 0, 7);
                if (Bstrncmp(playerNames[player], name, 10))
                    LOG_F(INFO, "Player %d's name is now %.10s", player, name);
                Bmemcpy(playerNames[player], name, 10);
                playerNames[player][10] = 0;
            }
        }
            break;

        case EXNET_PT_DROP:
        {
            // Only the master may evict, and only a slave listens to it.
            int const who = NNB_Get8(&r);
            uint32_t const tick = NNB_Get32(&r);
            if (!r.ok || from != connecthead || ExNet_IsServer())
                break;
            if (!ExNet_SlotActive(who) || s_gone[who])
                break;
            s_gone[who] = 1;
            s_goneTick[who] = max(tick, s_netTick);
            LOG_F(WARNING, "Exhumed net: the host takes player %d out of the match at tick %u", who, s_goneTick[who]);
            break;
        }

        case EXNET_PT_QUIT:
        {
            uint32_t const tick = NNB_Get32(&r);
            if (!r.ok || !ExNet_SlotActive(from))
                break;
            // Async: the tick a player leaves at is the host's to name (the
            // first it has not made; the player's own count may be one the
            // match has passed), for everybody (EXNET_PT_DROP).
            if (s_async && from != connecthead)
            {
                if (!ExNet_IsServer() || s_gone[from])
                    break;
                ExNet_HostDrop(from, s_tickEnd);
                LOG_F(INFO, "Exhumed net: player %d leaves at tick %u", from, s_goneTick[from]);
                break;
            }
            // Everyone drops this player at the same tick, so the sims stay
            // identical across the removal.
            s_gone[from] = 1;
            s_goneTick[from] = max(tick, s_netTick);
            LOG_F(INFO, "Exhumed net: player %d leaves at tick %u", from, s_goneTick[from]);
            break;
        }

        case EXNET_PT_LEVEL:
        {
            int const level = NNB_Get8(&r);
            uint32_t const tick = NNB_Get32(&r);
            if (!r.ok || NNB_ReadLeft(&r) || from != connecthead || ExNet_IsServer() || level > 32)
                break;
            s_levelTo = level;
            s_levelTick = max(tick, s_netTick);
            LOG_F(INFO, "Exhumed net: the host changes to level %d at tick %u", s_levelTo, s_levelTick);
            break;
        }

        case EXNET_PT_SERVER_COMMAND:
        case EXNET_PT_SERVER_MESSAGE:
        {
            int n = 0;
            const uint8_t *const p = NNB_GetRest(&r, &n);
            if (n < 1)
                break;
            char text[EXNET_SCRIPT_TEXT_MAX + 1];
            n = min(n, EXNET_SCRIPT_TEXT_MAX);
            Bmemcpy(text, p, n);
            text[n] = 0;
            ExNet_ScriptPacket(from, pkt[0] == EXNET_PT_SERVER_COMMAND, text);
            break;
        }

        case EXNET_PT_CHAT:
        {
            int const length = NNB_Get8(&r);
            int left = 0;
            const uint8_t *const p = NNB_GetRest(&r, &left);
            if (!r.ok || !ExNet_SlotActive(from))
                break;
            int const player = ExNet_PlayerForSlot(from);
            int const n = min(length, left);
            char text[sizeof(s_chatBuf)];
            Bmemcpy(text, p, min(n, (int)sizeof(text) - 1));
            text[min(n, (int)sizeof(text) - 1)] = 0;
            StatusMessage(360, "%s: %s", playerNames[player], text);
            LOG_F(INFO, "Exhumed chat: %s: %s", playerNames[player], text);
            break;
        }

        case EXNET_PT_SCORE_PING:
        {
            // Like chat, outside the tick stream: it only feeds the player list.
            uint8_t reply[NNB_ECHO_ROOM];
            if (ExNet_IsServer())
            {
                NNB_PingReceive(&s_scorePing, pkt, len, from, 1, reply);
                NNB_PingSkinEcho(pkt, len, from);
            }
            else if (from == connecthead)
            {
                int const rlen = NNB_PingSkinReply(&s_scorePing, pkt, len, from, myconnectindex, reply);
                if (rlen)
                    ExNet_SendDirect(connecthead, reply, rlen);
            }
            break;
        }

        case EXNET_PT_FILE_HEADER:
        case EXNET_PT_FILE_CHUNK:
        case EXNET_PT_FILES_DONE:
            if (from != connecthead || ExNet_IsServer() || s_filesDone)
                break;
            s_lastFileMs = timerGetTicks();
            if (pkt[0] == EXNET_PT_FILE_HEADER)
                NNB_RecvFileHeader(&s_recv, pkt, len, "Exhumed", ISDEMOVER ? "powerslave_demo" : "powerslave_exhumed",
                                   [](uint32_t id, uint8_t reply) { mmulti_filereply(EXNET_PT_FILE_HEADER, id, reply); });
            else if (pkt[0] == EXNET_PT_FILE_CHUNK)
                NNB_RecvFileChunk(&s_recv, pkt, len, "Exhumed");
            else
            {
                // Older hosts send the marker alone. A two-byte marker
                // selects a numbered level. A longer one repeats the
                // selected map's offer, even when it was already on disk.
                s_filesDone = 1;
                if (len == 2 && pkt[1] <= 32)
                    s_initialLevel = pkt[1];
                else if (len != 1 && (!NNB_XferParseOffer(pkt, len, &s_initialMap)
                         || !NNB_XferValidName(s_initialMap.name)
                         || (int)Bstrlen(s_initialMap.name) != len - NNB_XFER_OFFER_HEAD))
                    s_filesDone = -1;
            }
            break;

        case EXNET_PT_LATE_ANNOUNCE:
            if (!NNB_ReadLeft(&r) && from == connecthead && !ExNet_IsServer())
            {
                s_lateJoiner = 1;
                LOG_F(INFO, "Exhumed net: joining a game already in progress; waiting for host state");
            }
            break;

        case EXNET_PT_LATE_READY:
            // The staging client sends phase 0 immediately after it has heard
            // the announce, then phase 1 after the ordinary game-file stream
            // has mounted and its engine is ready to load an EXSN image.
        {
            int const phase = NNB_Get8(&r);
            int const color = NNB_Get8(&r);
            char name[sizeof(s_lateGo.name)];
            NNB_GetText(&r, name, sizeof(name));
            if (ExNet_IsServer() && from == s_latePendingSlot && r.ok && !NNB_ReadLeft(&r))
            {
                s_lateGo.color = clamp(color, 0, 7);
                Bmemcpy(s_lateGo.name, name, sizeof(s_lateGo.name));
                if (phase == 0)
                    s_lateAssetsReady = 1;
                else if (phase == 1 && s_lateAssetsSent)
                    s_lateSnapshotReady = 1;
            }
            break;
        }

        case EXNET_PT_LATE_FREEZE:
        {
            uint32_t const tick = NNB_Get32(&r);
            if (r.ok && !NNB_ReadLeft(&r) && from == connecthead && !s_lateJoiner && ExNet_SlotActive(myconnectindex))
            {
                if (tick == UINT32_MAX)
                {
                    NNB_FreezeStop(&s_freeze);
                    LOG_F(INFO, "Exhumed net: late-join transfer released without promotion");
                    break;
                }
                // A freeze instruction which arrived after its named tick is
                // unsafe: continuing would create a divergent snapshot. Leave
                // the existing roster alone and let the host's timeout abort
                // the staged connection instead.
                if (tick >= s_netTick)
                {
                    NNB_FreezeStart(&s_freeze, (int32_t)tick, 0);
                    LOG_F(INFO, "Exhumed net: freezing at tick %u for a late join", tick);
                }
                else
                    LOG_F(WARNING, "Exhumed net: late-join freeze tick %u arrived after local tick %u", tick, s_netTick);
            }
            break;
        }

        case EXNET_PT_LATE_FROZEN:
        {
            uint32_t const tick = NNB_Get32(&r);
            if (ExNet_IsServer() && r.ok && !NNB_ReadLeft(&r) && ExNet_SlotActive(from) && s_freeze.on
                && (uint32_t)s_freeze.tick == tick)
                NNB_FreezeAck(&s_freeze, from, s_freeze.number);
        }
            break;

        case EXNET_PT_LATE_SNAPSHOT:
        {
            // A piece (glue/nnblatejoin.h): its number, the count, its size, its bytes.
            nnb_reader_t head = r;
            NNB_Get16(&head);
            NNB_Get16(&head);
            uint32_t const bytes = NNB_Get16(&head);
            if (!s_lateJoiner || from != connecthead || !head.ok)
                break;
            if (bytes != (uint32_t)NNB_ReadLeft(&head))   // nothing after the piece
                break;
            int n = 0;
            const uint8_t *const piece = NNB_GetRest(&r, &n);
            NNB_ChunkIn(&s_lateSnapshot, piece, n, EXNET_LATE_CHUNK_SIZE, EXNET_LATE_MAX_BYTES / EXNET_LATE_CHUNK_SIZE);
            // A match that does not stop: what comes behind the state (the
            // state stream's key, the host's states) is for the newcomer it
            // makes of this machine; nothing more is read until then.
            if (s_lateGo.noStop && s_lateGoReady && NNB_ChunkInComplete(&s_lateSnapshot))
                s_lateGoHold = 1;
            break;
        }

        case EXNET_PT_LATE_GO:
        {
            ExAdmission go = {};
            go.slot = NNB_Get8(&r);
            int const color = NNB_Get8(&r);
            go.color = clamp(color, 0, 7);
            go.rejoin = NNB_Get8(&r);
            NNB_GetText(&r, go.name, sizeof(go.name));
            NNB_GetBytes(&r, go.slots, sizeof(go.slots));
            NNB_GetBytes(&r, go.gone, sizeof(go.gone));
            go.noStop = NNB_Get8(&r);
            go.tick = NNB_Get32(&r);
            if (!r.ok || NNB_ReadLeft(&r) || from != connecthead || go.noStop > 1 || go.rejoin > 1
                || go.slot <= 0 || go.slot >= numplayers || !go.slots[go.slot] || go.gone[go.slot])
                break;
            for (int i = 0; i < kMaxPlayers; i++)
                if (go.slots[i] > 1 || go.gone[i] > 1)
                    return;
            if (go.noStop && !s_lateJoiner)
            {
                if (s_peerJoins.add(go))
                    LOG_F(INFO, "Exhumed net: %s comes in at tick %u", go.name, go.tick);
                break;
            }
            // A newcomer still expects its snapshot. A lockstep game
            // must rebase before reading the packets behind the GO.
            s_lateGo = go;
            s_lateGoReady = 1;
            s_lateGoHold = !go.noStop;
            break;
        }

        default:
            break;
    }
}

static void ExNet_ReturnToMenu(char const *reason);

static void ExNet_Pump(bool playing = false)
{
    int from, len;

    if (ExNet_IsServer())
        s_hostFiles.poll();
    else
        NNB_RecvFilePoll(&s_recv, "Exhumed");
    if (s_recv.holdPush())
        mmulti_getpacket(&from, nullptr);

    // Stop at a GO (see s_lateGoHold); the rest is read after the rebase.
    while (!s_lateGoHold && !s_recv.holdPush() && (len = ExNet_Recv(&from, s_packbuf)) > 0)
        ExNet_HandlePacket(from, s_packbuf, len);

    if (char const *reason = mmulti_hostclosed(playing, s_lateJoiner))
        ExNet_ReturnToMenu(reason);
}

static void ExNet_SendRoster(void)
{
    uint8_t pkt[1 + kMaxPlayers + 4];   // slots, host watches, async, items come back, optional rules
    nnb_writer_t w = NNB_Writer(pkt, sizeof(pkt));
    NNB_Put8(&w, EXNET_PT_ROSTER);
    NNB_PutBytes(&w, s_activeSlot, sizeof(s_activeSlot));
    NNB_Put8(&w, s_hostSpectates);
    NNB_Put8(&w, s_async);
    NNB_Put8(&w, g_exItemsRespawn);
    if (nnbots::mode != nnbots::Deathmatch)
        NNB_Put8(&w, nnbots::mode);
    ExNet_Broadcast(pkt, w.len);
}

static int ExNet_WaitForRoster(void)
{
    uint32_t const start = timerGetTicks();
    while (!s_rosterReady && !s_lateJoiner)
    {
        handleevents();
        ExNet_Pump();
        ExNet_ClientPunchAttempt();
        if (quitevent || timerGetTicks() - start > 15000)
            return 0;
    }
    return s_rosterReady || s_lateJoiner;
}

// ---------------------------------------------------------------------------
// Masterserver / lobby / NAT punch -- the same behaviour every other
// NNBuild game has; the shared halves live in netshared.h.
// ---------------------------------------------------------------------------
static const char *ExNet_MasterAddr(void) { return s_masterAddr[0] ? s_masterAddr : NNB_DEFAULT_MASTERSERVER; }

#include "nnbmenulaunch.h"

void ExNet_CaptureLaunch(int argc, const char *const *argv)
{
#ifndef __EMSCRIPTEN__
    NNB_CaptureNetworkLaunch(argc, argv);
#endif
}

static void ExNet_ReturnToMenu(char const *reason)
{
    s_recv.reset();
#ifdef __EMSCRIPTEN__
    mmulti_webrestart("menu", reason);
#else
    mmulti_uninitmultiplayers();
    NNB_LaunchNetworkGame("exhumed", nullptr, 0, 0, ExNet_MasterAddr(), s_playerName,
                          [] { CONFIG_WriteSetup(2); }, reason);
    bail2dos("%s", reason);
#endif
}

bool ExNet_MenuLaunch(const char *server)
{
    if (ExNet_Enabled())
        return false;
    char endpoint[160];
    if (server)
    {
        char host[128];
        int port = 23513;
        if (!NNB_ParseEndpoint(server, host, sizeof(host), port))
            return false;
        Bsnprintf(endpoint, sizeof(endpoint), strchr(host, ':') ? "[%s]:%d" : "%s:%d", host, port);
    }
#ifdef __EMSCRIPTEN__
    if (!server)
        return false;
    CONFIG_WriteSetup(2);
    mmulti_webrestart("join", endpoint);
    return true;
#else
    return NNB_LaunchNetworkGame("exhumed", server ? endpoint : nullptr, 23513, kMaxPlayers,
                                 ExNet_MasterAddr(), s_playerName, [] { CONFIG_WriteSetup(2); });
#endif
}

static nnb_menubrowser_t menuBrowser;
void ExNet_MenuRefresh() { menuBrowser.refresh(ExNet_LobbyGame(), ExNet_MasterAddr()); }
int ExNet_MenuPoll(bool &failed) { return menuBrowser.poll(failed); }
const char *ExNet_MenuServer(int row, bool address) { return menuBrowser.entry(row, address); }

// A server can package the titles of its E1L<n> rotation with the maps.
static void ExNet_RotationTitle(int number, char *out, size_t capacity)
{
    out[0] = 0;
    auto const file = kopen4load("maplist.txt", 0);
    if (file == buildvfs_kfd_invalid) return;
    char buffer[8192];
    int const length = kread(file, buffer, sizeof(buffer)-1);
    kclose(file);
    if (length <= 0) return;
    buffer[length] = 0;
    for (char *line = buffer; line && *line;)
    {
        char *next = strchr(line, '\n');
        if (next) *next++ = 0;
        char title[96];
        int level = 0;
        if (sscanf(line, " E1L%d %95[^\r\n]", &level, title) == 2 && level == number)
        {
            Bstrncpyz(out, title, capacity);
            return;
        }
        line = next;
    }
}

// The lobby is pumped every frame, including before the first level.
// Refresh the rotation on level entry, after mounting any downloaded files.
char const *ExNet_CustomMapTitle(int number)
{
    if (bUserMap && gUserMapFilename[0])
        return NNB_XferBaseName(gUserMapFilename);

    static int lastNumber = -1, lastGen = -1;
    static char title[96];
    if (number != lastNumber || lastGen != s_levelGen)
    {
        ExNet_RotationTitle(number, title, sizeof(title));
        lastNumber = number;
        lastGen = s_levelGen;
    }
    return title;
}

void ExNet_HostAdvertise(void)
{
    if (!Masterserver_IsAdvertising || !ExNet_IsServer() || !Masterserver_IsAdvertising())
        return;

    static int punchFnRegistered = 0;
    if (!punchFnRegistered && Masterserver_SetPunchFn)
    {
        Masterserver_SetPunchFn(mmulti_punchto_str);
        punchFnRegistered = 1;
    }
    if (Masterserver_HostPump)
        Masterserver_HostPump();

    // While waiting for the first player, levelnew is the chosen level.
    char const *const title = ExNet_CustomMapTitle(levelnum < 0 ? levelnew : levelnum);
    char map[48];
    if (title[0])
        Bstrncpyz(map, title, sizeof(map));
    else if (levelnum < 0)
        Bstrncpyz(map, "LOBBY", sizeof(map));
    else
        Bsnprintf(map, sizeof(map), "LEV%d", (int)levelnum);

    int const hostPlayer = ExNet_PlayerForSlot(connecthead);
    char const *name = hostPlayer >= 0 ? playerNames[hostPlayer] : s_playerName;
    // Player indices are stable across a disconnect. The allocated roster
    // keeps those slots so a rejoin can take over, even on the next map.
    int advertisedPlayers = 0;
    NNB_LobbyRoster roster;
    for (int slot = 0; slot < numplayers; ++slot)
        if (mmulti_slotconnected(slot) && !mmulti_slotgone(slot)
            && (!s_rosterReady || (ExNet_SlotActive(slot) && !s_gone[slot])))
        {
            ++advertisedPlayers;
            int const player = ExNet_PlayerForSlot(slot);
            if ((slot != connecthead || !(s_hostSpectates || g_forceHeadless)) && (unsigned)player < kMaxPlayers)
                roster.add(playerNames[player]);
        }
    roster.publish(NNB_SetInfo);
    NNB_SetLobbyGame(ExNet_LobbyGame());
    NNB_SetInfo("edition", g_selectedGrp && g_selectedGrp->type ? g_selectedGrp->type->name : "Exhumed");
    NNB_SetInfo("maptype", title[0] ? "user" : levelnum < 0 ? "" : "level");
    NNB_SetInfo("web", mmulti_webplayersallowed() ? "1" : "0");
    NNB_HostAdvertisePulse(1, name && name[0] ? name : "NNBuild Powerslave server",
                          mmulti_getport(), advertisedPlayers, min((int)numplayers, (int)kMaxPlayers), map,
                          s_hostSpectates || g_forceHeadless);
}

void ExNet_ClientPunchAttempt(void)
{
    if (mmulti_queueposition() || !Masterserver_MakePunchReq || !s_punchTarget[0] || !s_masterAddr[0])
        return;

    // Wall-clock throttle, not an iteration counter: the connect cycle this runs
    // from spins far faster than the tic rate, and counting iterations turned
    // "every 60" into a punch request several hundred times a second.
    static int lastPunch = 0;
    int const now = (int)totalclock;
    if (lastPunch && now - lastPunch < 60)
        return;
    lastPunch = now ? now : 1;

    char msEp[128];
    unsigned char pbuf[160];
    int32_t const plen = Masterserver_MakePunchReq(s_masterAddr, s_punchTarget,
                                                   msEp, sizeof(msEp), pbuf, sizeof(pbuf));
    if (plen > 0)
    {
        mmulti_sendraw_str(msEp, pbuf, plen);
        LOG_F(INFO, "Exhumed: requested NAT punch to %s via masterserver %s", s_punchTarget, msEp);
    }
}

int ExNet_ResolveAutoJoin(void)
{
    if (!s_autoJoinMaster[0])
        return 0;

    char name[32] = "";
    NNB_SetLobbyGame(ExNet_LobbyGame());
    if (!NNB_QueryFirstServer(s_autoJoinMaster, ExNet_autoJoinServer, sizeof(ExNet_autoJoinServer),
                             name, sizeof(name)))
        return 0;

    ExNet_SetPunchTarget(ExNet_autoJoinServer);
    ExNet_SetMasterAddr(s_autoJoinMaster);
    LOG_F(INFO, "joinlobby: joining \"%s\" at %s (via masterserver %s)",
          name, ExNet_autoJoinServer, s_autoJoinMaster);
    return 1;
}

// ---------------------------------------------------------------------------
// Host -> joiner file transfer.  Identical wire format to SW's, so a mod GRP or
// a user map named with --netfile reaches every joiner before the level loads.
// ---------------------------------------------------------------------------
// mmulti's per-peer reliable ring (opak) holds FIFSIZ=512 unacked entries. A file
// is streamed as one packet per 1 KB chunk with no natural pacing, so anything
// past ~512 KB would wrap the ring and silently overwrite chunks a peer has not
// acknowledged yet -- the joiner then waits forever for a chunk that will never
// be resent. Hold the sender whenever the backlog nears the ring size, pumping
// mmulti (a NULL buffer processes acks and retransmits without delivering app
// packets) so the peers' ack counters actually advance. Same shape as Duke's
// Net_DrainReliableWindow(). Returns 0 if the window never drained, in which
// case the caller must stop queuing -- otherwise every remaining chunk would
// spin its own full timeout and the ring would be corrupted anyway.
#define EXNET_RELIABLE_WINDOW_MAX 480

static int ExNet_DrainReliableWindow(void)
{
    // The shared drain gives up only when nothing is acknowledged for 10 s
    // (this copy used to give up 10 s after it started, however it went).
    if (mmulti_drainoutput(EXNET_RELIABLE_WINDOW_MAX, 10000, NULL))
        return 1;
    LOG_F(WARNING, "Exhumed: reliable output window stalled while streaming; peer not acking -- aborting transfer");
    return 0;
}

static int s_sendAbort = 0;

static void ExNet_SendCb(void *ctx, const void *buf, int len)
{
    if (s_sendAbort)
        return;
    if (!ExNet_DrainReliableWindow())
    {
        s_sendAbort = 1;
        return;
    }

    int const slot = (int)(intptr_t)ctx;
    for (int i = 0; i < numplayers; i++)
        if (i != myconnectindex && !nnbots::controls(i) && (slot < 0 ? ExNet_SlotActive(i) : (i == slot && mmulti_slotconnected(i))))
            mmulti_sendpacket(i, (unsigned char *)const_cast<void *>(buf), len);
}

static void ExNet_FilesSent(int slot, nnb_filebatch_t const &batch)
{
    // Always terminate the stream, including when there was nothing to send.
    s_sendAbort = 0;
    uint8_t done[NNB_XFER_OFFER_HEAD + NNB_XFER_NAME_MAX];
    done[0] = EXNET_PT_FILES_DONE;
    done[1] = bUserMap || batch.level > 32 ? 255 : (batch.level < 0 ? 1 : batch.level);
    int const size = batch.map.size ? NNB_XferPackOffer(EXNET_PT_FILES_DONE, &batch.map, done) : 2;
    ExNet_SendCb((void *)(intptr_t)slot, done, size);
}

void ExNet_SendGameFiles(int slot, int level)
{
    if (!ExNet_IsServer())
        return;

    s_sendAbort = 0;
    nnb_mapfiles_t const files(bUserMap ? gUserMapFilename : "", &s_netFiles);
    for (int i = 0; i < numplayers; ++i)
        if (i != myconnectindex && !nnbots::controls(i) &&
            (slot < 0 ? ExNet_SlotActive(i) : slot == i && mmulti_slotconnected(i)))
            s_hostFiles.start(i, files, ExNet_SendCb, EXNET_PT_FILE_HEADER, EXNET_PT_FILE_CHUNK,
                              "Exhumed", ExNet_FilesSent, level);
    if (slot < 0)
        s_hostFiles.wait();
}

// Joiner side of the same exchange. The received files are mounted the moment
// they land (NNB_RecvFileChunk calls initgroupfile), so this has to complete
// BEFORE InstallEngine() reads the ART -- otherwise a mod GRP would be mounted
// after the tiles were already loaded from the base game and have no effect.
int ExNet_ReceiveGameFiles(int level)
{
    if (!s_enabled || ExNet_IsServer())
        return level;

    int const startTic = (int)totalclock;
    int lastLog = 0;

    s_lastFileMs = timerGetTicks();
    while (!s_filesDone)
    {
        handleevents();
        ExNet_Pump();

        if (quitevent)
            return level;

        int const elapsed = (int)totalclock - startTic;
        if (elapsed / 600 > lastLog)
        {
            lastLog = elapsed / 600;
            LOG_F(INFO, "Exhumed: waiting for the host's game files (%d s)...", lastLog * 5);
        }
        if (!s_filesDone && (uint32_t)timerGetTicks() - s_lastFileMs > 120000u)
        {
            LOG_F(ERROR, "Exhumed: timed out waiting for the host's game files");
            s_filesDone = -1;
        }
    }
    if (s_filesDone < 0 || (s_initialMap.size && !NNB_HaveFile(s_initialMap.name, s_initialMap.size, s_initialMap.crc)))
    {
        s_recv.reset();
#ifdef __EMSCRIPTEN__
        ExNet_WebBackToMenu("Could not load the host's map. Please reconnect.");
#else
        bail2dos("Could not load the host's map. Please reconnect.");
#endif
        return level;
    }
    if (s_initialMap.size || s_initialLevel >= 0)
    {
        bUserMap = s_initialMap.size != 0;
        Bstrncpyz(gUserMapFilename, s_initialMap.name, BMAX_PATH);
        if (bUserMap)
            LOG_F(INFO, "Exhumed: starting on the host's map %s", gUserMapFilename);
        else
            LOG_F(INFO, "Exhumed: starting on the host's level %d", s_initialLevel);
        return bUserMap ? 1 : s_initialLevel;
    }
    return level;
}

// ---------------------------------------------------------------------------
// Connect.
// ---------------------------------------------------------------------------
static void ExNet_SendOptions(void)
{
    if (!s_enabled)
        return;

    uint8_t pkt[1 + 1 + 11];
    nnb_writer_t w = NNB_Writer(pkt, sizeof(pkt));
    NNB_Put8(&w, EXNET_PT_OPTIONS);
    NNB_Put8(&w, s_playerColor);
    NNB_PutText(&w, playerNames[nLocalPlayer], 11);
    ExNet_Broadcast(pkt, w.len);
    for (int slot = 1; slot <= nnbots::count; ++slot)
    {
        int const i = ExNet_PlayerForSlot(slot);
        if (i < 0) continue;
        uint8_t proxy[2 + sizeof(pkt)];
        w = NNB_Writer(proxy, sizeof(proxy));
        NNB_Put8(&w, EXNET_PT_PROXY);
        NNB_Put8(&w, slot);
        NNB_Put8(&w, EXNET_PT_OPTIONS);
        NNB_Put8(&w, nPlayerColor[i]);
        NNB_PutText(&w, playerNames[i], 11);
        ExNet_Broadcast(proxy, w.len);
    }
}

static void ExNet_SendLateReady(int phase)
{
    if (!s_enabled || !s_lateJoiner || ExNet_IsServer())
        return;

    uint8_t pkt[1 + 1 + 1 + 11];
    nnb_writer_t w = NNB_Writer(pkt, sizeof(pkt));
    NNB_Put8(&w, EXNET_PT_LATE_READY);
    NNB_Put8(&w, phase);
    NNB_Put8(&w, s_playerColor);
    NNB_PutText(&w, s_playerName, 11);
    ExNet_SendDirect(connecthead, pkt, w.len);
}

static int ExNet_ApplyLateRoster(void)
{
    if (!s_lateGoReady || (unsigned)s_lateGo.slot >= (unsigned)numplayers
        || s_lateGo.slots[s_lateGo.slot] != 1 || s_lateGo.gone[s_lateGo.slot])
        return -1;

    int const oldPlayers = s_activePlayers;
    int oldMap[kMaxPlayers];
    Bmemcpy(oldMap, s_slotToPlayer, sizeof(oldMap));

    int wanted = 0;
    for (int slot = 0; slot < numplayers; slot++)
        wanted += s_lateGo.slots[slot] != 0;
    if (wanted < 2 || wanted > kMaxPlayers)
        return -1;

    // Compact game indices are a public deterministic contract. Reordering an
    // existing player would remap every PlayerList[] record in the snapshot,
    // so this first implementation only admits a slot that appends to it.
    if (!s_lateJoiner)
        for (int slot = 0; slot < numplayers; slot++)
            if (oldMap[slot] >= 0 && s_lateGo.slots[slot] != 1)
                return -1;

    if (!ExNet_ApplyRoster(s_lateGo.slots))
        return -1;

    for (int slot = 0; slot < numplayers; slot++)
        if (oldMap[slot] >= 0 && ExNet_PlayerForSlot(slot) != oldMap[slot])
            return -1;

    int const newPlayer = ExNet_PlayerForSlot(s_lateGo.slot);
    if (s_lateGo.rejoin)
    {
        // A rejoin reactivates a departed record in place. Its PlayerList[]
        // index was part of the frozen EXSN image, so changing it would make
        // every existing peer address a different player after the handoff.
        if ((!s_lateJoiner && (oldPlayers != wanted || oldMap[s_lateGo.slot] != newPlayer
                               || s_gone[s_lateGo.slot] != 2))
            || newPlayer < 0 || newPlayer >= wanted)
            return -1;
    }
    else if (newPlayer != wanted - 1 || (!s_lateJoiner && oldPlayers != wanted - 1))
        return -1;

    nTotalPlayers = (short)wanted;
    nNetPlayerCount = wanted - 1;
    nLocalPlayer = ExNet_PlayerForSlot(myconnectindex);
    wConsoleNode = ExNet_PlayerForSlot(connecthead);
    if (nLocalPlayer < 0 || wConsoleNode < 0)
        return -1;

    for (int slot = 0; slot < numplayers; slot++)
    {
        // (A match that did not stop: who left since the GO went is in this
        // machine's own record, not in the GO; only the newcomer's changes.)
        if (s_lateGo.noStop && !s_lateJoiner && slot != s_lateGo.slot)
            continue;
        // A departure already in the snapshot was applied before this tick.
        s_gone[slot] = s_lateGo.gone[slot] ? 2 : 0;
        s_goneTick[slot] = 0;
    }
    if (ExNet_IsServer())
        s_joinLevel[s_lateGo.slot] = s_readyGen[s_lateGo.slot] = s_levelGen;
    // A reclaimed slot may still carry the old process's watchdog timestamp.
    // Treat the authoritative GO as current traffic so the master gives the
    // returning client the normal input-delay window after the rebase.
    NNB_SilenceHeard(&s_heard, s_lateGo.slot, timerGetTicks());

    return newPlayer;
}

static int ExNet_SpawnLatePlayer(int player)
{
    if (player < 0 || player >= nTotalPlayers)
        return 0;
    if (s_lateGo.rejoin)
    {
        // LogoffPlayer() deliberately hides but does not destroy the body,
        // floor marker or player record. Restarting that same record preserves
        // the score and compact roster index while producing a fresh spawn.
        if (PlayerCount != nTotalPlayers || PlayerList[player].someNetVal != -1)
            return 0;
    }
    else
    {
        if (PlayerCount != player || GrabPlayer() != player)
            return 0;
        InitPlayerInventory(player);
    }

    PlayerList[player].someNetVal = player == wConsoleNode ? -3 : -4;
    Bstrncpyz(playerNames[player], s_lateGo.name[0] ? s_lateGo.name : "PLAYER", sizeof(playerNames[player]));

    if (!KexCheckpoint_PrepareSpawn(player))
    {
        // The newcomer's save point and its double's initial sector must
        // agree on every machine. A dedicated host has the map's original
        // start in its save point.
        int const nHost = PlayerList[wConsoleNode].nSprite;
        if ((unsigned)nHost < (unsigned)kMaxSprites && (unsigned)sprite[nHost].sectnum < (unsigned)numsectors)
        {
            SetSavePoint(player, sprite[nHost].x, sprite[nHost].y, sprite[nHost].z, sprite[nHost].sectnum, sprite[nHost].ang);
            KexTravel_PrepareSpawn(player, sprite[nHost].ang);
        }
        else
        {
            int x, y, z;
            short sectnum, ang;
            RestoreSavePoint(wConsoleNode, &x, &y, &z, &sectnum, &ang);
            SetSavePoint(player, x, y, z, sectnum, ang);
            KexTravel_PrepareSpawn(player, ang);
        }
    }
    RestartPlayer(player);
    InitPlayerKeys(player);
    KexCampaign_FinishSpawn(player);
    KexCheckpoint_CaptureEntry(player);
    KexCheckpoint_FinishSpawn(player);

    nPlayerColor[player] = (short)s_lateGo.color;
    return 1;
}

// A GO acted on (or given up): this machine is no newcomer and expects none.
static void ExNet_LateGoDone(void)
{
    NNB_FreezeStop(&s_freeze);
    s_lateGoReady = 0;
    s_lateGoHold = 0;
    s_lateGo.slot = -1;
    s_lateGo.rejoin = 0;
    s_lateGo.noStop = 0;
    s_latePendingRejoin = 0;
    s_lateJoiner = 0;
    s_heldTicks.clear();
    if (ExNet_IsServer())
        mmulti_setextraslot(-1);
}

static void ExNet_RebaseLateJoin(void)
{
    Bmemset(s_ring, 0, sizeof(s_ring));
    Bmemset(s_ringHave, 0, sizeof(s_ringHave));
    ExNet_SyncReset();
    ExNet_ResyncNewCount();     // a state on its way to a player is of the old count (state sync)
    s_netTick = 0;
    ExNet_RewindNewCount();     // and where everybody was (lag compensation)
    if (s_async)
    {
        // Async: inputs are numbered from 0 again; the host makes the ticks.
        s_sendTick = 0;
        ExNet_AsyncReset();
    }
    else
    {
    // These initial delayed-input ticks are intentionally idle. Existing peers
    // may resume a few frames before the staging process leaves its loader, so
    // accepting a freshly sampled tick 0 input here would desync that player
    // from the joiner. Real input starts at tick EXNET_INPUT_DELAY on everyone.
    s_sendTick = EXNET_INPUT_DELAY;
    ExNet_LagReset(s_sendTick);

    for (int slot = 0; slot < numplayers; slot++)
        if (ExNet_SlotActive(slot) && !s_gone[slot])
            ExNet_SeedIdleTicks(slot);
    }

    ExNet_LateGoDone();
}

static int ExNet_FinishLatePromotion(int player)
{
    int const slot = s_lateGo.slot;
    if (!ExNet_SpawnLatePlayer(player))
        return 0;
    ExNet_RebaseLateJoin();
    LOG_F(INFO, "Exhumed net: promoted transport slot %d as player %d; lockstep rebased",
          slot, player);
    return 1;
}

static void ExNet_LateSnapshotPath(char *path, size_t size)
{
    char const *const tmp = Bgetenv("TMPDIR");
#ifdef _WIN32
    Bsnprintf(path, size, "%s\\exnet-late-%u.exsn", tmp && tmp[0] ? tmp : ".", timerGetTicks());
#else
    Bsnprintf(path, size, "%s/exnet-late-%ld.exsn", tmp && tmp[0] ? tmp : ".", (long)getpid());
#endif
}

// The order of taking a newcomer in, its times and the giving up are the ones
// every game shares (glue/nnblatejoin.h).
static nnb_joinhost_t s_join = { NNB_ADMIT_IDLE, -1 };

static void ExNet_AbortLateJoin(char const *reason)
{
    int const slot = s_latePendingSlot;
    NNB_JoinHostReset(&s_join);
    LOG_F(WARNING, "Exhumed net: late join aborted%s%s", reason ? ": " : "", reason ? reason : "");

    // Existing peers may already be parked at the agreed tick. A special
    // all-ones freeze value is a release marker, not a simulation tick.
    if (s_freeze.on)
    {
        uint8_t thaw[1 + 4];
        nnb_writer_t w = NNB_Writer(thaw, sizeof(thaw));
        NNB_Put8(&w, EXNET_PT_LATE_FREEZE);
        NNB_Put32(&w, UINT32_MAX);
        ExNet_Broadcast(thaw, w.len);
    }
    NNB_FreezeStop(&s_freeze);

    if ((unsigned)slot < (unsigned)numplayers)
        mmulti_dropslot(slot);
    mmulti_setextraslot(-1);
    s_latePendingSlot = -1;
    s_latePendingRejoin = 0;
    s_lateAssetsReady = 0;
    s_lateAssetsSent = 0;
    s_lateSnapshotReady = 0;
}

// The GO (EXNET_PT_LATE_GO): who comes in, the players then, and for a
// match that does not stop the tick it comes in at.
#define EXNET_LATE_GO_BYTES (1 + 1 + 1 + 1 + 11 + kMaxPlayers + kMaxPlayers + 1 + 4)
static int ExNet_PackLateGo(uint8_t *go, const uint8_t *roster, const uint8_t *gone, bool noStop, uint32_t tick)
{
    nnb_writer_t w = NNB_Writer(go, EXNET_LATE_GO_BYTES);
    NNB_Put8(&w, EXNET_PT_LATE_GO);
    NNB_Put8(&w, s_latePendingSlot);
    NNB_Put8(&w, s_lateGo.color);
    NNB_Put8(&w, s_latePendingRejoin);
    NNB_PutText(&w, s_lateGo.name[0] ? s_lateGo.name : "PLAYER", 11);
    NNB_PutBytes(&w, roster, kMaxPlayers);
    NNB_PutBytes(&w, gone, kMaxPlayers);
    NNB_Put8(&w, noStop);
    NNB_Put32(&w, tick);
    return w.len;
}

// Host: the state of the match for a newcomer, of tick <tick>, packed
// (malloc'd; NULL: it could not be made, <why> says why).
// <rewind>: with where everybody was in the last ticks (lag compensation), for
// a match that did not stop: the newcomer runs the same ticks as everybody
// from that tick on, and a shot of one of them is tried against those places.
static uint8_t *ExNet_WriteLateState(uint32_t tick, bool rewind, int32_t *stateBytes, long *imageBytes, const char **why)
{
    char path[BMAX_PATH];
    ExNet_LateSnapshotPath(path, sizeof(path));
    LoadSave::SaveNetworkSnapshot(path);

    FILE *const fp = Bfopen(path, "rb");
    if (!fp)
    {
        *why = "could not read the EXSN image";
        return NULL;
    }
    Bfseek(fp, 0, SEEK_END);
    long const fileBytes = Bftell(fp);
    Bfseek(fp, 0, SEEK_SET);
    *imageBytes = fileBytes;
    if (fileBytes <= 0 || fileBytes > EXNET_LATE_MAX_BYTES)
    {
        Bfclose(fp);
        remove(path);
        *why = "EXSN image is outside the transfer limit";
        return NULL;
    }

    // The image goes in the state container every game shares
    // (glue/nnbstate.h), packed: SAVE, and HOST, one byte, whether the host
    // only watches. The container's format is the EXSN version; it carries
    // the size and checksum.
    uint8_t const hostSpectates = s_hostSpectates != 0;
    uint8_t const async = s_async != 0;
    nnb_statewriter_t sw;
    NNB_StateBegin(&sw);
    NNB_StateAdd(&sw, "HOST", &hostSpectates, 1);
    NNB_StateAdd(&sw, "ASYN", &async, 1);   // async netplay (the host's choice)
    uint8_t const mode = nnbots::mode;
    if (mode != nnbots::Deathmatch)
        NNB_StateAdd(&sw, "MODE", &mode, 1);
    uint8_t const respawn = g_exItemsRespawn != 0;
    NNB_StateAdd(&sw, "RSPN", &respawn, 1); // items come back on every level (--respawn)
    if (rewind)
        NNB_StateAdd(&sw, "RWND", &s_rewind, sizeof(s_rewind));
    uint8_t *const image = NNB_StateAdd(&sw, "SAVE", NULL, (int32_t)fileBytes);
    bool const readOk = image && Bfread(image, 1, fileBytes, fp) == (size_t)fileBytes;
    Bfclose(fp);
    remove(path);
    uint8_t *const state = NNB_StateFinish(&sw, NNB_GAME_EXHUMED, LoadSave::NetworkSnapshotFormat(), tick, true, stateBytes);
    if (!readOk || !state)
    {
        free(state);
        *why = "could not read the EXSN image";
        return NULL;
    }
    return state;
}

// Host: the players with the newcomer, and who of them has gone.
static void ExNet_LateRosterNow(uint8_t *roster, uint8_t *gone)
{
    Bmemcpy(roster, s_activeSlot, kMaxPlayers);
    roster[s_latePendingSlot] = 1;
    for (int slot = 0; slot < kMaxPlayers; slot++)
        gone[slot] = s_gone[slot] != 0;
    gone[s_latePendingSlot] = 0;  // this is the player being admitted/rejoined
}

static int ExNet_SendLateSnapshot(void)
{
    int32_t stateBytes = 0;
    long fileBytes = 0;
    const char *why = NULL;
    uint8_t *const state = ExNet_WriteLateState((uint32_t)s_freeze.tick, false, &stateBytes, &fileBytes, &why);
    if (!state)
    {
        ExNet_AbortLateJoin(why);
        return 0;
    }

    // In pieces, without overrunning the reliable window (glue/nnblatejoin.h).
    LOG_F(INFO, "Exhumed net: streaming %ld-byte EXSN image (%d bytes packed) to staged slot %d", fileBytes, (int)stateBytes,
          s_latePendingSlot);
    uint8_t const head = EXNET_PT_LATE_SNAPSHOT;
    bool const sent = NNB_ChunkSend(&head, 1, state, stateBytes, EXNET_LATE_CHUNK_SIZE,
                                    [](const uint8_t *pkt, int len) { ExNet_SendDirect(s_latePendingSlot, (void *)pkt, len); },
                                    [] { return ExNet_DrainReliableWindow() != 0; });
    free(state);
    if (!sent)
    {
        ExNet_AbortLateJoin("staged client stopped acknowledging EXSN data");
        return 0;
    }

    uint8_t roster[kMaxPlayers], gone[kMaxPlayers];
    ExNet_LateRosterNow(roster, gone);
    uint8_t go[EXNET_LATE_GO_BYTES];
    int const goBytes = ExNet_PackLateGo(go, roster, gone, false, (uint32_t)s_freeze.tick);

    // Reliable ordering guarantees the joiner processes every preceding EXSN
    // chunk before this GO command. Existing peers are frozen, so they cannot
    // simulate a changed roster before they receive the same command.
    ExNet_SendDirect(s_latePendingSlot, go, goBytes);
    ExNet_Broadcast(go, goBytes);
    s_lateGo.slot = s_latePendingSlot;
    s_lateGo.color = clamp(s_lateGo.color, 0, 7);
    s_lateGo.rejoin = s_latePendingRejoin;
    Bmemcpy(s_lateGo.slots, roster, sizeof(roster));
    Bmemcpy(s_lateGo.gone, gone, sizeof(gone));
    s_lateGoReady = 1;

    int const player = ExNet_ApplyLateRoster();
    if (player < 0 || !ExNet_FinishLatePromotion(player))
    {
        ExNet_AbortLateJoin("could not promote the deterministic roster");
        return 0;
    }
    s_latePendingSlot = -1;
    return 1;
}

// ---------------------------------------------------------------------------
// Async: a newcomer comes in and the match goes on (as in every game since
// 1.0.60). The host names the next tick it makes (ExNet_NoStopName) and
// tells everybody, the newcomer first; from that tick on the newcomer is in
// the host's tick inputs. Right before that tick every machine takes it in
// (ExNet_NoStopAdmit), as the old way did at its frozen tick: the roster,
// then its player. The host first writes the state of that tick, the
// world before the newcomer, and sends it without waiting for it to arrive.
// The newcomer loads it and takes itself in the same way
// (ExNet_NoStopEnter), then runs the host's ticks since.
// ---------------------------------------------------------------------------
static int ExNet_NoStopName(void)
{
    int const slot = s_latePendingSlot;
    uint32_t const tick = s_tickEnd;    // the next tick the host makes
    uint8_t roster[kMaxPlayers], gone[kMaxPlayers];
    ExNet_LateRosterNow(roster, gone);
    s_lateGo.color = clamp(s_lateGo.color, 0, 7);
    uint8_t go[EXNET_LATE_GO_BYTES];
    int const goBytes = ExNet_PackLateGo(go, roster, gone, true, tick);
    ExNet_SendDirect(slot, go, goBytes);
    ExNet_Broadcast(go, goBytes);       // (before it is named here: it has its own)

    s_lateGo.slot = slot;
    s_lateGo.rejoin = s_latePendingRejoin;
    Bmemcpy(s_lateGo.slots, roster, sizeof(roster));
    Bmemcpy(s_lateGo.gone, gone, sizeof(gone));
    s_lateGo.noStop = 1;
    s_lateGo.tick = tick;
    s_lateGoReady = 1;

    // Its inputs, numbered from that tick (the first one it makes).
    NNB_AsyncInReset(&s_asyncIn[slot]);
    s_asyncIn[slot].next = (int32_t)tick;
    s_asyncEnd[slot] = tick;
    s_asyncLast[slot] = s_asyncCarry[slot] = {};
    s_asyncLast[slot].nItem = s_asyncCarry[slot].nItem = -1;
    NNB_AsyncBaseReset(&s_asyncBase[slot]);
    s_rewindLead[slot] = 0;
    NNB_SilenceHeard(&s_heard, slot, timerGetTicks());
    NNB_StreamHostNewcomer(&s_streamHost, slot);   // (nothing streamed to it before its own input: glue/nnbstream.h)
    LOG_F(INFO, "Exhumed net: %s comes in at tick %u; the match does not stop", s_lateGo.name, tick);
    return 1;
}

// Host: the state of the tick the newcomer comes in at, to it, at once.
static void ExNet_NoStopSendState(int slot)
{
    double const t0 = timerGetFractionalTicks();
    int32_t stateBytes = 0;
    long fileBytes = 0;
    const char *why = NULL;
    uint8_t *const state = ExNet_WriteLateState(s_lateGo.tick, true, &stateBytes, &fileBytes, &why);
    if (!state)
    {
        // It comes in all the same (everybody has been told); it never gets
        // the state, and its silence takes it out again.
        LOG_F(ERROR, "Exhumed net: no state of the match for the newcomer: %s", why);
        return;
    }
    // (Not waiting for the pieces to arrive: the transport queues them.)
    uint8_t const head = EXNET_PT_LATE_SNAPSHOT;
    int pieces = 0;
    NNB_ChunkSend(&head, 1, state, stateBytes, EXNET_LATE_CHUNK_SIZE,
                  [slot, &pieces](const uint8_t *pkt, int len) { ExNet_SendDirect(slot, (void *)pkt, len); pieces++; },
                  [] { return true; });
    free(state);
    mmulti_flushpackets();
    LOG_F(INFO, "Exhumed net: sent the state of tick %u to slot %d (%ld bytes, %d packed, %d pieces, %.1f ms)", s_lateGo.tick,
          slot, fileBytes, (int)stateBytes, pieces, timerGetFractionalTicks() - t0);
}

// Every machine, the newcomer too: it is in the match from tick <tick>.
static void ExNet_NoStopCameIn(int slot, uint32_t tick)
{
    NNB_SyncReset(&s_sync, (int32_t)(tick + 2 * EXNET_SYNC_INTERVAL));  // (the newcomer's values from here)
    NNB_StreamPlayerFloor(&s_streamPlayer, (int32_t)tick);   // no state of before it, which has no newcomer
    ExDemo_Cut();
    NNB_SilenceHeard(&s_heard, slot, timerGetTicks());
    if (ExNet_IsServer())
        s_latePendingSlot = -1;
    ExNet_LateGoDone();
}

// Right before tick <t> (on the host and the players): the newcomer named
// for it comes in.
static void ExNet_NoStopAdmitOne(uint32_t t)
{
    int const slot = ExNet_AdmitSlot();
    if (slot < 0 || t < s_lateGo.tick)
        return;
    // This game took the host's state of a later tick (it was far behind),
    // which holds the newcomer's player already: only the roster changes.
    bool const past = t > s_lateGo.tick;
    if (ExNet_IsServer() && !past)
        ExNet_NoStopSendState(slot);
    uint32_t const tick = s_lateGo.tick;
    int const player = ExNet_ApplyLateRoster();
    if (player < 0 || (!past && !ExNet_SpawnLatePlayer(player)))
    {
        LOG_F(ERROR, "Exhumed net: could not take %s in at tick %u", s_lateGo.name, tick);
        ExNet_NoStopCameIn(slot, tick);
        return;
    }
    if (past)
        LOG_F(WARNING, "Exhumed net: %s came in at tick %u, which this game went past (now %u)", s_lateGo.name, tick, t);
    LOG_F(INFO, "Exhumed net: %s is in the match from tick %u as player %d. Players now: %d", s_lateGo.name, tick, player,
          NNB_PlayableSlots(ExNet_PresentSlots(), s_hostSpectates));
    ExNet_NoStopCameIn(slot, tick);
}

static void ExNet_NoStopAdmit(uint32_t t)
{
    // The host schedules just one spawn. A running client must apply
    // every intermediate roster, since each one extends the previous one.
    if (s_lateGoReady)
        ExNet_NoStopAdmitOne(t);
    while (s_peerJoins.take(t, s_lateGo))
    {
        s_lateGoReady = 1;
        ExNet_NoStopAdmitOne(t);
    }
}

static void ExNet_SendLateAnnounce(int slot)
{
    uint8_t announce[1];
    nnb_writer_t w = NNB_Writer(announce, sizeof(announce));
    NNB_Put8(&w, EXNET_PT_LATE_ANNOUNCE);
    ExNet_SendDirect(slot, announce, w.len);
}

// Exhumed's steps of taking a newcomer (or a player coming back) in.
// The newcomer's connection has ended (a page that was closed, or a player
// that went away without a word): the place stays taken at the transport
// (mmulti_slotconnected) until the game lets it go, so it is looked at too.
static bool ExNet_NewcomerGone(int slot)
{
    return !mmulti_slotconnected(slot) || mmulti_slotgone(slot);
}

struct ExJoinHost
{
    const char *gone = nullptr;
    const char *why() { return gone ? gone : "the state of the match did not reach it"; }

    int pick(uint32_t)
    {
        if (s_lateGoReady)
            return -1;      // (one named and not in yet: ExNet_NoStopAdmit)
        for (int slot = 0; slot < numplayers; slot++)
        {
            if (slot == myconnectindex || !mmulti_slotconnected(slot))
                continue;
            // Somebody who connected and went away again before its turn:
            // the place is let go, for the next one.
            if (!ExNet_SlotActive(slot) && mmulti_slotgone(slot))
            {
                LOG_F(INFO, "Exhumed net: the player waiting in transport slot %d went away; slot freed", slot);
                mmulti_dropslot(slot);
                continue;
            }
            int const rejoin = ExNet_SlotActive(slot) && s_gone[slot] == 2;
            if (ExNet_SlotActive(slot) && !rejoin)
                continue;
            s_latePendingSlot = slot;
            s_latePendingRejoin = rejoin;
            s_lateAssetsReady = 0;
            s_lateAssetsSent = 0;
            s_lateSnapshotReady = 0;
            mmulti_setextraslot(slot);
            LOG_F(INFO, "Exhumed net: staged %s in transport slot %d",
                  rejoin ? "rejoiner" : "late joiner", slot);
            return slot;
        }
        return -1;
    }

    void offer(int slot) { ExNet_SendLateAnnounce(slot); }
    int answered(int slot, uint32_t)
    {
        if (ExNet_NewcomerGone(slot)) { gone = "it went away"; return -2; }
        return s_lateAssetsReady;
    }

    void prepare(int slot)
    {
        ExNet_SendGameFiles(slot, levelnum);
        s_lateAssetsSent = 1;
        LOG_F(INFO, "Exhumed net: staged client received game files; waiting for snapshot readiness");
    }

    int prepared(int slot, uint32_t)
    {
        if (ExNet_NewcomerGone(slot)) { gone = "it went away"; return -1; }
        return s_lateSnapshotReady;
    }
    void keepAlive(int) {}

    // Not a drain: every machine stops at a tick a little ahead.
    void freeze()
    {
        if (s_async)
            return;     // the match does not stop (finish)
        // Every player in the match answers, except a rejoiner: it still has
        // an active compact roster entry, but it was already LogoffPlayer()'d
        // and is deliberately outside normal traffic until GO, so it cannot
        // acknowledge this freeze from its loader.
        uint32_t need = 0;
        for (int slot = 0; slot < numplayers; slot++)
            if (slot != myconnectindex && ExNet_SlotActive(slot) && !s_gone[slot])
                need |= 1u << slot;
        NNB_FreezeStart(&s_freeze, (int32_t)(s_netTick + EXNET_LATE_FREEZE_LEAD), need & ~nnbots::mask());
        uint8_t pkt[1 + 4];
        nnb_writer_t w = NNB_Writer(pkt, sizeof(pkt));
        NNB_Put8(&w, EXNET_PT_LATE_FREEZE);
        NNB_Put32(&w, (uint32_t)s_freeze.tick);
        ExNet_Broadcast(pkt, w.len);
        LOG_F(INFO, "Exhumed net: late join will freeze at tick %d", s_freeze.tick);
    }

    int frozen(uint32_t)
    {
        if (s_latePendingSlot >= 0 && ExNet_NewcomerGone(s_latePendingSlot)) { gone = "it went away"; return -1; }
        if (s_async)
            return 1;
        if (s_netTick != (uint32_t)s_freeze.tick)
            return 0;
        for (int slot = 0; slot < numplayers; slot++)
            if (!ExNet_SlotActive(slot) || s_gone[slot])
                NNB_FreezeExcuse(&s_freeze, slot);    // gone meanwhile: not waited for
        return NNB_FreezeAllAnswered(&s_freeze);
    }

    // (ExNet_SendLateSnapshot gives up itself, saying why.)
    int finish(int)
    {
        if (s_async)
            return ExNet_NoStopName() ? NNB_FINISH_IN : NNB_FINISH_FAILED;
        return ExNet_SendLateSnapshot() ? NNB_FINISH_IN : NNB_FINISH_FAILED;
    }

    void forget(int, const char *why)
    {
        if (s_latePendingSlot >= 0)
            ExNet_AbortLateJoin(why ? why : "its turn is over");
    }
};

static void ExNet_HostCheckLateJoin(void)
{
    if (!s_lateJoinEnabled || !ExNet_IsServer() || !s_enabled || numplayers < 2)
        return;

    // Two minutes for each step at most.
    static nnb_joinlimits_t const limits = { 500, 120000, 0, 120000, 120000 };
    ExJoinHost game;
    NNB_JoinHostService(&s_join, game, limits, timerGetTicks());
}

static int ExNet_EnterLateJoin(void);

int ExNet_LoadLateJoinSnapshot(void)
{
    if (!s_lateJoiner)
        return 0;

    // Exhumed's steps of coming into a running match, in the order every game
    // shares (glue/nnblatejoin.h). The host has offered the place already.
    struct ExJoining
    {
        uint32_t start;
        bool offered() { return true; }
        void answer() { ExNet_SendLateReady(1); }
        bool here() { return s_lateGoReady && NNB_ChunkInComplete(&s_lateSnapshot); }
        bool enter() { return ExNet_EnterLateJoin() != 0; }
        uint32_t heard() { return start; }      // two minutes in all
        void fail(const char *why)
        {
            LOG_F(WARNING, "Exhumed net: timed out waiting for the late-join EXSN image (%s)", why);
            ExNet_ClearLateSnapshot();
            s_heldTicks.clear();
        }
    } game;

    nnb_joining_t coming;
    game.start = timerGetTicks();
    NNB_JoiningStart(&coming, game.start);
    uint32_t lastReady = game.start;
    for (;;)
    {
        handleevents();
        ExNet_Pump();
        uint32_t const now = timerGetTicks();
        if (now - lastReady >= 500)
        {
            lastReady = now;
            ExNet_SendLateReady(1);
        }
        if (quitevent)
        {
            game.fail("closed by the player");
            return 0;
        }
        int const r = NNB_JoiningService(&coming, game, 0, 120000, now);
        if (r <= 0)
            return r == 0;
    }
}

// The newcomer to a match that did not stop: the state of the tick it comes
// in at is loaded; it takes itself in as everybody did, and the count of
// ticks goes on from that tick. The host's ticks since are kept: they are run
// now, as fast as the loop lets a player behind run.
static int ExNet_NoStopEnter(int player, const uint8_t *rewind)
{
    uint32_t const tick = s_lateGo.tick;
    int const slot = s_lateGo.slot;
    if (!ExNet_SpawnLatePlayer(player))
    {
        LOG_F(ERROR, "Exhumed net: could not create the staged player from EXSN");
        return 0;
    }
    Bmemset(s_ring, 0, sizeof(s_ring));
    Bmemset(s_ringHave, 0, sizeof(s_ringHave));
    ExNet_SyncReset();
    ExNet_ResyncNewCount();
    s_netTick = tick;
    ExNet_RewindNewCount();
    if (rewind)
        memcpy(&s_rewind, rewind, sizeof(s_rewind));   // (where everybody was in the last ticks, as the host has it)
    ExNet_AsyncReset();
    s_tickEnd = tick;
    s_sendTick = tick;

    std::deque<std::vector<uint8_t>> held;
    held.swap(s_heldTicks);
    ExNet_NoStopCameIn(slot, tick);     // (no newcomer any more: the ticks are read now)
    for (auto const &pkt : held)
        ExNet_HandlePacket(connecthead, pkt.data(), (int)pkt.size());
    // Our inputs from that tick on; those of the ticks since at once (they come
    // late to the host and are put in its next tick: no input is lost).
    s_inputAt = (int32_t)totalclock - 4 * (int32_t)(s_tickEnd - tick);
    LOG_F(INFO, "Exhumed net: in the match at tick %u without it stopping, as player %d of %d (%u of its ticks to run)", tick,
          player, (int)nTotalPlayers, s_tickEnd - tick);
    return 1;
}

// The state of the match and the host's GO are here: step in.
static int ExNet_EnterLateJoin(void)
{
    int const player = ExNet_ApplyLateRoster();
    if (player < 0)
    {
        LOG_F(ERROR, "Exhumed net: invalid late-join roster from host");
        ExNet_ClearLateSnapshot();
        return 0;
    }

    // The container checks the EXSN version, the size and the checksum, and
    // unpacks the image.
    nnb_state_t st;
    bool const opened = NNB_StateOpen(&st, s_lateSnapshot.data, NNB_ChunkInSize(&s_lateSnapshot), NNB_GAME_EXHUMED,
                                      LoadSave::NetworkSnapshotFormat());
    ExNet_ClearLateSnapshot();
    if (!opened)
    {
        LOG_F(ERROR, "Exhumed net: cannot use the state of the match the host sent: %s", st.error);
        return 0;
    }
    int32_t bytes = 0, hostBytes = 0;
    const uint8_t *const image = NNB_StateFind(&st, "SAVE", &bytes);
    const uint8_t *const host = NNB_StateFind(&st, "HOST", &hostBytes);
    if (!host || hostBytes != 1 || host[0] > 1)
    {
        NNB_StateFree(&st);
        LOG_F(ERROR, "Exhumed net: the state of the match the host sent does not say whether the host plays");
        return 0;
    }
    s_hostSpectates = host[0];
    if (s_hostSpectates)
        LOG_F(INFO, "Exhumed net: the host has no window and only watches");
    int32_t asyncBytes = 0;
    const uint8_t *const async = NNB_StateFind(&st, "ASYN", &asyncBytes);
    s_async = async && asyncBytes == 1 && async[0] == 1;
    int32_t modeBytes = 0;
    const uint8_t *const mode = NNB_StateFind(&st, "MODE", &modeBytes);
    nnbots::mode = mode && modeBytes == 1 && *mode <= nnbots::Cooperative ?
        nnbots::Mode(*mode) : nnbots::Deathmatch;
    int32_t respawnBytes = 0;
    const uint8_t *const respawn = NNB_StateFind(&st, "RSPN", &respawnBytes);
    g_exItemsRespawn = respawn && respawnBytes == 1 && respawn[0] == 1;
    if (g_exItemsRespawn)
        LOG_F(INFO, "Exhumed net: picked up items come back on every level");
    LOG_F(INFO, "Exhumed net: %s netplay", s_async ? "async" : "lockstep");

    char path[BMAX_PATH];
    ExNet_LateSnapshotPath(path, sizeof(path));
    FILE *const fp = image && bytes > 0 ? Bfopen(path, "wb") : NULL;
    if (!fp || Bfwrite(image, 1, bytes, fp) != (size_t)bytes)
    {
        if (fp) Bfclose(fp);
        remove(path);
        NNB_StateFree(&st);
        LOG_F(ERROR, "Exhumed net: could not write the staged EXSN image");
        return 0;
    }
    Bfclose(fp);
    int32_t rewindBytes = 0;
    const uint8_t *const rewind = NNB_StateFind(&st, "RWND", &rewindBytes);
    uint8_t *const rewindKept = rewind && rewindBytes == (int32_t)sizeof(s_rewind) ? (uint8_t *)Xmalloc(rewindBytes) : NULL;
    if (rewindKept)
        memcpy(rewindKept, rewind, rewindBytes);
    NNB_StateFree(&st);
    LoadSave::LoadNetworkSnapshot(path);
    remove(path);

    if (s_lateGo.noStop)
    {
        int const ok = ExNet_NoStopEnter(player, rewindKept);
        Xfree(rewindKept);
        return ok;
    }
    Xfree(rewindKept);
    if (!ExNet_FinishLatePromotion(player))
    {
        LOG_F(ERROR, "Exhumed net: could not create the staged player from EXSN");
        return 0;
    }
    return 1;
}


#ifdef __EMSCRIPTEN__
extern "C" int nnb_webnet_state(void);   // platform/web/webnet-lib.js: 2 connected, 3 failed or closed

// The web build joins the host named in its page's address (?join=). When the
// join comes to nothing, the page loads again without that address, which
// brings the game back at its menu, and says why (nnbRestart in
// platform/web/index.html). Does not return.
void ExNet_WebBackToMenu(const char *reason)
{
    LOG_F(INFO, "%s Returning to the menu.", reason);
    mmulti_webrestart("menu", reason);
}
#endif

// While connecting: nothing more to wait for, as the host runs another version
// (mmulti_connecterror) or, in a web page, could not be reached. Does not
// return when that is so.
static void ExNet_CheckConnectError(void)
{
    if (myconnectindex == connecthead)
        return;
    char const *const why = mmulti_connecterror();
#ifdef __EMSCRIPTEN__
    if (why)
        ExNet_WebBackToMenu(why);
    if (nnb_webnet_state() == 3)
        ExNet_WebBackToMenu("Could not connect to the server.");
#else
    if (why)
        bail2dos("%s", why);
#endif
}

void ExNet_Connect(int argc, char const * const *argv, int firstnet)
{
    s_scorePing = {};
    // Exhumed's late-join snapshot is fixed-width, just like the other games'
    // portable snapshots. Let a 32-bit browser join a 64-bit host without
    // restarting the page as WASM64 (mmulti.cpp checks this before connecting).
    mmulti_portablesnapshot = 1;

    if (!s_playerName[0])
        ExNet_SetPlayerName(g_exMenuName[0] ? g_exMenuName : "PLAYER");

    // A player running a release before 1.0.7 (mmulti's own protocol, not
    // enet) gets this as the host's first message. Those releases have no
    // message that stops them, so it says why nothing more comes; the player
    // gives up waiting for the match after 15 seconds.
    {
        static const char text[] = "This server runs a newer NNBuild. Update to join it.";
        uint8_t olderPlayer[1 + sizeof(text) - 1];
        nnb_writer_t w = NNB_Writer(olderPlayer, sizeof(olderPlayer));
        NNB_Put8(&w, EXNET_PT_SERVER_MESSAGE);
        NNB_PutBytes(&w, text, sizeof(text) - 1);
        mmulti_setlegacyreject(olderPlayer, w.len);
    }

    if (ExNet_ResolveAutoJoin())
    {
        char const *netargv[2] = { ExNet_autoJoinServer, NULL };
        if (initmultiplayersparms(1, netargv))
        {
            s_broadcastMode = (networkmode == MMULTI_MODE_P2P);
            LOG_F(INFO, "Exhumed: joining lobby server %s...", ExNet_autoJoinServer);
            while (initmultiplayerscycle())
            {
                handleevents();
                ExNet_ClientPunchAttempt();
                ExNet_CheckConnectError();
                if (quitevent) return;
            }
        }
    }
    else if (!firstnet)
    {
        mmulti_initmultiplayers(0, NULL, 0, 0, 0);
    }
    else if (initmultiplayersparms(argc - firstnet, &argv[firstnet]))
    {
        s_broadcastMode = (networkmode == MMULTI_MODE_P2P);

        // --startnow / --nplayers / a dedicated server: come out of the connect
        // cycle as soon as that many players are here, instead of holding for
        // the full count the -net spec declared. --wait is the opposite and is
        // simply the absence of this call.
        if (s_startNow && !s_wait)
        {
            mmulti_allowlatejoin(s_startNowPlayers);
            LOG_F(INFO, "Exhumed: starting as soon as %d player(s) are connected",
                  NNB_PlayableSlots(s_startNowPlayers, g_forceHeadless));
        }

        LOG_F(INFO, "Exhumed: waiting for players...");
        while (initmultiplayerscycle())
        {
            handleevents();
            if (g_forceHeadless && ExNet_IsServer())
                OSD_PollStdin(true);
            ExNet_HostAdvertise();
            ExNet_ClientPunchAttempt();
            ExNet_CheckConnectError();
            if (quitevent) return;
        }
    }

    if (numplayers <= 1)
        return;

    if (numplayers - mmulti_dedicated > kMaxHumanPlayers)
        bail2dos("Exhumed supports at most %d network players", kMaxHumanPlayers);

    s_enabled       = 1;
    s_filesDone     = 0;
    s_initialLevel  = -1;
    s_initialMap    = {};
    s_recv.reset();
    s_rosterReady   = 0;
    s_activePlayers = 0;
    s_hostSpectates = 0;
    s_levelGen = 0;
    Bmemset(s_readyGen, 0, sizeof(s_readyGen));
    Bmemset(s_joinLevel, 0, sizeof(s_joinLevel));
    Bmemset(s_gone, 0, sizeof(s_gone));
    Bmemset(s_goneTick, 0, sizeof(s_goneTick));
    Bmemset(s_activeSlot, 0, sizeof(s_activeSlot));
    for (int slot = 0; slot < kMaxPlayers; slot++)
        s_slotToPlayer[slot] = -1;
    if (ExNet_IsServer())
    {
        if (!s_lateJoinEnabled)
            mmulti_setclosed(1);
        else
            mmulti_setcallbacks(nullptr, nullptr, mmulti_markgone);
        uint8_t slots[kMaxPlayers] = {};
        for (int slot = 0; slot < numplayers; slot++)
            slots[slot] = (mmulti_slotconnected(slot) || nnbots::controls(slot)) ? 1 : 0;
        if (!ExNet_ApplyRoster(slots))
        {
            s_enabled = 0;
            LOG_F(ERROR, "Exhumed net: host could not form an initial player roster");
            return;
        }
        s_hostSpectates = g_forceHeadless ? 1 : 0;   // a host without a window only watches
        if (s_hostSpectates)
            LOG_F(INFO, "Exhumed net: this host has no window and only watches; its player is not in the match");
        // Async netplay (the default; --lockstep turns it off) needs master/slave.
        s_async = s_asyncChoice && !s_broadcastMode;
        LOG_F(INFO, "Exhumed net: %s netplay", s_async ? "async" : "lockstep");
        g_exItemsRespawn = s_respawnChoice != 0;
        if (g_exItemsRespawn)
            LOG_F(INFO, "Exhumed net: picked up items come back on every level");
        ExNet_SendRoster();
    }
    else if (!ExNet_WaitForRoster())
    {
        s_enabled = 0;
        LOG_F(ERROR, "Exhumed net: timed out waiting for the host's initial roster");
        return;
    }

    // A staging client has no active simulation roster yet. Give the regular
    // engine startup a harmless one-player identity solely so it can install
    // its assets and reach ExNet_LoadLateJoinSnapshot(); that function replaces
    // the entire world and applies the compact authoritative roster from GO.
    if (s_lateJoiner)
    {
        nTotalPlayers = 1;
        nNetPlayerCount = 0;
        nLocalPlayer = 0;
        wConsoleNode = 0;
        Bstrncpyz(playerNames[0], s_playerName, sizeof(playerNames[0]));
        nPlayerColor[0] = (short)s_playerColor;
        ExNet_SendLateReady(0);
        LOG_F(INFO, "Exhumed: late-join client staged in transport slot %d", myconnectindex);
        OSD_RegisterFunction("say", "say <text>: send a chat message to the other players", ExNet_OSDCmd_Say);
        OSD_RegisterFunction("name", "name <new name>: change your multiplayer nickname (the others see it at once)", ExNet_OSDCmd_Name);
        return;
    }

    nTotalPlayers   = (short)s_activePlayers;
    nNetPlayerCount = s_activePlayers - 1;
    nLocalPlayer    = ExNet_PlayerForSlot(myconnectindex);
    wConsoleNode    = ExNet_PlayerForSlot(connecthead);

    for (int slot = 1; slot <= nnbots::count; ++slot)
    {
        int const i = ExNet_PlayerForSlot(slot);
        if (i < 0) continue;
        Bstrncpyz(playerNames[i], nnbots::name(slot), sizeof(playerNames[i]));
        nPlayerColor[i] = PlayerColourIndex(i);
    }
    for (int i = 0; i < s_activePlayers; i++)
        if (!playerNames[i][0])
            Bsnprintf(playerNames[i], sizeof(playerNames[i]), "PLAYER %d", i + 1);
    Bstrncpyz(playerNames[nLocalPlayer], s_playerName, sizeof(playerNames[0]));
    nPlayerColor[nLocalPlayer] = (short)s_playerColor;

    LOG_F(INFO, "Exhumed: multiplayer up -- %d active player(s) in %d transport slot(s), I am player %d \"%s\" (%s), transport %s",
          NNB_PlayableSlots(s_activePlayers, s_hostSpectates), numplayers, nLocalPlayer, playerNames[nLocalPlayer],
          ExNet_IsServer() ? "master" : "slave",
          s_broadcastMode ? "peer-to-peer" : "master/slave");

    ExNet_SendOptions();

    // A headless dedicated server has no HUD chat prompt, so give every machine
    // the same line over the console. OSD_Init() has already run by now (it is
    // part of the pre-InstallEngine startup).
    OSD_RegisterFunction("say", "say <text>: send a chat message to the other players", ExNet_OSDCmd_Say);
    OSD_RegisterFunction("name", "name <new name>: change your multiplayer nickname (the others see it at once)", ExNet_OSDCmd_Name);
}

// ---------------------------------------------------------------------------
// Level start barrier.  Every machine resets its tick cursors to zero and then
// waits until all of them have said they are there, so tick 0 is the same
// moment everywhere.
// ---------------------------------------------------------------------------
void ExNet_LevelStart(void)
{
    nnbround::reset();
    s_peerJoins.count = 0;
    if (!s_enabled)
        return;

    // Level transitions reuse the player slots. A frag belongs to this
    // round only. Late joiners restore the running score from the snapshot
    // and bypass this barrier, as do ordinary respawns.
    if (!ExNet_Coop())
        Bmemset(nPlayerScore, 0, sizeof(nPlayerScore[0]) * kMaxPlayers);

    s_levelTick = UINT32_MAX;
    ExNet_ResyncNewCount();     // a state on its way to a player is of the level left (state sync)

    Bmemset(s_ring,     0, sizeof(s_ring));
    Bmemset(s_ringHave, 0, sizeof(s_ringHave));
    ExNet_SyncReset();
    s_levelGen++;
    if (nnbots::count)
    {
        nnbots::reset();
        Bmemset(s_botVelocity, 0, sizeof(s_botVelocity));
    }
    s_netTick   = 0;
    // A previous level's quit tick can be far in the future on this map.
    // Completed departures stay out, pending departures apply at tick zero.
    Bmemset(s_goneTick, 0, sizeof(s_goneTick));
    ExNet_RewindNewCount();     // where everybody was is of the level left (lag compensation)
    // Lockstep: real input starts at tick EXNET_INPUT_DELAY on everyone, as
    // after a late join (ExNet_RebaseLateJoin). Up to 1.0.38 each machine
    // also published its input for the seeded ticks: it ran them with that
    // input itself, and another machine with it or with the seed, whichever
    // was there when it got to the tick, so the two could part at tick 0.
    s_sendTick  = s_async ? 0 : EXNET_INPUT_DELAY;
    ExNet_LagReset(EXNET_INPUT_DELAY);     // the first ticks are seeded idle below
    ExNet_AsyncReset();                    // async: inputs are numbered from 0 again

    // Nobody publishes input for the first EXNET_INPUT_DELAY ticks --
    // by construction, since publishing runs ahead of simulation by exactly
    // that much.  Seed them idle on every machine so the pipeline starts full
    // and identical. (Async: the host makes every tick; nothing to seed.)
    for (int p = 0; p < numplayers && !s_async; p++)
        if (ExNet_SlotActive(p))
            ExNet_SeedIdleTicks(p);

    int const present = ExNet_PresentSlots();
    LOG_F(INFO, "Exhumed net: waiting for %d connections at the level-start barrier...", present);

    // The wait every game shares (glue/nnblatejoin.h). Exhumed's players all
    // hear each other; the "ready" carries the level's number, so it is said
    // again every second (a peer that was still loading when the first went
    // out has no other way to learn this machine is here) and a copy of it
    // does no harm.
    struct ExBarrier
    {
        int32_t &ready(int p) { return s_readyGen[p]; }
        uint32_t players()
        {
            uint32_t mask = 0;
            for (int p = 0; p < numplayers; p++)
                if (ExNet_SlotActive(p))
                    mask |= 1u << p;
            return mask & ~nnbots::mask();
        }
        void send(int, int32_t gen)
        {
            if (ExNet_IsServer() && !s_broadcastMode)
            {
                ExNet_HostSendReady(myconnectindex, gen);
                for (int i = 1; i <= nnbots::count; ++i)
                    ExNet_HostSendReady(i, gen);
                return;
            }
            uint8_t pkt[5];
            nnb_writer_t w = NNB_Writer(pkt, sizeof(pkt));
            NNB_Put8(&w, EXNET_PT_READY);
            NNB_Put32(&w, (uint32_t)gen);
            ExNet_Broadcast(pkt, w.len);
        }
        bool giveUp(int p, uint32_t ms)
        {
            if (s_gone[p])
                return true;
            if (ExNet_IsServer() && !s_broadcastMode
                && (mmulti_slotgone(p) || (s_levelGen > 1 && mmulti_barriersilent(p, ms, EXNET_INPUT_TIMEOUT_MS))))
            {
                // A late joiner and the host can have different READY
                // counts. Only the host decides who leaves this roster.
                ExNet_HostDrop(p, 0);
                LOG_F(INFO, "Exhumed net: player %d disconnected during the level change, dropping at tick 0", p);
                return true;
            }
            return ms > 30000;
        }
    } game;

    s_readyGen[myconnectindex] = s_levelGen - 1;   // counted up to the level's number
    nnb_barrier_t barrier;
    NNB_BarrierEnter(&barrier, game, myconnectindex, connecthead, true, timerGetTicks(), 1000);

    char const *mapTitle = ExNet_CustomMapTitle(levelnum);
    char filename[24];
    if (!mapTitle[0])
    {
        Bsnprintf(filename, sizeof(filename), "LEV%d.MAP", (int)levelnum);
        mapTitle = filename;
    }
    uint32_t lastDraw = barrier.start - 150;
    for (;;)
    {
        handleevents();
        ExNet_Pump();
        ExNet_HostAdvertise();

        if (quitevent)
            return;

        uint32_t const now = timerGetTicks();
        if (!g_forceHeadless && now - lastDraw >= 150)
        {
            char line[160];
            Bsnprintf(line, sizeof(line), "Entering %s", mapTitle);
            videoClearScreen(0);
            int row = PrintHudLines(5, line, 12);
            if (NNB_XferProgress(&s_recv.download.in, line, sizeof(line), now))
                PrintHudLines(row, line, 12);
            NNB_MapWaitProgress(mapTitle, true, barrier.start);
            videoNextPage();
            lastDraw = timerGetTicks();
        }
        if (NNB_BarrierPoll(&barrier, game, now) == NNB_BARRIER_DONE)
        {
            if (now - barrier.start > 30000)
                LOG_F(WARNING, "Exhumed net: level-start barrier timed out, starting anyway");
            break;
        }
    }

    LOG_F(INFO, "Exhumed net: all players ready, starting level %d", (int)levelnum);
    // Loading and waiting for slower peers is not a gap in player input.
    if (ExNet_IsServer())
        for (int p = 0; p < numplayers; ++p)
            if (p != myconnectindex && ExNet_SlotActive(p) && !s_gone[p])
                NNB_SilenceHeard(&s_heard, p, timerGetTicks());
    s_inputAt = (int32_t)totalclock;   // async: our inputs are due from now on

    // What came while this machine waited here was of the level left: pieces
    // of a state (state sync), and check values with that level's tick
    // numbers, which the same numbers of this level would be compared with.
    // Every player's "ready" came after all of them.
    ExNet_ResyncNewCount(true);
    ExNet_SyncReset();
}

// Is a new tick's worth of local input about to be published?  The game loop
// asks before gathering, because gathering CONSUMES the accumulators:
// PlayerInterruptKeys() accumulates nPlayerDAng every 120 Hz tic. The game loop spins
// far faster than either rate -- measured at ~10,000 passes per published tick
// -- so gathering unconditionally threw away all but ~0.01% of the turn input
// the player had actually accumulated, and a networked player could walk and
// shoot but not turn.  Single-player has the same structure and solves it the
// same way: it only gathers on a tick boundary.
int ExNet_WantsInput(void)
{
    if (!s_enabled)
        return 0;
    if (!s_async)
        return s_sendTick < s_netTick + ExNet_InputDelay();

    // Async: an input every tick by our own clock (the host's clock, as
    // steered by its reports, on a player), not by how far the match has run.
    // None past a tick the match stops at (a level, a player taken in): an
    // input made then would be counted in the next count of ticks.
    if (s_lateJoiner || s_inputTaken)
        return s_inputTaken;
    if (s_freeze.on && (s_sendTick >= (uint32_t)s_freeze.tick || s_netTick >= (uint32_t)s_freeze.tick))
        return 0;
    if (s_levelTick != UINT32_MAX && s_sendTick >= s_levelTick)
        return 0;
    if (s_sendTick - s_netTick >= EXNET_RINGSIZ - 16 && (int32_t)(s_sendTick - s_netTick) > 0)
        return 0;   // the match has not run for seconds; the ring holds no more
    int32_t const now = (int32_t)totalclock;
    // A client resumes from its next real sample after suspension. The
    // host's already elapsed ticks are covered by ExNet_AsyncCatchUp.
    if (!ExNet_IsServer() && NNB_InputBatch(now, s_inputAt, 4, kTimerTicks).restart)
        s_inputAt = now;
    else if (now - s_inputAt > 32 * 4)
        s_inputAt = now - 32 * 4;
    if (now - s_inputAt < 0)
        return 0;
    s_inputTaken = 1;
    return 1;
}

// Keep the full turn visible now, even if the match is several ticks
// behind. As we publish the input, its share moves from nPlayerDAng into
// ExNet_PendingTurn instead of sending the whole turn in one tick.
int32_t ExNet_TakeTurn(void)
{
    int const due = s_enabled && s_async ? 1 + ((int32_t)totalclock - s_inputAt) / 4 : 1;
    return NNB_TakeInputShare(nPlayerDAng, due);
}

void ExNet_RecordVelocity(int32_t tick, int32_t x, int32_t y)
{
    s_velocity.add(tick, x, y);
}

void ExNet_ClearVelocity()
{
    s_velocity.count = 0;
}

// The 120 Hz device poll discarded a gap. Its previous poll can precede
// the next 30 Hz input deadline by four ticks. In that window the normal
// deadline check still allowed eight rows, all with the same velocity.
int ExNet_ResumeControls(int32_t now)
{
    if (ExNet_AsyncPlayer() && !s_inputTaken && (int32_t)((uint32_t)now - (uint32_t)s_inputAt) > 0)
    {
        int const polls = s_velocity.pollsUntil(s_inputAt, 4);
        ExNet_ClearVelocity();
        s_inputAt = now;
        return polls;
    }
    return 4;
}

// ---------------------------------------------------------------------------
// Per game-loop pass: read what arrived, then publish local input far enough
// ahead that the simulation never has to wait on our own machine.
// ---------------------------------------------------------------------------
// Master-only liveness watchdog.  A client that crashed or was killed never
// publishes another input, and lockstep would otherwise wait on it forever --
// freezing everybody.  The master announces the eviction with the tick it takes
// effect on, so all the survivors drop the player at the same instant.
static void ExNet_CheckTimeouts(void)
{
    if (!ExNet_IsServer() || s_activePlayers < 2)
        return;

    uint32_t const now = timerGetTicks();

    for (int p = 0; p < numplayers; p++)
    {
        if (!ExNet_SlotActive(p) || p == myconnectindex || s_gone[p] || nnbots::controls(p))
            continue;
        bool const disconnected = mmulti_slotgone(p);
        if (!disconnected && !s_heard.heard[p])    // never heard from yet: start the clock
        {
            NNB_SilenceHeard(&s_heard, p, now);
            continue;
        }
        if (!disconnected && NNB_SilenceFor(&s_heard, p, now) < EXNET_INPUT_TIMEOUT_MS)
            continue;

        // Everyone is stalled on the same first missing tick, so naming the
        // master's current tick is a point every machine can honour. (Async:
        // nobody is stalled; the first tick the host has not made is one no
        // machine has run.)
        ExNet_HostDrop(p, s_async ? s_tickEnd : s_netTick);
        LOG_F(INFO, "Exhumed net: player %d %s, dropping at tick %u", p,
              disconnected ? "disconnected" : "timed out", s_goneTick[p]);

        // Lockstep: the match stood still for that player, and nobody makes
        // an input while it does, so the others have been as silent for
        // almost as long. Their time starts again here: up to 1.0.38 a player
        // whose next input took longer to come than the little it had sent
        // after the silent one's last was dropped right after it (seen with
        // 60 ms each way between it and the host).
        if (!s_async)
            for (int q = 0; q < numplayers; q++)
                if (q != p && s_heard.heard[q])
                    NNB_SilenceHeard(&s_heard, q, now);
    }
}

static void ExNet_CheckLateFreeze(void)
{
    if (s_lateJoiner || !s_freeze.on || s_netTick != (uint32_t)s_freeze.tick
        || NNB_FreezeHasAck(&s_freeze, myconnectindex))
        return;

    NNB_FreezeAck(&s_freeze, myconnectindex, s_freeze.number);
    if (!ExNet_IsServer())
    {
        uint8_t pkt[1 + 4];
        nnb_writer_t w = NNB_Writer(pkt, sizeof(pkt));
        NNB_Put8(&w, EXNET_PT_LATE_FROZEN);
        NNB_Put32(&w, (uint32_t)s_freeze.tick);
        ExNet_SendDirect(connecthead, pkt, w.len);
    }
    LOG_F(INFO, "Exhumed net: reached late-join freeze tick %d", s_freeze.tick);
}

static void ExNet_CheckLatePromotion(void)
{
    if (!s_lateGoReady || s_lateJoiner)
        return;
    if (!s_freeze.on || s_netTick != (uint32_t)s_freeze.tick)
        return;

    int const player = ExNet_ApplyLateRoster();
    if (player < 0 || !ExNet_FinishLatePromotion(player))
    {
        LOG_F(ERROR, "Exhumed net: rejected invalid late-join promotion");
        s_lateGoReady = 0;
        s_lateGoHold = 0;
        if (ExNet_IsServer())
            ExNet_AbortLateJoin("one peer rejected roster promotion");
    }
}

// Player list: the transport slot of a game player, or -1.
static int ExNet_SlotForPlayer(int player)
{
    for (int slot = 0; slot < kMaxPlayers; slot++)
        if (ExNet_SlotActive(slot) && s_slotToPlayer[slot] == player)
            return slot;
    return -1;
}

int ExNet_ScorePlayerState(int player)
{
    int const slot = ExNet_SlotForPlayer(player);
    if (slot < 0)
        return EXNET_SCORE_NONE;
    if (slot == connecthead && ExNet_ScoreHostHeadless())
        return EXNET_SCORE_NONE;    // a host without a window does not play
    if (s_gone[slot] == 2)
        return EXNET_SCORE_LEFT;
    return slot == connecthead ? EXNET_SCORE_HOST : EXNET_SCORE_PLAYING;
}

int ExNet_ScorePing(int player)
{
    return NNB_PingOf(&s_scorePing, ExNet_SlotForPlayer(player));
}

int ExNet_ScoreHostHeadless(void)
{
    return (s_enabled && s_hostSpectates) || NNB_PingHostHeadless(&s_scorePing, ExNet_IsServer(), g_forceHeadless);
}

static void ExNet_ScorePingPulse(void)
{
    if (!ExNet_IsServer() || s_activePlayers < 2)
        return;
    uint8_t buf[NNB_PROBE_ROOM + 1];
    int const len = NNB_PingSkinProbe(&s_scorePing, EXNET_PT_SCORE_PING, numplayers, g_forceHeadless, myconnectindex, buf);
    if (len <= 0)
        return;
    for (int p = 0; p < numplayers; p++)
        if (p != myconnectindex && ExNet_SlotActive(p) && !s_gone[p])
            ExNet_SendDirect(p, buf, len);
}

// ---------------------------------------------------------------------------
// State sync (glue/nnbresync.h): the host's state of the match is the truth.
//
// A player whose state is not the host's any more (the check finds it, on the
// host and on the player), or who has fallen far behind the match, gets the
// host's state of one tick and takes it in place: it loads it between two
// frames, runs the ticks played since again from the inputs it already holds
// (silently), and plays on. Nobody else notices and the match does not stop.
// Up to 1.0.38 such a player stayed out of sync for good. A peer-to-peer
// match has no host whose state could be sent.
//
// The state is the EXSN image a newcomer loads, written to memory between two
// ticks of the running match (not at a tick everybody stops at, as for a
// newcomer) and not packed, so that the second state a player needs goes as
// its difference from the first.
//
// What is tied to a tick and does not come through the input ring stays this
// machine's own across the load, and is put in step with the state's tick:
// a player who left (s_gone, s_goneTick: taken out again as the ticks are run
// again), the host's change of level (s_levelTick) and the tick the match
// stops at for a newcomer (s_freeze), which both lie ahead of any state.
//
//   NNB_RESYNC_TEST=<n>   (player) ask for the state every n ticks although
//                         nothing is wrong: every load must leave it in sync
//   NNB_RESYNC_EVERY=<ms> (host) least time between two states for a player
//   NNB_DESYNC_AT / NNB_DESYNC_EVERY  (player) spoil the game on purpose
//   NNB_SLOW_TICK=<ms>[,<from>[,<to>]]  (player) every tick takes that much
//                         longer: it falls behind and jumps to the state
//   NNB_EXNET_STATESUMS=<n>  every n ticks, a checksum of every value of the
//                         state to exnet-statesums.txt, to compare two machines
//   NNB_EXNET_RESYNC_HOLD=<n>  (player) a state comes n ticks late: that many
//                         ticks are run again
// ---------------------------------------------------------------------------
static int ExNet_ResyncApplies(void)
{
    return s_enabled && !s_broadcastMode && !s_lateJoiner && s_activePlayers > 1 && ExNet_SlotActive(myconnectindex);
}

// (Or of a demo, on the way to another moment of it.)
bool ExNet_ResyncQuiet(void) { return NNB_ResyncPlayerQuiet(&s_resyncPlayer) || ExDemo_Quiet(); }

// What came on the lossy lane (mmulti's second one, whose datagrams go once):
// on a player, the pieces of the host's snapshots (the state stream).
// <keep> false: they are of a count of ticks that is over.
static void ExNet_StreamRead(bool keep = true)
{
    uint8_t buf[MMULTI_STREAM_MAX];
    int other = -1, len;
    while ((len = mmulti_getstream(&other, buf, sizeof(buf))) > 0)
        if (keep && other == connecthead && !ExNet_IsServer())
            NNB_StreamPlayerDatagram(&s_streamPlayer, buf, len);
}

// Player: the ticks since a state of the stream have been run again (or the
// count of ticks is over). A sound whose sprite is not the same thing now as
// before that state is stopped; one of a sprite made in those ticks plays on,
// which it would not if this were looked at right after the load, when the
// sprite is not there yet (LoadSave::LoadNetworkSnapshotInPlace).
static void ExNet_StreamSoundsCheck(void)
{
    if (!s_streamSoundsDue)
        return;
    s_streamSoundsDue = 0;
    SoundResyncStopStray();
}

// Player: how many of the ticks since a state taken in place are still to be
// run again (0: none). They run silently and at once, and no further: the
// tick after them is a new one, with its sounds.
static int ExNet_ResyncTicksAgain(void)
{
    if (!NNB_ResyncPlayerQuiet(&s_resyncPlayer))
        return 0;
    int32_t const left = s_resyncPlayer.catchUpTo - (int32_t)s_netTick;
    return left > 0 ? left : 0;
}

// The count of ticks starts again (a level, a newcomer taken in): a state on
// its way is of the old count. What a player holds stays the base of its next
// one; if the two ends do not agree on it any more, the player says so and
// gets a whole one.
//
// <keepKey>: this count has begun already (the level start barrier is over).
// The pieces of a state that came meanwhile are of the count before, but
// those of a key of the state stream can be of this one: the host makes its
// first key right after its first tick, and that can be here already, behind
// the host's "ready". A key is not loaded, it is only what the snapshots to
// come build on, whichever count it is of: its pieces stay.
static void ExNet_ResyncNewCount(bool keepKey)
{
    ExDemo_NewCount();
    Gun_AheadReset();
    NNB_ResyncHostNewCount(s_resyncHost, kMaxPlayers);
    nnb_resyncplayer_t const &rp = s_resyncPlayer;
    bool const key = keepKey && !ExNet_IsServer() && rp.set && rp.data && rp.seen && rp.total > 0 && rp.seen[0]
                     && !memcmp(rp.data, "NNBK", 4);
    bool quiet;
    if (key)
    {
        // (All that NNB_ResyncPlayerNewCount does, but for the pieces.)
        quiet = s_resyncPlayer.catchUpTo >= 0;
        s_resyncPlayer.in.asked = 0;
        s_resyncPlayer.in.behindSince = 0;
        s_resyncPlayer.tookTick = -1;
        s_resyncPlayer.catchUpTo = -1;
    }
    else
        quiet = NNB_ResyncPlayerNewCount(&s_resyncPlayer);
    if (quiet)
        SoundToggle = s_resyncSavedSound;
    ExNet_StreamSoundsCheck();
    s_resyncHeldLen = 0;
    // The state stream: the host's next state is a key of the new count, and
    // a player takes no state before it holds that key. The snapshots still
    // on their way are of the old count; kept, they would wait for this
    // count to get to their ticks, in the places of its own.
    ExNet_StreamRead(false);
    NNB_StreamHostNewCount(&s_streamHost);
    NNB_StreamPlayerNewCount(&s_streamPlayer);
}

// Host: the state of the match at the tick it has run to, as an unpacked
// container (glue/nnbstate.h). Nothing here changes the match.
// <stream>: one of the states that go out all the time (the state stream): it
// says nothing.
static uint8_t *ExNet_ResyncWrite(int32_t *size, int32_t *tick, bool stream = false)
{
    double const t0 = timerGetFractionalTicks();
    *size = 0;
    *tick = (int32_t)s_netTick;
    // The image is written where the state will hold it (behind the room for
    // the state's head and the section's), and is not copied again.
    int32_t bytes = 0, cap = 0;
    uint8_t *const block = LoadSave::SaveNetworkSnapshotMemory(NNB_STATE_HEAD + 8, &bytes, &cap);
    if (!block)
        return nullptr;
    nnb_statewriter_t sw;
    NNB_StateBeginIn(&sw, block, cap, "SAVE", bytes);      // (the block is the writer's from here)
    if (ExNet_IsServer() && s_async && !g_nnbNoLagComp)
        NNB_RewindWriteHistory(&sw, s_rewind, (int32_t)s_netTick);
    uint8_t *const state = NNB_StateFinish(&sw, NNB_GAME_EXHUMED, LoadSave::NetworkSnapshotFormat(), s_netTick, false, size);
    if (state && !stream)
        LOG_F(INFO, "State sync: the state of tick %u (%d bytes) written in %.1f ms", s_netTick, (int)*size,
              timerGetFractionalTicks() - t0);
    return state;
}

// Player: loads the host's state (an unpacked container) in place and makes
// its tick the next one to run. Returns NULL, or why it could not.
// <stream>: one of the states that come all the time (the state stream): it
// says nothing, and what this computer shows and plays goes on as it was.
static const char *ExNet_ResyncLoad(const uint8_t *container, int32_t size, int32_t *outTick, bool stream = false)
{
    double const t0 = timerGetFractionalTicks();
    // (Read where it lies: it is not packed, and the caller keeps it.)
    nnb_state_t st;
    if (!NNB_StateOpenEx(&st, container, size, NNB_GAME_EXHUMED, LoadSave::NetworkSnapshotFormat(), true))
        return st.error;
    int32_t bytes = 0;
    const uint8_t *const image = NNB_StateFind(&st, "SAVE", &bytes);
    uint32_t const tick = st.tick, was = s_netTick;

    // The match's inputs from that tick on have to be here still: the ticks
    // since are run again from them. (When the state is ahead of this
    // machine the match simply goes on from it.) And nothing the match stops
    // at may lie before it.
    const char *err = nullptr;
    if (!image || bytes <= 0)
        err = "it is missing a part";
    else if ((s_freeze.on && (int32_t)tick > s_freeze.tick) || (s_levelTick != UINT32_MAX && tick > s_levelTick))
        err = "the match stops before its tick";
    else if (s_async)
    {
        // The ring holds the ticks the host has made, the newest EXNET_RINGSIZ
        // of them (a little room is left for those that come meanwhile).
        if (tick > s_tickEnd)
            err = "the match's inputs up to its tick have not come";
        else if (tick < s_ringFrom || s_tickEnd - tick > EXNET_RINGSIZ - 32)
            err = "the match's inputs since its tick are not here any more";
    }
    else
    {
        // Lockstep: every player's input sits in the ring up to the newest
        // tick heard of; this machine's own must reach the state's tick.
        uint32_t newest = s_sendTick;
        for (int slot = 0; slot < numplayers; slot++)
            if (ExNet_SlotActive(slot) && !s_gone[slot] && s_heardEnd[slot] > newest)
                newest = s_heardEnd[slot];
        if (tick > s_sendTick)
            err = "the match's inputs up to its tick have not come";
        else if (newest - tick > EXNET_RINGSIZ - 32)
            err = "the match's inputs since its tick are not here any more";
    }
    // A state of the stream that lies before the tick this game has run to:
    // the ticks since are run again at once, and only then is it known which
    // sounds lost their sprite (ExNet_StreamSoundsCheck).
    bool const soundsLater = stream && tick < was;
    if (!err)
    {
        ExNet_StreamSoundsCheck();
        err = LoadSave::LoadNetworkSnapshotInPlace(image, bytes, stream, soundsLater);
    }
    if (!err && tick > was)
    {
        NNB_RewindReadHistory(&st, s_rewind, (int32_t)tick, numsectors);
        // A bullet already in flight resolves using the previous input's
        // view age. A skipped tick has inputs but never recorded that age.
        if (stream && s_async)
            ExNet_RewindRecord(tick - 1, true);
    }
    NNB_StateFree(&st);
    if (err)
        return err;
    s_streamSoundsDue = soundsLater;

    for (int slot = 0; slot < numplayers; slot++)
    {
        if (!ExNet_SlotActive(slot))
            continue;
        // A player who left: the state of a tick before it left still has
        // it, and it is taken out again as that tick is run again; the state
        // of a later tick has it out already.
        if (s_gone[slot] == 2 && s_goneTick[slot] >= tick)
            s_gone[slot] = 1;
        else if (s_gone[slot] == 1 && s_goneTick[slot] < tick)
            s_gone[slot] = 2;
        if (s_async)
            continue;
        // Lockstep runs a tick when every player's input for it is marked as
        // here, and takes the mark away as it runs: the ticks run again get
        // theirs back (the inputs themselves never left the ring), and those
        // stepped over lose theirs, or the same places of the ring would
        // count as filled the next time round.
        if (tick < was)
        {
            for (uint32_t t = tick; t != was; t++)
                if (!(s_gone[slot] && t >= s_goneTick[slot]))
                    s_ringHave[slot][t & EXNET_RINGMASK] = 1;
        }
        else
            for (uint32_t t = was; t != tick; t++)
                s_ringHave[slot][t & EXNET_RINGMASK] = 0;
    }

    // Play on from the state's tick. The ticks run again are counted again
    // as they run, so the clock the view goes by (tclocks) steps back with
    // them, or on when the state is ahead.
    tclocks += ((int32_t)tick - (int32_t)was) * 4;
    s_netTick = tick;
    s_ringFrom = 0;
    Bmemset(s_predHave, 0, sizeof(s_predHave));    // the view's own walking starts again from the state
    NNB_SyncRewind(&s_sync, (int32_t)tick);

    if (!stream)
        LOG_F(INFO, "State sync: the state of tick %u loaded in %.1f ms", tick, timerGetFractionalTicks() - t0);
    *outTick = (int32_t)tick;
    return nullptr;
}

// What the two sequencers (glue/nnbresync.h) need of this game. A player is
// its transport slot here, as in every packet.
struct ExResyncHost
{
    bool there(int p) { return p != myconnectindex && ExNet_SlotActive(p) && !s_gone[p] && mmulti_slotconnected(p); }
    const char *name(int p) { return playerNames[ExNet_PlayerForSlot(p)]; }
    bool differs(int p) { return NNB_SyncPlayerDiffers(&s_sync, p); }
    int32_t firstTick() { return s_sync.firstTick; }
    // Not while the match stops for a newcomer: the count of ticks is about
    // to start again, and that state would be of the old one.
    bool mayWrite() { return !s_freeze.on && !s_lateGoReady && levelnew < 0; }
    uint8_t *write(int32_t *size, int32_t *tick) { return ExNet_ResyncWrite(size, tick); }
    int chunk() { return EXNET_LATE_CHUNK_SIZE; }
    bool room(int p) { return mmulti_slotwindow(p) < 192; }
    int keyBudget(int p, int bytes) { return mmulti_keybudget(p, bytes); }
    void send(int p, int id, const uint8_t *piece, int len, bool key = false)
    {
        uint8_t pkt[2 + NNB_RESYNC_PIECE_HEAD + NNB_RESYNC_PIECE_MAX];
        pkt[0] = EXNET_PT_RESYNC_PIECE;
        pkt[1] = (uint8_t)id;
        memcpy(pkt + 2, piece, len);
        if (key) mmulti_sendkey(p, pkt, 2 + len);
        else ExNet_SendDirect(p, pkt, 2 + len);
    }
    void say(int level, const char *text)
    {
        if (level == NNB_RESYNC_SAY_WARN)
            LOG_F(WARNING, "%s", text);
        else
            LOG_F(INFO, "%s", text);
    }
};

struct ExResyncPlayer
{
    int32_t tick() { return (int32_t)s_netTick; }
    int32_t hostEnd() { return s_peerJoins.readyEnd((int32_t)(s_async ? s_tickEnd : s_heardEnd[connecthead])); }
    bool differs(int32_t *tick)
    {
        if (!NNB_SyncPlayerDiffers(&s_sync, connecthead))
            return false;
        *tick = s_sync.firstTick;
        return true;
    }
    void ask(int why, int32_t tick, int32_t base)
    {
        uint8_t pkt[16];
        nnb_writer_t w = NNB_Writer(pkt, sizeof(pkt));
        NNB_Put8(&w, EXNET_PT_RESYNC_ASK);
        NNB_Put8(&w, why);
        NNB_Put32(&w, (uint32_t)tick);
        NNB_Put32(&w, (uint32_t)base);
        ExNet_SendDirect(connecthead, pkt, w.len);
    }
    void done(int32_t tick, int32_t at, bool ok)
    {
        uint8_t pkt[16];
        nnb_writer_t w = NNB_Writer(pkt, sizeof(pkt));
        NNB_Put8(&w, EXNET_PT_RESYNC_DONE);
        NNB_Put32(&w, (uint32_t)tick);
        NNB_Put32(&w, (uint32_t)at);
        NNB_Put8(&w, ok);
        ExNet_SendDirect(connecthead, pkt, w.len);
    }
    const char *load(const uint8_t *container, int32_t size, int32_t *tick) { return ExNet_ResyncLoad(container, size, tick); }
    const char *take(const uint8_t *container, int32_t size, int32_t *tick) { return ExNet_ResyncLoad(container, size, tick, true); }
    // The ticks run again were heard the first time. (No new sound starts
    // in them; what is playing plays on.)
    void quiet(bool on)
    {
        if (on)
        {
            s_resyncSavedSound = SoundToggle;
            SoundToggle = 0;
        }
        else
        {
            SoundToggle = s_resyncSavedSound;
            ExNet_StreamSoundsCheck();
        }
    }
    // The state is the present's again: the lifts and doors that grind are
    // those that move in it (sound.cpp).
    void settled() { SoundSettleLoops(); }
    void giveUp(const char *why)
    {
        // Three states in a row were of no use: the player is told, as every
        // player out of sync was up to 1.0.38. It goes on asking.
        LOG_F(ERROR, "Exhumed net: Out Of Sync, and the host's state could not repair it (%s)", why);
        StatusMessage(300, "OUT OF SYNC");
    }
    void say(int level, const char *text)
    {
        if (level == NNB_RESYNC_SAY_WARN)
            LOG_F(WARNING, "%s", text);
        else
            LOG_F(INFO, "%s", text);
    }
};

// ---------------------------------------------------------------------------
// The state stream (glue/nnbstream.h): the host sends its state of the match
// to every player all the time.
//
// Ten times a second (--staterate <n>; 0: none, state sync above is what is
// left then) the host writes its state down right after a tick and every
// player gets what changed in it. A player takes each state at the tick it
// is of: what its own game worked out for that tick is replaced by the
// host's. So a difference between a player and the host is gone a few ticks
// later, whatever caused it; nobody asks for anything, and the sync check
// only counts (NNB_STREAMLOG=1: a line a second in the log).
//
// The state is the one state sync sends and it is taken the same way
// (ExNet_ResyncWrite, ExNet_ResyncLoad). Whole states, the keys, travel as the
// pieces of a state sync message and are answered with its DONE; what changed
// since a key travels as datagrams on mmulti's second lane, which go once.
// ---------------------------------------------------------------------------
struct ExStreamHost : ExResyncHost
{
    uint8_t *write(int32_t *size, int32_t *tick) { return ExNet_ResyncWrite(size, tick, true); }
    void stream(int p, const uint8_t *datagram, int len) { mmulti_sendstream(p, datagram, len); }
};

// The host, right after every tick it has run: the state of the match goes
// to the players when one is due. (Before the next tick's inputs go out: a
// player that has this state when it gets to the tick takes it there, and
// has nothing to run again.)
static void ExNet_StreamAfterTick(void)
{
    if (!ExNet_IsServer() || !ExNet_ResyncApplies() || levelnew >= 0)
        return;
    s_streamHost.hz = g_nnbStateRate;
    s_streamHost.kb = g_nnbStateKb;
    ExStreamHost game;
    if (NNB_StreamHostState(&s_streamHost, kMaxPlayers, game, timerGetTicks(), &s_sync))
        mmulti_flushpackets();      // on its way now
}

// The most ticks of those since a state taken in place run again in one pass
// of the game loop.
#define EXNET_RESYNC_TICKS_A_PASS 16

// How many ticks a pass runs when <again> of them are run again after a
// state taken in place: those at once, not at the pace of the clock. After a
// state of the stream the <due> ticks the clock asks for follow in the same
// pass: such a state can come several times a second, and the match would
// stop for a tick each time. They are new ticks, with their sounds
// (ExNet_StreamTick ends the silence before the first). After a state sync's
// they come a pass later, once the host has been told (ExNet_ResyncService).
static int ExNet_TicksWithAgain(int again, int due)
{
    if (again >= EXNET_RESYNC_TICKS_A_PASS)
        return EXNET_RESYNC_TICKS_A_PASS;
    return s_resyncPlayer.tookTick >= 0 ? again : again + due;
}

// A player, before every tick it runs: the host's state of that tick, if it
// is here, replaces what this game worked out. <frames> is how many ticks
// this pass of the game loop still runs; returns how many it runs now, for
// the state may be of another tick. One of a tick gone by takes the game
// back to it, and the ticks since are run again in this same pass, before
// anything is drawn; one far ahead (this computer fell behind) is where the
// game goes on from.
int ExNet_StreamTick(int frames)
{
    if (!s_enabled || frames <= 0 || ExNet_IsServer() || !ExNet_ResyncApplies() || levelnew >= 0)
        return frames;
    // A computer too slow for the match runs ticks as fast as it can, up to
    // eight a pass, and falls behind all the same; the host's newest state is
    // what brings it back (a jump). But the network is read once a pass: with
    // passes of half a second the host's inputs were read late, and answered
    // late, so that every packet lost on the way took a second or more to
    // come again. The newest state was then always ahead of the inputs heard
    // of and could not be taken: the player fell behind for good. So a pass
    // that has taken long ends here, while the states come; the ticks left
    // are run in the next one. (Not in the middle of ticks run again after a
    // state: nothing is drawn from those.)
    if (s_async && s_passTicks > 0 && s_streamPlayer.key.have
        && NNB_StreamFrameDue(timerGetTicks() - s_passMs, s_resyncPlayer.catchUpTo >= 0))
    {
        tclocks -= frames * 4;
        return 0;
    }
    // (A state that came since this pass began is seen before the tick it
    // is of is run.)
    ExNet_StreamRead();
    uint32_t const was = s_netTick;
    ExResyncPlayer game;
    if (!NNB_StreamPlayerTick(&s_streamPlayer, &s_resyncPlayer, game, timerGetTicks(),
                              nnb_streampass_t::beforeTick, &s_sync, &NNB_Zp().effects))
        return frames;
    // Back: the ticks since, then those this pass was going to run (their
    // inputs are here: they were looked at when the pass began). On: only as
    // many as have their inputs here.
    int const now = s_netTick <= was ? frames + (int)(was - s_netTick) : ExNet_MoveFrames(frames);
    // (The load moved the clock the view goes by to the state's tick; the
    // pass has counted <frames> ticks on it already.)
    tclocks += (now - frames) * 4;
    return now;
}

// Once a pass of the game loop, between two ticks.
static void ExNet_ResyncService(void)
{
    ExNet_StreamRead();
    if (!ExNet_ResyncApplies() || levelnew >= 0)
        return;
    uint32_t const now = timerGetTicks();
    if (ExNet_IsServer())
    {
        s_streamHost.hz = g_nnbStateRate;
        s_streamHost.kb = g_nnbStateKb;
        if (NNB_StreamHz(&s_streamHost) > 0)
        {
            // The state goes to every player all the time: nothing is asked
            // for and no check value is acted on. (The states themselves:
            // ExNet_StreamAfterTick; here the pieces of the keys.)
            ExStreamHost game;
            NNB_StreamHostPump(&s_streamHost, kMaxPlayers, game, now);
            s_sync.streamMask = ~(1u << myconnectindex);
        }
        else
        {
            ExResyncHost game;
            NNB_ResyncHostRun(s_resyncHost, kMaxPlayers, game, now);
            s_sync.streamMask = 0;
        }
    }
    else
    {
        if (s_resyncHeldLen && s_netTick >= s_resyncHeldUntil)     // (NNB_EXNET_RESYNC_HOLD)
        {
            NNB_ResyncPlayerPiece(&s_resyncPlayer, s_resyncHeld + 1, s_resyncHeldLen - 1);
            s_resyncHeldLen = 0;
        }
        ExResyncPlayer game;
        // (A key of the stream comes in the pieces of a state sync message:
        // it is taken out of them first.)
        NNB_StreamPlayerRun(&s_streamPlayer, &s_resyncPlayer, game, now, NNB_CatchUpKey);
        NNB_ResyncPlayerRun(&s_resyncPlayer, game, now);
        NNB_StreamPlayerTick(&s_streamPlayer, &s_resyncPlayer, game, now,
                             nnb_streampass_t::poll, &s_sync, &NNB_Zp().effects);
        // While the host's states come, a difference from it is only counted.
        s_sync.streamMask = s_streamPlayer.key.have ? 1u << connecthead : 0;
    }
}

// ---------------------------------------------------------------------------
// Demos (matchdemo.cpp, glue/nnbdemo.h): the whole state of the match, the one
// state sync sends, and what it does not hold: where everybody was in the last
// ticks (lag compensation), and who is who.
// ---------------------------------------------------------------------------
int32_t ExNet_DemoTickNumber(void) { return s_enabled ? (int32_t)s_netTick : totalmoves; }

uint32_t ExNet_DemoCheck(void)
{
    return ExNet_Mix(ExNet_Mix(ExNet_StateCrc(), ExNet_SpriteSum()), ExNet_SectorSum());
}

#define EXNET_DEMO_REWIND (int32_t)(sizeof(s_rewind) + sizeof(s_rewindAge) + sizeof(s_rewindAgeTick))

uint8_t *ExNet_DemoState(int32_t *size)
{
    int32_t length = 0, tick;
    uint8_t *const state = ExNet_ResyncWrite(&length, &tick, true);
    if (!state)
        return nullptr;
    int32_t const rewind = s_enabled ? EXNET_DEMO_REWIND : 0;
    uint8_t *const out = (uint8_t *)malloc((size_t)(4 + rewind + length));
    if (out)
    {
        NNB_StatePut32(out, (uint32_t)rewind);
        if (rewind)
        {
            memcpy(out + 4, &s_rewind, sizeof(s_rewind));
            memcpy(out + 4 + sizeof(s_rewind), s_rewindAge, sizeof(s_rewindAge));
            memcpy(out + 4 + sizeof(s_rewind) + sizeof(s_rewindAge), s_rewindAgeTick, sizeof(s_rewindAgeTick));
        }
        memcpy(out + 4 + rewind, state, (size_t)length);
        *size = 4 + rewind + length;
    }
    free(state);
    return out;
}

const char *ExNet_DemoLoad(const uint8_t *data, int32_t size, bool newLevel)
{
    int32_t const rewind = size >= 4 ? (int32_t)NNB_StateGet32(data) : -1;
    if (rewind < 0 || rewind > size - 4 || (rewind && rewind != EXNET_DEMO_REWIND))
        return "its states are of another version of NNBuild";
    nnb_state_t st;
    if (!NNB_StateOpenEx(&st, data + 4 + rewind, size - 4 - rewind, NNB_GAME_EXHUMED, LoadSave::NetworkSnapshotFormat(), true))
        return st.error;
    int32_t bytes = 0;
    const uint8_t *const image = NNB_StateFind(&st, "SAVE", &bytes);
    const char *const why = newLevel ? LoadSave::LoadDemoSnapshot(image, bytes) : LoadSave::LoadNetworkSnapshotInPlace(image, bytes, 1, 0);
    s_netTick = st.tick;
    NNB_StateFree(&st);
    if (why)
        return why;
    if (rewind)
    {
        memcpy(&s_rewind, data + 4, sizeof(s_rewind));
        memcpy(s_rewindAge, data + 4 + sizeof(s_rewind), sizeof(s_rewindAge));
        memcpy(s_rewindAgeTick, data + 4 + sizeof(s_rewind) + sizeof(s_rewindAge), sizeof(s_rewindAgeTick));
    }
    Gun_AheadReset();
    return nullptr;
}

static struct
{
    int enabled, async, hostSpectates, slots, host, netPlayers;
} s_demo;

int ExNet_DemoRosterWrite(uint8_t *out, int size)
{
    nnb_writer_t w = NNB_Writer(out, size);
    NNB_Put8(&w, s_enabled != 0);
    NNB_Put8(&w, s_async != 0);
    NNB_Put8(&w, s_hostSpectates != 0);
    NNB_Put8(&w, numplayers);
    NNB_Put8(&w, connecthead);
    NNB_Put8(&w, (uint8_t)nNetPlayerCount);
    NNB_Put8(&w, nTotalPlayers);
    for (int slot = 0; slot < kMaxPlayers; slot++)
    {
        NNB_Put8(&w, s_enabled && s_activeSlot[slot]);
        NNB_Put8(&w, (uint8_t)s_slotToPlayer[slot]);
        NNB_Put8(&w, s_enabled && s_gone[slot] && s_netTick >= s_goneTick[slot]);
    }
    NNB_Put8(&w, bSlipMode != 0);      // (a cheat the game logic reads)
    // The reader infers the slot count from the length. Keep one flag byte.
    NNB_Put8(&w, (g_exItemsRespawn != 0) | (nnbots::mode << 1));
    return w.len;
}

// Who plays in the demo being watched. <data> nullptr: it is over.
bool ExNet_DemoRosterRead(const uint8_t *data, int size)
{
    s_demo = {};
    s_enabled = 0;
    nNetPlayerCount = 0;
    nTotalPlayers = 1;
    Bmemset(s_activeSlot, 0, sizeof(s_activeSlot));
    Bmemset(s_gone, 0, sizeof(s_gone));
    if (!data)
    {
        numplayers = 1;
        myconnectindex = connecthead = 0;
        s_async = s_hostSpectates = 0;
        s_netTick = 0;
        bSlipMode = kFalse;
        g_exItemsRespawn = 0;
        ExNet_RewindNewCount();
        return true;
    }
    nnb_reader_t r = NNB_Reader(data, size);
    s_demo.enabled = NNB_Get8(&r);
    s_demo.async = NNB_Get8(&r);
    s_demo.hostSpectates = NNB_Get8(&r);
    s_demo.slots = NNB_Get8(&r);
    s_demo.host = NNB_Get8(&r);
    s_demo.netPlayers = (int8_t)NNB_Get8(&r);
    int const count = NNB_Get8(&r);
    // Previous releases stored eight slot records, plus one or two flags.
    int const records = NNB_ReadLeft(&r) / 3;
    if ((records != kMaxPlayers && records != kMaxHumanPlayers) ||
        s_demo.slots < 1 || s_demo.slots > records || s_demo.host >= s_demo.slots ||
        count < 1 || count > records || (unsigned)s_demo.netPlayers >= (unsigned)count)
        return false;
    nTotalPlayers = count;
    int active = 0;
    for (int slot = 0; slot < records; slot++)
    {
        s_activeSlot[slot] = NNB_Get8(&r);
        s_slotToPlayer[slot] = (int8_t)NNB_Get8(&r);
        s_gone[slot] = NNB_Get8(&r) ? 2 : 0;
        s_goneTick[slot] = 0;
        if (s_activeSlot[slot] && (slot >= s_demo.slots || s_slotToPlayer[slot] != active++))
            return false;
    }
    if (s_demo.enabled && (active != count || !s_activeSlot[s_demo.host]))
        return false;
    bSlipMode = NNB_Get8(&r) != 0;
    int const rules = NNB_ReadLeft(&r) ? NNB_Get8(&r) : 0;
    if ((rules >> 1) > nnbots::Cooperative) return false;
    nnbots::mode = nnbots::Mode(rules >> 1);
    g_exItemsRespawn = rules & 1;
    return r.ok && !NNB_ReadLeft(&r);
}

bool ExNet_DemoSpectates(int nPlayer)
{
    if (!s_demo.enabled)
        return false;
    for (int slot = 0; slot < s_demo.slots; slot++)
        if (s_activeSlot[slot] && s_slotToPlayer[slot] == nPlayer)
            return s_gone[slot] || (s_demo.hostSpectates && slot == s_demo.host);
    return true;
}

void ExNet_DemoEnter(void)
{
    if (!s_demo.enabled)
        return;
    s_enabled = 1;
    s_async = s_demo.async;
    s_hostSpectates = s_demo.hostSpectates;
    numplayers = s_demo.slots;
    connecthead = s_demo.host;
    nNetPlayerCount = s_demo.netPlayers;
    ExNet_RewindRecord(s_netTick);
}

void ExNet_DemoLeave(void)
{
    if (!s_enabled)
        return;
    s_netTick++;
    s_enabled = 0;
    numplayers = 1;
    myconnectindex = connecthead = 0;
    nNetPlayerCount = 0;
}

static void ExNet_SendClientInput(int32_t n, PlayerInput const &local)
{
    uint8_t pkt[1 + 4 + EXNET_INPUT_BYTES];
    nnb_writer_t w = NNB_Writer(pkt, sizeof(pkt));
    NNB_Put8(&w, EXNET_PT_INPUT);
    NNB_Put32(&w, n);
    ExNet_PackInput(&w, &local);
    ExNet_SendDirect(connecthead, pkt, w.len);
}

// A slow picture may cover several local inputs. Send their held movement
// now, with the turn divided over exactly those ticks. Keep items and other
// one-shot actions on the first input. Pump the connection just once per
// loop pass, even when the view also needs a fresh input before drawing.
void ExNet_PublishAsyncInputs(void)
{
    if (!s_enabled || !s_async || !s_inputTaken)
        return;

    PlayerInput local = ExNet_LocalInput();
    if (s_chatOpen)
        local.buttons |= kButtonMenu;
    if (local.buttons & kButtonMenu)
        ExNet_ClearVelocity();
    if (!ExNet_IsServer())
        sPlayerInput[nLocalPlayer].nItem = -1;

    int const rows = NNB_InputBatch((int32_t)totalclock, s_inputAt, 4, kTimerTicks).rows;
    for (int count = 1; ; ++count)
    {
        s_inputTaken = 0;
        if (!ExNet_IsServer())
        {
            uint32_t const end = s_freeze.on ? min(s_levelTick, (uint32_t)s_freeze.tick) : s_levelTick;
            uint32_t const received = min(s_tickEnd, end);
            int const lead = NNB_AsyncInitialLead(mmulti_slotjoinrtt(connecthead), EXNET_TICKS_A_SECOND);
            NNB_AsyncPlayerCatchUp(&s_asyncOwed, EXNET_OWED_N, s_sendTick, (int32_t)s_netTick, (int32_t)received,
                                   EXNET_RINGMASK + 1,
                                   [](int32_t t) -> PlayerInput & {
                                       // PowerSlave predicts from a separate local ring. As for a
                                       // regular sample, copy a confirmed input if it arrived
                                       // first, and put future neutral inputs in that same ring.
                                       auto &mine = s_mine[t & EXNET_RINGMASK];
                                       if ((uint32_t)t < s_tickEnd)
                                           mine = s_ring[myconnectindex][t & EXNET_RINGMASK];
                                       return mine;
                                   },
                                   [](int32_t tick, PlayerInput &in) {
                                       in.nItem = -1;
                                       ExNet_SendClientInput(tick, in);
                                   }, ExNet_Owed{}, (int)min((uint32_t)lead, end - received),
                                   s_asyncClock, { NNB_StreamResumeEpoch(&s_streamPlayer), EXNET_PT_INPUT_RESUME,
                                                   [](uint8_t *msg, int len) { ExNet_SendDirect(connecthead, msg, len); } });
            if (s_sendTick >= end)
                return;
        }
        uint32_t const n = s_sendTick++;
        // Use the 120 Hz poll at each 30 Hz deadline. The newest poll
        // can be three steps past the last deadline. Using it early
        // makes adjacent inputs span seven steps and then just one.
        if (!ExNet_IsServer() && !nnbround::intermission() && !(local.buttons & kButtonMenu) &&
            !s_velocity.read(s_inputAt, local.xVel, local.yVel))
        {
            // No history after a clock discontinuity or a level change.
            local.xVel = sPlayerInput[nLocalPlayer].xVel;
            local.yVel = sPlayerInput[nLocalPlayer].yVel;
        }
        s_inputAt += 4;
        // Lag compensation (glue/nnbrewind.h): how many ticks old the view is
        // that this input was made in: its number less the ticks this machine
        // has run. (Not in lockstep, whose inputs are not the host's to bound.)
        ExNet_RewindSetBits(local, numplayers >= 2 && !g_nnbNoLagComp ? NNB_RewindOwn((int32_t)n, (int32_t)s_netTick) : 0);
        if (ExNet_IsServer())
        {
            local.i = (char)NNB_ZpMatchStamp();   // the match's --zeroping fields (glue/nnbzpfields.h)
            s_ring[myconnectindex][n & EXNET_RINGMASK] = local;
            ExNet_AsyncSendTick(n);
            return;
        }
        // (When the host's tick of it came first, what the match runs stays.)
        local.buttons = (local.buttons & ~kButtonFire) |
            NNB_AsyncTriggers(s_asyncOwed, rows - count + 1, sPlayerInput[nLocalPlayer].buttons & kButtonFire);
        bool const hostHere = (int32_t)(n - s_tickEnd) < 0;
        s_mine[n & EXNET_RINGMASK] = hostHere ? s_ring[myconnectindex][n & EXNET_RINGMASK] : local;
        NNB_AsyncOwedMade(&s_asyncOwed, EXNET_OWED_N, &s_mine[n & EXNET_RINGMASK], hostHere, local, ExNet_Owed{});
        viewtrace_move(n, local.xVel, local.yVel);
        ExNet_SendClientInput(n, local);
        // Keep our inputs arriving a little before the host makes their
        // ticks: no later (they would miss them), no earlier (that is input
        // lag for nothing). From when the host's report comes, over a few
        // ticks: the clock moves (timerSlewClock), not s_inputAt at once,
        // which made the predicted view jump.
        timerSlewClock(4 * NNB_AsyncClockUpdate(&s_asyncClock, timerClockSlewing()));

        if (count >= rows || !ExNet_WantsInput())
            break;
        local.nItem = -1;
        local.buttons &= ~EXNET_ONESHOT_BUTTONS;
        local.nAngle = (local.buttons & kButtonMenu) ? 0 : ExNet_TakeTurn();
    }
}

void ExNet_Update(void)
{
    if (!s_enabled)
        return;

    s_passMs = timerGetTicks();
    s_passTicks = 0;
    ExNet_Pump(!s_freeze.on && levelnew < 0 && !s_lateGoHold);
    ExNet_ScorePingPulse();
    ExNet_HostAdvertise();
    ExNet_CheckTimeouts();
    if (g_forceHeadless && ExNet_IsServer())
        OSD_PollStdin();
    ExNet_CheckLateFreeze();
    ExNet_HostCheckLateJoin();
    ExNet_CheckLatePromotion();
    ExNet_ResyncService();      // state sync: the host's state repairs a player's, between two ticks

    if (s_async)
    {
        ExNet_PublishAsyncInputs();
        return;
    }

    // Publishing is driven by simulation progress, not by the wall clock: one
    // new input per tick we have run.  That makes the pipeline self-regulating
    // -- if a peer stalls us, we stop producing too, and nothing runs away.
    while (s_sendTick < s_netTick + ExNet_InputDelay())
    {
        PlayerInput local = ExNet_LocalInput();
        if (s_chatOpen) local.buttons |= kButtonMenu;

        s_ring[myconnectindex][s_sendTick & EXNET_RINGMASK] = local;
        s_ringHave[myconnectindex][s_sendTick & EXNET_RINGMASK] = 1;

        uint8_t pkt[1 + 4 + EXNET_INPUT_BYTES];
        nnb_writer_t w = NNB_Writer(pkt, sizeof(pkt));
        NNB_Put8(&w, EXNET_PT_INPUT);
        NNB_Put32(&w, s_sendTick);
        ExNet_PackInput(&w, &local);
        ExNet_Broadcast(pkt, w.len);

        for (int i = 1; i <= nnbots::count; ++i)
        {
            auto &row = s_ring[i][s_sendTick & EXNET_RINGMASK];
            row = ExNet_BotInput(i);
            s_ringHave[i][s_sendTick & EXNET_RINGMASK] = 1;
            s_heardEnd[i] = s_sendTick + 1;
            uint8_t proxy[2 + sizeof(pkt)];
            w = NNB_Writer(proxy, sizeof(proxy));
            NNB_Put8(&w, EXNET_PT_PROXY);
            NNB_Put8(&w, i);
            NNB_Put8(&w, EXNET_PT_INPUT);
            NNB_Put32(&w, s_sendTick);
            ExNet_PackInput(&w, &row);
            ExNet_Broadcast(proxy, w.len);
        }

        s_sendTick++;

        // How far behind this machine's own input the others' is.
        for (int p = 0; p < numplayers; p++)
            if (p != myconnectindex && ExNet_SlotActive(p) && !s_gone[p])
                NNB_LagNote(&s_lag, p, (int32_t)(s_sendTick - 1) - (int32_t)s_heardEnd[p]);
        if (NNB_LagUpdateDue((int32_t)(s_sendTick - 1), 16))
            NNB_LagUpdate(&s_lag);
    }
}

// How many ticks may run right now: however many consecutive ticks from
// s_netTick every live player has published, capped by the wall clock so a
// machine that fell behind catches up smoothly instead of in one lurch.
int ExNet_MoveFrames(int wallClockFrames)
{
    if (!s_enabled)
        return wallClockFrames;

    if (s_levelTick != UINT32_MAX && s_netTick >= s_levelTick)
    {
        // Every machine stops at this same tick and goes to the level.
        LOG_F(INFO, "Exhumed net: going to level %d at tick %u", s_levelTo, s_netTick);
        bUserMap = false;
        gUserMapFilename[0] = 0;
        levelnew = levelnum = (short)s_levelTo;
        s_levelTick = UINT32_MAX;
        return 0;
    }

    int ready = 0;
    if (s_async)
    {
        // Async: a tick runs once the host has made it. A player that has
        // fallen behind the host's ticks (a burst after a slow moment on the
        // way) runs one more a pass until it is no more than two behind.
        // (Behind: not counting the ticks that are only run again after a
        // state taken in place.)
        int limit = wallClockFrames;
        int const again = ExNet_ResyncTicksAgain();
        // The host runs a tick in the pass it made it (ExNet_Update: one a
        // pass, at the pace of its input clock), whatever the loop's own
        // clock says. That clock and the input clock are two: up to 1.0.39
        // a tick could wait a whole tick's time after its inputs had gone
        // out, and one more after every slow moment of the host, for the
        // rest of the level. The players had then run a tick before the
        // host had, and its state of the match (the state stream,
        // ExNet_StreamAfterTick) came after the tick it was of. Now a state
        // leaves a tick's time before the inputs of its tick do.
        if (ExNet_IsServer())
            limit = 8;
        else if (s_tickEnd - (s_netTick + again) > 2 && limit < 8)
            limit++;
        // The ticks since a state taken in place are run again at once
        // (state sync, the state stream), not at the pace of the clock.
        if (again)
            limit = ExNet_TicksWithAgain(again, limit);
        // Too far behind for the ring: no tick until the host's state comes.
        if (s_netTick < s_ringFrom)
            limit = 0;
        while (ready < limit)
        {
            uint32_t const t = s_netTick + ready;
            if (!s_lateJoiner && s_freeze.on && (int32_t)t >= s_freeze.tick)
                break;
            if (t >= s_levelTick || t >= s_tickEnd)
                break;
            ready++;
        }
        // (A host that plays: its view moves between two ticks by how long
        // ago the last one was, counted on tclocks. The game loop adds these
        // ticks to it; it is then the moment the newest of them was due.
        // A player: the moment the newest of them is run, now. Counted on
        // by the ticks run alone, its tclocks fell behind the wall clock by
        // every tick that came late, for good: everything of the match was
        // drawn where its last tick left it, 30 steps a second, other players,
        // enemies, projectiles, doors and lifts under this player's own
        // smoothly moving view.)
        if (ready > 0)
            tclocks = (ExNet_IsServer() ? s_inputAt - 4 : (int32_t)totalclock) - ready * 4;
        return ready;
    }
    // (Lockstep too runs the ticks since a state taken in place at once: the
    // others wait for this machine's next input, which it makes only once it
    // is back where it was.)
    if (int const again = ExNet_ResyncTicksAgain())
        wallClockFrames = ExNet_TicksWithAgain(again, wallClockFrames);
    while (ready < wallClockFrames)
    {
        uint32_t const t = s_netTick + ready;
        if (!s_lateJoiner && s_freeze.on && (int32_t)t >= s_freeze.tick)
            break;
        if (t >= s_levelTick)
            break;
        // The lockstep loop every game shares: a tick runs once the input of
        // every player in it is here (a player gone by then counts as here).
        uint32_t present = 0;
        for (int p = 0; p < numplayers; p++)
            if (ExNet_SlotActive(p) && !(s_gone[p] && t >= s_goneTick[p]))
                present |= 1u << p;
        if (!NNB_LockstepReady(present, (int32_t)t,
                               [t](int p) { return (int32_t)(s_ringHave[p][t & EXNET_RINGMASK] ? t + 1 : t); }))
            break;
        ready++;
    }

    return ready;
}

void ExNet_LoadTickInputs(void)
{
    if (!s_enabled)
        return;

    uint32_t const t = s_netTick;
    ExNet_NoStopAdmit(t);       // a newcomer to a match that does not stop, right before its tick

    for (int p = 0; p < numplayers; p++)
    {
        if (!ExNet_SlotActive(p))
            continue;
        int const player = ExNet_PlayerForSlot(p);
        if (s_gone[p] && t >= s_goneTick[p])
        {
            if (s_gone[p] == 1 && t == s_goneTick[p])
            {
                s_gone[p] = 2;          // apply the removal exactly once, on every machine
                LogoffPlayer(player);
                // Release the transport exactly once, together with the
                // departing player's roster entry, for quits and timeouts.
                if (ExNet_IsServer() && mmulti_slotconnected(p))
                    mmulti_dropslot(p);
            }
            sPlayerInput[player] = {};
            sPlayerInput[player].nItem = -1;
            continue;
        }
        sPlayerInput[player] = s_ring[p][t & EXNET_RINGMASK];
        s_ringHave[p][t & EXNET_RINGMASK] = 0;

        // A host that only watches does nothing in the world: it walks, fires
        // and uses nothing, whatever keys reach its program (on every
        // machine, so all run the same).
        if (ExNet_PlayerSpectates(player))
        {
            sPlayerInput[player].xVel = sPlayerInput[player].yVel = 0;
            sPlayerInput[player].buttons = 0;
            sPlayerInput[player].nItem = -1;
        }
    }

    ExNet_RewindRecord(t);      // lag compensation: where everybody is at the start of this tick
    NNB_ZpTick();
    if (s_async && numplayers >= 2)
        NNB_ZpMatchPlayed((uint8_t)sPlayerInput[nLocalPlayer].i);   // the host's --zeroping projectiles, environment
}

// Testing aid (NNB_ASYNCLOG), an async player after each tick: how far the
// match put us from where the view had put us after our input for the tick,
// and how many inputs ahead of the match we were; a line a second.
static void ExNet_PredictCheck(uint32_t t)
{
    static uint32_t s_ticks, s_checked, s_off, s_pending;
    static int32_t s_worst;
    if (!s_predLog || !s_async || ExNet_IsServer())
        return;
    s_ticks++;
    s_pending += (int32_t)(s_sendTick - s_netTick) > 0 ? s_sendTick - s_netTick : 0;
    if (s_predHave[t & EXNET_RINGMASK])
    {
        s_predHave[t & EXNET_RINGMASK] = 0;
        spritetype const *const pSprite = &sprite[PlayerList[nLocalPlayer].nSprite];
        int32_t const d = max(klabs(pSprite->x - s_predX[t & EXNET_RINGMASK]), klabs(pSprite->y - s_predY[t & EXNET_RINGMASK]));
        s_checked++;
        if (d > 0)
            s_off++;
        s_worst = max(s_worst, d);
    }
    if (s_ticks >= 30)
    {
        LOG_F(INFO, "predict: tick %u: %u of %u predicted places off (worst %d units), %.1f inputs ahead", t, s_off,
              s_checked, s_worst, s_pending / (double)s_ticks);
        s_ticks = s_checked = s_off = s_pending = 0;
        s_worst = 0;
    }
}

int32_t ExNet_PresentationTick(void) { return s_netTick; }
int32_t ExNet_PredictionTick(void) { return s_enabled && !ExNet_IsServer() ? s_sendTick : s_netTick; }

void ExNet_EndTick(void)
{
    if (!s_enabled)
        return;

    ExNet_PredictCheck(s_netTick);
    s_passTicks++;
    uint32_t const t = s_netTick++;
    uint32_t const crc = ExNet_StateCrc();

    ExNet_NetworkSnapshotSelftest();

    if ((t % EXNET_SYNC_INTERVAL) == 0)
    {
        if (!s_sync.count)
            ExNet_SyncReset();
        uint32_t const values[EXNET_SYNC_CHECKS] = { crc, ExNet_SpriteSum(), ExNet_SectorSum() };
        NNB_SyncRecord(&s_sync, (int32_t)t, values, ExNet_ReportDesync);
        uint8_t pkt[1 + 1 + 4 * (4 + 4 * EXNET_SYNC_CHECKS)];
        nnb_writer_t w = NNB_Writer(pkt, sizeof(pkt));
        NNB_Put8(&w, EXNET_PT_SYNC);
        if (w.len + NNB_SyncPackMax(&s_sync) <= w.cap)    // the values the shared check packs (glue/nnbsynccheck.h)
        {
            w.len += NNB_SyncPack(&s_sync, w.buf + w.len);
            // With a host a player's values are for the host alone (see
            // EXNET_PT_SYNC): the host's go to everybody.
            if (!s_broadcastMode && !ExNet_IsServer())
                ExNet_SendDirect(connecthead, pkt, w.len);
            else
                ExNet_Broadcast(pkt, w.len);
        }
    }

    // For the tests: this machine spoils its own random numbers, once
    // (NNB_DESYNC_AT) or again every so many ticks (NNB_DESYNC_EVERY, a
    // player only: a game that keeps going its own way). Not in a tick run
    // again after the host's state was taken: that tick is the host's.
    if (!ExNet_ResyncQuiet())
    {
        static int faultAt = -1, faultEvery = -1;
        static uint32_t faultNext;
        if (faultAt < 0)
        {
            faultAt = NNB_SyncTestFaultTick(nullptr);
            faultEvery = NNB_SyncTestFaultEvery();
            faultNext = (uint32_t)max(faultEvery, 0);
        }
        if (faultAt > 0 && t == (uint32_t)faultAt)
        {
            RandomTestSpoil();
            LOG_F(WARNING, "Test: the random seed was changed on this computer at its tick %u (NNB_DESYNC_AT)", t);
        }
        if (faultEvery > 0 && !ExNet_IsServer())
        {
            if (faultNext > t + (uint32_t)faultEvery)
                faultNext = t + (uint32_t)faultEvery;    // the count of ticks started again
            if (t >= faultNext)
            {
                faultNext = t + (uint32_t)faultEvery;
                RandomTestSpoil();
                LOG_F(WARNING, "Test: the random seed was changed on this computer at its tick %u (NNB_DESYNC_EVERY)", t);
            }
        }
    }

    // NNB_EXNET_STATESUMS=<n>: every n ticks a checksum of every value of
    // the state goes to exnet-statesums.txt, with the tick the state is of
    // (the next to run). Two machines' files of one match say which values
    // differ, and from which tick on; what is a machine's own (its view, its
    // status bar, shades) differs by right.
    {
        static int32_t sumsEvery = -1;
        static FILE *sumsFile;
        if (sumsEvery < 0)
        {
            char const *const env = Bgetenv("NNB_EXNET_STATESUMS");
            sumsEvery = env != NULL ? Batoi(env) : 0;
            if (sumsEvery > 0)
                sumsFile = Bfopen("exnet-statesums.txt", "w");
        }
        if (sumsEvery > 0 && sumsFile && (s_netTick % (uint32_t)sumsEvery) == 0)
        {
            fprintf(sumsFile, "%u check %08x %08x %08x\n", s_netTick, crc, ExNet_SpriteSum(), ExNet_SectorSum());
            LoadSave::WriteStateSums(sumsFile, s_netTick);
            fflush(sumsFile);
        }
    }

    // NNB_EXNET_DEBUG=<ticks> traces the lockstep cursor. Without it a clean
    // "no desyncs" result is not worth much -- a sim that never advanced also
    // never disagrees -- so this is what makes the two-instance test mean
    // something.
    {
        static int32_t traceEvery = -1;
        if (traceEvery < 0)
        {
            char const *const env = Bgetenv("NNB_EXNET_DEBUG");
            traceEvery = env != NULL ? Batoi(env) : 0;
        }
        if (traceEvery > 0 && (t % (uint32_t)traceEvery) == 0)
        {
            int const nSprite = PlayerList[nLocalPlayer].nSprite;
            LOG_F(INFO, "EXNET tick %u crc %08x send %u  me(%d,%d) hp %d",
                  t, crc, s_sendTick,
                  (unsigned)nSprite < MAXSPRITES ? sprite[nSprite].x : 0,
                  (unsigned)nSprite < MAXSPRITES ? sprite[nSprite].y : 0,
                  (int)PlayerList[nLocalPlayer].nHealth);
        }
    }

    // Test (NNB_SLOW_TICK, glue/nnbresync.h): a player's computer too slow
    // for the match, which falls behind and is given the state to jump to.
    if (!ExNet_IsServer())
        NNB_ResyncTestSlowTick((int32_t)t);

    ExNet_StreamAfterTick();    // the state stream: the host's state goes out before the next tick's inputs
}

// ---------------------------------------------------------------------------
// The match run ahead (zero ping: glue/nnbahead.h, which says how it works;
// this game's callbacks are in net_ahead.cpp). A run starts from the match's
// state, written as for the state stream and taken back in place; its ticks
// are GameMoveAhead's, with the others' inputs as far as the host's ticks have
// come and none after that, and this player's own (s_mine) when it is the
// run with them. Nothing of the match's records (the lag compensation's
// places, the sync check, the demo) is touched by it.
// ---------------------------------------------------------------------------
static uint8_t *s_aheadImage;
static int32_t  s_aheadBytes, s_aheadCap;
static uint32_t s_aheadTick;
// What the ticks change that is in no state: the inputs of the tick (this
// player's next is made from its own), and what the view has of this
// player's (its bob, the look keys' lock, the camera after death, the sector
// its eyes are in, its picture on the map).
extern short bLockPan, bPlayerPan, nLocalEyeSect;   // player.cpp, sound.cpp
extern int32_t nCameraDist, nCameraClock, nMapPic;  // view.cpp, map.cpp
static struct
{
    PlayerInput input[kMaxPlayers];
    short bobangle, obobangle, lockPan, playerPan, eyeSect;
    int32_t cameraDist, cameraClock, mapPic;
    short levelNew;   // (the level to go to: not in the state; FinishLevel)
} s_aheadKeep;

bool ExNet_AheadSave(void)
{
    LoadSave::GiveNetworkSnapshotMemory(s_aheadImage, s_aheadCap);
    s_aheadImage = LoadSave::SaveNetworkSnapshotMemory(0, &s_aheadBytes, &s_aheadCap);
    s_aheadTick = s_netTick;
    Bmemcpy(s_aheadKeep.input, sPlayerInput, sizeof(s_aheadKeep.input));
    auto &k = s_aheadKeep;
    k.bobangle = bobangle, k.obobangle = obobangle, k.lockPan = bLockPan, k.playerPan = bPlayerPan, k.eyeSect = nLocalEyeSect;
    k.cameraDist = nCameraDist, k.cameraClock = nCameraClock, k.mapPic = nMapPic;
    k.levelNew = levelnew;
    return s_aheadImage != nullptr;
}

bool ExNet_AheadRestore(void)
{
    const char *const err = s_aheadImage ? LoadSave::LoadNetworkSnapshotInPlace(s_aheadImage, s_aheadBytes, 1, 0, 1) : "nothing was kept";
    s_netTick = s_aheadTick;
    Bmemcpy(sPlayerInput, s_aheadKeep.input, sizeof(s_aheadKeep.input));
    auto const &k = s_aheadKeep;
    bobangle = k.bobangle, obobangle = k.obobangle, bLockPan = k.lockPan, bPlayerPan = k.playerPan, nLocalEyeSect = k.eyeSect;
    nCameraDist = k.cameraDist, nCameraClock = k.cameraClock, nMapPic = k.mapPic;
    levelnew = k.levelNew;
    if (err)
        LOG_F(ERROR, "Zero ping: the match's state could not be taken back (%s)", err);
    return err == nullptr;
}

int32_t ExNet_AheadTickNow(void) { return (int32_t)s_netTick; }
int32_t ExNet_AheadInputEnd(void) { return (int32_t)s_sendTick; }
uint32_t ExNet_AheadSeen(void) { return s_tickEnd; }

// This player's input of tick <t> as far as it is known: the host's, if its
// tick has come, else the one sent.
static PlayerInput const &ExNet_AheadMyInput(uint32_t t)
{
    return (int32_t)(t - s_tickEnd) < 0 ? s_ring[myconnectindex][t & EXNET_RINGMASK] : s_mine[t & EXNET_RINGMASK];
}

int ExNet_AheadIntent(int32_t from, int32_t to)
{
    bool moving = false;
    for (int32_t t = from; t < to; t++)
    {
        PlayerInput const &in = ExNet_AheadMyInput((uint32_t)t);
        if ((in.buttons & (kButtonOpen | kButtonFire)) || in.nItem >= 0)
            return NNB_AHEAD_WHY_KEYS;
        if (in.xVel || in.yVel || (in.buttons & (kButtonJump | kButtonCrouch)))
            moving = true;
    }
    return moving ? NNB_AHEAD_WHY_MOVE : 0;
}

bool ExNet_AheadTick(bool mine)
{
    if (!s_enabled || levelnew >= 0)
        return false;
    uint32_t const t = s_netTick;
    for (int p = 0; p < numplayers; p++)
    {
        if (!ExNet_SlotActive(p))
            continue;
        int const player = ExNet_PlayerForSlot(p);
        if ((unsigned)player >= kMaxPlayers)
            continue;
        PlayerInput in = {};
        in.nItem = -1;
        if (!(s_gone[p] && t >= s_goneTick[p]) && !ExNet_PlayerSpectates(player))
        {
            if (p == myconnectindex)
            {
                if (mine)
                    in = ExNet_AheadMyInput(t);
            }
            else if ((int32_t)(t - s_tickEnd) < 0)
                in = s_ring[p][t & EXNET_RINGMASK];
        }
        in.buttons &= ~(kButtonCheatGuns | kButtonCheatGodMode | kButtonCheatKeys | kButtonCheatItems);
        sPlayerInput[player] = in;
    }
    GameMoveAhead();
    s_netTick++;
    if (mine && (unsigned)nLocalPlayer < kMaxPlayers)
    {
        s_pushThrough = (int32_t)s_netTick;
        s_aheadPush[s_netTick & EXNET_RINGMASK] = { nXDamage[nLocalPlayer], nYDamage[nLocalPlayer] };
    }
    return levelnew < 0;
}

bool ExNet_AheadNotNow(void)
{
    extern short bPause;   // exhumed.cpp
    return !s_enabled || !s_async || numplayers < 2 || ExNet_IsServer() || s_freeze.on || levelnew >= 0
           || levelnum == 20 /* kMap20: the countdown */ || levelnum < 0 || nFreeze || ExDemo_Watching() || ExNet_PlayerSpectates(nLocalPlayer)
           || (unsigned)PlayerList[nLocalPlayer].nSprite >= kMaxSprites;
}

// Not for a moment: what the last run showed stays (NNB_AheadHold).
bool ExNet_AheadHold(void)
{
    extern short bPause;   // exhumed.cpp
    return ExNet_ResyncQuiet() || bPause;
}

// ---------------------------------------------------------------------------
// Chat.  A blocking text prompt (the one the save-game menu uses) would stall
// this machine's tick stream and leave every peer waiting on input, so the
// prompt is a per-frame state machine instead: the sim keeps running at full
// rate underneath while a message is being typed.
// ---------------------------------------------------------------------------
int ExNet_ChatActive(void) { return s_chatOpen; }

static void ExNet_ChatClose(void)
{
    s_chatOpen = 0;
    s_chatBuf[0] = 0;
    KB_FlushKeyboardQueue();
    KB_ClearKeysDown();
    CONTROL_BindsEnabled = 1;
}

// One place that puts a line on the wire, whether it came from the HUD prompt
// or from the console's "say" (which is how a headless dedicated server talks).
void ExNet_ChatSendText(const char *text)
{
    if (!s_enabled || !text || !text[0])
        return;

    int const n = min((int)Bstrlen(text), (int)sizeof(s_chatBuf) - 1);

    uint8_t pkt[2 + sizeof(s_chatBuf)];
    nnb_writer_t w = NNB_Writer(pkt, sizeof(pkt));
    NNB_Put8(&w, EXNET_PT_CHAT);
    NNB_Put8(&w, n);
    NNB_PutBytes(&w, text, n);
    ExNet_Broadcast(pkt, w.len);

    StatusMessage(360, "%s: %s", playerNames[nLocalPlayer], text);
    LOG_F(INFO, "Exhumed chat: %s: %s", playerNames[nLocalPlayer], text);
}

static void ExNet_ChatSend(void)
{
    if (*s_chatBuf && !ExNet_ScriptChatCommand(s_chatBuf))
        ExNet_ChatSendText(s_chatBuf);
    ExNet_ChatClose();
}

// NNBuild: name <new name> changes this player's name during a match, on every
// computer at once (the options packet a player sends at the start). There
// was no way to change it but the command line.
void ExNet_MenuName(const char *name)
{
    if (!name || !*name)
        return;
    ExNet_SetPlayerName(name);
    Bstrncpyz(g_exMenuName, s_playerName, sizeof(g_exMenuName));
#ifdef __EMSCRIPTEN__
    CONFIG_WriteSetup(2); // a browser tab can close without going through Quit
#endif
    if ((unsigned)nLocalPlayer < kMaxPlayers)
        Bstrncpyz(playerNames[nLocalPlayer], s_playerName, sizeof(playerNames[0]));
    OSD_Printf("name %s\n", s_playerName);
    if (ExNet_Enabled())
        ExNet_SendOptions();
}

static int ExNet_OSDCmd_Name(osdcmdptr_t parm)
{
    if (parm->numparms < 1)
    {
        OSD_Printf("\"name\" is \"%s\"\n", s_playerName);
        return OSDCMD_OK;
    }
    char name[sizeof(s_playerName)] = {};
    for (int i = 0; i < parm->numparms; i++)
    {
        if (i)
            Bstrncat(name, " ", sizeof(name) - Bstrlen(name) - 1);
        Bstrncat(name, parm->parms[i], sizeof(name) - Bstrlen(name) - 1);
    }
    while (name[0] == ' ')
        memmove(name, name + 1, Bstrlen(name));
    for (size_t n = Bstrlen(name); n && name[n - 1] == ' ';)
        name[--n] = 0;
    if (!name[0])
        return OSDCMD_OK;
    ExNet_MenuName(name);
    return OSDCMD_OK;
}

static int ExNet_OSDCmd_Say(osdcmdptr_t parm)
{
    if (parm->numparms < 1)
        return OSDCMD_SHOWHELP;
    if (!s_enabled)
    {
        OSD_Printf("say: not in a multiplayer game\n");
        return OSDCMD_OK;
    }

    char text[sizeof(s_chatBuf)];
    text[0] = 0;
    for (int i = 0; i < parm->numparms; i++)
    {
        if (i)
            Bstrncat(text, " ", sizeof(text) - Bstrlen(text) - 1);
        Bstrncat(text, parm->parms[i], sizeof(text) - Bstrlen(text) - 1);
    }

    ExNet_ChatSendText(text);
    return OSDCMD_OK;
}

void ExNet_ChatUpdate(void)
{
    if (!s_enabled)
        return;

    if (!s_chatOpen)
    {
        // The key of "Send Message" (T unless changed), or T when nothing
        // has it. (Only the unbound T used to count, and T is bound to "Send
        // Message" by default, so the prompt never opened.)
        int sendKey = -1;
        for (int k = 0; k < 2 && sendKey < 0; k++)
        {
            int const sc = KeyboardKeys[gamefunc_SendMessage][k];
            if (sc != 0xff && sc && KB_KeyPressed(sc))
                sendKey = sc;
        }
        if (sendKey < 0 && KB_UnBoundKeyPressed(sc_T))
            sendKey = sc_T;
        if (sendKey >= 0)
        {
            KB_ClearKeyDown(sendKey);
            CONTROL_ClearButton(gamefunc_SendMessage);
            KB_FlushKeyboardQueue();
            s_chatOpen = 1;
            s_chatBuf[0] = 0;
            OSD_BeginChat(s_chatBuf, sizeof(s_chatBuf), [] { return s_enabled && s_chatOpen; });
            // Suppress the gameplay binds while typing, so "walk forward" and
            // "open the menu" don't fire on the letters being entered.
            CONTROL_BindsEnabled = 0;
        }
        return;
    }

    int const result = OSD_ChatResult();
    if (result > 0) ExNet_ChatSend();
    if (result < 0) ExNet_ChatClose();
}

void ExNet_ChatDraw(void)
{
    if (!s_enabled)
        return;

    int row = NetMessageFirstRow();
    if (s_chatOpen)
    {
        int const height = OSD_DrawChat(2 + row * 9 * ydim / 200);
        if (height > 0) row += max(2, (height * 200 + 9 * ydim - 1) / (9 * ydim));
    }
    char progress[96];
    if (NNB_XferProgress(&s_recv.download.in, progress, sizeof(progress), timerGetTicks()))
        row = PrintHudLines(row, progress, 12);
    DrawNetMessages(row);
}

void ExNet_SendQuit(void)
{
    if (!s_enabled || mmulti_endhost())
        return;

    uint8_t pkt[5];
    nnb_writer_t w = NNB_Writer(pkt, sizeof(pkt));
    NNB_Put8(&w, EXNET_PT_QUIT);
    // Gone from the first tick this machine has not published input for.
    // (s_netTick + EXNET_INPUT_DELAY is that tick only right after an
    // ExNet_Update; a tick run since then left a hole the others waited on
    // for ever.)
    NNB_Put32(&w, s_sendTick);
    ExNet_Broadcast(pkt, w.len);

    // The reliable channel needs a moment to hand the message over before we
    // tear the socket down, or the peers sit waiting on input from a player
    // that is already gone.
    for (int i = 0; i < 30; i++)
    {
        handleevents();
        ExNet_Pump();
    }
}

void ExNet_Shutdown(void)
{
    s_recv.reset();
    s_peerJoins.count = 0;
    if (!s_enabled)
        return;
    ExNet_ResyncNewCount();     // (state sync: the sound back on, if it was off for ticks run again)
    NNB_StreamHostReset(&s_streamHost);
    NNB_StreamPlayerReset(&s_streamPlayer);
    s_sync.streamMask = 0;
    s_enabled = 0;
    s_hostSpectates = 0;
    g_exItemsRespawn = 0;
    mmulti_uninitmultiplayers();
}

// ---------------------------------------------------------------------------
static bool ExNet_HasLevel(int level)
{
    char filename[24];
    Bsnprintf(filename, sizeof(filename), "lev%d.map", level);
    auto const f = kopen4load(filename, 0);
    if (f == buildvfs_kfd_invalid) return false;
    kclose(f);
    return true;
}

void ExNet_CheckRound()
{
    if (!nnbround::options.enabled() || !s_enabled || s_broadcastMode || !ExNet_IsServer() ||
        ExNet_Coop() || s_levelTick != UINT32_MAX) return;

    nnbround::Standings board(ExNet_Teams());
    for (int slot = 0; slot < numplayers; ++slot)
    {
        if (!ExNet_SlotActive(slot) || s_gone[slot] || (slot == connecthead && ExNet_ScoreHostHeadless())) continue;
        int const p = ExNet_PlayerForSlot(slot);
        if ((unsigned)p >= kMaxPlayers) continue;
        if (board.teams) board.team(PlayerColourIndex(p), nPlayerScore[p], false);
        else board.player(playerNames[p], nPlayerScore[p]);
    }
    if (!nnbround::update(timerGetTicks(), nnbround::options, board)) return;

    int const last = ISDEMOVER ? (EXHUMED ? 3 : 4) : 32;
    auto const next = nnbround::nextMap(1, levelnum, gUserMapFilename, [&](nnbround::Map const &m) {
        return m.episode == 1 && m.level <= last && ExNet_HasLevel(m.level);
    });
    if (next.level) ExNet_ChangeLevel(next.level);
    else for (int step = 1; step <= last; ++step)
    {
        int const level = (max(1, (int)levelnum) - 1 + step) % last + 1;
        if (ExNet_HasLevel(level))
        {
            ExNet_ChangeLevel(level);
            break;
        }
    }
}

// ---------------------------------------------------------------------------
// The host's console "changelevel" in a network game.  The level must change
// on every machine at the same tick.  The host names the first tick it has not
// yet sent its own input for: no machine can have run that tick, since each
// needs the host's input for it, and the message travels ahead of that input on
// the same reliable channel.  Every machine runs the ticks before it and then
// goes to the level (ExNet_MoveFrames); the level start barrier follows.
// ---------------------------------------------------------------------------
int ExNet_ChangeLevel(int level)
{
    // ExNet_Connect polls the terminal before it has a roster. The first
    // join gets forcelevel, not the current single-player level number.
    if (!s_enabled && g_forceHeadless && networkmode >= 0 && ExNet_IsServer())
    {
        if (!ExNet_HasLevel(level))
        {
            OSD_Printf("changelevel: level %d is unavailable\n", level);
            return 1;
        }
        bUserMap = false;
        gUserMapFilename[0] = 0;
        forcelevel = (short)level;
        OSD_Printf("Starting on level %d when players join.\n", level);
        return 1;
    }
    if (!s_enabled)
        return 0;
    if (!ExNet_IsServer())
    {
        OSD_Printf("changelevel: only the host changes the level\n");
        return 1;
    }
    if (s_levelTick != UINT32_MAX)
        return 1;   // one change at a time

    s_levelTo = level;
    s_levelTick = s_sendTick;

    uint8_t pkt[6];
    nnb_writer_t w = NNB_Writer(pkt, sizeof(pkt));
    NNB_Put8(&w, EXNET_PT_LEVEL);
    NNB_Put8(&w, level);
    NNB_Put32(&w, s_levelTick);
    ExNet_Broadcast(pkt, w.len);
    LOG_F(INFO, "changelevel: the host starts level %d for every player at tick %u", level, s_levelTick);
    return 1;
}

// ---------------------------------------------------------------------------
// Server scripts (--js; source/glue/nnbjs.h): what the script runtime gets
// from Powerslave.  A "!command" typed into the chat goes to the host alone,
// and the script's answers come back to that player, shown as "Server: ...".
// Like the chat, none of this is simulated.  Players are named by their
// transport slot, the number that stays the same while they play.
// ---------------------------------------------------------------------------
static int ex_isServer(void) { return s_enabled && ExNet_IsServer() && !s_broadcastMode; }
static int ex_gameStarted(void) { return levelnum > 0; }
static int ex_episode(void) { return 1; }
static int ex_level(void) { return levelnum; }
static int ex_localPlayer(void) { return s_enabled ? myconnectindex : 0; }
static int ex_hostPlayer(void) { return s_enabled ? connecthead : 0; }

static int ex_playerInMatch(int slot)
{
    return ExNet_SlotActive(slot) && !s_gone[slot];
}

static int ex_playerCount(void)
{
    if (!s_enabled) return 1;
    int count = 0;
    for (int slot = 0; slot < kMaxPlayers; slot++)
        if (ex_playerInMatch(slot)) ++count;
    return count;
}

static int ex_playerAt(int ordinal)
{
    if (!s_enabled) return ordinal == 0 ? 0 : -1;
    for (int slot = 0; slot < kMaxPlayers; slot++)
        if (ex_playerInMatch(slot) && ordinal-- == 0) return slot;
    return -1;
}

static const char *ex_playerName(int slot)
{
    if (!s_enabled) return playerNames[nLocalPlayer];
    int const player = ExNet_PlayerForSlot(slot);
    return player >= 0 ? playerNames[player] : nullptr;
}

static void ex_sendScriptText(int slot, int command, const char *text)
{
    uint8_t pkt[1 + EXNET_SCRIPT_TEXT_MAX + 1];
    int const n = min((int)Bstrlen(text), EXNET_SCRIPT_TEXT_MAX);
    nnb_writer_t w = NNB_Writer(pkt, sizeof(pkt));
    NNB_Put8(&w, command ? EXNET_PT_SERVER_COMMAND : EXNET_PT_SERVER_MESSAGE);
    NNB_PutBytes(&w, text, n);
    NNB_Put8(&w, 0);
    if (command)    // a player to the host: always its own link (as ExNet_Broadcast)
        mmulti_sendpacket(connecthead, pkt, w.len);
    else
        ExNet_SendDirect(slot, pkt, w.len);
}

static void ex_showServerMessage(const char *text)
{
    StatusMessage(360, "Server: %s", text);
    LOG_F(INFO, "Server: %s", text);
}

static void ex_sendChat(const char *text)
{
    if (!text || !text[0]) return;
    if (ex_isServer())
    {
        for (int slot = 0; slot < kMaxPlayers; slot++)
            if (slot != myconnectindex && ex_playerInMatch(slot))
                ex_sendScriptText(slot, 0, text);
        ex_showServerMessage(text);
        return;
    }
    ExNet_ChatSendText(text);   // a player: an ordinary line in its name
}

static void ex_sendPrivate(int slot, uint32_t, const char *text)
{
    if (!text || !text[0]) return;
    if (slot == myconnectindex)
    {
        ex_showServerMessage(text);
        return;
    }
    if (!ex_isServer() || !ex_playerInMatch(slot)) return;
    LOG_F(INFO, "Server to %s: %s", ex_playerName(slot), text);
    ex_sendScriptText(slot, 0, text);
}

int ExNet_ScriptChatCommand(const char *text)
{
    if (!s_enabled || s_broadcastMode || !NNBJS_IsServerCommandText(text))
        return 0;
    if (ExNet_IsServer())
        return NNBJS_QueueServerCommand(myconnectindex, text);
    ex_sendScriptText(connecthead, 1, text);   // to the host only: the others do not see it
    StatusMessage(360, "%s: %s", playerNames[nLocalPlayer], text);
    LOG_F(INFO, "Exhumed chat: %s: %s", playerNames[nLocalPlayer], text);
    return 1;
}

void ExNet_ScriptPacket(int from, int command, const char *text)
{
    if (command)
    {
        if (ExNet_IsServer() && from != myconnectindex && ex_playerInMatch(from))
            NNBJS_QueueServerCommand(from, text);
        return;
    }
    if (from != connecthead || ExNet_IsServer())
        return;   // only the host speaks as the server
    ex_showServerMessage(text);
    NNBJS_FireChat("chatMessage", connecthead, text);
}

static const nnbjs_services_t s_exhumedServices = {
    "exhumed",
    ex_isServer,
    ex_sendChat,
    ex_sendPrivate,
    nullptr,            // the runtime counts the slots' comings and goings
    nullptr,            // console commands: the runtime's queue, NNBJS_DispatchCommands
    ex_gameStarted,
    nullptr, ex_episode, ex_level,
    nullptr, nullptr,
    nullptr,
    nullptr,
    nullptr,
    ex_localPlayer, ex_hostPlayer,
    ex_playerCount,
    ex_playerAt,
    ex_playerName,
    nullptr,
};

void ExNet_ScriptInit(void)
{
    NNBJS_SetGenericMode(1);
    NNBJS_SetServices(&s_exhumedServices);
    NNBJS_Init();
}
