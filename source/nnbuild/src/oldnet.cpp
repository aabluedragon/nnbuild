#define OLDNET_CPP_

#include "duke3d.h"
#include "osd.h"
#include "nnbbots.h"
#include "conlabels.h"
#include "crc32.h"
#include "grpscan.h"
#include "oldnet.h"
#include "nnbloadui.h"
#include "premap.h"
#include "nnbfire.h"
#include "net_predict.h"
#include "viewtrace.h"
#include "nnblatejoin.h"   // NNBuild: taking players into a running match, the waits (every game)
#include "nnbasync.h"      // NNBuild: async netplay, the host never waits (every game)
#include "nnbresume.h"
#include "nnbstate.h"      // NNBuild: the state a joiner receives, one container for every game
#include "nnbresync.h"     // NNBuild: state sync, the host's state repairs a player's (every game)
#include "nnbstream.h"     // NNBuild: the state stream, the host's state goes to every player all the time (every game)
#include "nnbrewindstate.h"
#include "nnbzeroping.h"   // NNBuild: this player's own shots are shown at once (every game)
#include "nnbmovingwalls.h"
#include "nnbdemofeed.h"   // NNBuild: demos, the options to record them
#include "nnbrewind.h"     // NNBuild: lag compensation, a shot hits what the shooter saw (every game)
extern int g_nnbStateRate; // mmulti.cpp: --staterate (glue/netargs.h)
extern int g_nnbStateKb;   // mmulti.cpp: --statekb
extern int g_nnbNoLagComp; // mmulti.cpp: --nolagcomp
#include "nnbskin.h"
#include "nnbpacket.h"     // NNBuild: the bytes of a message, one writer and reader for every game
#include "masterserver.h"
#include "netcontent.h"
#include "serverlevel.h"
#include "nnbjs.h"

#ifdef _WIN32
# include <process.h>  // _execv, for the desync self-reconnect
#else
# include <unistd.h>   // execv
#endif
#include <sys/stat.h>
#include <algorithm>
#include <deque>
#include "../../glue/nnbround.h"

#ifdef __EMSCRIPTEN__
# include <emscripten.h>
static void Net_WebRestart(const char *what, const char *value);   // below, with the other restarts
#endif

// Masterserver the in-game lobby queries and HOST INTERNET GAME reports to;
// overridable with the cl_masterserver cvar. Defaults to the public lobby.
char g_masterServerAddr[128] = NNB_DEFAULT_MASTERSERVER;

// The short name the lobby files this game's matches under. A player is only
// shown matches with the same name, so data sets that cannot play together get
// different names. Valid once the game data and its CON are loaded.
static const char *Net_LobbyBaseGameName(void);

// A match playing Shadow Warrior's levels (--game.levels sw) is listed apart:
// only players who have Shadow Warrior's data too can join it.
const char *Net_LobbyGameName(void)
{
    static char name[40];
    char const *const base = Net_LobbyBaseGameName();
    if (artCrossplayForeignDataCount() <= 0 || artCrossplayDomainGame(ART_CROSSPLAY_DOMAIN_LEVELS) != ART_CROSSPLAY_GAME_SW)
        return base;
    Bsnprintf(name, sizeof(name), "%s+swlevels", base);
    return name;
}

static const char *Net_LobbyBaseGameName(void)
{
    // Ion Fury alone and Ion Fury with Aftershock have different data.
    if (FURY)      return G_FuryWithoutAftershock() ? "ionfury-base" : "ionfury";
    if (WW2GI)     return "ww2gi";
    if (NAPALM)    return "napalm";
    if (NAM)       return "nam";
    if (WORLDTOUR) return "duke-worldtour";
    if (VOLUMEONE) return "duke-shareware";
    return g_scriptVersion == 13 ? "duke13" : "duke";
}

#include "nnblobby.h"   // what the match says about itself, as every game says it

// What this match says about itself in the lobby's list, besides its name,
// map and player counts (masterserver.h lists the keys). Set before every
// report: what changed since the last one goes out with the next.
static void Net_SetLobbyInfo(void)
{
    nnb_matchinfo_t m = {};
    m.edition = g_gameNamePtr ? g_gameNamePtr : "Duke Nukem 3D";
    // The map: one of the game's own levels (with its title) or a map file.
    m.userMap = boardfilename[0] != 0;
    if (!m.userMap && (unsigned)ud.volume_number < MAXVOLUMES && (unsigned)ud.level_number < MAXLEVELS)
        m.mapTitle = g_mapInfo[ud.volume_number * MAXLEVELS + ud.level_number].name;
    m.mode = Gametypes[ud.coop].name;
    // Monsters, and how hard they are: the game counts its skills from 1.
    m.monsters = !DMFLAGS_TEST(DMFLAG_NOMONSTERS);
    if (ud.player_skill >= 1 && ud.player_skill <= (int)ARRAY_SIZE(g_skillNames))
    {
        m.skill = ud.player_skill;
        m.skillName = g_skillNames[ud.player_skill - 1];
    }
    m.web = mmulti_webplayersallowed();
    m.titleCase = 1;
    NNB_SetHostInfo(Masterserver_SetInfo);
    NNB_SetMatchInfo(Masterserver_SetInfo, &m);

    // The mods: the extra group files and the mod folder the match was started with.
    char mods[160];
    G_CommandGroupNames(mods, sizeof(mods));
    if (g_modDir[0] && Bstrcmp(g_modDir, "/"))
    {
        const char *slash = Bstrrchr(g_modDir, '/');
        const char *dir = slash && slash[1] ? slash + 1 : g_modDir;
        size_t const used = Bstrlen(mods);
        if (used + Bstrlen(dir) + 2 < sizeof(mods))
            Bsnprintf(mods + used, sizeof(mods) - used, "%s%s", used ? ";" : "", dir);
    }
    Masterserver_SetInfo("mods", mods);
}

// When a client is relaunched to join a specific server (from the lobby or a
// manual address), this holds that server's "host:port" so the connection loop
// can ask the masterserver to punch a NAT hole to it if the direct connect
// stalls. Empty for hosts / non-lobby launches.
char g_punchTargetAddr[128] = "";

// Set via -joinerror when a client relaunches back to the menu after a failed
// join; the JOIN GAME menu shows it once so the user learns why. Cleared after
// being displayed.
char g_joinErrorMsg[128] = "";

// Joining a listed server tries its IPv4 and IPv6 address at the same time.
// When set (cl_preferipv6, the default), IPv6 is used if it answers, and gets a
// little extra time to do so after IPv4 answered. When clear, the first answer
// wins.
int32_t g_netPreferIPv6 = 1;
int32_t g_netHostPort = NET_DEFAULT_PORT;

#define TIMERUPDATESIZ 32

int netQuitSend  = 0;
int quittimer = 0;
int lastpackettime = 0;
// Async netplay, the host never waiting for a player (glue/nnbasync.h), is
// the default; --lockstep turns it off. A player takes the host's choice from
// its settings (PACKET_TYPE_INIT_SETTINGS).
int32_t g_netAsyncMode = 1;
nnb_lag_t g_lag = { 1 };   // the buffer and clock of the lockstep loop every game shares (glue/nnblockstep.h)

int movefifosendplc;
int movefifoplc;

// Lockstep lag handling (Warcraft 3 style): when the master stalls waiting
// for a slow player, open a countdown; if it expires (or a majority votes to
// drop), the laggard is removed instead of hanging every machine forever.
#define LAGWAIT_COUNTDOWN_SEC 30
static int32_t lagWaitActive;      // Master: a stall dialog is currently open.
static uint32_t lagWaitDeadline;   // timerGetTicks() value when the countdown hits 0.
static uint16_t lagStalledMask;    // Which slots we are stalled on.
static uint16_t lagDropVoteMask;   // Which slots have been voted to drop.
// Master: every LAGWAIT_LOOK_MS of a countdown, whether the match moved on
// meanwhile (see Net_LagUpdate): when the current look began, and the tick then.
#define LAGWAIT_LOOK_MS 3000
static uint32_t lagLookStart;
static int32_t lagLookTick;

static int32_t lateJoinPending = -1;
static bool lateJoinJoinerReady = false;   // master: joiner reached its main loop (its READY arrived)
static uint32_t lateJoinLastProgressMs = 0; // joiner: last time snapshot/file data arrived (idle timeout)
static int32_t lateJoinGoSlot = -1;
// Joiner: every player's input for the ticks since the state (host's
// numbering), until it has simulated them; the tick the GO takes it in at.
struct ljtick_t { int32_t tick; uint16_t mask; input_t in[MAXPLAYERS]; };
static std::deque<ljtick_t> lateJoinTicks;
static int32_t lateJoinGoTick = -1;
// A newcomer comes in without the match stopping (async, since 1.0.60): the
// GO names the tick the host is at; the host and every player take it in
// right before running that tick, nobody waits for anybody and the count of
// ticks goes on. Up to 1.0.59 the match stopped at that tick until the
// newcomer had reached it, every machine met at a ready barrier and the count
// started again from 0: every player saw the match stand still for a round
// trip or two and the level's name again. (Lockstep still does so.)
static bool lateJoinGoNoStop;
// Joiner, after a GO that did not stop the match: the host's tick inputs that
// came while it was still catching up, read once it is in.
static std::deque<std::vector<uint8_t>> lateJoinHeldTicks;
static int32_t lateJoinCatchUpFrom;
static uint32_t lateJoinCatchUpMs;
static int32_t lateJoinSavedSoundToggle = 1;
static void Net_LateJoinNoteCaughtUp(int32_t slot, int32_t tick);

// The order of taking a newcomer in, its times and the giving up are the ones
// every game shares (glue/nnblatejoin.h): the host's side, and the joiner's.
static nnb_joinhost_t lateJoinHost = { NNB_ADMIT_IDLE, -1, 0, {}, nullptr };
static nnb_joining_t lateJoinComing;

// Abort the late join only after this long with NO progress at all - a genuine
// stall (dead host / lost link), never while a large mod download is streaming.
#define NET_LATEJOIN_IDLE_MS 20000

// Called whenever snapshot or file-transfer data arrives during a late join, so
// the idle timeout above measures a real stall rather than total elapsed time.
static inline void Net_NoteLateJoinProgress(void) { lateJoinLastProgressMs = timerGetTicks(); }

// Async (glue/nnbasync.h). A player's outgoing inputs: each is sent as the
// change from the one before (g_asyncOutPrev), and the host decodes it against
// the newest input it had from that player (g_asyncInLast), not against the
// tick inputs, whose row for the player may hold a stand-in. All of them are
// reset with the fifo (Net_ClearFIFO), so the first input after a reset is
// encoded and decoded against the same zeroed base.
static input_t g_asyncOutPrev, g_asyncOutCur;
// Host, for each player: its input numbering and lead, its newest input (also
// what a stand-in repeats), and what its late inputs did that no tick took yet.
static nnb_asyncin_t g_asyncIn[MAXPLAYERS];
static input_t g_asyncInLast[MAXPLAYERS], g_asyncInCarry[MAXPLAYERS];
static nnb_asyncbase_t g_asyncBase[MAXPLAYERS];   // what each tick's stand-in had (glue/nnbasync.h)
// Player: the host's reports of how early our inputs arrive, for our clock.
static nnb_asyncclock_t g_asyncClock;
// Player: its turning and walking the match has yet to use (glue/nnbasync.h).
static nnb_asyncowed_t g_asyncOwed;
static nnb_streamhost_t streamHost;
static nnb_streamplayer_t streamPlayer;
// What a late input carries (glue/nnbasync.h): turning, looking, walking.
struct Net_Owed
{
    enum { aimAxes = 2 };
    static int32_t get(input_t const &in, int k) { return k == 0 ? in.q16avel : k == 1 ? in.q16horz : k == 2 ? in.fvel : in.svel; }
    static void set(input_t &in, int k, int32_t v)
    {
        if (k == 0) in.q16avel = v;
        else if (k == 1) in.q16horz = v;
        else if (k == 2) in.fvel = NNB_AsyncClamp16(v);
        else in.svel = NNB_AsyncClamp16(v);
    }
};

void Net_CaptureAim(nnb_poseaim_t &pose, int32_t tick)
{
    if (!g_netAsyncMode || myconnectindex == connecthead || numplayers < 2)
    {
        pose = {};
        return;
    }
    NNB_AsyncCaptureAim(pose, g_asyncOwed, tick, g_player[myconnectindex].movefifoend, g_player[connecthead].movefifoend,
                        MOVEFIFOSIZ, [](int t) -> input_t const & { return inputfifo[t & (MOVEFIFOSIZ - 1)][myconnectindex]; },
                        Net_Owed{});
}

// Per-slot client identity (from PACKET_TYPE_PLAYER_NAME). The master uses these
// plus the slot IP to restore a reconnecting player's score by identity.
static char g_playerGuid[MAXPLAYERS][NET_GUID_LEN];
static uint32_t playerConnections[MAXPLAYERS];
static uint32_t contentReconnectTime;
static bool contentReconnectPending;

// Master-side score archive: when a player leaves, we stash their score keyed by
// GUID+IP so we can restore it if the same player rejoins the SAME match. It is
// cleared whenever a new match starts (level change / fraglimit), so a rejoin
// after the match ended starts fresh. Score fields are not part of the sync CRC,
// so restoring them cannot desync the simulation.
#define MAXSCOREARCHIVE 32
struct scoresave_t { bool used; char guid[NET_GUID_LEN]; uint32_t ip; int32_t frag, fraggedself, deaths; };
static scoresave_t g_scoreArchive[MAXSCOREARCHIVE];
// Restore values chosen by the master for a rejoining slot (computed once its
// GUID is known), then broadcast so every scoreboard agrees.
static int32_t g_lateJoinRestoreFrag = 0, g_lateJoinRestoreFraggedself = 0, g_lateJoinRestoreDeaths = 0;
// Master: slots that just late-joined and are waiting for their GUID to arrive
// so a score-restore decision can be made and broadcast.
static bool g_slotAwaitingRestore[MAXPLAYERS];
// Only a host or the newcomer itself has a single in-flight GO. An
// existing client can read several more while catching up to the host.
struct DukePeerJoin { int32_t slot, tick; uint16_t mask, epoch; };
static nnb_pendingjoins_t<DukePeerJoin, MAXPLAYERS> peerJoins;
static uint16_t lateJoinGoMask;
static uint16_t inputEpoch, lateJoinInputEpoch;
// What the state a joiner receives holds (the container's format,
// glue/nnbstate.h): the revision of the snapshot's layout in the low byte, and
// the savegame version, which differs with the game data. A joiner whose
// format differs is told so before it reads anything. The snapshot is the
// same for 32-bit and 64-bit builds (savegame.cpp, gamevars.cpp: the parts of
// a saved game that depend on the size of a pointer are written in a fixed
// form), so a browser's 32-bit build joins a 64-bit host and the reverse.
// Releases up to 1.0.15 put the size of a pointer in the low byte (4 or 8),
// and wrote a layout that depended on it; LATEJOIN_STATE_PORTABLE is neither,
// so those builds and this one refuse each other's snapshot.
// 1.0.60: the savegame's blocks are stored as they are (vfs.cpp g_dfStore;
// the container packs it all with LZ4), and a per-actor variable holds the
// sprites whose value is not its default (gamevars.cpp): written in a few
// milliseconds, where it was a quarter of a second for Ion Fury.
#define LATEJOIN_STATE_PORTABLE 0x13u
// Ion Fury snapshots now store a Clusterpuck aim trace for every player.
#define LATEJOIN_STATE_FURY 0x14u
#define LATEJOIN_STATE_FORMAT ((FURY ? LATEJOIN_STATE_FURY : LATEJOIN_STATE_PORTABLE) | ((uint32_t)BYTEVERSION << 8))
enum
{
    LATEJOIN_RNG_RANDOMSEED,
    LATEJOIN_RNG_GLOBAL_RANDOM,
    LATEJOIN_RNG_AUX_GLOBAL,
    LATEJOIN_RNG_ANIMWALL,
    LATEJOIN_RNG_PLAYER,
    LATEJOIN_RNG_PLAYERWEAPON,
    LATEJOIN_RNG_WRANDOMSEED,
    LATEJOIN_RNG_COUNT
};
// The RNG state at the frozen tick. The joiner takes it from the state's RNG
// section; the players already in the match, who get no state, from the GO.
static int32_t lateJoinGoRNG[LATEJOIN_RNG_COUNT];

// The host's RNG state, in LATEJOIN_RNG_* order.
static void Net_TakeLateJoinRNG(int32_t *rng)
{
    rng[LATEJOIN_RNG_RANDOMSEED]    = (int32_t)randomseed;
    rng[LATEJOIN_RNG_GLOBAL_RANDOM] = (int32_t)g_globalRandom;
    rng[LATEJOIN_RNG_AUX_GLOBAL]    = g_random.global;
    rng[LATEJOIN_RNG_ANIMWALL]      = g_random.animwall;
    rng[LATEJOIN_RNG_PLAYER]        = g_random.player;
    rng[LATEJOIN_RNG_PLAYERWEAPON]  = g_random.playerweapon;
    rng[LATEJOIN_RNG_WRANDOMSEED]   = (int32_t)wrandomseed;
}
static void Net_IntegrateLateJoin(int32_t slot, bool noStop);
static void Net_StartSlotInputs(int32_t slot, int32_t tick);
static void Net_ReadHostTick(int other, int packbufleng);
extern void Net_DebugStateDump(const char *tag);
static void Net_LoadLateJoinState(void);
static void Net_DropLaggard(int32_t slot);
static nnb_chunkin_t snapshotIn;   // the pieces of the state, put together (glue/nnblatejoin.h)
static uint8_t *Net_BuildLateJoinState(int32_t *outLen, bool forRepair = false);
static void Net_StreamFloor(int32_t tick);
static int32_t lateJoinStateCap;   // of the block Net_BuildLateJoinState returned, when written in place (else 0)
static void Net_ResyncNewCount(void);
static void Net_ResyncGotAsk(int32_t from, int why, int32_t tick, int32_t base);
static void Net_ResyncGotPiece(const uint8_t *piece, int len);
static void Net_ResyncGotDone(int32_t from, int32_t tick, int32_t at, bool ok);
static void Net_ResyncNoteHostEvent(struct hostevent_t const &ev);
#define SNAPSHOT_CHUNK_MAX 1024
// Debug: NNB_SNAPCHUNK=<bytes> (both ends) cuts the snapshot into smaller
// pieces, to test a transfer of many messages without a big game state.
static int32_t Net_SnapshotChunkSize(void)
{
    static int32_t size;
    if (!size)
    {
        char const *e = getenv("NNB_SNAPCHUNK");
        size = e ? clamp(atoi(e), 64, SNAPSHOT_CHUNK_MAX) : SNAPSHOT_CHUNK_MAX;
    }
    return size;
}
#define SNAPSHOT_CHUNK_SIZE (Net_SnapshotChunkSize())

static void Net_ClearLateJoinSnapshot(void)
{
    NNB_ChunkInFree(&snapshotIn);
}

static void Net_ApplyLateJoinRNG(void)
{
    randomseed           = (uint32_t)lateJoinGoRNG[LATEJOIN_RNG_RANDOMSEED];
    g_globalRandom       = (short)lateJoinGoRNG[LATEJOIN_RNG_GLOBAL_RANDOM];
    g_random.global      = lateJoinGoRNG[LATEJOIN_RNG_AUX_GLOBAL];
    g_random.animwall    = lateJoinGoRNG[LATEJOIN_RNG_ANIMWALL];
    g_random.player      = lateJoinGoRNG[LATEJOIN_RNG_PLAYER];
    g_random.playerweapon = lateJoinGoRNG[LATEJOIN_RNG_PLAYERWEAPON];
    wrandomseed          = (uint32_t)lateJoinGoRNG[LATEJOIN_RNG_WRANDOMSEED];
}

static int g_chatPlayer = -1;
static char recbuf[180];

// A text that ends with a 0 (a name, an identity): the text, then the 0.
static void Net_PutCText(nnb_writer_t *w, const char *text, int maxLen)
{
    int n = 0;
    while (n < maxLen && text[n])
        n++;
    NNB_PutBytes(w, text, n);
    NNB_Put8(w, 0);
}

// Reads such a text up to its 0 (or the end of the message), keeping the
// first <n> - 1 characters in <out>.
static void Net_GetCText(nnb_reader_t *r, char *out, int n)
{
    int k = 0;
    while (NNB_ReadLeft(r) > 0)
    {
        uint8_t const c = NNB_Get8(r);
        if (!c)
            break;
        if (k < n - 1)
            out[k++] = (char)c;
    }
    out[k] = 0;
}

// The player a passed-on message is about ([1]). The host corrects it to the
// player that sent it before passing it on.
static int32_t Net_PacketPlayer(nnb_reader_t *r, int other, int len, const char *what)
{
    int32_t playerNum = NNB_Get8(r);
    if (myconnectindex == connecthead && playerNum != other)
    {
        OSD_Printf("%s: Player index doesn't match client index!\n", what);
        playerNum = other;
        nnb_writer_t fix = NNB_WriterAt(packbuf, len, 1); // Sanitize before re-transmit.
        NNB_Put8(&fix, playerNum);
    }
    return playerNum;
}

extern char *rtsptr; // game.c

int pingTime;

// PING: the host's send time, then (host to players) each player's ping.
static void Net_SendPing(void)
{
    if (myconnectindex != connecthead)
        return;

    static uint32_t lastPingTime;

    uint32_t tics = timerGetTicks();
    if (nnbround::probeDue(tics, lastPingTime))
    {
        nnb_writer_t w = NNB_Writer(packbuf, sizeof(packbuf));
        NNB_Put8(&w, PACKET_TYPE_PING);

        lastPingTime = pingTime = tics;
        NNB_Put32(&w, pingTime);

        int i;
        TRAVERSE_CONNECT(i)
        {
            NNB_Put32(&w, g_player[i].ping);
        }
        uint8_t round[nnbround::maxWire];
        NNB_PutBytes(&w, round, nnbround::write(round, sizeof(round), tics));
        uint8_t skins[nnb_skinwire_t::offerSize];
        NNB_PutBytes(&w, skins, NNB_OfferSkins(skins, sizeof(skins), myconnectindex, g_forceHeadless));

        TRAVERSE_CONNECT(i)
        {
            if (i != myconnectindex)
                mmulti_sendpacket(i, (unsigned char*)packbuf, w.len);
        }
    }
}

void Net_GetPackets(void)
{
#if 1
    if ((totalclock > quittimer) && (g_gameQuit == 1))
    {
        OSD_Printf("Timeout: Didn't get quit packet in time, exiting.\n");
        G_GameExit(" ");
    }
#endif

    ChatPipe_Poll();

    if (numplayers < 2 || g_networkBroadcastMode == NETMODE_OFFLINE)
        return;

    Net_SendPing();
    Net_ParsePackets();
}

// One player's input as a change from the last: [input flags 1][ext flags 1],
// then each field that changed, in flag order. Input flags: 1 fvel (2 bytes),
// 2 svel (2), 4 q16avel (4), 8 q16horz (4), 16/32/64/128 a byte of bits (low
// first); ext flags: 1/2/4/8 a byte of extbits (low first).
static void Net_AddPlayerInputToPacket(nnb_writer_t *w, int playerNum, input_t* osyn, input_t* nsyn)
{
    input_t const &o = osyn[playerNum], &n = nsyn[playerNum];
    uint32_t const bitsChanged = (uint32_t)(n.bits ^ o.bits), extChanged = (uint32_t)(n.extbits ^ o.extbits);

    uint8_t inputFlags = 0, extFlags = 0;
    if (n.fvel != o.fvel)       inputFlags |= 1;
    if (n.svel != o.svel)       inputFlags |= 2;
    if (n.q16avel != o.q16avel) inputFlags |= 4;
    if (n.q16horz != o.q16horz) inputFlags |= 8;
    for (int b = 0; b < 4; b++)
    {
        if (bitsChanged & (0xffu << (b * 8))) inputFlags |= 16 << b;
        if (extChanged & (0xffu << (b * 8)))  extFlags |= 1 << b;
    }

    NNB_Put8(w, inputFlags);
    NNB_Put8(w, extFlags);
    if (inputFlags & 1) NNB_Put16(w, (uint16_t)n.fvel);
    if (inputFlags & 2) NNB_Put16(w, (uint16_t)n.svel);
    if (inputFlags & 4) NNB_Put32(w, (uint32_t)n.q16avel);
    if (inputFlags & 8) NNB_Put32(w, (uint32_t)n.q16horz);
    for (int b = 0; b < 4; b++)
        if (inputFlags & (16 << b))
            NNB_Put8(w, ((uint32_t)n.bits >> (b * 8)) & 255);
    for (int b = 0; b < 4; b++)
        if (extFlags & (1 << b))
            NNB_Put8(w, ((uint32_t)n.extbits >> (b * 8)) & 255);
}

// One input as a change from <base> (Net_AddPlayerInputToPacket's layout).
static void Net_ReadInput(nnb_reader_t *r, input_t const &base, input_t &n)
{
    uint8_t const inputFlags = NNB_Get8(r);
    uint8_t const extFlags = NNB_Get8(r);

    n = base;
    if (inputFlags & 1) n.fvel = (int16_t)NNB_Get16(r);
    if (inputFlags & 2) n.svel = (int16_t)NNB_Get16(r);
    if (inputFlags & 4) n.q16avel = (fix16_t)NNB_Get32(r);
    if (inputFlags & 8) n.q16horz = (fix16_t)NNB_Get32(r);

    for (int b = 0; b < 4; b++)
        if (inputFlags & (16 << b))
            n.bits = (n.bits & ~(0xffu << (b * 8))) | ((uint32_t)NNB_Get8(r) << (b * 8));
    for (int b = 0; b < 4; b++)
        if (extFlags & (1 << b))
            n.extbits = (n.extbits & ~(0xffu << (b * 8))) | ((uint32_t)NNB_Get8(r) << (b * 8));
}

// Async host: what a late input did that its tick's stand-in did not, kept for
// the player's next tick: its turning and looking add up, and the buttons it
// pressed are pressed then (a weapon choice only if that tick makes none).
// Lag compensation (glue/nnbrewind.h). Every input says in four bits of its
// extbits how many ticks old the view was that it was made in; every machine
// keeps where each player's sprite was at the start of the last ticks
// (Net_RewindRecord, once a tick); and for the length of a player's hitscan
// shot the other players stand where that player saw them (A_Shoot).
// The places kept are not part of a state: a machine that takes one keeps its
// own, which are the host's when it was in step, and after a few ticks in any
// case.
static nnb_rewind_t g_dukeRewind;
static nnb_rewind_t g_missileView;     // private to a prediction, including its starting position
static nnb_rewind_t lateJoinRewind;     // a newcomer's, from the state of the match ("RWND")
static bool lateJoinRewindHere;
static int32_t g_dukeRewindLead[MAXPLAYERS];   // host: how far ahead of its tick each player's last input came

static inline uint32_t Net_RewindAge(input_t const &in) { return ((uint32_t)in.extbits & EXTBIT_REWIND_MASK) >> EXTBIT_REWIND_SHIFT; }

// The host: what a player's input may claim (its round trip time bounds it).
static void Net_RewindBound(int32_t slot, input_t &in)
{
    uint32_t const age = NNB_RewindAllowed(Net_RewindAge(in), mmulti_slotrtt(slot), REALGAMETICSPERSEC, g_dukeRewindLead[slot],
                                           g_nnbNoLagComp != 0);
    in.extbits = (in.extbits & ~(EXTBIT_REWIND_MASK | EXTBIT_ZPMATCH_MASK)) | (age << EXTBIT_REWIND_SHIFT)
                 | (NNB_ZpMatchStamp() << EXTBIT_ZPMATCH_SHIFT);
}

// The fields of --zeroping the host stamped on an input (glue/nnbzpfields.h).
int Net_ZpMatchOf(input_t const &in) { return NNB_ZpMatchOf(((uint32_t)in.extbits & EXTBIT_ZPMATCH_MASK) >> EXTBIT_ZPMATCH_SHIFT); }

// Where everybody is at the start of a tick, or after player movement
// when predicting a missile already in flight.
void Net_RewindRecord(void)
{
    if (ud.multimode < 2)
        return;
    if (g_nnbAhead)
    {
        if (g_nnbAhead != 1 || C_MissileLightTile() < 0 || !(NNB_ZpShown() & NNB_ZPF_PROJECTILES))
            return;
        // Include the view at the start of the run and its predicted
        // steps, without ever writing them into match history.
        if (NNB_Ahead().runFrom == movefifoplc)
            g_missileView = g_dukeRewind;
    }
    auto &history = g_nnbAhead ? g_missileView : g_dukeRewind;
    for (int ALL_PLAYERS(p))
    {
        int const i = g_player[p].ps->i;
        if ((unsigned)i >= MAXSPRITES)
            continue;
        auto const &s = sprite[i];
        bool const alive = s.statnum != MAXSTATUS && s.extra > 0 && !g_player[p].ps->dead_flag && (unsigned)s.sectnum < (unsigned)numsectors;
        auto const at = NNB_TrainHistory(s.sectnum, s.xy, false);
        NNB_RewindRecord(&history, p, movefifoplc, at.x, at.y, s.z, s.sectnum, alive, 1024);
    }
}

// A local prediction plays one step per tick. The match plays the
// launch and then several catch-up steps in a single tick. Feed each
// predicted guidance event the target poses of the corresponding step.
int Net_RewindPredictedMissile(int i, net_rewound_t *out, bool moving)
{
    auto const &a = NNB_Ahead();
    int const me = myconnectindex;
    if (g_nnbAhead != 1 || sprite[i].owner != g_player[me].ps->i || !(NNB_ZpShown() & NNB_ZPF_PROJECTILES)
        || VM_HaveEvent(EVENT_WORLD))  // no catch-up in A_ProjectileCatchUp
        return 0;
    if (!NNB_AheadMade(a, i))
    {
        if (a.held[i] < 0)
            return 0;
        // The match already advanced this shot. Stay on that timeline
        // and use the players' post-input poses for the current tick.
        Net_RewindRecord();
        return Net_RewindOthersAt(me, movefifoplc, out, true);
    }
    int32_t const launch = a.born[i];
    if (a.firedAt[i].match || a.firedAt[i].run != a.runId || launch < a.runFrom || launch >= g_player[me].movefifoend)
        return 0;
    // Net_AheadInput strips the match fields from the simulation. The
    // original local input still tells us which view aimed this shot.
    int const age = Net_RewindAge(inputfifo[launch & (MOVEFIFOSIZ - 1)][me]);
    int const steps = NNB_FfSteps(age, REALGAMETICSPERSEC);
    int const step = movefifoplc - 1 - launch;
    if (!age || step < 0 || (moving && !step))
        return 0;
    // At launch the normal move precedes target acquisition. After
    // catch-up the host has already moved the players for each tick.
    int32_t const targetTick = !step ? launch - age :
        step <= steps ? NNB_FfStepTick(launch, steps, step) : launch + step - steps + 1;
    return Net_RewindOthersAt(me, targetTick, out, true);
}

// Player <playerNum> shoots: the others go where it saw them. Returns how
// many were moved, listed in <out> for Net_RewindBack.
int Net_RewindOthers(int playerNum, net_rewound_t *out, bool guidance)
{
    if (ud.multimode < 2 || oldnet_predicting || (unsigned)playerNum >= MAXPLAYERS)
        return 0;
    uint32_t const age = Net_RewindAge(*g_player[playerNum].inputBits);
    if (!age)
        return 0;
    // The tick being run is movefifoplc-1 (it is counted at its start).
    return Net_RewindOthersAt(playerNum, movefifoplc - 1 - (int32_t)age, out, guidance);
}

// After the last received input Net_AheadInput supplies zeroes. A player
// strafing at full speed then appears to brake just as the missile turns.
// For the local missile only, continue a steady walk within the predictor's
// carry limit. Let the game handle changes of sector, height and direction.
static vec2_t Net_MissileTargetXY(int q, nnb_rewindat_t const &at, vec2_t fallback)
{
    int32_t const last = max<int32_t>(NNB_Ahead().runFrom, g_player[q].movefifoend);
    if (at.tick <= last || NNB_TrainInSector(at.sect) >= 0)
        return fallback;
    auto const *base = NNB_RewindAt(&g_missileView, q, last);
    auto const *prev = NNB_RewindAt(&g_missileView, q, last - 1);
    auto const *older = NNB_RewindAt(&g_missileView, q, last - 2);
    if (!base || !prev || !older || base->sect != at.sect || prev->sect != at.sect || older->sect != at.sect)
        return fallback;
    int const dx = base->x - prev->x, dy = base->y - prev->y;
    if ((!dx && !dy) || abs(dx - (prev->x - older->x)) > 16 || abs(dy - (prev->y - older->y)) > 16)
        return fallback;
    int const steps = min<int32_t>(at.tick - last, NNB_AHEAD_CARRY);
    vec2_t const p = { base->x + steps * dx, base->y + steps * dy };
    int const z = at.z - ZOFFSET2;
    if (inside(p.x, p.y, at.sect) != 1 || z <= getceilzofslope(at.sect, p.x, p.y) || z >= getflorzofslope(at.sect, p.x, p.y)
        || !cansee(base->x, base->y, base->z - ZOFFSET2, at.sect, p.x, p.y, z, at.sect))
        return fallback;
    return p;
}

// The same, to where they stood at the start of <tick>.
int Net_RewindOthersAt(int playerNum, int32_t tick, net_rewound_t *out, bool guidance)
{
    if (ud.multimode < 2 || oldnet_predicting || (g_nnbAhead && !guidance) || (unsigned)playerNum >= MAXPLAYERS)
        return 0;
    auto const &history = g_nnbAhead ? g_missileView : g_dukeRewind;
    int n = 0;
    for (int ALL_PLAYERS(q))
    {
        if (q == playerNum)
            continue;
        int const i = g_player[q].ps->i;
        auto const at = NNB_RewindAt(&history, q, tick);
        if (!at || (unsigned)i >= MAXSPRITES || sprite[i].statnum == MAXSTATUS || sprite[i].extra <= 0
            || (unsigned)at->sect >= (unsigned)numsectors)
            continue;
        out[n].spr = (int16_t)i;
        out[n].sect = sprite[i].sectnum;
        out[n].pos = sprite[i].xyz;
        out[n].player = guidance ? q : -1;
        if (guidance)
        {
            // Duke64 tests the sprite's position but aims at player[].posz.
            auto &z = g_player[q].ps->pos.z;
            out[n].eyeZ = z;
            z += at->z - sprite[i].z;
        }
        n++;
        auto const xy = NNB_TrainHistory(at->sect, { at->x, at->y }, true);
        sprite[i].xy = g_nnbAhead ? Net_MissileTargetXY(q, *at, xy) : xy;
        sprite[i].z = at->z;
        if (at->sect != sprite[i].sectnum)
            changespritesect(i, at->sect);
    }
    return n;
}

void Net_RewindBack(net_rewound_t const *list, int n)
{
    for (int k = n - 1; k >= 0; k--)
    {
        int const i = list[k].spr;
        if (list[k].player >= 0)
            g_player[list[k].player].ps->pos.z = list[k].eyeZ;
        sprite[i].xyz = list[k].pos;
        if (sprite[i].sectnum != list[k].sect)
            changespritesect(i, list[k].sect);
    }
}

// The host already accounts for held triggers with stand-ins. Only carry
// the edge. A late second sample of a click can arrive after the weapon is
// ready again, together with the release, and must not fire it again.
static void Net_AsyncCarry(int32_t slot, input_t &carry, input_t const &late, int32_t tick)
{
    NNB_AsyncCarryLate(&g_asyncBase[slot], tick, NNB_ASYNC_OWED_N, late, Net_Owed{});
    uint32_t const pressed = g_asyncBase[slot].pressedFire;
    uint32_t bits = (late.bits & ~BIT(SK_FIRE)) | (pressed & BIT(SK_FIRE));
    if (carry.bits & SK_WEAPON_MASK)
        bits &= ~SK_WEAPON_MASK;
    carry.bits |= bits;
    carry.extbits |= (late.extbits & ~(EXTBIT_REWIND_MASK | EXTBIT_ZPMATCH_MASK | EXTBIT_TRAIN_MASK | EXTBIT_ALTFIRE))
                   | (pressed & EXTBIT_ALTFIRE);
}

static void Net_AsyncTakeCarry(int slot, input_t &in, input_t &carry)
{
    NNB_AsyncTakeCarry(&g_asyncBase[slot], NNB_ASYNC_OWED_N, in, Net_Owed{});
    uint32_t bits = carry.bits;
    if (in.bits & SK_WEAPON_MASK)
        bits &= ~SK_WEAPON_MASK;
    in.bits |= bits;
    in.extbits |= carry.extbits;
    carry = {};
}

// Missing input retains the game's held movement and buttons. The shared
// stand-in records any extrapolated turn before late input is applied.
static void Net_AsyncStandIn(int32_t slot, input_t &in, int32_t tick)
{
    if (NNB_AsyncStandInHolds(&g_asyncIn[slot]))
    {
        in = g_asyncInLast[slot];
        auto const released = NNB_AsyncUnheldFire(g_asyncBase[slot], g_asyncIn[slot].missing);
        in.bits &= ~(released & BIT(SK_FIRE));
        in.extbits &= ~(released & EXTBIT_ALTFIRE);
        in.q16avel = in.q16horz = 0;
    }
    else
        in = {};
    NNB_AsyncStandInMade(&g_asyncBase[slot], tick, NNB_ASYNC_OWED_N, in, Net_Owed{}, 2, g_asyncIn[slot].missing);
    Net_AsyncTakeCarry(slot, in, g_asyncInCarry[slot]);
    Net_RewindBound(slot, in);
}

// Async host: a player's input came. It fills its own tick if that is still
// to be sent (inputs come in order, so that is the player's next row), and
// is otherwise carried into the next one.
static void Net_StreamHeard(int slot, bool newcomer);
static void Net_AsyncReceive(int32_t slot, input_t const &in)
{
    Net_StreamHeard(slot, false);   // (the state stream: a newcomer is in)
    NNB_AsyncObserveInput(&g_asyncBase[slot], g_asyncIn[slot].next, in, Net_Owed{},
                          (in.bits & BIT(SK_FIRE)) | (in.extbits & EXTBIT_ALTFIRE));
    g_asyncInLast[slot] = in;
    int32_t const n = NNB_AsyncArrived(&g_asyncIn[slot], movefifosendplc);
    g_dukeRewindLead[slot] = n - movefifosendplc;
    if (n < g_player[slot].movefifoend)
    {
        g_asyncIn[slot].late++;
        Net_AsyncCarry(slot, g_asyncInCarry[slot], in, n);
        return;
    }
    input_t &row = inputfifo[g_player[slot].movefifoend & (MOVEFIFOSIZ - 1)][slot];
    row = in;
    Net_AsyncTakeCarry(slot, row, g_asyncInCarry[slot]);
    Net_RewindBound(slot, row);
    g_player[slot].movefifoend++;
}

// <tick>: the tick whose inputs these are (nsyn's row).
static void Net_GetPlayerInputFromPacket(nnb_reader_t *r, int playerNum, input_t* osyn, input_t* nsyn, int32_t tick)
{
    // Our own input, back from the host. Lockstep: the same as ours (the host
    // never changes it), already in our fifo. Async: what the match used for
    // the tick (a stand-in when ours came late); it replaces the input we put
    // there and predicted with. Our own count of inputs (movefifoend) stays
    // ours: it numbers the inputs we send.
    if (playerNum == myconnectindex)
    {
        input_t n;
        Net_ReadInput(r, osyn[playerNum], n);
        if (g_netAsyncMode)
        {
            // What it lacks of our turning (a stand-in) goes into our next
            // input, as the host puts it into our next tick.
            // (Not the host's count: when it plays, its input came first and
            // that count went on already.)
            int32_t const mine = g_player[myconnectindex].movefifoend;
            if (tick < mine && (((nsyn[playerNum].bits & ~n.bits) & BIT(SK_FIRE)) ||
                                ((nsyn[playerNum].extbits & ~n.extbits) & EXTBIT_ALTFIRE)))
                Net_PostponeTrigger(tick);
            if (n.bits & BIT(SK_FIRE))
            {
                bool const first = NNB_FireAccepted(NNB_FireFeedback(), tick);
                // The local weapon may still be busy when the player
                // clicks. Preserve the host's firing edge through a short
                // catch-up even if there was no immediate preview.
                if (g_nnbZeroPing && (first || !(osyn[playerNum].bits & BIT(SK_FIRE))))
                    NNB_Zp().effects.trigger = tick;
            }
            NNB_AsyncOwedHostRow(&g_asyncOwed, NNB_ASYNC_OWED_N, tick < mine ? &nsyn[playerNum] : nullptr, n,
                                 tick + 1 < mine ? &inputfifo[(tick + 1) & (MOVEFIFOSIZ - 1)][playerNum] : nullptr, Net_Owed{});
            nsyn[playerNum] = n;
        }
        return;
    }

    Net_ReadInput(r, osyn[playerNum], nsyn[playerNum]);
    g_player[playerNum].movefifoend++;

    if (TEST_SYNC_KEY(nsyn[playerNum].bits, SK_GAMEQUIT) &&
        (playerNum == connecthead) && 
        (playerNum != myconnectindex))
    {
        G_GameExit("Host has terminated the game.");
    }
}

// Count connected players that are NOT in the stalled set - the electorate
// that can vote a laggard out.
static int32_t Net_CountVoters(uint16_t stalledMask)
{
    int32_t n = 0;
    for (int32_t i = 0; i < numplayers; i++)
        if (g_player[i].connected && !((stalledMask >> i) & 1) && i != myconnectindex)
            n++;
    return n;
}

static void Net_BroadcastLagState(void)
{
    nnb_writer_t w = NNB_Writer(packbuf, sizeof(packbuf));
    NNB_Put8(&w, PACKET_TYPE_LAG_NOTIFY);
    NNB_Put16(&w, lagStalledMask);
    NNB_Put16(&w, (uint16_t)g_netLagSecsLeft);
    NNB_Put16(&w, lagDropVoteMask);
    for (int32_t i = 0; i < numplayers; i++)
        if (i != myconnectindex && g_player[i].connected)
            mmulti_sendpacket(i, (unsigned char *)packbuf, w.len);

    g_netLagActive = 1;
    g_netLagMask = lagStalledMask;
    g_netLagVoteMask = lagDropVoteMask;
}

// Master: close the countdown, and tell the players if it was open.
static void Net_LagClear(void)
{
    bool const wasOpen = lagWaitActive;
    lagWaitActive = 0;
    lagStalledMask = 0;
    lagDropVoteMask = 0;
    g_netLagActive = 0;
    g_netLagMask = 0;
    if (!wasOpen)
        return;
    nnb_writer_t w = NNB_Writer(packbuf, sizeof(packbuf));
    NNB_Put8(&w, PACKET_TYPE_LAG_CLEAR);
    for (int32_t i = 0; i < numplayers; i++)
        if (i != myconnectindex && g_player[i].connected)
            mmulti_sendpacket(i, (unsigned char *)packbuf, w.len);
}

// Master: whether the stalled players hold anyone up: the host's own player
// (unless the host only watches), another player, or a newcomer that answered
// and waits to come in. A player alone on a dedicated server holds up no one,
// and dropping it would gain nothing; a player that is gone is let go after
// NET_CLIENT_TIMEOUT_MS of silence all the same (Net_MasterCheckTimeouts).
static bool Net_LagHoldsSomeoneUp(uint16_t stalledMask)
{
    if (!g_netServerDedicated && !((stalledMask >> myconnectindex) & 1))
        return true;
    if (Net_CountVoters(stalledMask) > 0)
        return true;
    return lateJoinPending >= 0 && lateJoinJoinerReady;
}

// Master, every frame (from the main loop, independent of the simulation
// clock): detect a lockstep stall, run the WC3-style countdown dialog, and
// drop a laggard on timeout or majority vote so the game never hangs.
void Net_LagUpdate(void)
{
    if (g_netAsyncMode || myconnectindex != connecthead || numplayers < 2)
        return;

    if (!(ud.gm & MODE_GAME) || ud.recstat == 2 || g_lateJoinFreeze)
        return;

    uint32_t const now = timerGetTicks();

    // Track when the broadcast tick last advanced; a stall only counts once
    // the master has been unable to progress for a short grace period, so
    // ordinary network jitter never flickers the dialog.
    static int32_t lastSendPlc = -1;
    static uint32_t lastAdvanceTime;
    if (movefifosendplc != lastSendPlc)
    {
        lastSendPlc = movefifosendplc;
        lastAdvanceTime = now;
    }

    // Are we waiting on anyone for the tick we're trying to broadcast?
    int i;
    uint16_t stalled = 0;
    TRAVERSE_CONNECT(i)
        if (i != myconnectindex && g_player[i].movefifoend <= movefifosendplc)
            stalled |= (1 << i);

    if (stalled && !lagWaitActive && (now - lastAdvanceTime) < 500)
        return;  // Within the grace period; not a real stall yet.

    // Nobody to wait for, or nobody held up by the wait: no countdown. (It
    // dropped a player alone on Vienna's Ion Fury server, "You were removed
    // from the game", for keeping no one waiting.)
    if (!stalled || !Net_LagHoldsSomeoneUp(stalled))
    {
        Net_LagClear();
        return;
    }

    if (!lagWaitActive)
    {
        int32_t secs = LAGWAIT_COUNTDOWN_SEC;
        char const *e = getenv("NETDUKE_LAGSECS");  // test override
        if (e) secs = atoi(e);

        lagWaitActive = 1;
        lagDropVoteMask = 0;
        lagWaitDeadline = now + (uint32_t)secs * 1000u;
        lagLookStart = now;
        lagLookTick = movefifosendplc;
        LOG_F(INFO, "Lockstep stall: waiting for player(s) mask 0x%x, %d second countdown", stalled, secs);
    }
    else if (now - lagLookStart >= LAGWAIT_LOOK_MS)
    {
        // Did the match move on meanwhile? A player whose input comes late or
        // in bursts (a slow phone, a busy connection, a page the browser runs
        // less often) is the one the host waits for at nearly every look,
        // although the match goes on; the countdown only closed at a moment
        // when nobody was waited for, so it could run out on a match that
        // never stopped. At a third of the game's speed or more, the player
        // keeps up: the countdown closes, and opens anew from the top at the
        // next real stop.
        int32_t const ran = movefifosendplc - lagLookTick;
        uint32_t const looked = now - lagLookStart;
        if ((int64_t)ran * 1000 * 3 >= (int64_t)looked * REALGAMETICSPERSEC)
        {
            LOG_F(INFO, "Lockstep stall over: the match ran %d ticks in %u ms", ran, looked);
            Net_LagClear();
            return;
        }
        lagLookStart = now;
        lagLookTick = movefifosendplc;
    }

    lagStalledMask = stalled;
    g_netLagSecsLeft = max(0, (int32_t)(lagWaitDeadline - now) / 1000);

    // Tally votes; drop on timeout or majority of eligible (non-stalled) voters.
    int32_t const voters = Net_CountVoters(lagStalledMask);
    int32_t votes = 0;
    for (int32_t v = 0; v < numplayers; v++)
        if ((lagDropVoteMask >> v) & 1)
            votes++;
    bool const timedOut = (int32_t)(lagWaitDeadline - now) <= 0;

    if (timedOut || (voters > 0 && votes * 2 >= voters))
    {
        for (int32_t i = 0; i < numplayers; i++)
            if ((lagStalledMask >> i) & 1)
            {
                Net_DropLaggard(i);
                return;  // Handle one per frame; a second laggard re-opens next frame.
            }
    }

    // Refresh the shared dialog roughly twice a second.
    static uint32_t lastBroadcast;
    if (now - lastBroadcast >= 400)
    {
        lastBroadcast = now;
        Net_BroadcastLagState();
    }
}

// Master: schedule a player's removal. Freeze input and fill the target's
// pending ticks; the actual removal happens once every machine has drained to
// the same tick (Net_MasterCheckDrop), matching the late-join discipline so
// the roster change lands on one identical tick everywhere.
// More than one player can leave before the next game tick. Host
// requests and received departures each retain their reliable order.
struct PendingKick { int32_t slot; char reason[32]; };
struct PendingDrop { int32_t slot, tick; uint16_t mask; bool beforeJoin; };
static std::deque<PendingKick> g_pendingKicks;
static std::deque<PendingDrop> g_pendingDrops;
static int32_t Net_LateJoinDrop(uint16_t remaining);

static bool Net_RemovalPending(int32_t slot)
{
    for (auto const &kick : g_pendingKicks)
        if (kick.slot == slot)
            return true;
    return false;
}

// Master: when the last packet came from each slot, for detecting a client
// that left ungracefully (crash/close/network loss) so its slot can be freed
// for someone to rejoin. Not watched until heard from this session
// (glue/nnblatejoin.h).
static nnb_silence_t g_slotHeard;
#define NET_CLIENT_TIMEOUT_MS 5000
#define NET_INPUT_LEAD_MAX 30   // ticks (one second): see Net_HandleInput

// ---- Score persistence across reconnects (master, keyed by client GUID) ----

void Net_ClearScoreArchive(void)
{
    Bmemset(g_scoreArchive, 0, sizeof(g_scoreArchive));
}

// Master: stash a departing player's score so the same identity can reclaim it
// if they rejoin this match.
static void Net_ArchiveScore(int32_t slot)
{
    if (myconnectindex != connecthead || (unsigned)slot >= MAXPLAYERS || !g_player[slot].ps)
        return;
    if (!g_playerGuid[slot][0])
        return;  // no identity to key on; nothing to restore later

    uint32_t const ip = (uint32_t)mmulti_getslotip(slot);

    int32_t idx = -1, freeIdx = -1;
    for (int32_t i = 0; i < MAXSCOREARCHIVE; i++)
    {
        if (!g_scoreArchive[i].used) { if (freeIdx < 0) freeIdx = i; continue; }
        if (g_scoreArchive[i].ip == ip && !Bstrcmp(g_scoreArchive[i].guid, g_playerGuid[slot])) { idx = i; break; }
    }
    if (idx < 0)
    {
        if (freeIdx < 0)
        {
            // Archive full (>32 distinct identities churned this match) and this
            // one isn't already stored: drop it rather than clobbering another
            // player's saved score at a fixed index.
            LOG_F(WARNING, "Score archive full; not saving score for slot %d", slot);
            return;
        }
        idx = freeIdx;
    }

    g_scoreArchive[idx].used = true;
    Bstrncpyz(g_scoreArchive[idx].guid, g_playerGuid[slot], NET_GUID_LEN);
    g_scoreArchive[idx].ip = ip;
    g_scoreArchive[idx].frag = g_player[slot].ps->frag;
    g_scoreArchive[idx].fraggedself = g_player[slot].ps->fraggedself;
    g_scoreArchive[idx].deaths = g_player[slot].ps->deaths;
}

// Master: decide what score a rejoining slot should get, per the identity rules:
// exactly one archived entry for this GUID -> restore it; several entries for the
// GUID -> disambiguate by IP and restore only if exactly one GUID+IP match;
// otherwise (ambiguous, or no match, or the match already ended so the archive
// was cleared) -> start fresh at zero. Result goes into g_lateJoinRestore*.
static bool Net_ComputeRestoreScore(int32_t slot)
{
    g_lateJoinRestoreFrag = g_lateJoinRestoreFraggedself = g_lateJoinRestoreDeaths = 0;

    if (myconnectindex != connecthead || (unsigned)slot >= MAXPLAYERS || !g_playerGuid[slot][0])
        return false;

    uint32_t const ip = (uint32_t)mmulti_getslotip(slot);

    int32_t byGuid = 0, byGuidIp = 0, guidIdx = -1, guidIpIdx = -1;
    for (int32_t i = 0; i < MAXSCOREARCHIVE; i++)
    {
        if (!g_scoreArchive[i].used || Bstrcmp(g_scoreArchive[i].guid, g_playerGuid[slot]))
            continue;
        byGuid++; guidIdx = i;
        if (g_scoreArchive[i].ip == ip) { byGuidIp++; guidIpIdx = i; }
    }

    int32_t pick = -1;
    if (byGuid == 1)
        pick = guidIdx;                 // unique identity -> restore
    else if (byGuid > 1 && byGuidIp == 1)
        pick = guidIpIdx;               // ambiguous GUID, but IP breaks the tie
    // else: ambiguous even with IP, or no entry -> leave at zero (fresh)

    if (pick < 0)
        return false;

    g_lateJoinRestoreFrag        = g_scoreArchive[pick].frag;
    g_lateJoinRestoreFraggedself = g_scoreArchive[pick].fraggedself;
    g_lateJoinRestoreDeaths      = g_scoreArchive[pick].deaths;
    g_scoreArchive[pick].used    = false;  // consumed
    LOG_F(INFO, "Restoring score (%d frags) for rejoining player in slot %d.", g_lateJoinRestoreFrag, slot);
    return true;
}

// Every machine: apply the master's chosen restore score to a just-spawned
// joiner. With no restore this simply confirms the fresh zero the spawn set.
static void Net_ApplyRestoreScore(int32_t slot)
{
    if ((unsigned)slot >= MAXPLAYERS || !g_player[slot].ps)
        return;
    g_player[slot].ps->frag        = g_lateJoinRestoreFrag;
    g_player[slot].ps->fraggedself = g_lateJoinRestoreFraggedself;
    g_player[slot].ps->deaths      = g_lateJoinRestoreDeaths;
}

// Master, each frame: a slot that just late-joined has its GUID a moment later
// (its name packet only flushes once it is fully in the game). Once we have it,
// decide the reconnect score restore and broadcast it so every scoreboard
// matches, then stop waiting on that slot.
void Net_MasterCheckRestore(void)
{
    if (myconnectindex != connecthead)
        return;

    for (int32_t slot = 0; slot < numplayers; slot++)
    {
        if (!g_slotAwaitingRestore[slot])
            continue;
        if (!g_player[slot].connected)      // gave up / left before we could
        {
            g_slotAwaitingRestore[slot] = false;
            continue;
        }
        if (!g_playerGuid[slot][0])
            continue;                        // GUID not here yet; wait

        g_slotAwaitingRestore[slot] = false;

        // Only touch the score when we actually matched an archived identity.
        // Broadcasting a zero "restore" for a fresh joiner would wipe any frags
        // it earned in the brief window between spawning and its GUID arriving.
        if (!Net_ComputeRestoreScore(slot))  // fills g_lateJoinRestore* on a match
            continue;
        Net_ApplyRestoreScore(slot);         // apply locally

        // Tell everyone so their scoreboards agree.
        nnb_writer_t w = NNB_Writer(packbuf, sizeof(packbuf));
        NNB_Put8(&w, PACKET_TYPE_RESTORE_SCORE);
        NNB_Put8(&w, slot);
        NNB_Put32(&w, g_lateJoinRestoreFrag);
        NNB_Put32(&w, g_lateJoinRestoreFraggedself);
        NNB_Put32(&w, g_lateJoinRestoreDeaths);
        for (int32_t i = 0; i < numplayers; i++)
            if (i != myconnectindex && g_player[i].connected)
                mmulti_sendpacket(i, (unsigned char *)packbuf, w.len);
    }
}

static void Net_ScheduleRemove(int32_t slot, const char *reasonQuote)
{
    if ((unsigned)slot >= MAXPLAYERS || slot == connecthead || !g_player[slot].connected || Net_RemovalPending(slot))
        return;
    Net_ArchiveScore(slot);

    while (g_player[slot].movefifoend <= movefifosendplc)
    {
        int32_t const e = g_player[slot].movefifoend;
        inputfifo[e & (MOVEFIFOSIZ-1)][slot] = inputfifo[(e-1) & (MOVEFIFOSIZ-1)][slot];
        g_player[slot].movefifoend++;
    }

    PendingKick kick{slot, {}};
    Bstrncpyz(kick.reason, reasonQuote, sizeof(kick.reason));
    g_pendingKicks.push_back(kick);
    g_lateJoinFreeze = 1;  // pause the master's input flow while we drain
}

// The message for a player the host removed, from the host's reason (the
// quote the others see after the player's name; empty from an older host).
static const char *Net_RemovedWhy(const char *reason)
{
    static char msg[160];
    char const *why = nullptr;
    if (!Bstrcmp(reason, "dropped (lag)"))
        why = "the match waited 30 seconds for your game to go on";
    else if (!Bstrcmp(reason, "timed out"))
        why = "the server heard nothing from your game for 5 seconds";
    else if (!Bstrcmp(reason, "was kicked"))
        why = "the server's operator removed you";
    else if (!Bstrcmp(reason, "was banned"))
        why = "the server's operator banned you";
    if (why)
        Bsnprintf(msg, sizeof(msg), "You were removed from the game: %s.", why);
    else if (reason[0])
        Bsnprintf(msg, sizeof(msg), "You were removed from the game (%s).", reason);
    else
        Bstrncpyz(msg, "You were removed from the game.", sizeof(msg));
    return msg;
}

static void Net_ApplyRemoval(int32_t slot, const char *reasonQuote)
{
    if ((unsigned)slot >= MAXPLAYERS || slot == connecthead)
        return;
    g_player[slot].connected = 0;
    Net_RebuildConnectList();
    if (screenpeek == slot)
        screenpeek = myconnectindex;
    P_RemovePlayerSprite(slot);
    if (!reasonQuote)
        return;
    Bsprintf(buf, "%s^00 %s", g_player[slot].user_name, reasonQuote);
    G_AddUserQuote(buf);
}

// Drain the already published inputs, then stamp the next departure
// with the tick every machine will remove that actor on.
void Net_MasterCheckDrop(void)
{
    if (myconnectindex != connecthead || g_pendingKicks.empty() || movefifoplc < movefifosendplc)
        return;

    auto const kick = g_pendingKicks.front();
    g_pendingKicks.pop_front();
    int32_t const slot = kick.slot;
    // Everyone removes the player right before simulating this tick, so the
    // roster change lands identically without needing a ready barrier.
    int32_t const dropTick = movefifosendplc;

    uint16_t const remaining = Net_ConnectedMask() & ~(1u << slot);
    int32_t const joiner = Net_LateJoinDrop(remaining);
    auto sendDrop = [&](int32_t to, uint16_t mask)
    {
        nnb_writer_t w = NNB_Writer(packbuf, sizeof(packbuf));
        NNB_Put8(&w, PACKET_TYPE_DROP_PLAYER);
        NNB_Put8(&w, slot);
        NNB_Put16(&w, mask);
        NNB_Put32(&w, dropTick);
        // Players of 1.0.32 and before read the fields above only.
        NNB_PutText(&w, kick.reason, sizeof(kick.reason));
        mmulti_sendpacket(to, (unsigned char *)packbuf, w.len);
    };
    for (int32_t i = 0; i < numplayers; i++)
        if (i != myconnectindex && g_player[i].connected)
            sendDrop(i, remaining);
    // Older clients drain the queue only after GO. Include the reserved
    // slot in their copy so they cannot remove themselves on the first tick.
    if (joiner >= 0)
        sendDrop(joiner, remaining | (1u << joiner));

    Net_ApplyRemoval(slot, kick.reason);
    mmulti_dropslot(slot);

    g_lateJoinFreeze = !g_pendingKicks.empty();
}

// Master, each frame: drop a client we've stopped hearing from entirely
// (ungraceful leave - crash, window closed, network dropped). This uses real
// time, so it fires in async mode (which never stalls and has no lag dialog)
// and also cuts short a lockstep stall once a peer is clearly gone, rather than
// waiting out the full lag vote. Dropping frees the slot so someone can rejoin.
// Host: periodically publish this server's details to the masterserver, so it
// shows up in the in-game lobby. Cheap and rate-limited inside the pulse.
void Net_HostAdvertise(void)
{
    if (myconnectindex != connecthead || !Masterserver_IsAdvertising())
        return;

    // Register (once) the callback that opens a NAT hole toward a waiting client
    // by firing a marker packet from our game socket.
    static int punchFnRegistered = 0;
    if (!punchFnRegistered)
    {
        Masterserver_SetPunchFn(mmulti_punchto_str);
        punchFnRegistered = 1;
    }

    // Service NAT-punch requests the masterserver forwards to us (opens a hole
    // toward each waiting client via mmulti_punchto_str). Do this even between
    // levels, before the MODE_GAME gate below.
    Masterserver_HostPump();

    if (!(ud.gm & MODE_GAME))
        return;

    char map[24];
    if (boardfilename[0])
    {
        char const *slash = Bstrrchr(boardfilename, '/');
        Bstrncpyz(map, slash ? slash + 1 : boardfilename, sizeof(map));
    }
    else
        Bsnprintf(map, sizeof(map), "E%dL%d", ud.volume_number + 1, ud.level_number + 1);

    char const *name = g_player[connecthead].user_name;
    int32_t const dedic = g_netServerDedicated ? 1 : 0;

    // Who is in the match now, and how many it has room for. In a match that
    // can be joined while it runs, numplayers is the number of slots, so the
    // players present are counted from the connect list. A dedicated host takes
    // a slot but does not play.
    int32_t const present = NNB_PlayersPresent(connecthead, connectpoint2, dedic);

    Masterserver_SetGame(Net_LobbyGameName());
    Net_SetLobbyInfo();
    NNB_SetLobbyRoster(Masterserver_SetInfo, connecthead, connectpoint2, dedic,
                       [](int i) { return g_player[i].user_name; });
    Masterserver_AdvertisePulse(name && name[0] ? name : "NNBuild server",
                                mmulti_getport(), present,
                                NNB_PlayableSlots(numplayers, dedic), map);
}

void Net_MasterCheckTimeouts(void)
{
    if (myconnectindex != connecthead || numplayers < 2)
        return;
    if (!(ud.gm & MODE_GAME) || ud.recstat == 2)
        return;

    uint32_t const now = timerGetTicks();

    // The host's own stalls (a slow first frame, loading textures, the window
    // being dragged) are not the players' silence: their packets wait unread
    // meanwhile. Move every player's last-heard time on by the stall, so only
    // silence while the host was running counts. Measured on every frame,
    // also those that check nothing below: the time a newcomer took to come
    // in was taken for a stall of the host's, and excused everyone's silence.
    static uint32_t lastCheck;
    if (lastCheck && now - lastCheck > 1000)
    {
        LOG_F(INFO, "Host stalled for %u ms; not counted as the players' silence.", now - lastCheck);
        NNB_SilenceExcuse(&g_slotHeard, now - lastCheck, now);
    }
    lastCheck = now;

    // A removal under way, or the match stopped for a newcomer to come in:
    // the roster is changing. While a newcomer only gets ready, the players
    // in the match are watched as ever (a newcomer that kept connecting and
    // going away left them unwatched for minutes).
    if (!g_pendingKicks.empty() || g_lateJoinFreeze)
        return;

    for (int32_t i = 0; i < numplayers; i++)
    {
        if (i == myconnectindex || !g_player[i].connected || nnbots::controls(i))
            continue;
        // A player in a web browser whose connection has ended (the tab was
        // closed, say) is let go at once, like a native player who quits.
        if (mmulti_slotgone(i))
        {
            LOG_F(INFO, "Player %d (%s) closed the connection; dropping.", i, g_player[i].user_name);
            NNB_SilenceForget(&g_slotHeard, i);
            Net_ScheduleRemove(i, "left");
            return;
        }
        // 0: haven't heard from this slot yet this session.
        uint32_t const silent = NNB_SilenceFor(&g_slotHeard, i, now);
        if (silent > NET_CLIENT_TIMEOUT_MS)
        {
            LOG_F(INFO, "Player %d (%s) timed out (%u ms silent); dropping.",
                  i, g_player[i].user_name, silent);
            NNB_SilenceForget(&g_slotHeard, i);
            Net_ScheduleRemove(i, "timed out");
            return;
        }
    }
}

// Several reliable departures may arrive together on a slow client.
// Apply all those due before checking whose input the next tick needs.
// A new board interrupts the old tick sequence, so finish the old roster
// before the new player starts are allocated.
enum class DropPhase { Playing, CatchingUp, ChangingLevel };

static void Net_ApplyPendingDrops(DropPhase phase)
{
    while (!g_pendingDrops.empty())
    {
        auto const drop = g_pendingDrops.front();
        if (phase != DropPhase::ChangingLevel && movefifoplc < drop.tick)
            break;
        if (phase == DropPhase::CatchingUp && !drop.beforeJoin)
            break;
        g_pendingDrops.pop_front();
        // A join snapshot may include departures from before we arrived.
        // Apply those to the world without replaying old lobby messages.
        bool const announce = !drop.beforeJoin && phase != DropPhase::CatchingUp && g_player[drop.slot].connected;
        Net_ApplyConnectedMask(drop.mask);
        Net_ApplyRemoval(drop.slot, announce ? "left" : nullptr);
        // The snapshot numbered N was written at the end of N-1. Drops
        // run before Net_StreamTick, so taking N now resurrects the actor.
        if (phase == DropPhase::Playing)
            Net_StreamFloor(drop.tick + 1);
    }
}

void Net_PeerCheckDrop(void)
{
    Net_ApplyPendingDrops(DropPhase::Playing);
}

static void Net_DropLaggard(int32_t slot)
{
    LOG_F(INFO, "Dropping lagging player %d (%s)", slot, g_player[slot].user_name);
    Net_ScheduleRemove(slot, "dropped (lag)");
    Net_LagClear();
}

// A non-laggard presses the vote key: tell the master (or, on the master,
// record it directly).
void Net_LagVote(void)
{
    if (!g_netLagActive)
        return;

    if (myconnectindex == connecthead)
    {
        lagDropVoteMask |= (1 << myconnectindex);
    }
    else
    {
        nnb_writer_t w = NNB_Writer(packbuf, sizeof(packbuf));
        NNB_Put8(&w, PACKET_TYPE_LAG_VOTE);
        NNB_Put8(&w, myconnectindex);
        mmulti_sendpacket(connecthead, (unsigned char *)packbuf, w.len);
    }

    g_netLagVoteMask |= (1 << myconnectindex);
}

//////////////////////////////////////////////////////////////////////////////
// Host administration: ban list, kick, ban, and the join/leave notifications.
//////////////////////////////////////////////////////////////////////////////

struct banentry_t { uint32_t ip; char name[32]; };
static banentry_t g_banList[MAXBANS];
static int32_t g_banCount;
static int32_t g_banLoaded;

static void Net_FormatIP(uint32_t ip, char *out, size_t outsize)
{
    Bsnprintf(out, outsize, "%u.%u.%u.%u", ip & 255, (ip >> 8) & 255, (ip >> 16) & 255, (ip >> 24) & 255);
}

static uint32_t Net_ParseIP(const char *s)
{
    // Produce the same little-endian s_addr layout inet_addr() yields (first
    // octet in the low byte), matching how mmulti stores otherip[].
    unsigned a, b, c, d;
    if (sscanf(s, "%u.%u.%u.%u", &a, &b, &c, &d) == 4 && a < 256 && b < 256 && c < 256 && d < 256)
        return a | (b << 8) | (c << 16) | (d << 24);
    return 0;
}

// True for the IPv4 loopback range 127.0.0.0/8 (the first octet is the low
// byte in mmulti's layout). The mmulti transport is IPv4-only, so an IPv6
// loopback (::1) or IPv4-mapped loopback would already appear here as a
// 127.x.x.x address once resolved. We never ban these - banning the host's own
// loopback would lock the operator (and any local clients) out of their server.
static bool Net_IsLoopbackIP(uint32_t ip)
{
    return (ip & 0xFF) == 127;
}

static void Net_LoadBanList(void)
{
    if (g_banLoaded)
        return;
    g_banLoaded = 1;
    g_banCount = 0;

    int32_t fil = kopen4loadfrommod("banlist.txt", 0);
    if (fil == -1)
        return;

    int32_t len = kfilelength(fil);
    char *text = (char *)Xmalloc(len + 1);
    kread(fil, text, len);
    text[len] = 0;
    kclose(fil);

    char *line = strtok(text, "\r\n");
    while (line && g_banCount < MAXBANS)
    {
        while (*line == ' ' || *line == '\t') line++;
        if (*line && *line != '#')
        {
            char ipstr[64] = {0}, name[32] = {0};
            sscanf(line, "%63s %31[^\r\n]", ipstr, name);
            uint32_t ip = Net_ParseIP(ipstr);
            if (ip)
            {
                g_banList[g_banCount].ip = ip;
                Bstrncpyz(g_banList[g_banCount].name, name, sizeof(g_banList[0].name));
                g_banCount++;
            }
        }
        line = strtok(NULL, "\r\n");
    }
    Xfree(text);
    LOG_F(INFO, "Loaded %d ban(s) from banlist.txt", g_banCount);
}

static void Net_SaveBanList(void)
{
    char temp[BMAX_PATH];
    if (g_modDir[0] != '/')
        Bsnprintf(temp, sizeof(temp), "%s/banlist.txt", g_modDir);
    else
        Bstrcpy(temp, "banlist.txt");

    buildvfs_FILE fil = buildvfs_fopen_write(temp);
    if (!fil)
    {
        LOG_F(ERROR, "Couldn't write banlist.txt");
        return;
    }

    char linebuf[128], ipstr[64];
    buildvfs_fputstrptr(fil, "# " APPNAME " ban list - one entry per line: <ip> <name>\n");
    for (int32_t i = 0; i < g_banCount; i++)
    {
        Net_FormatIP(g_banList[i].ip, ipstr, sizeof(ipstr));
        Bsnprintf(linebuf, sizeof(linebuf), "%s %s\n", ipstr, g_banList[i].name);
        buildvfs_fputstrptr(fil, linebuf);
    }
    buildvfs_fclose(fil);
}

// Registered with mmulti; called at the transport handshake.
static int Net_BanCheck(int ip)
{
    if (Net_IsLoopbackIP((uint32_t)ip))
        return 0;  // never lock out localhost, even from a stale ban entry
    Net_LoadBanList();
    for (int32_t i = 0; i < g_banCount; i++)
        if (g_banList[i].ip == (uint32_t)ip)
        {
            char ipstr[64];
            Net_FormatIP((uint32_t)ip, ipstr, sizeof(ipstr));
            LOG_F(INFO, "Refused banned address %s", ipstr);
            Bsprintf(buf, "Refused banned %s", ipstr);
            G_AddUserQuote(buf);
            return 1;
        }
    return 0;
}

// Registered with mmulti; called when a new address begins the handshake.
static void Net_JoinNotify(int ip)
{
    char ipstr[64];
    Net_FormatIP((uint32_t)ip, ipstr, sizeof(ipstr));
    LOG_F(INFO, "%s is attempting to join", ipstr);
    Bsprintf(buf, "%s is joining...", ipstr);
    G_AddUserQuote(buf);
}

// mmulti calls this only for a different ENet peer at the same endpoint.
// A restarted client has none of the files, snapshot chunks or input history
// already sent to its predecessor. Keep the new peer waiting until the host
// retires the old slot, then admit it from the start.
static int Net_ReconnectNotify(int slot)
{
    if (myconnectindex != connecthead || (unsigned)slot >= MAXPLAYERS || !(ud.gm & MODE_GAME))
        return 0;
    if (slot == lateJoinGoSlot)
        return 1;  // GO reached the other players. Integrate first, then remove.
    if (slot == lateJoinPending)
        return mmulti_markgone(slot);  // DukeJoinHost will discard the old transfer.
    if (!g_player[slot].connected)
        return 0;  // not an in-game player; let the normal join handshake proceed

    if (g_pendingKicks.empty() && !g_lateJoinFreeze)
    {
        LOG_F(INFO, "Slot %d re-handshaked while in-game; dropping stale connection to re-admit", slot);
        Net_ScheduleRemove(slot, "reconnecting");
    }
    return 1;
}

void Net_AdminInit(void)
{
    g_pendingKicks.clear();
    g_pendingDrops.clear();
    peerJoins.count = 0;
    Net_LoadBanList();
    mmulti_setcallbacks(Net_BanCheck, Net_JoinNotify, Net_ReconnectNotify);
}

// Resolve a player reference (name or slot number string) to a connected slot,
// or -1. Name match is case-insensitive and may be a prefix.
int32_t Net_ResolvePlayer(const char *ref)
{
    if (ref[0] >= '0' && ref[0] <= '9' && !ref[1 + strspn(ref+1, "0123456789")])
    {
        int32_t s = atoi(ref);
        if ((unsigned)s < (unsigned)numplayers && g_player[s].connected)
            return s;
        return -1;
    }
    size_t const n = strlen(ref);
    for (int32_t i = 0; i < numplayers; i++)
        if (g_player[i].connected && !Bstrncasecmp(g_player[i].user_name, ref, n))
            return i;
    return -1;
}

int32_t Net_KickPlayer(const char *ref)
{
    if (myconnectindex != connecthead || numplayers < 2)
        return -1;
    int32_t slot = Net_ResolvePlayer(ref);
    if (slot < 0 || slot == myconnectindex)
        return -1;

    LOG_F(INFO, "Kicked player %d (%s)", slot, g_player[slot].user_name);
    Net_ScheduleRemove(slot, "was kicked");
    return slot;
}

static void Net_AddBanIP(uint32_t ip, const char *name)
{
    if (!ip)
        return;  // not an IPv4 address; see Net_BanPlayer
    if (Net_IsLoopbackIP(ip))
    {
        LOG_F(WARNING, "Refusing to ban a loopback address (localhost).");
        return;
    }
    Net_LoadBanList();
    for (int32_t i = 0; i < g_banCount; i++)
        if (g_banList[i].ip == ip)
            return;  // already banned
    if (g_banCount >= MAXBANS)
    {
        LOG_F(ERROR, "Ban list is full (%d)", MAXBANS);
        return;
    }
    g_banList[g_banCount].ip = ip;
    Bstrncpyz(g_banList[g_banCount].name, name ? name : "", sizeof(g_banList[0].name));
    g_banCount++;
    Net_SaveBanList();
}

// Ban by connected player (name/slot) or by literal IP string.
int32_t Net_BanPlayer(const char *ref)
{
    if (myconnectindex != connecthead)
        return -1;

    char ipstr[64];
    int32_t slot = Net_ResolvePlayer(ref);

    if (slot >= 0 && slot != myconnectindex)
    {
        uint32_t ip = (uint32_t)mmulti_getslotip(slot);
        if (!ip)
        {
            // The ban list holds IPv4 addresses. An entry of 0 would match
            // every IPv6 player, so do not create one.
            LOG_F(WARNING, "Cannot ban %s: they are connected over IPv6 and the ban list is IPv4 only. Use kick instead.",
                  g_player[slot].user_name);
            return -1;
        }
        if (Net_IsLoopbackIP(ip))
        {
            LOG_F(WARNING, "Refusing to ban %s: they are on localhost.", g_player[slot].user_name);
            return -1;
        }
        Net_FormatIP(ip, ipstr, sizeof(ipstr));
        LOG_F(INFO, "Banned player %d (%s) at %s", slot, g_player[slot].user_name, ipstr);
        Net_AddBanIP(ip, g_player[slot].user_name);
        Net_ScheduleRemove(slot, "was banned");
        return slot;
    }

    // Not a connected player - treat the argument as an IP to blacklist.
    uint32_t ip = Net_ParseIP(ref);
    if (ip)
    {
        if (Net_IsLoopbackIP(ip))
        {
            LOG_F(WARNING, "Refusing to ban a loopback address (localhost).");
            return -1;
        }
        Net_FormatIP(ip, ipstr, sizeof(ipstr));
        Net_AddBanIP(ip, "");
        LOG_F(INFO, "Banned address %s", ipstr);
        return 0;
    }
    return -1;
}

int32_t Net_Unban(const char *ref)
{
    // An empty reference must match nothing: a zero-length name compare returns
    // "equal" against every entry and would wipe the whole ban list at once.
    if (!ref || !ref[0])
        return 0;

    Net_LoadBanList();
    uint32_t ip = Net_ParseIP(ref);
    size_t const n = strlen(ref);
    int32_t removed = 0;

    for (int32_t i = 0; i < g_banCount; )
    {
        bool match = (ip && g_banList[i].ip == ip)
                  || (!ip && g_banList[i].name[0] && !Bstrncasecmp(g_banList[i].name, ref, n));
        if (match)
        {
            g_banList[i] = g_banList[--g_banCount];
            removed++;
        }
        else i++;
    }
    if (removed)
        Net_SaveBanList();
    return removed;
}

void Net_ListBans(void)
{
    Net_LoadBanList();
    OSD_Printf("Ban list (%d):\n", g_banCount);
    char ipstr[64];
    for (int32_t i = 0; i < g_banCount; i++)
    {
        Net_FormatIP(g_banList[i].ip, ipstr, sizeof(ipstr));
        OSD_Printf("  %s %s\n", ipstr, g_banList[i].name);
    }
}

// Limit the packets in flight while streaming over the reliable ring.
// The host's match goes on meanwhile (a newcomer's files).
static void Net_DrainPump(void) { gameHandleEvents(); G_PumpMatchDuringTransfer(); }

bool Net_DrainReliableWindow(int limit)
{
    if (mmulti_drainoutput(limit, 10000, Net_DrainPump))
        return true;
    LOG_F(WARNING, "Reliable output window stalled while streaming; peer not acking - aborting transfer");
    return false;
}

// Dedicated-server status screen, drawn in place of the 3D view. Local only.
void Net_DrawServerScreen(void)
{
    videoClearScreen(0L);

    int y = 20;
    gametext(160, y, "NETDUKE32 DEDICATED SERVER", 14, 2); y += 12;

    if (boardfilename[0])
        Bsprintf(tempbuf, "Map: %s", boardfilename);
    else
        Bsprintf(tempbuf, "Map: E%dL%d", ud.volume_number + 1, ud.level_number + 1);
    gametext(160, y, tempbuf, 0, 2); y += 12;

    Bsprintf(tempbuf, "Players: %d", numplayers - 1);  // minus the server itself
    gametext(160, y, tempbuf, 0, 2); y += 12;

    for (int32_t i = 0; i < numplayers; i++)
    {
        if (!g_player[i].connected || i == myconnectindex)
            continue;
        Bsprintf(tempbuf, "%d: %s", i, g_player[i].user_name);
        gametext(160, y, tempbuf, 0, 2); y += 8;
    }

    y += 8;
    gametext(160, y, "console: kick ban listplayers nextmap", 14, 2);

    videoNextPage();
}

void Net_ListPlayers(void)
{
    char ipstr[64];
    OSD_Printf("Players:\n");
    for (int32_t i = 0; i < numplayers; i++)
    {
        if (!g_player[i].connected || (g_netServerDedicated && i == connecthead))
            continue;
        if (i == myconnectindex)
            Bstrcpy(ipstr, "(this machine)");
        else
        {
            // Full address so IPv6 peers show correctly (getslotip is IPv4-only).
            mmulti_getslotaddrstr(i, ipstr, sizeof(ipstr));
            if (!ipstr[0])
                Net_FormatIP((uint32_t)mmulti_getslotip(i), ipstr, sizeof(ipstr));
        }
        OSD_Printf("  %d: %s  %s%s\n", i, g_player[i].user_name, ipstr,
                   i == connecthead ? "  [host]" : "");
    }
}

// Drawn every frame from G_DrawFrame. While a lockstep stall is open this
// shows the Warcraft 3-style countdown and lets other players vote the
// laggard out with F9.
void Net_DisplayLagDialog(void)
{
    if (!g_netLagActive)
        return;

    int const meLagging = (g_netLagMask >> myconnectindex) & 1;

    int y = 60;
    gametext(160, y, "WAITING FOR PLAYERS", 14, 2); y += 12;

    for (int32_t i = 0; i < numplayers; i++)
    {
        if (!((g_netLagMask >> i) & 1))
            continue;
        Bsprintf(tempbuf, "%s is lagging", g_player[i].user_name);
        gametext(160, y, tempbuf, 14, 2);
        y += 8;
    }

    Bsprintf(tempbuf, "Continuing in %d...", g_netLagSecsLeft);
    gametext(160, y, tempbuf, 14, 2); y += 12;

    if (!meLagging)
    {
        int const voted = (g_netLagVoteMask >> myconnectindex) & 1;
        gametext(160, y, voted ? "Vote to drop cast" : "Press F9 to vote to drop", 14, 2);

        if (!voted && KB_UnBoundKeyPressed(sc_F9))
        {
            KB_ClearKeyDown(sc_F9);
            Net_LagVote();
        }
    }
    else
        gametext(160, y, "Reconnect or you will be dropped", 14, 2);
}

// Renamed from faketimerhandler: the engine's per-tic callback is now a
// dispatcher in gameselect.cpp routing to this (Duke, a no-op) or SW's.
void Duke_faketimerhandler(void) { };

// Host: the players whose inputs the tick being made carries. Those in the
// match, and a newcomer from the tick it comes in at: the host makes that
// tick a little before it runs it, and takes the newcomer in right before
// running it (lateJoinGoNoStop).
static uint32_t Net_TickPlayers(void)
{
    uint32_t players = 0;
    int i;
    TRAVERSE_CONNECT(i)
        players |= 1u << i;
    if (lateJoinGoSlot >= 0 && lateJoinGoNoStop && myconnectindex == connecthead && movefifosendplc >= lateJoinGoTick)
        players |= 1u << lateJoinGoSlot;
    return players;
}

static void Net_SendClientInput(input_t const *made)
{
    nnb_writer_t w = NNB_Writer(packbuf, sizeof(packbuf));
    NNB_Put8(&w, PACKET_TYPE_SLAVE_TO_MASTER);
    NNB_Put16(&w, inputEpoch);

    if (made)
    {
        // Sent as the change from the input we sent before, which the host
        // keeps for us: our fifo's row before may hold its stand-in.
        g_asyncOutPrev = g_asyncOutCur;
        g_asyncOutCur = *made;
        Net_AddPlayerInputToPacket(&w, 0, &g_asyncOutPrev, &g_asyncOutCur);
    }
    else
    {
        auto *osyn = (input_t *)&inputfifo[(g_player[myconnectindex].movefifoend-2)&(MOVEFIFOSIZ-1)][myconnectindex];
        auto *nsyn = (input_t *)&inputfifo[(g_player[myconnectindex].movefifoend-1)&(MOVEFIFOSIZ-1)][myconnectindex];
        Net_AddPlayerInputToPacket(&w, 0, osyn, nsyn);
    }
    Net_AddSyncInfoToPacket(&w);

    mmulti_sendpacket(connecthead, (unsigned char*)packbuf, w.len);
}

bool Net_InputBacklogged(void)
{
    return g_player[myconnectindex].movefifoend - movefifoplc >= NET_INPUT_LEAD_MAX;
}

void Net_HandleInput(int rows)
{
    int i;
    input_t *osyn, *nsyn;

    if (quickExit == 0 && KB_KeyPressed(sc_LeftControl) && KB_KeyPressed(sc_LeftAlt) && KB_KeyPressed(sc_Delete))
    {
        quickExit = 1;
        G_GameExit("Quick Exit.");
    }

    Net_GetPackets();

    // A late-join state transfer is in progress: stop generating and
    // aggregating input so every machine settles on the same tick. A joiner
    // catching up sends nothing until it is in.
    if (g_lateJoinFreeze || g_netLateJoiner == 3)
        return;

    // Async player (glue/nnbasync.h): our input goes into our game at once,
    // where the prediction plays it, and to the host; the host's tick inputs
    // replace it with what the match used.
    bool const asyncPlayer = g_netAsyncMode && numplayers >= 2 && myconnectindex != connecthead;

    if (asyncPlayer)
        NNB_AsyncPlayerCatchUp(&g_asyncOwed, NNB_ASYNC_OWED_N, g_player[myconnectindex].movefifoend, movefifoplc,
                               g_player[connecthead].movefifoend, MOVEFIFOSIZ,
                               [](int32_t t) -> input_t & { return inputfifo[t & (MOVEFIFOSIZ - 1)][myconnectindex]; },
                               [](int32_t, input_t const &in) { Net_SendClientInput(&in); }, Net_Owed{},
                               NNB_AsyncInitialLead(mmulti_slotjoinrtt(connecthead), REALGAMETICSPERSEC), g_asyncClock,
                               { NNB_StreamResumeEpoch(&streamPlayer), PACKET_TYPE_RESUME,
                                 [](uint8_t *msg, int len) { mmulti_sendpacket(connecthead, msg, len); } });

    // How far this machine's input may run ahead of the game. One second is
    // more than any playable ping needs; while the match waits for a player
    // (one who timed out, say), more would only pile up input for the game to
    // work through afterwards before this player sends anything new. It was
    // 100 ticks: Ion Fury, whose ticks cost far more than Duke's, then kept
    // the match waiting on this player for seconds after the drop.
    if (Net_InputBacklogged())
        return;

    // Put our local input into the FIFO to be processed by P_ProcessInput and such.
    // Async: when the host's inputs for this tick are here already (our clock
    // fell behind the host's), they hold what the match used, which stays.
    // Lag compensation (glue/nnbrewind.h): how many ticks old the view is that
    // this input is made in: its number less the ticks this machine has run.
    // (Not in lockstep, whose inputs are not the host's to bound.)
    netInput.extbits &= ~(EXTBIT_REWIND_MASK | EXTBIT_ZPMATCH_MASK);
    if (g_netAsyncMode && numplayers >= 2 && !g_nnbNoLagComp)
        netInput.extbits |= NNB_RewindOwn(g_player[myconnectindex].movefifoend, movefifoplc) << EXTBIT_REWIND_SHIFT;

    if (asyncPlayer)
    {
        unsigned const fire = NNB_AsyncTriggers(g_asyncOwed, rows, (netInput.bits & BIT(SK_FIRE)) |
                                                (netInput.extbits & EXTBIT_ALTFIRE));
        netInput.bits = (netInput.bits & ~BIT(SK_FIRE)) | (fire & BIT(SK_FIRE));
        netInput.extbits = (netInput.extbits & ~EXTBIT_ALTFIRE) | (fire & EXTBIT_ALTFIRE);
        viewtrace_move(g_player[myconnectindex].movefifoend, netInput.fvel, netInput.svel);
        P_PreviewFire(g_player[myconnectindex].movefifoend, netInput);
    }
    nsyn = &inputfifo[g_player[myconnectindex].movefifoend&(MOVEFIFOSIZ-1)][myconnectindex];
    if (!asyncPlayer || g_player[myconnectindex].movefifoend >= g_player[connecthead].movefifoend)
        *nsyn = netInput;
    if (asyncPlayer)
        NNB_AsyncOwedMade(&g_asyncOwed, NNB_ASYNC_OWED_N, nsyn, g_player[myconnectindex].movefifoend < g_player[connecthead].movefifoend, netInput, Net_Owed{});

    g_player[myconnectindex].movefifoend++;

    // Make each command exactly once, before the master assembles the
    // authoritative row. Prediction, playback and clients consume that row.
    if (myconnectindex == connecthead && g_nnbDemoMode != NNB_DEMOMODE_PLAY)
        for (i = 1; i <= nnbots::count; ++i)
        {
            if (!g_player[i].connected || !g_player[i].isBot) continue;
            int const tick = g_player[myconnectindex].movefifoend - 1;
            auto &input = inputfifo[tick & (MOVEFIFOSIZ-1)][i];
            if (nnbround::intermission()) input = {};
            else DukeBot_GetInput(i, &input);
            g_player[i].movefifoend = tick + 1;
        }

    if (numplayers < 2)
        return;

    TRAVERSE_CONNECT(i)
    if (i != myconnectindex)
        NNB_LagNote(&g_lag, i, (g_player[myconnectindex].movefifoend-1)-g_player[i].movefifoend);

    if (NNB_LagUpdateDue(g_player[myconnectindex].movefifoend - 1, TIMERUPDATESIZ))
        NNB_LagUpdate(&g_lag);

    // Master/Slave
    if (myconnectindex != connecthead)   //Slave
    {
        //Fix timers and buffer/jitter value
        if (((g_player[myconnectindex].movefifoend-1)&(TIMERUPDATESIZ-1)) == 0)
        {
            if (!asyncPlayer)
                totalclock -= TICSPERFRAME * NNB_LagClockShift(&g_lag, connecthead);
            NNB_LagClearMins(&g_lag);
        }
        // Async: keep our inputs arriving at the host a little before it
        // sends their ticks: no later (they would miss them), no earlier (that
        // is input lag for nothing). Start adjusting when its report comes.
        if (asyncPlayer)
        {
            // Over a few ticks (timerSlewClock): moved at once, even a
            // quarter of a tick at a time, the predicted view jumped.
            timerSlewClock(TICSPERFRAME * NNB_AsyncClockUpdate(&g_asyncClock, timerClockSlewing()));
        }

        Net_SendClientInput(asyncPlayer ? &netInput : nullptr);
        return;
    }

    while (1)  //Master
    {
        if (g_netAsyncMode)
        {
            // Async (glue/nnbasync.h): never wait for a player. The ticks go
            // at the pace of our own input; a player whose input for a tick
            // is not here gets a stand-in, and its input, when it comes, fills
            // no later tick (Net_AsyncReceive).
            if (g_player[myconnectindex].movefifoend <= movefifosendplc)
                return;

            uint32_t const players = Net_TickPlayers();
            for (i = 0; i < MAXPLAYERS; i++)
                if (players & (1u << i))
                    while (g_player[i].movefifoend <= movefifosendplc)
                    {
                        Net_AsyncStandIn(i, inputfifo[g_player[i].movefifoend & (MOVEFIFOSIZ-1)][i], g_player[i].movefifoend);
                        g_player[i].movefifoend++;
                    }
        }
        else
        {
            // Lockstep: can't advance until every player's input for this tick
            // has arrived. The lag dialog / drop countdown is driven separately
            // from the main loop (Net_LagUpdate) so it keeps running even while
            // the simulation is fully stalled.
            TRAVERSE_CONNECT(i)
            {
                if (g_player[i].movefifoend <= movefifosendplc)
                    return;
            }
        }

        osyn = (input_t *)&inputfifo[(movefifosendplc-1)&(MOVEFIFOSIZ-1)];
        nsyn = (input_t *)&inputfifo[(movefifosendplc)&(MOVEFIFOSIZ-1)];

        //MASTER -> SLAVE packet
        // [type][epoch 2][player count 1], then per player [index 1][lag 1][input].
        uint32_t const players = Net_TickPlayers();
        uint8_t playerCount = 0;
        for (i = 0; i < MAXPLAYERS; i++)
            playerCount += (players >> i) & 1;

        nnb_writer_t w = NNB_Writer(packbuf, sizeof(packbuf));
        NNB_Put8(&w, PACKET_TYPE_MASTER_TO_SLAVE);
        NNB_Put16(&w, inputEpoch);
        NNB_Put8(&w, playerCount);
        for (i = 0; i < MAXPLAYERS; i++)
        {
            if (!(players & (1u << i)))
                continue;
            NNB_Put8(&w, i); // Player Index

            //Fix timers and buffer/jitter value 
            // Async: how early the player's inputs arrive (its lead), for its clock.
            NNB_Put8(&w, (uint8_t)(g_netAsyncMode ? NNB_AsyncLeadByte(&g_asyncIn[i]) : NNB_LagReport(&g_lag, i)));
            if (NNB_AsyncReportDue(movefifosendplc, TIMERUPDATESIZ, g_netAsyncMode))
            {
                // Testing aid: NNB_ASYNCLOG=1 logs each player's report.
                static int const asyncLog = getenv("NNB_ASYNCLOG") ? 1 : 0;
                if (asyncLog && g_netAsyncMode && i != myconnectindex)
                    LOG_F(INFO, "async: tick %d player %d lead %d late %d stand-ins %d", (int)movefifosendplc, i,
                          (int)NNB_AsyncLeadByte(&g_asyncIn[i]), (int)g_asyncIn[i].late, (int)g_asyncIn[i].standins);
                g_lag.minlag[i] = NNB_LAG_NONE;
                NNB_AsyncNewReport(&g_asyncIn[i]);
            }

            Net_AddPlayerInputToPacket(&w, i, osyn, nsyn);
        }

        Net_AddSyncInfoToPacket(&w); // Must always be at the end of the packet.

        for (i = 0; i < MAXPLAYERS; i++)
            if (players & (1u << i))
                mmulti_sendpacket(i, (unsigned char*)packbuf, w.len);

        movefifosendplc++;

        // We're the host, terminate the match after sending the packet.
        if (TEST_SYNC_KEY(nsyn[myconnectindex].bits, SK_GAMEQUIT) &&
            (myconnectindex == connecthead))
        {
            G_GameExit(" ");
        }
    }
}

// ---------------------------------------------------------------------------
// Deterministic host events (server-console spawn / monster control)
//
// Any mid-game world change must happen identically on every machine at the
// same sim tick or the lockstep simulation desyncs (see NETCODE.md). So the
// host doesn't mutate the world directly: it schedules the change for a
// near-future tick, applies it locally at that tick, AND broadcasts it so every
// peer applies the same change at the same tick. Because all machines run the
// same ticks in order with the same sprite pool and RNG state, the result is
// bit-identical.
// ---------------------------------------------------------------------------

// How many ticks ahead of the host's latest generated input to schedule an
// event. Peers can never simulate past the host's movefifoend, so any tick
// beyond it is guaranteed to be in every machine's future; this margin only
// needs to cover the reliable packet reaching the peers, which it does many
// times over. Small so the command feels responsive.
#define NET_HOSTEVENT_MARGIN 12
// A peer keeps events the host has already fired (it runs behind the host),
// so its queue must hold more than the host lets itself schedule.
#define NET_MAX_HOSTEVENTS 1024
#define NET_HOST_SCHEDULE_LIMIT 128

enum { HOSTEV_MONSTERS, HOSTEV_SPAWN };

struct hostevent_t { int32_t tick, kind, a, b, c, d, e, f; };
static hostevent_t g_hostEvents[NET_MAX_HOSTEVENTS];
static int32_t g_hostEventCount;

static void Net_QueueHostEvent(hostevent_t const &ev)
{
    if (g_hostEventCount < NET_MAX_HOSTEVENTS)
        g_hostEvents[g_hostEventCount++] = ev;
}

static void Net_ApplyHostEvent(hostevent_t const &ev)
{
    switch (ev.kind)
    {
        case HOSTEV_MONSTERS:
        {
            int32_t const on = ev.a, skill = ev.b;
            DMFLAGS_SET(DMFLAG_NOMONSTERS, !on);
            M_DMFLAGS_SET(DMFLAG_NOMONSTERS, !on);
            if (!on)
            {
                // Kill-and-remove every enemy actor. Iterating the sprite pool
                // by index and deleting in place is deterministic: the pool is
                // identical on every machine, so the same slots are freed in the
                // same order and stay in lockstep.
                for (int32_t i = 0; i < MAXSPRITES; i++)
                    if (sprite[i].statnum != MAXSTATUS && A_CheckEnemySprite(&sprite[i]))
                        A_DeleteSprite(i);
            }
            else if (skill >= 0)
                ud.player_skill = ud.m_player_skill = skill;
            break;
        }
        case HOSTEV_SPAWN:
        {
            int32_t const picnum = ev.a, x = ev.b, y = ev.c, z = ev.d, sectnum = ev.e, ang = ev.f;
            if ((unsigned)sectnum >= (unsigned)numsectors || (unsigned)picnum >= MAXTILES)
                break;
            int32_t const s = A_InsertSprite(sectnum, x, y, z, picnum, -16, 48, 48, ang, 0, 0, -1, 0);
            if (s >= 0)
                A_Spawn(-1, s);  // run the actor's spawn init (same code, same RNG, on every machine)
            break;
        }
    }
}

// Pumped once per simulated tick from G_DoMoveThings, right after movefifoplc++.
// Fires any scheduled event whose tick has arrived. Every machine reaches each
// tick in order, so they all fire at the identical tick.
//
// Events due at the same tick fire in the order the host scheduled them: the
// queue keeps that order (a peer gets them in it, on the ordered stream). The
// queue used to be compacted by moving its last entry into the hole, so the
// order of same-tick events depended on what else was queued, which differs
// between the host and a peer (a peer still holds events the host has fired).
// Two spawns at one tick then took each other's sprite numbers on different
// machines, and the match lost sync (seen with many spawn commands at once).
void Net_RunHostEvents(void)
{
    int32_t kept = 0;
    for (int32_t i = 0; i < g_hostEventCount; i++)
    {
        if (movefifoplc >= g_hostEvents[i].tick)
        {
            Net_ResyncNoteHostEvent(g_hostEvents[i]);
            Net_ApplyHostEvent(g_hostEvents[i]);
            G_DemoCut();
        }
        else
            g_hostEvents[kept++] = g_hostEvents[i];
    }
    g_hostEventCount = kept;
}

static void Net_SendHostEventTo(int32_t slot, hostevent_t const &ev)
{
    nnb_writer_t w = NNB_Writer(packbuf, sizeof(packbuf));
    NNB_Put8(&w, PACKET_TYPE_HOST_EVENT);
    NNB_Put32(&w, ev.tick);
    NNB_Put8(&w, ev.kind);
    NNB_Put32(&w, ev.a);
    NNB_Put32(&w, ev.b);
    NNB_Put32(&w, ev.c);
    NNB_Put32(&w, ev.d);
    NNB_Put32(&w, ev.e);
    NNB_Put32(&w, ev.f);
    mmulti_sendpacket(slot, (unsigned char *)packbuf, w.len);
}

static int32_t Net_LateJoinStreamSlot(void);

// Host side: schedule an event for a future tick, apply it locally at that tick,
// and broadcast it to every connected peer to apply at the same tick.
static int32_t Net_ScheduleHostEvent(int32_t kind, int32_t a, int32_t b, int32_t c, int32_t d, int32_t e, int32_t f)
{
    if (myconnectindex != connecthead)
        return -1;

    // Never send an event the host itself could not queue.
    if (g_hostEventCount >= NET_HOST_SCHEDULE_LIMIT)
    {
        LOG_F(WARNING, "Too many world changes waiting; this one is not made.");
        return -1;
    }

    hostevent_t ev;
    ev.tick = g_player[connecthead].movefifoend + NET_HOSTEVENT_MARGIN;
    ev.kind = kind; ev.a = a; ev.b = b; ev.c = c; ev.d = d; ev.e = e; ev.f = f;

    Net_QueueHostEvent(ev);

    int32_t i;
    TRAVERSE_CONNECT(i)
        if (i != myconnectindex)
            Net_SendHostEventTo(i, ev);
    // A newcomer catching up simulates the same ticks.
    int32_t const joiner = Net_LateJoinStreamSlot();
    if (joiner >= 0)
        Net_SendHostEventTo(joiner, ev);
    return 0;
}

void Net_HostMonsters(int32_t on, int32_t skill)
{
    Net_ScheduleHostEvent(HOSTEV_MONSTERS, on, skill, 0, 0, 0, 0);
}

int32_t Net_HostSpawn(int32_t picnum, int32_t x, int32_t y, int32_t z, int32_t sectnum, int32_t ang)
{
    if ((unsigned)sectnum >= (unsigned)numsectors || (unsigned)picnum >= MAXTILES)
        return -1;
    return Net_ScheduleHostEvent(HOSTEV_SPAWN, picnum, x, y, z, sectnum, ang);
}

struct PrivateCommand
{
    int slot;
    uint32_t connection;
    std::string text;
};
static std::deque<PrivateCommand> privateCommands;

uint32_t Net_PlayerConnection(int slot)
{
    return (unsigned)slot < MAXPLAYERS && g_player[slot].connected ? playerConnections[slot] + 1 : 0;
}

void Net_ServerMessage(int slot, const char *text)
{
    if (myconnectindex != connecthead || !text || !text[0])
        return;

    // [type][the line, no 0]
    char line[MAXUSERQUOTELEN - 1];
    Bsnprintf(line, sizeof(line), "^07Server: %s", text);
    if (slot < 0 || slot == myconnectindex)
        G_AddUserQuote(line);

    uint8_t packet[MAXUSERQUOTELEN];
    nnb_writer_t w = NNB_Writer(packet, sizeof(packet));
    NNB_Put8(&w, PACKET_TYPE_SERVER_MESSAGE);
    NNB_PutBytes(&w, line, Bstrlen(line));
    for (int i = 0; i < numplayers; ++i)
        if (i != myconnectindex && g_player[i].connected && (slot < 0 || i == slot))
            mmulti_sendpacket(i, packet, w.len);
}

static void Net_QueuePrivateCommand(int slot, const char *text, size_t length)
{
    if (length == 0 || length > 120 || *text != '!' || privateCommands.size() >= 64 ||
        !Net_PlayerConnection(slot) || memchr(text, '\0', length))
        return;

    privateCommands.push_back({slot, Net_PlayerConnection(slot), std::string(text, length)});
}

void Net_PollPrivateCommands(void)
{
    auto commands = std::move(privateCommands);
    privateCommands.clear();
    for (auto const &command : commands)
    {
        if (Net_PlayerConnection(command.slot) != command.connection)
            continue;
        if (!NNBJS_RunServerCommand(command.slot, command.connection, command.text.c_str()))
            Net_ServerMessage(command.slot, "Unknown server command.");
    }
}

void Net_SendServerCommand(const char *text)
{
    if (myconnectindex == connecthead)
        Net_QueuePrivateCommand(myconnectindex, text, Bstrlen(text));
    else
    {
        // [type][the command, no 0; at most 120 bytes]
        uint8_t packet[121];
        nnb_writer_t w = NNB_Writer(packet, sizeof(packet));
        NNB_Put8(&w, PACKET_TYPE_SERVER_COMMAND);
        NNB_PutBytes(&w, text, (int)min<size_t>(sizeof(packet) - 1, Bstrlen(text)));
        mmulti_sendpacket(connecthead, packet, w.len);
    }
}

void Net_BroadcastRotationMode(void)
{
    if (myconnectindex != connecthead || numplayers < 2)
        return;
    uint8_t packet[2];
    nnb_writer_t w = NNB_Writer(packet, sizeof(packet));
    NNB_Put8(&w, PACKET_TYPE_ROTATION_MODE);
    NNB_Put8(&w, g_mapRotationMode);
    for (int i = 1; i < numplayers; ++i)
        if (g_player[i].connected)
            mmulti_sendpacket(i, packet, w.len);
}

static void Net_ParsePackets_(void);
// NNBuild: a sound a packet sets off as it arrives (a chat line's) is this
// computer's, even when packets are read during a game tick: it stays out of
// the game logic's record of sounds (sounds.cpp, S_SimSoundContext).
void Net_ParsePackets(void)
{
    extern int g_nnbLocalDepth;
    ++g_nnbLocalDepth;
    Net_PollContent();
    Net_ParsePackets_();
    --g_nnbLocalDepth;
    if (!g_gameQuit && !netQuitSend && !g_netReconnectPending && !contentReconnectPending)
        if (char const *reason = mmulti_hostclosed(ready2send && (ud.gm & MODE_GAME) && !g_lateJoinFreeze,
                                                   g_netLateJoiner && g_netLateJoiner != 2))
            Net_LaunchMenu(reason);
}

// A player: the host's inputs of one tick (PACKET_TYPE_MASTER_TO_SLAVE, in
// packbuf).
static void Net_ReadHostTick(int other, int packbufleng)
{
    input_t *const osyn = (input_t*)&inputfifo[(g_player[connecthead].movefifoend - 1) & (MOVEFIFOSIZ - 1)];
    input_t *const nsyn = (input_t*)&inputfifo[(g_player[connecthead].movefifoend) & (MOVEFIFOSIZ - 1)];

    int32_t const tick = g_player[connecthead].movefifoend;
    nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 1);
    uint16_t const epoch = NNB_Get16(&r);
    uint8_t const playerCount = NNB_Get8(&r);
    if (!r.ok || epoch != inputEpoch)
        return;
    for(int32_t i = 0; i < playerCount; i++)
    {
        int32_t playerNum = NNB_Get8(&r);

        //Fix timers and buffer/jitter value 
        int32_t minlag = (int8_t)NNB_Get8(&r);
        if (!r.ok || playerNum >= MAXPLAYERS)
            break;

        if (NNB_AsyncReportDue(g_player[other].movefifoend, TIMERUPDATESIZ, g_netAsyncMode) && (playerNum == myconnectindex))
        {
            g_lag.hostminlag = minlag;
            NNB_AsyncClockReport(&g_asyncClock, minlag);
        }

        Net_GetPlayerInputFromPacket(&r, playerNum, osyn, nsyn, tick);
    }

    Net_GetSyncInfoFromPacket(&r, other);

    movefifosendplc++;
}

// Fury maps Duke's menu sounds only while a menu is open. Incoming
// messages must not play its menu closing sequence or request an undefined
// Duke sound during gameplay. Look up the installed game's own UI cue.
static void Net_PlayNotification(int dukeSound)
{
    if (!FURY)
    {
        S_PlaySound(dukeSound);
        return;
    }

    int const cue = C_DefineValue(dukeSound == EXITMENUSOUND ? "S_SWITCH_BUTTONBLEEP" : "S_RADIO_OFF", -1);
    if (S_SoundIsValid(cue))
        S_PlaySound(cue);
}

static void Net_ParsePackets_(void)
{
    int i, j;
    int other;
    int packbufleng;

    input_t *osyn, *nsyn;
    
    if (numplayers < 2 || (g_networkBroadcastMode == NETMODE_OFFLINE))
        return;

    {
        static int dbg = -1;
        static uint32_t last;
        if (dbg < 0) dbg = getenv("NNB_MMDEBUG") != nullptr;
        if (dbg && timerGetTicks() - last >= 1000)
        {
            last = timerGetTicks();
            for (int32_t s = 0; s < numplayers; s++)
                if (s != myconnectindex && (myconnectindex != connecthead ? s == connecthead : mmulti_slotconnected(s)))
                    mmulti_logslotstate(s, "tick");
        }
    }

    while ((packbufleng = mmulti_getpacket_sized(&other, (unsigned char*)packbuf, sizeof(packbuf))) > 0)
    {
#if 0
        LOG_F(INFO, "RECEIVED PACKET: type: %d : len %d", packbuf[0], packbufleng);
#endif
        // If we're a client, reject any packets that don't come from the server.
        if ((myconnectindex != connecthead) && other != connecthead)
            continue;

        if (packbuf[0] >= PACKET_END) // Don't accept anything that isn't in our range of defined packets.
            continue;

        lastpackettime = (int32_t)totalclock;
        NNB_SilenceHeard(&g_slotHeard, other, timerGetTicks());

        if (Net_HandleContentPacket(other, packbuf, packbufleng))
        {
            if (myconnectindex != connecthead)
                Net_NoteLateJoinProgress();
            continue;
        }
        if (Net_ContentOnly())
            continue;

        switch (packbuf[0])
        {
            // ****** Base master/slave packets ******
            case PACKET_TYPE_MASTER_TO_SLAVE:  //[0] (receive master sync buffer)
            {
                if (myconnectindex == connecthead)
                {
                    OSD_Printf("PACKET_TYPE_MASTER_TO_SLAVE: MASTER SHOULDN'T GET THIS PACKET!\n");
                    continue;
                }
                // A newcomer that the match took in without stopping, still
                // catching up: kept until it is in (Net_LateJoinCatchUp).
                if (g_netLateJoiner == 3)
                {
                    lateJoinHeldTicks.emplace_back((uint8_t *)packbuf, (uint8_t *)packbuf + packbufleng);
                    break;
                }
                Net_ReadHostTick(other, packbufleng);
                break;
            }
            case PACKET_TYPE_RESUME:
                if (g_netAsyncMode && myconnectindex == connecthead && (unsigned)other < MAXPLAYERS &&
                    other != myconnectindex && g_player[other].connected)
                    NNB_AsyncAcceptResume(g_asyncIn[other], g_asyncBase[other], movefifosendplc,
                                          streamHost.epoch, NNB_ReaderAt(packbuf, packbufleng, 1));
                break;
            case PACKET_TYPE_SLAVE_TO_MASTER:  //[1] (receive slave sync buffer)
            {
                nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 1);
                uint16_t const epoch = NNB_Get16(&r);
                if (myconnectindex != connecthead || !r.ok || epoch != inputEpoch)
                    break;

                if (g_netAsyncMode)
                {
                    input_t in;
                    Net_ReadInput(&r, g_asyncInLast[other], in);
                    Net_GetSyncInfoFromPacket(&r, other);
                    if (r.ok && (unsigned)other < MAXPLAYERS && other != myconnectindex)
                        Net_AsyncReceive(other, in);
                    break;
                }

                osyn = (input_t *)&inputfifo[(g_player[other].movefifoend-1)&(MOVEFIFOSIZ-1)];
                nsyn = (input_t *)&inputfifo[(g_player[other].movefifoend)&(MOVEFIFOSIZ-1)];

                Net_GetPlayerInputFromPacket(&r, other, osyn, nsyn, g_player[other].movefifoend);
                Net_GetSyncInfoFromPacket(&r, other);
                break;
            }

            // ****** Misc packets ******
            case PACKET_TYPE_INIT_SETTINGS:
            {
                if (myconnectindex == connecthead)
                    continue;

                // Read whole before anything is applied: a short message
                // changes nothing.
                nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 1);
                uint8_t const level = NNB_Get8(&r), volume = NNB_Get8(&r), skill = NNB_Get8(&r);
                uint8_t const coop = NNB_Get8(&r), warp = NNB_Get8(&r), fraglimit = NNB_Get8(&r);
                uint8_t const multimode = NNB_Get8(&r), playerai = NNB_Get8(&r);
                uint32_t const dmflags = NNB_Get32(&r), bots = NNB_Get32(&r);
                uint16_t const mask = NNB_Get16(&r);
                uint8_t const async = NNB_Get8(&r), dedicated = NNB_Get8(&r);
                uint8_t const rotation = NNB_Get8(&r), lateJoin = NNB_Get8(&r);
                if (!r.ok || NNB_ReadLeft(&r))
                    continue;

                ud.m_level_number = ud.level_number     = level;
                ud.m_volume_number = ud.volume_number   = volume;
                ud.m_player_skill = ud.player_skill     = skill;

                // Non-menu variables handled by G_EnterLevel
                ud.m_coop               = coop;
                ud.warp_on              = warp;
                ud.fraglimit            = fraglimit;
                ud.multimode            = multimode;
                ud.playerai             = playerai;
                ud.m_dmflags            = (int32_t)dmflags;

                Net_ApplyConnectedMask(mask);
                if (playerai && (bots >> 24) == 0xb0)
                    DukeBot_Profiles(bots & mask, (bots >> 16) & 3, dedicated);
                Net_RebuildConnectList();
                g_netAsyncMode = async;
                g_netServerDedicated = dedicated;
                // Mirror the host's rotation state so our level-end handling
                // matches the host's (see Net_EndOfLevel / Net_BuildInitialSettings).
                g_mapRotationMode = rotation;
                g_netLateJoin = lateJoin;

                if (M_DMFLAGS_TEST(DMFLAG_ALLOWVISIBILITYCHANGE))
                    LOG_F(INFO, "Visibility adjustment enabled for multiplayer.");

                oldnet_gotinitialsettings = true;
                LOG_F(INFO, "Late join: received host initial settings");

                break;
            }
            case PACKET_TYPE_LATEJOIN_ANNOUNCE:
            {
                nnb_reader_t announce = NNB_ReaderAt(packbuf, packbufleng, 1);   // nothing follows the type
                if (myconnectindex == connecthead || NNB_ReadLeft(&announce))
                    break;
                if (!g_netLateJoiner)
                {
                    LOG_F(INFO, "Joining a game in progress; waiting for the state snapshot...");
                    Bstrncpyz(g_lateJoinStatus, "Connecting to game in progress", sizeof(g_lateJoinStatus));
                    g_lateJoinPercent = 0;
                    NNB_JoiningStart(&lateJoinComing, timerGetTicks());
                }
                Net_NoteLateJoinProgress();
                g_netLateJoiner = 1;
                g_noLogo = 1;  // Straight into the game once the snapshot lands.
                LOG_F(INFO, "Late join: announcement received (game mode %d)", !!(ud.gm & MODE_GAME));
                // The announcement itself is proof that the client is
                // receiving packets. Reply now instead of waiting for the
                // game loop: a browser can still be in startup/logo code,
                // where waiting for the first frame would deadlock this
                // handshake. The transport queues the reliable snapshot until
                // the normal packet pump resumes.
                Net_SendLateJoinReady();
                break;
            }
            case PACKET_TYPE_SNAPSHOT_CHUNK:
            {
                bool const first = !snapshotIn.data;
                if (!NNB_ChunkIn(&snapshotIn, (const uint8_t *)packbuf + 1, packbufleng - 1, SNAPSHOT_CHUNK_SIZE, 65535))
                    break;
                if (first)
                {
                    LOG_F(INFO, "Late join: first snapshot chunk received");
                    Bstrncpyz(g_lateJoinStatus, "Receiving game state", sizeof(g_lateJoinStatus));
                }
                Net_NoteLateJoinProgress();
                g_lateJoinPercent = NNB_ChunkInPercent(&snapshotIn);
                break;
            }
            case PACKET_TYPE_LATEJOIN_GO:
            {
                // Slot, roster, the RNG state (for the players already in the
                // match; the joiner has it in the state), input epoch.
                nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 1);
                uint8_t const goSlot = NNB_Get8(&r);
                uint16_t const goMask = NNB_Get16(&r);
                int32_t goRNG[LATEJOIN_RNG_COUNT];
                for (i = 0; i < LATEJOIN_RNG_COUNT; i++)
                    goRNG[i] = (int32_t)NNB_Get32(&r);
                uint16_t const goEpoch = NNB_Get16(&r);
                int32_t const goTick = (int32_t)NNB_Get32(&r);
                bool const goNoStop = NNB_Get8(&r) != 0;
                if (myconnectindex == connecthead || !r.ok || NNB_ReadLeft(&r) || goSlot >= numplayers)
                    break;
                if (g_netLateJoiner == 1 && !NNB_ChunkInComplete(&snapshotIn))
                {
                    LOG_F(WARNING, "Late join: GO arrived before complete snapshot (%d/%d chunks); waiting",
                          snapshotIn.got, snapshotIn.total);
                    break;
                }

                // Never integrate from inside the packet parser: the joiner
                // waits until its init is done (see Net_GetPackets), and
                // existing peers wait until they have simulated every tick
                // the master broadcast (see Net_PeerCheckLateJoin), so that
                // all machines fold the new player in on the identical tick.
                if (goNoStop && goSlot != myconnectindex)
                {
                    if (!goSlot || !peerJoins.add({ goSlot, goTick, goMask, goEpoch }))
                        break;
                    // The next input packet already includes this slot,
                    // even if we haven't run its spawn tick yet.
                    if (g_player[connecthead].movefifoend != goTick)
                        LOG_F(WARNING, "Late join: the host takes slot %d in at tick %d; its inputs here end at %d",
                              goSlot, goTick, (int)g_player[connecthead].movefifoend);
                    Net_StartSlotInputs(goSlot, goTick);
                    break;
                }
                lateJoinGoSlot = goSlot;
                lateJoinGoMask = goMask;
                Bmemcpy(lateJoinGoRNG, goRNG, sizeof(lateJoinGoRNG));
                lateJoinInputEpoch = goEpoch;
                lateJoinGoTick = goTick;
                lateJoinGoNoStop = goNoStop;
                if (goNoStop)
                    break;
                // Drain through the final broadcast tick even when the local
                // jitter buffer would normally keep that tick queued.
                if (lateJoinGoSlot != myconnectindex && (ud.gm & MODE_GAME))
                    g_lateJoinFreeze = 1;
                break;
            }
            case PACKET_TYPE_LATEJOIN_INPUTS:
            {
                // Every player's input for the ticks since the state.
                nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 1);
                int32_t const first = (int32_t)NNB_Get32(&r);
                int32_t const count = NNB_Get8(&r);
                uint16_t const mask = NNB_Get16(&r);
                if (other != connecthead || myconnectindex == connecthead || !g_netLateJoiner || g_netLateJoiner == 2 || !r.ok)
                    break;
                for (int32_t t = 0; t < count && r.ok; t++)
                {
                    ljtick_t tk = {};
                    tk.tick = first + t;
                    tk.mask = mask;
                    for (int32_t p = 0; p < MAXPLAYERS; p++)
                        if (mask & (1u << p))
                        {
                            input_t &in = tk.in[p];
                            in.bits = NNB_Get32(&r);
                            in.extbits = NNB_Get32(&r);
                            in.fvel = (int16_t)NNB_Get16(&r);
                            in.svel = (int16_t)NNB_Get16(&r);
                            in.q16avel = (fix16_t)NNB_Get32(&r);
                            in.q16horz = (fix16_t)NNB_Get32(&r);
                        }
                    if (r.ok)
                        lateJoinTicks.push_back(tk);
                }
                Net_NoteLateJoinProgress();
                break;
            }
            case PACKET_TYPE_LATEJOIN_CAUGHTUP:
            {
                nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 1);
                int32_t const tick = (int32_t)NNB_Get32(&r);
                if (r.ok && myconnectindex == connecthead)
                    Net_LateJoinNoteCaughtUp(other, tick);
                break;
            }
            case PACKET_TYPE_RESYNC_ASK:
            {
                // A player asks for the state of the match (state sync).
                nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 1);
                int const why = NNB_Get8(&r);
                int32_t const tick = (int32_t)NNB_Get32(&r);
                int32_t const base = (int32_t)NNB_Get32(&r);
                if (r.ok && myconnectindex == connecthead)
                    Net_ResyncGotAsk(other, why, tick, base);
                break;
            }
            case PACKET_TYPE_RESYNC_CHUNK:
            {
                // A piece of the state this player takes in place.
                if (other == connecthead && myconnectindex != connecthead && packbufleng > 2)
                    Net_ResyncGotPiece((const uint8_t *)packbuf + 1, packbufleng - 1);
                break;
            }
            case PACKET_TYPE_RESYNC_DONE:
            {
                nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 1);
                int32_t const tick = (int32_t)NNB_Get32(&r);
                int32_t const at = (int32_t)NNB_Get32(&r);
                int const ok = NNB_Get8(&r);
                if (r.ok && myconnectindex == connecthead)
                    Net_ResyncGotDone(other, tick, at, ok != 0);
                break;
            }
            case PACKET_TYPE_RESTORE_SCORE:
            {
                nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 1);
                int32_t const slot = NNB_Get8(&r);
                int32_t const frag = (int32_t)NNB_Get32(&r);
                int32_t const fraggedself = (int32_t)NNB_Get32(&r);
                int32_t const deaths = (int32_t)NNB_Get32(&r);
                if (r.ok && (unsigned)slot < MAXPLAYERS && g_player[slot].ps)
                {
                    g_player[slot].ps->frag        = frag;
                    g_player[slot].ps->fraggedself = fraggedself;
                    g_player[slot].ps->deaths      = deaths;
                }
                break;
            }
            case PACKET_TYPE_LATEJOIN_READY:
            {
                // The late joiner has reached its main loop and is now actively
                // reading packets, so it can safely receive the snapshot stream.
                // Only then do we start streaming - sending earlier races the
                // joiner's init and drops chunks it isn't yet listening for.
                if (myconnectindex == connecthead && other == lateJoinPending)
                    lateJoinJoinerReady = true;
                break;
            }
            case PACKET_TYPE_PLAYER_LEAVING:
            {
                // A client is dropping out on purpose (reconnecting after a
                // desync). Drop it cleanly, right now, so its slot and transport
                // sequence reset before its relaunched self re-handshakes.
                if (myconnectindex == connecthead && (unsigned)other < MAXPLAYERS
                    && g_player[other].connected)
                    Net_ScheduleRemove(other, "left to reconnect");
                break;
            }
            case PACKET_TYPE_HOST_EVENT:
            {
                // Host scheduled a world change (spawn / monster control) for a
                // future tick. Queue it with the same tick the host chose; we
                // apply it when our movefifoplc reaches it, in lockstep.
                if (other == connecthead && myconnectindex != connecthead)
                {
                    hostevent_t ev;
                    nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 1);
                    ev.tick = (int32_t)NNB_Get32(&r);
                    ev.kind = NNB_Get8(&r);
                    ev.a = (int32_t)NNB_Get32(&r);
                    ev.b = (int32_t)NNB_Get32(&r);
                    ev.c = (int32_t)NNB_Get32(&r);
                    ev.d = (int32_t)NNB_Get32(&r);
                    ev.e = (int32_t)NNB_Get32(&r);
                    ev.f = (int32_t)NNB_Get32(&r);
                    if (r.ok)
                        Net_QueueHostEvent(ev);
                }
                break;
            }
            case PACKET_TYPE_LAG_NOTIFY:
            {
                nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 1);
                uint16_t const mask = NNB_Get16(&r);
                int16_t const secs = (int16_t)NNB_Get16(&r);
                uint16_t const votes = NNB_Get16(&r);
                if (!r.ok)
                    break;
                g_netLagActive = 1;
                g_netLagMask = mask;
                g_netLagSecsLeft = secs;
                g_netLagVoteMask = votes;
                break;
            }
            case PACKET_TYPE_LAG_CLEAR:
            {
                g_netLagActive = 0;
                g_netLagMask = 0;
                g_netLagVoteMask = 0;
                break;
            }
            case PACKET_TYPE_LAG_VOTE:
            {
                // Master tallies a slave's drop vote.
                nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 1);
                uint8_t const voter = NNB_Get8(&r);
                if (myconnectindex == connecthead && r.ok && voter < MAXPLAYERS)
                    lagDropVoteMask |= (1 << voter);
                break;
            }
            case PACKET_TYPE_DROP_PLAYER:
            {
                nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 1);
                int32_t const slot = NNB_Get8(&r);
                uint16_t const dropMask = NNB_Get16(&r);
                int32_t const dropTick = (int32_t)NNB_Get32(&r);
                if (!r.ok || other != connecthead || myconnectindex == connecthead || slot == connecthead
                    || (unsigned)slot >= MAXPLAYERS || slot >= numplayers || dropTick < 0)
                    break;

                if (slot == myconnectindex)
                {
                    // We were removed by the host; a host of 1.0.33 or later
                    // says why.
                    char why[32] = "";
                    if (NNB_ReadLeft(&r) >= (int)sizeof(why))
                        NNB_GetText(&r, why, sizeof(why));
                    // Keep the reason visible when the player returns to the menu.
                    Net_LaunchMenu(Net_RemovedWhy(why));
                    break;
                }

                // Apply at the master-tagged tick (Net_PeerCheckDrop) so every
                // machine removes the player on the identical tick.
                if (g_pendingDrops.size() < MAXPLAYERS)
                {
                    // The ordered channel can deliver departures on either
                    // side of GO at the very same tick. The snapshot doesn't
                    // include our own slot until we apply GO.
                    bool const beforeJoin = (g_netLateJoiner == 1 || g_netLateJoiner == 3) && lateJoinGoSlot < 0;
                    uint16_t const mask = beforeJoin ? dropMask & ~(1u << myconnectindex) : dropMask;
                    g_pendingDrops.push_back({slot, dropTick, mask, beforeJoin});
                }
                g_netLagActive = 0;
                g_netLagMask = 0;
                break;
            }
            case PACKET_TYPE_CONTENT_RECONNECT:
                if (myconnectindex != connecthead && packbufleng == 1)   // nothing follows the type
                {
                    contentReconnectTime = timerGetTicks();
                    contentReconnectPending = true;
                    ready2send = 0;
                }
                break;
            case PACKET_TYPE_ROTATION_MODE:
            {
                nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 1);
                uint8_t const mode = NNB_Get8(&r);
                if (myconnectindex != connecthead && r.ok && !NNB_ReadLeft(&r) && mode <= 2)
                    g_mapRotationMode = mode;
                break;
            }
            case PACKET_TYPE_SERVER_COMMAND:
            {
                // [type][the command, no 0]
                nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 1);
                int n;
                const uint8_t *const command = NNB_GetRest(&r, &n);
                if (myconnectindex == connecthead && r.ok && n >= 1)
                    Net_QueuePrivateCommand(other, (const char *)command, n);
                break;
            }
            case PACKET_TYPE_SERVER_MESSAGE:
            {
                // [type][the line, no 0]
                nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 1);
                int n;
                const uint8_t *const text = NNB_GetRest(&r, &n);
                if (myconnectindex != connecthead && r.ok && n >= 1 && n < MAXUSERQUOTELEN - 1)
                {
                    char line[MAXUSERQUOTELEN];
                    Bmemcpy(line, text, n);
                    line[n] = 0;
                    G_AddUserQuote(line);
                    NNBJS_FireChat("chatMessage", connecthead, line);
                    Net_PlayNotification(EXITMENUSOUND);
                }
                break;
            }
            case PACKET_TYPE_NEW_GAME:
            {
                nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 1);
                uint8_t const level = NNB_Get8(&r), volume = NNB_Get8(&r);
                uint8_t const skill = NNB_Get8(&r), coop = NNB_Get8(&r);
                uint32_t const dmflags = NNB_Get32(&r);
                uint32_t flags = NNB_Get32(&r);
                uint16_t const epoch = NNB_Get16(&r);
                if (!r.ok || NNB_ReadLeft(&r))
                    break;
                if (myconnectindex == connecthead)
                {
                    OSD_Printf("PACKET_TYPE_NEW_GAME: MASTER SHOULDN'T GET THIS PACKET!\n");
                    continue;
                }

                if (vote.level != -1 || vote.episode != -1 || vote.starter != -1)
                    G_AddUserQuote("VOTE SUCCEEDED");

                Net_ApplyPendingDrops(DropPhase::ChangingLevel);
                // Non-menu versions of these variables are handled by G_EnterLevel
                ud.m_level_number   = level;
                ud.m_volume_number  = volume;
                ud.m_player_skill   = skill;
                ud.m_coop           = coop;
                ud.m_dmflags        = (int32_t)dmflags;
                inputEpoch          = epoch;
                G_NewGame(flags | NEWGAME_FROMSERVER);
                break;
            }
            case PACKET_TYPE_NULL_PACKET:
            {
                break;
            }
            case PACKET_TYPE_PLAYER_READY:
            {
                g_player[other].playerreadyflag++;
                if (myconnectindex == connecthead)
                    LOG_F(INFO, "Player %d is ready (%d)", other, g_player[other].playerreadyflag);
                return;
            }
            case PACKET_TYPE_PING:
            {
                nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 1);
                int32_t const sent = (int32_t)NNB_Get32(&r);
                if (!r.ok)
                    break;
                if (myconnectindex == connecthead)
                {
                    pingTime = sent;
                    uint32_t tics = timerGetTicks();
                    g_player[other].ping = tics - pingTime;
                    int len;
                    auto const data = NNB_GetRest(&r, &len);
                    NNB_AcceptSkin(other, data, len);
                }
                else if (other == connecthead)
                {
                    pingTime = sent;
                    TRAVERSE_CONNECT(i)
                    {
                        uint32_t const ping = NNB_Get32(&r);
                        if (r.ok)
                            g_player[i].ping = ping;
                    }

                    int len;
                    auto const data = NNB_GetRest(&r, &len);
                    uint8_t skin[nnb_skinwire_t::replySize];
                    int const skip = nnbround::read(data, len, timerGetTicks());
                    int const size = NNB_ReceiveSkins(data + skip, len - skip, skin, sizeof(skin), myconnectindex);
                    // Send ping time we got from master back to it, to calculate how long it took.
                    nnb_writer_t w = NNB_Writer(packbuf, sizeof(packbuf));
                    NNB_Put8(&w, PACKET_TYPE_PING);
                    NNB_Put32(&w, pingTime);
                    NNB_PutBytes(&w, skin, size);
                    mmulti_sendpacket(connecthead, (unsigned char*)packbuf, w.len);
                }
                break;
            }
            case PACKET_TYPE_MESSAGE:
            {
                // [type][to 1: a player, or 255 all][text]
                nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 1);
                uint8_t const to = NNB_Get8(&r);
                int textLen;
                const uint8_t *const text = NNB_GetRest(&r, &textLen);
                if (!r.ok || textLen <= 0 || textLen >= MAXUSERQUOTELEN)
                    break;
                //slaves in M/S mode only send to master
                if (myconnectindex == connecthead)
                {
                    if (to == 255)
                    {
                        //Master re-transmits message to all others
                        TRAVERSE_CONNECT(i)
                            if (i != other)
                                mmulti_sendpacket(i, (unsigned char*)packbuf, packbufleng);
                    }
                    else if (to != myconnectindex)
                    {
                        //Master re-transmits message not intended for master
                        if (to < numplayers && g_player[to].connected)
                            mmulti_sendpacket(to, (unsigned char*)packbuf, packbufleng);
                        break;
                    }
                }

                textLen = min<int>(textLen, sizeof(recbuf) - 1);
                Bmemcpy(recbuf, text, textLen);
                recbuf[textLen] = 0;

                G_AddUserQuote(recbuf);
                NNBJS_FireChat("chatMessage", myconnectindex == connecthead ? other : -1, recbuf);
                Net_PlayNotification(EXITMENUSOUND);

                pus = NUMPAGES;
                pub = NUMPAGES;

                break;
            }
            case PACKET_TYPE_FRAGLIMIT_CHANGED:
            {
                if (myconnectindex == connecthead)
                {
                    OSD_Printf("PACKET_TYPE_FRAGLIMIT_CHANGED: MASTER SHOULDN'T GET THIS PACKET!\n");
                    continue;
                }

                nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 1);
                uint8_t const fraglimit = NNB_Get8(&r);
                if (!r.ok)
                    break;
                ud.fraglimit = fraglimit;
                Bsprintf(tempbuf, "FRAGLIMIT CHANGED TO %d", ud.fraglimit);
                G_AddUserQuote(tempbuf);
                break;
            }
            case PACKET_TYPE_EOL:
            {
                nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 1);
                uint8_t const level = NNB_Get8(&r), fromBonus = NNB_Get8(&r), secret = NNB_Get8(&r);
                if (!r.ok)
                    break;
                ud.gm = MODE_EOL;
                ud.level_number = level;
                ud.from_bonus = fromBonus;
                ud.secretlevel = secret;
                break;
            }

            // ****** Re-transmittable packets ******
            default:
            {
                switch (packbuf[0])
                {
                    case PACKET_TYPE_VERSION:
                    {
                        // [type][player 1][program version 1][savegame version 1]
                        nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 2);
                        uint8_t const version = NNB_Get8(&r), byteVersion = NNB_Get8(&r);
                        if (!r.ok)
                            continue;
                        if (version != (uint8_t)atoi(VERSION))
                        {
                            LOG_F(ERROR, "Player has version %d, expecting %d", version, (uint8_t)atoi(VERSION));
                            G_GameExit("You cannot play with different versions of " APPNAME "!");
                        }
                        if (byteVersion != (uint8_t)BYTEVERSION)
                        {
                            LOG_F(ERROR, "Player has version %d, expecting %d (%d, %d, %d)", byteVersion, BYTEVERSION, BYTEVERSION_NETDUKE32, PLUTOPAK, VOLUMEONE);
                            G_GameExit("You cannot play Duke with different versions!");
                        }

                        break;
                    }
                    case PACKET_TYPE_PLAYER_OPTIONS:
                    {
                        // [type][player 1][auto aim 1][weapon switch 1][colour 1][team 1][skin 1]
                        nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 1);
                        int32_t const playerNum = Net_PacketPlayer(&r, other, packbufleng, "PACKET_TYPE_PLAYER_OPTIONS");
                        uint8_t const autoAim = NNB_Get8(&r), weaponSwitch = NNB_Get8(&r), color = NNB_Get8(&r);
                        uint8_t const team = NNB_Get8(&r), skin = NNB_Get8(&r);
                        if (!r.ok || playerNum >= MAXPLAYERS || !g_player[playerNum].ps)
                            continue;

                        if (g_player[playerNum].pcolor != playerColor_getValidPal(color))
                            LOG_F(INFO, "Player %d's colour is now %d", playerNum, playerColor_getValidPal(color));
                        g_player[playerNum].ps->auto_aim = autoAim;
                        g_player[playerNum].ps->weaponswitch = weaponSwitch;
                        g_player[playerNum].ps->palookup = g_player[playerNum].pcolor = playerColor_getValidPal(color);
                        g_player[playerNum].pteam = team;
                        // Late join can deliver the roster during sound precache,
                        // before local ART and edition checks finish (notably Fury).
                        // Keep the wire ID. Validate against local art at use time.
                        g_player[playerNum].pskin = skin < MAXPLAYERSKINS ? skin : 0;
                        {
                            // NNBuild: the new colour on that player's body at once,
                            // as its own computer did (G_UpdatePlayerFromMenu), not
                            // at its next life.
                            int const body = g_player[playerNum].ps->i;
                            if ((unsigned)body < MAXSPRITES && sprite[body].picnum == APLAYER && sprite[body].pal != 1)
                                sprite[body].pal = g_player[playerNum].pcolor;
                        }

                        if (P_ValidateSkin(g_player[playerNum].pskin))
                            LOG_F(INFO, "Player %d is using the %s skin", playerNum,
                                  P_SkinName(g_player[playerNum].pskin));

                        break;
                    }
                    case PACKET_TYPE_PLAYER_NAME:
                    {
                        // [type][player 1][name, 0][identity, 0]
                        nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 1);
                        int32_t const playerNum = Net_PacketPlayer(&r, other, packbufleng, "PACKET_TYPE_PLAYER_NAME");
                        if (!r.ok || playerNum >= MAXPLAYERS)
                            continue;

                        // (at most sizeof - 2 characters, as always)
                        Net_GetCText(&r, g_player[playerNum].user_name, sizeof(g_player[0].user_name) - 1);
                        // Read the appended GUID (see Net_SendPlayerName).
                        Net_GetCText(&r, g_playerGuid[playerNum], NET_GUID_LEN);

                        LOG_F(INFO, "Player %d's name is now %s", playerNum, g_player[playerNum].user_name);

                        break;
                    }
                    case PACKET_TYPE_WEAPON_CHOICE:
                    {
                        // [type][player 1][weapon order 10]
                        nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 1);
                        int32_t const playerNum = Net_PacketPlayer(&r, other, packbufleng, "PACKET_TYPE_WEAPON_CHOICE");
                        uint8_t choice[10];
                        NNB_GetBytes(&r, choice, sizeof(choice));
                        if (!r.ok || playerNum >= MAXPLAYERS)
                            continue;

                        //This used to be Duke packet #9... now concatenated with Duke packet #6
                        for (i = 0; i < 10; i++) g_player[playerNum].wchoice[i] = choice[i];

                        break;
                    }
                    case PACKET_TYPE_RTS:
                    {
                        if (rts_numlumps == 0)
                            continue;

                        if (ud.config.SoundToggle == 0 || ud.lockout == 1 || ud.config.FXDevice < 0 || !(ud.config.VoiceToggle & 4))
                            break;

                        nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 1);
                        int const lump = NNB_Get8(&r);   // [type][sound 1]
                        if (!r.ok)
                            continue;
                        rtsptr = (char*)RTS_GetSound(lump - 1);
                        FX_Play3D(rtsptr, RTS_SoundLength(lump - 1), FX_ONESHOT, 0, 0, 1, 255, fix16_one, -lump);
                        g_RTSPlaying = 7;
                        break;
                    }
                    case PACKET_TYPE_MENU_LEVEL_QUIT:
                    {
                        // A player leaving from the lobby only releases
                        // that player's slot. Never relay it as a host quit.
                        if (myconnectindex == connecthead)
                        {
                            if ((unsigned)other < MAXPLAYERS && other != connecthead && g_player[other].connected)
                                Net_ScheduleRemove(other, "left");
                            continue;
                        }
                        Net_LaunchMenu("The host ended the match.");
                        break;
                    }
                    case PACKET_TYPE_USER_MAP:
                    {
                        // [type][the map's file name, no 0]
                        nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 1);
                        int length;
                        const uint8_t *const name = NNB_GetRest(&r, &length);
                        if (!r.ok || length >= (int)sizeof(boardfilename) || memchr(name, '\0', length))
                            break;

                        Bmemcpy(boardfilename, name, length);
                        boardfilename[length] = 0;
                        Bcorrectfilename(boardfilename, 0);
                        if (boardfilename[0] != 0)
                        {
                            i = kopen4loadfrommod(boardfilename, 0);
                            if (i < 0 && G_CrossplayLevel(boardfilename))
                                ;   // in the other game's data, which every player has
                            else if (i < 0)
                            {
                                boardfilename[0] = 0;
                                if (myconnectindex == connecthead)
                                    Net_SendUserMapName();
                            }
                            else
                                kclose(i);
                        }
                        break;
                    }
                    case PACKET_TYPE_MAP_VOTE:
                    {
                        // [type][player 1][yes 1]
                        nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 1);
                        int32_t const playerNum = Net_PacketPlayer(&r, other, packbufleng, "PACKET_TYPE_MAP_VOTE");
                        uint8_t const yes = NNB_Get8(&r);
                        if (!r.ok || playerNum >= MAXPLAYERS)
                            continue;

                        if ((vote.starter == myconnectindex || myconnectindex == connecthead) && g_player[playerNum].gotvote == 0)
                        {
                            g_player[playerNum].gotvote = 1;
                            if (yes)
                                vote.yes_votes++;

                            Bsprintf(tempbuf, "CONFIRMED VOTE FROM %s", g_player[playerNum].user_name);
                            G_AddUserQuote(tempbuf);
                        }
                        break;
                    }
                    case PACKET_TYPE_MAP_VOTE_INITIATE: // call map vote
                    {
                        // [type][player 1][episode 1][level 1][skill 1][game type 1][dmflags 4]
                        nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 1);
                        int32_t const playerNum = Net_PacketPlayer(&r, other, packbufleng, "PACKET_TYPE_MAP_VOTE_INITIATE");
                        uint8_t const episode = NNB_Get8(&r), level = NNB_Get8(&r);
                        uint8_t const skill = NNB_Get8(&r), gametype = NNB_Get8(&r);
                        uint32_t const dmflags = NNB_Get32(&r);
                        if (!r.ok || playerNum >= MAXPLAYERS || episode >= MAXVOLUMES || level >= MAXLEVELS)
                            continue;

                        vote.starter            = playerNum;
                        vote.episode            = episode;
                        vote.level              = level;
                        vote.skill              = skill;
                        vote.gametype           = gametype;
                        vote.dmflags            = (int32_t)dmflags;

                        Bsprintf(tempbuf, "%s^00 HAS CALLED A VOTE TO CHANGE MAP TO %s (E%dL%d)",
                            g_player[playerNum].user_name,
                            g_mapInfo[vote.episode * MAXLEVELS + vote.level].name,
                            vote.episode + 1, vote.level + 1);
                        G_AddUserQuote(tempbuf);

                        Bsprintf(tempbuf, "PRESS F1 TO ACCEPT, F2 TO DECLINE");
                        G_AddUserQuote(tempbuf);

                        for (ALL_PLAYERS(i))
                        {
                            g_player[i].gotvote = 0;
                        }

                        g_player[vote.starter].gotvote = vote.yes_votes = 1;
                        break;
                    }
                    case PACKET_TYPE_MAP_VOTE_CANCEL: // cancel map vote
                    {
                        // [type][player 1]
                        nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 1);
                        int32_t const playerNum = Net_PacketPlayer(&r, other, packbufleng, "PACKET_TYPE_MAP_VOTE_CANCEL");
                        if (!r.ok || playerNum >= MAXPLAYERS)
                            continue;

                        if (vote.starter == playerNum)
                        {
                            vote = votedata_t();
                            int32_t numVotes = 0;

                            for(ALL_PLAYERS(i))
                                numVotes += g_player[i].gotvote;

                            if (numVotes != numplayers)
                                Bsprintf(tempbuf, "%s^00 HAS CANCELED THE VOTE", g_player[playerNum].user_name);
                            else
                                Bsprintf(tempbuf, "VOTE FAILED");

                            G_AddUserQuote(tempbuf);

                            for (ALL_PLAYERS(i))
                            {
                                g_player[i].gotvote = 0;
                            }
                            
                        }
                        break;
                    }
                    case PACKET_TYPE_LOAD_GAME:
                    {
                        // [type][save slot 1][player 1]
                        nnb_reader_t r = NNB_ReaderAt(packbuf, packbufleng, 1);
                        uint8_t const slot = NNB_Get8(&r), who = NNB_Get8(&r);
                        if (!r.ok)
                            continue;
                        multiflag = 2;
                        multiwhat = 0;
                        multiwho = who; //other: need to send in m/s mode because of possible re-transmit
                        multipos = slot;
                        G_LoadPlayer(multipos);
                        multiflag = 0;
                        break;
                    }
                }

                //Slaves in M/S mode only send to master
                //Master re-transmits message to all others
                if (myconnectindex == connecthead)
                    TRAVERSE_CONNECT(i)
                        if (i != other)
                            mmulti_sendpacket(i, (unsigned char*)packbuf, packbufleng);
                break;
            }
        }
    }
}

void Net_SendQuit(void)
{
    if (netQuitSend)
    {
        //game.cpp@app_crashhandler() calls Net_SendQuit(). It has been called already when the crash has happen within Net_SendQuit().
        //Abort the second call
        return;
    }
    netQuitSend = 1;
    // The host never receives a quit tick for itself. Its console slot
    // does not even submit player inputs on a dedicated server.
    if (numplayers > 1 && myconnectindex == connecthead)
    {
        G_GameExit(" ");
        return;
    }
    if (g_gameQuit == 0 && (numplayers > 1))
    {
        if (ud.gm & MODE_GAME)
        {
            g_gameQuit = 1;
            quittimer = (int32_t)totalclock+(CLOCKTICKSPERSECOND*2);
        }
        else
        {
            int i;

            nnb_writer_t w = NNB_Writer(tempbuf, sizeof(tempbuf));
            NNB_Put8(&w, PACKET_TYPE_MENU_LEVEL_QUIT);
            NNB_Put8(&w, myconnectindex);

            TRAVERSE_CONNECT(i)
            {
                if (i != myconnectindex) mmulti_sendpacket(i, (unsigned char*)tempbuf, w.len);
                if (myconnectindex != connecthead) break; //slaves in M/S mode only send to master
            }
            G_GameExit(" ");
        }
    }
    else if (numplayers < 2)
        G_GameExit(" ");

    if ((totalclock > quittimer) && (g_gameQuit == 1))
        G_GameExit("Timed out.");
}

void Net_SendWeaponChoice(void)
{
    int i,l;

    nnb_writer_t w = NNB_Writer(buf, sizeof(buf));
    NNB_Put8(&w, PACKET_TYPE_WEAPON_CHOICE);
    NNB_Put8(&w, myconnectindex);

    for (i=0;i<10;i++)
    {
        g_player[myconnectindex].wchoice[i] = g_player[0].wchoice[i];
        NNB_Put8(&w, g_player[0].wchoice[i]);
    }
    l = w.len;

    TRAVERSE_CONNECT(i)
    {
        if (i != myconnectindex) mmulti_sendpacket(i, (unsigned char*)&buf[0],l);
        if (myconnectindex != connecthead) break; //slaves in M/S mode only send to master
    }
}

void Net_SendVersion(void)
{
    int i;

    if (numplayers < 2) return;

    nnb_writer_t w = NNB_Writer(buf, sizeof(buf));
    NNB_Put8(&w, PACKET_TYPE_VERSION);
    NNB_Put8(&w, myconnectindex);
    NNB_Put8(&w, atoi(s_buildRev));
    NNB_Put8(&w, BYTEVERSION);

    TRAVERSE_CONNECT(i)
    {
        if (i != myconnectindex) mmulti_sendpacket(i, (unsigned char*)&buf[0], w.len);
        if (myconnectindex != connecthead) break; //slaves in M/S mode only send to master
    }

    // A late joiner must stay out of the ready-flag protocol until the
    // final integration barrier, or its counters contaminate the running
    // game's barrier bookkeeping.
    if (!g_netLateJoiner)
        Net_WaitForPlayers();
}

void Net_SendLateJoinReady(void)
{
    // Heartbeat from a late joiner to the master: "I've reached my main loop
    // and I'm reading packets now - it's safe to stream the snapshot." Sent
    // repeatedly (throttled) until we start receiving the snapshot, because a
    // single ready packet can be lost while the master is still announcing.
    static uint32_t lastReadyTic = 0;

    if (g_netLateJoiner != 1 || numplayers < 2 || myconnectindex == connecthead)
        return;

    // Duke's steps of coming into a running match, in the order every game
    // shares (glue/nnblatejoin.h). Started when the host's first
    // LATEJOIN_ANNOUNCE arrived, so the place is offered already; the READY
    // heartbeat below answers it. Runs from the main loop, so the GO is acted
    // on once init is done and the engine can load and draw.
    struct DukeJoining
    {
        bool offered() { return true; }
        void answer() {}
        // The state is in: load it and catch up (Net_LateJoinCatchUp), while
        // the match goes on; the GO comes once that is done.
        bool here() { return NNB_ChunkInComplete(&snapshotIn) && in3dmode() && g_netLateJoinerReady; }
        bool enter()
        {
            Net_LoadLateJoinState();   // exits the game if it fails
            return true;
        }
        // Backstop: abort only on a genuine stall - no snapshot/file data at
        // all for NET_LATEJOIN_IDLE_MS. A large mod download keeps resetting
        // the progress timer (Net_NoteLateJoinProgress), so a slow-but-advancing
        // transfer never trips this; only a dead host or lost link does.
        uint32_t heard() { return lateJoinLastProgressMs; }
        void fail(const char *)
        {
            mmulti_logslotstate(connecthead, "timeout");
            G_GameExit("Timed out joining the game in progress (no data from host).");
        }
    } game;

    uint32_t const now = timerGetTicks();
    if (NNB_JoiningService(&lateJoinComing, game, 0, NET_LATEJOIN_IDLE_MS, now) != 1)
        return;   // in the match

    if (now - lastReadyTic < 150)
        return;
    lastReadyTic = now;

    nnb_writer_t w = NNB_Writer(buf, sizeof(buf));
    NNB_Put8(&w, PACKET_TYPE_LATEJOIN_READY);
    NNB_Put8(&w, myconnectindex);
    mmulti_sendpacket(connecthead, (unsigned char *)&buf[0], w.len);
}

void Net_SendPlayerOptions(void)
{
    int i,l;

    nnb_writer_t w = NNB_Writer(buf, sizeof(buf));
    NNB_Put8(&w, PACKET_TYPE_PLAYER_OPTIONS);
    NNB_Put8(&w, myconnectindex);

    NNB_Put8(&w, g_player[myconnectindex].ps->auto_aim = ud.config.AutoAim);
    NNB_Put8(&w, g_player[myconnectindex].ps->weaponswitch = ud.weaponswitch);
    NNB_Put8(&w, g_player[myconnectindex].ps->palookup = g_player[myconnectindex].pcolor = playerColor_getValidPal(ud.color));
    NNB_Put8(&w, g_player[myconnectindex].pteam = ud.team);
    NNB_Put8(&w, g_player[myconnectindex].pskin = P_ValidateSkin(ud.skin));
    l = w.len;

    TRAVERSE_CONNECT(i)
    {
        if (i != myconnectindex) mmulti_sendpacket(i, (unsigned char*)&buf[0],l);
        if (myconnectindex != connecthead) break; //slaves in M/S mode only send to master
    }
}

void Net_SendFragLimit(void)
{
    if (myconnectindex != connecthead)
        return;

    nnb_writer_t w = NNB_Writer(packbuf, sizeof(packbuf));
    NNB_Put8(&w, PACKET_TYPE_FRAGLIMIT_CHANGED);
    NNB_Put8(&w, ud.fraglimit);

    int32_t i;
    TRAVERSE_CONNECT(i)
    {
        if (i != myconnectindex) mmulti_sendpacket(i, (unsigned char*)packbuf, w.len);
        if (myconnectindex != connecthead) break; //slaves in M/S mode only send to master
    }
}

// TODO: Give player number parameter. (Useful for sending bot names)
void Net_SendPlayerName(void)
{
    int i,l;

    for (l=0;(unsigned)l<sizeof(szPlayerName)-1;l++)
        g_player[myconnectindex].user_name[l] = Btoupper(szPlayerName[l]);

    if (numplayers < 2)
        return;

    nnb_writer_t w = NNB_Writer(buf, sizeof(buf));
    NNB_Put8(&w, PACKET_TYPE_PLAYER_NAME);
    NNB_Put8(&w, myconnectindex);

    //null terminated player name to send
    char name[sizeof(szPlayerName)];
    for (i=0;szPlayerName[i] && i < (int)sizeof(name) - 1;i++) name[i] = Btoupper(szPlayerName[i]);
    name[i] = 0;
    Net_PutCText(&w, name, sizeof(name));

    // Append our stable GUID (also null-terminated) so the host can key score
    // restoration on identity rather than nickname. Remember our own too.
    Bstrncpyz(g_playerGuid[myconnectindex], g_netClientGuid, NET_GUID_LEN);
    Net_PutCText(&w, g_netClientGuid, NET_GUID_LEN);
    l = w.len;

    TRAVERSE_CONNECT(i)
    {
        if (i != myconnectindex) mmulti_sendpacket(i, (unsigned char*)&buf[0],l);
        if (myconnectindex != connecthead) break; //slaves in M/S mode only send to master
    }
}

void Net_SendUserMapName(void)
{
    if (numplayers < 2)
        return;

    Bcorrectfilename(boardfilename, 0);
    // [type][the map's file name, no 0]
    uint8_t packet[1 + BMAX_PATH];
    nnb_writer_t w = NNB_Writer(packet, sizeof(packet));
    NNB_Put8(&w, PACKET_TYPE_USER_MAP);
    NNB_PutBytes(&w, boardfilename, Bstrlen(boardfilename));

    if (myconnectindex != connecthead)
        mmulti_sendpacket(connecthead, packet, w.len);
    else
        for (int i = 1; i < numplayers; ++i)
            if (g_player[i].connected)
                mmulti_sendpacket(i, packet, w.len);
}

uint16_t Net_ConnectedMask(void)
{
    uint16_t mask = 0;
    for (int32_t i = 0; i < numplayers && i < 16; i++)
        if (g_player[i].connected)
            mask |= (1 << i);
    return mask;
}

void Net_ApplyConnectedMask(uint16_t mask)
{
    for (int32_t i = 0; i < numplayers && i < 16; i++)
    {
        g_player[i].connected = (mask >> i) & 1;
        if (g_player[i].connected)
        {
            G_MaybeAllocPlayer(i);
        }
    }
}

// Rebuild connecthead/connectpoint2 to span exactly the connected players,
// in ascending slot order so every machine derives the identical list.
void Net_RebuildConnectList(void)
{
    mmulti_connectlist_set(Net_ConnectedMask(), numplayers);
}

static void Net_SendInitialSettingsTo(int32_t playerNum);

// Master: tell a late joiner what every other player in the match chose for
// itself: its name, its options (colour, team, skin) and its weapon order.
//
// Each player sends these once, when it starts, and the master passes them on
// to whoever is connected at that moment. Someone who joins later never got
// them, and the saved game a late joiner loads does not hold them either: they
// live in g_player[], not in the player structs. The weapon order is part of
// the game, not only of the display: when a player's weapon runs dry,
// P_CheckWeapon picks the next one in that order (and a pick-up does, with
// cl_weaponswitch 4). A joiner that had zeros there took the knee where the
// others took the next gun, and lost sync the moment another player's weapon
// ran empty. These messages travel on the same ordered stream as the snapshot
// that follows, so the joiner has them before it runs a single tick. (The
// player structs' copies of the options are then overwritten by the snapshot,
// which is right: those come from the host's game.)
static void Net_SendPlayerInfoTo(int32_t joiner)
{
    for (int32_t k = 0; k < numplayers; k++)
    {
        if (k == joiner || !g_player[k].connected || !g_player[k].ps)
            continue;

        nnb_writer_t w = NNB_Writer(buf, sizeof(buf));
        NNB_Put8(&w, PACKET_TYPE_PLAYER_NAME);
        NNB_Put8(&w, k);
        Net_PutCText(&w, g_player[k].user_name, sizeof(g_player[k].user_name) - 1);
        NNB_Put8(&w, 0); // no identity: only the master keys scores on it
        mmulti_sendpacket(joiner, (unsigned char *)&buf[0], w.len);

        w = NNB_Writer(buf, sizeof(buf));
        NNB_Put8(&w, PACKET_TYPE_PLAYER_OPTIONS);
        NNB_Put8(&w, k);
        NNB_Put8(&w, g_player[k].ps->auto_aim);
        NNB_Put8(&w, g_player[k].ps->weaponswitch);
        NNB_Put8(&w, g_player[k].pcolor);
        NNB_Put8(&w, g_player[k].pteam);
        NNB_Put8(&w, g_player[k].pskin);
        mmulti_sendpacket(joiner, (unsigned char *)&buf[0], w.len);

        w = NNB_Writer(buf, sizeof(buf));
        NNB_Put8(&w, PACKET_TYPE_WEAPON_CHOICE);
        NNB_Put8(&w, k);
        for (int32_t i = 0; i < 10; i++)
            NNB_Put8(&w, g_player[k].wchoice[i]);
        mmulti_sendpacket(joiner, (unsigned char *)&buf[0], w.len);
    }
}

// Shared by every machine when a late joiner is admitted: flip the slot on,
// rebuild the rotation, and rewind the input pipeline to tick zero. The
// world state itself is untouched on existing peers - the joiner arrives at
// the identical state by loading the master's snapshot.
static void Net_IntegrateLateJoin(int32_t slot, bool noStop)
{
    G_MaybeAllocPlayer(slot);
    g_player[slot].connected = 1;
    g_player[slot].isBot = 0;

    // Give the freshly-joined slot a current heartbeat so the idle-timeout
    // drop doesn't fire before its first input packet arrives.
    NNB_SilenceHeard(&g_slotHeard, slot, timerGetTicks());

    Net_RebuildConnectList();

    // A newcomer the match did not stop for has been to as many level-start
    // waits as this machine (Net_WaitForPlayers counts them): the host waits
    // there until a player's count has come up to its own. Left as it was
    // (none, or a count of the slot's last player), the next level change
    // waited 45 s for the newcomer and dropped it (1.0.60; Vienna's "!map").
    // The newcomer counts from none, as its count of the host does
    // (Net_LateJoinCatchUp).
    if (noStop)
        g_player[slot].playerreadyflag = g_player[myconnectindex].playerreadyflag;

    if (noStop)
    {
        // The count goes on (the newcomer's inputs: Net_StartSlotInputs). The
        // checks of the match start again 256 ticks on, as after a restart.
        Net_SyncReset(movefifoplc + MOVEFIFOSIZ);
        G_DemoCut();        // (a demo being recorded: a key at this tick, the newcomer in it)
    }
    else
    {
        for (int32_t i = 0; i < MAXPLAYERS; i++)
            g_player[i].playerreadyflag = 0;

        // Full input-fifo wipe (not just the counters): the wire format encodes
        // inputs as deltas against the previous fifo slot, so its contents must
        // be identical on every machine when the tick counter restarts.
        clearfifo();

        // Packets stamped with the old tick numbering may still be in flight;
        // don't let them false-positive the desync detector.
        Net_SyncReset(MOVEFIFOSIZ);

        g_lateJoinFreeze = 0;
    }
    lateJoinPending = -1;
    // The joiner is now in the connect list; mmulti services it normally.
    mmulti_setextraslot(-1);

    LOG_F(INFO, "Player %d (%s) joined the game in progress", slot, g_player[slot].user_name);
    Bsprintf(buf, "%s^00 joined", g_player[slot].user_name);
    G_AddUserQuote(buf);
}

// Joiner: opens the streamed state and loads it, then catches up on the
// ticks played since (Net_LateJoinCatchUp) until the host's GO, while the
// match goes on. Exits the game if the state cannot be used.
static void Net_LoadLateJoinState(void)
{
    // One container (glue/nnbstate.h): opening it checks the game, the
    // host's build and data (LATEJOIN_STATE_FORMAT), size and CRC, and unpacks.
    nnb_state_t state;
    bool const opened = NNB_StateOpen(&state, snapshotIn.data, NNB_ChunkInSize(&snapshotIn),
                                      NNB_GAME_DUKE, LATEJOIN_STATE_FORMAT);
    Net_ClearLateJoinSnapshot();

    // A host of release 1.0.15 or older wrote a snapshot that depended on the
    // size of a pointer (its format's low byte, 4 or 8); this build reads
    // only the portable one, whatever its own pointer size.
    uint32_t const hostRevision = state.format & 0xff;
    if (!opened && state.game == NNB_GAME_DUKE && (hostRevision == 4 || hostRevision == 8))
    {
        LOG_F(ERROR, "Late join: the host (a %d-bit build) runs an older version of NNBuild", (int)hostRevision * 8);
#ifdef __EMSCRIPTEN__
        Net_WebRestart("menu", "The host runs an older version of NNBuild.");
#endif
        G_GameExit("Late join failed: the host runs an older version of NNBuild.");
    }
    if (!opened)
    {
        LOG_F(ERROR, "Late join: the state of the match could not be opened: %s", state.error);
        Bsnprintf(tempbuf, sizeof(tempbuf), "Late join failed: %s.", state.error);
        G_GameExit(tempbuf);
    }

    int32_t saveLen = 0, rngLen = 0;
    uint8_t const *const save = NNB_StateFind(&state, "SAVE", &saveLen);
    uint8_t const *const rngBytes = NNB_StateFind(&state, "RNG ", &rngLen);
    if (!save || !saveLen || !rngBytes || rngLen != LATEJOIN_RNG_COUNT * 4)
    {
        NNB_StateFree(&state);
        G_GameExit("Late join failed: the state of the match is missing a part.");
    }
    int32_t const tick = (int32_t)state.tick;
    LOG_F(INFO, "Late join: state of tick %d, savegame %d bytes", tick, saveLen);
    int32_t tickLen = 0, rewindLen = 0;
    uint8_t const *const tickBytes = NNB_StateFind(&state, "TICK", &tickLen);
    uint8_t const *const rewindBytes = NNB_StateFind(&state, "RWND", &rewindLen);
    lateJoinRewindHere = rewindBytes && rewindLen == (int32_t)sizeof(lateJoinRewind);
    if (lateJoinRewindHere)
        memcpy(&lateJoinRewind, rewindBytes, sizeof(lateJoinRewind));
    int32_t hostEveryOther = 0;
    if (tickBytes && tickLen >= 4)
    {
        nnb_reader_t tr = NNB_Reader(tickBytes, tickLen);
        hostEveryOther = (int32_t)NNB_Get32(&tr);
    }

    // The RNG state at that tick, applied after the load (below).
    nnb_reader_t rr = NNB_Reader(rngBytes, rngLen);
    for (int32_t i = 0; i < LATEJOIN_RNG_COUNT; i++)
        lateJoinGoRNG[i] = (int32_t)NNB_Get32(&rr);

    // The savegame is read by the game's own reader, from the file it reads.
    char temp[BMAX_PATH];
    if (g_modDir[0] != '/')
        Bsnprintf(temp, sizeof(temp), "%s/egamlj.sav", g_modDir);
    else
        Bstrcpy(temp, "egamlj.sav");

    buildvfs_FILE fil = buildvfs_fopen_write(temp);
    if (fil == NULL)
    {
        NNB_StateFree(&state);
        G_GameExit("Late join failed: can't write state snapshot.");
    }
    buildvfs_fwrite(save, 1, saveLen, fil);
    buildvfs_fclose(fil);
    NNB_StateFree(&state);

    Bstrncpyz(g_lateJoinStatus, "Catching up with the match", sizeof(g_lateJoinStatus));
    g_lateJoinPercent = 0;

    // Our own player is not in this world yet (the state is of the players
    // already in the match, with their roster); it comes in at the GO. The
    // load keeps the state's roster and tick count (g_netLateJoiner 3).
    G_MaybeAllocPlayer(myconnectindex);
    g_netLateJoiner = 3;
    // The fast replay would play every sound of the ticks it goes through.
    // (The game logic's own record of its sounds does not depend on this.)
    lateJoinSavedSoundToggle = ud.config.SoundToggle;
    ud.config.SoundToggle = 0;
    FX_StopAllSounds();

    LOG_F(INFO, "Late join: loading the state");
    multiflag = 0;
    g_dfStore = 1;   // (its blocks as they are, whole: Net_BuildLateJoinState)
    g_netStateWhole = 1;
    int const loadFailed = G_LoadPlayer(LATEJOIN_SAVE_SPOT);
    g_dfStore = 0;
    g_netStateWhole = 0;
    if (loadFailed)
        G_GameExit("Late join failed: couldn't load state snapshot.");

    int const mapIndex = ud.volume_number * MAXLEVELS + ud.level_number;
    if (static_cast<unsigned>(mapIndex) < ARRAY_SIZE(g_mapInfo))
    {
        auto const name = Menu_HaveUserMap() ? boardfilename : g_mapInfo[mapIndex].name;
        if (name)
            LOG_F(INFO, "Joined E%dL%d: %s", ud.volume_number + 1, ud.level_number + 1, name);
    }

    // RNG state lives outside the savegame snapshot, and so do these.
    Net_ApplyLateJoinRNG();
    everyothertime = hostEveryOther;
    if (lateJoinRewindHere)
        memcpy(&g_dukeRewind, &lateJoinRewind, sizeof(g_dukeRewind));

    // Who is in the match is the state's roster (the players at its tick),
    // as on the host: our own slot is not in it until the GO. The per-player
    // loops of a game tick go by these flags.
    {
        uint16_t mask = 0;
        int32_t p;
        TRAVERSE_CONNECT(p)
            mask |= 1u << p;
        for (p = 0; p < MAXPLAYERS; p++)
            g_player[p].connected = (mask >> p) & 1;
        LOG_F(INFO, "Late join: catching up with players 0x%x", mask);
    }
    screenpeek = connecthead;
    // The prediction keeps pointers to the game's variables and a copy of
    // the world; set it up for the state just loaded (with the pointers of
    // before the load, each tick's prediction reset put the game's weapon
    // variables back to the old, empty ones).
    Net_InitializePrediction();

    // Carry on from the state's tick, in the host's numbering, with the
    // inputs the host sends for every tick from it on.
    movefifoplc = movefifosendplc = tick;
    for (int32_t p = 0; p < MAXPLAYERS; p++)
        g_player[p].movefifoend = tick;
    while (!lateJoinTicks.empty() && lateJoinTicks.front().tick < tick)
        lateJoinTicks.pop_front();
    lateJoinCatchUpFrom = tick;
    lateJoinCatchUpMs = timerGetTicks();
    Net_NoteLateJoinProgress();
}

// Joiner, from G_MoveLoop while catching up: simulate the ticks whose input
// has come (for a while each frame, faster than real time), tell the host how
// far it has come, and come in at the GO.
void Net_LateJoinCatchUp(void)
{
    if (g_netLateJoiner != 3)
        return;

    uint32_t const start = timerGetTicks();
    int32_t const before = movefifoplc;
    while (!lateJoinTicks.empty() && lateJoinTicks.front().tick == movefifoplc
           && !(lateJoinGoTick >= 0 && movefifoplc >= lateJoinGoTick) && timerGetTicks() - start < 40)
    {
        Net_ApplyPendingDrops(DropPhase::CatchingUp);
        ljtick_t const &t = lateJoinTicks.front();
        for (int32_t p = 0; p < MAXPLAYERS; p++)
            if (t.mask & (1u << p))
            {
                inputfifo[t.tick & (MOVEFIFOSIZ - 1)][p] = t.in[p];
                g_player[p].movefifoend = t.tick + 1;
            }
        lateJoinTicks.pop_front();
        G_LateJoinSimTick();
    }
    // A departure at the admission tick need not have an input after it.
    Net_ApplyPendingDrops(DropPhase::CatchingUp);
    if (!lateJoinTicks.empty() && lateJoinTicks.front().tick != movefifoplc
        && !(lateJoinGoTick >= 0 && movefifoplc >= lateJoinGoTick))
    {
        LOG_F(ERROR, "Late join: input for tick %d came where tick %d was due", lateJoinTicks.front().tick, (int)movefifoplc);
        ud.config.SoundToggle = lateJoinSavedSoundToggle;
        G_GameExit("Late join failed: the match's inputs came out of order.");
    }

    uint32_t const now = timerGetTicks();
    static uint32_t lastSaid;
    static int32_t lastTick = -1;
    if (movefifoplc != before || now - lastSaid > 100)
    {
        if (movefifoplc != lastTick || now - lastSaid > 100)
        {
            nnb_writer_t w = NNB_Writer(buf, sizeof(buf));
            NNB_Put8(&w, PACKET_TYPE_LATEJOIN_CAUGHTUP);
            NNB_Put32(&w, (uint32_t)movefifoplc);
            mmulti_sendpacket(connecthead, (unsigned char *)&buf[0], w.len);
            lastSaid = now;
            lastTick = movefifoplc;
        }
        Net_NoteLateJoinProgress();
    }
    int32_t const behind = lateJoinTicks.empty() ? 0 : (int32_t)lateJoinTicks.size();
    int32_t const done = movefifoplc - lateJoinCatchUpFrom;
    g_lateJoinPercent = (done + behind) > 0 ? clamp(done * 100 / (done + behind), 0, 99) : 0;

    if ((int32_t)(now - lateJoinLastProgressMs) > NET_LATEJOIN_IDLE_MS)
    {
        ud.config.SoundToggle = lateJoinSavedSoundToggle;
        mmulti_logslotstate(connecthead, "timeout");
        G_GameExit("Timed out joining the game in progress (no data from host).");
    }

    if (lateJoinGoSlot != myconnectindex || movefifoplc < lateJoinGoTick)
        return;
    if (movefifoplc != lateJoinGoTick)
    {
        LOG_F(ERROR, "Late join: at tick %d, the match took us in at tick %d", (int)movefifoplc, lateJoinGoTick);
        ud.config.SoundToggle = lateJoinSavedSoundToggle;
        G_GameExit("Late join failed: the match went past the tick it took us in at.");
    }

    // Come in: the same steps as every other machine, at the same tick.
    int32_t const slot = lateJoinGoSlot;
    lateJoinGoSlot = -1;
    lateJoinGoTick = -1;
    LOG_F(INFO, "Late join: caught up on %d ticks in %u ms; coming in at tick %d", (int)movefifoplc - lateJoinCatchUpFrom,
          timerGetTicks() - lateJoinCatchUpMs, (int)movefifoplc);

    // The RNG state we reached ourselves must be the host's. (A match that
    // did not stop: the host named a tick it had not run yet, and sent no RNG
    // of it; the checks of the match and the state stream see to it.)
    bool const noStop = lateJoinGoNoStop;
    int32_t mine[LATEJOIN_RNG_COUNT];
    Net_TakeLateJoinRNG(mine);
    for (int32_t i = 0; i < LATEJOIN_RNG_WRANDOMSEED && !noStop; i++)
        if (mine[i] != lateJoinGoRNG[i])
        {
            LOG_F(WARNING, "Late join: our RNG %d is %d, the host's %d (out of sync)", i, mine[i], lateJoinGoRNG[i]);
            break;
        }

    ud.config.SoundToggle = lateJoinSavedSoundToggle;
    inputEpoch = lateJoinInputEpoch;
    Net_IntegrateLateJoin(slot, noStop);
    Net_ApplyConnectedMask(lateJoinGoMask);
    Net_RebuildConnectList();
    if (!noStop)
        Net_ApplyLateJoinRNG();
    screenpeek = myconnectindex;
    P_SpawnLateJoiner(myconnectindex);
    Net_DebugStateDump("joiner-spawn");
    if (noStop)
    {
        // In at the tick the host named, as everybody else: the host's tick
        // inputs go on from here (those that came meanwhile are read below),
        // each player's against its input of the tick just run, ours against
        // zero (Net_StartSlotInputs); our own inputs are numbered from here.
        int32_t const tick = movefifoplc;
        for (int32_t p = 0; p < MAXPLAYERS; p++)
            g_player[p].movefifoend = tick;
        // Level-start waits are counted from here, ours and the host's alike
        // (the host gave us its own count: Net_IntegrateLateJoin).
        for (int32_t p = 0; p < MAXPLAYERS; p++)
            g_player[p].playerreadyflag = 0;
        Net_StartSlotInputs(myconnectindex, tick);
        movefifosendplc = tick;
        g_asyncOutPrev = g_asyncOutCur = {};
        NNB_AsyncClockReset(&g_asyncClock);
        timerSlewClockStop();   // and a move of the input clock still being made
        NNB_AsyncOwedReset(&g_asyncOwed);
    }
    Net_InitializePrediction();
    lateJoinTicks.clear();
    g_netLateJoiner = 2;
    Bstrncpyz(g_lateJoinStatus, "Entering the level", sizeof(g_lateJoinStatus));
    g_lateJoinPercent = 100;
    if (noStop)
    {
        // Our clocks start now (the game's own, lockclock, is the match's and
        // goes on); the ticks that came while we caught up are read.
        totalclock = ototalclock;
        ready2send = 1;
        g_levelTextTime = 85;
        int32_t const held = (int32_t)lateJoinHeldTicks.size();
        while (!lateJoinHeldTicks.empty())
        {
            std::vector<uint8_t> const &t = lateJoinHeldTicks.front();
            int const len = min<int>((int)t.size(), (int)sizeof(packbuf));
            memcpy(packbuf, t.data(), len);
            Net_ReadHostTick(connecthead, len);
            lateJoinHeldTicks.pop_front();
        }
        // Those ticks need our inputs too (numbered from the tick we came in
        // at, as the host counts them): our input clock goes that far back,
        // and the next pass makes them at once (late at the host, which
        // carries them into its next tick), as the other games do.
        int32_t const behind = g_player[connecthead].movefifoend - g_player[myconnectindex].movefifoend;
        if (behind > 0)
            ototalclock -= TICSPERFRAME * behind;
        LOG_F(INFO, "Late join: in the match as player %d, the match did not stop (%d of its ticks came meanwhile)", myconnectindex, held);
        return;
    }
    Net_WaitForPlayers();
    G_ResetTimers();
    LOG_F(INFO, "Late join: in the match as player %d", myconnectindex);
}

// Existing peers: integrate a pending late join once every broadcast tick
// has been simulated, which matches the tick the master snapshotted.
void Net_PeerCheckLateJoin(void)
{
    DukePeerJoin go;
    while (peerJoins.take(movefifoplc, go))
    {
        Net_ApplyConnectedMask(go.mask);
        inputEpoch = go.epoch;
        Net_IntegrateLateJoin(go.slot, true);
        if (movefifoplc == go.tick)
            P_SpawnLateJoiner(go.slot);
        // A state from before the spawn (including the state of this
        // tick) has no newcomer, and cannot replay its GO.
        Net_StreamFloor(go.tick + 1);
        Net_DebugStateDump("peer-spawn");
        Net_InitializePredictionKeepView();
    }

    if (lateJoinGoSlot < 0 || lateJoinGoSlot == myconnectindex)
        return;
    if (myconnectindex == connecthead && !lateJoinGoNoStop)
        return;

    // The match did not stop: right before running the tick the host took the
    // newcomer in at (G_MoveLoop asks before every tick), here as on the host.
    // Else once every tick the host sent has run: it stopped there.
    if (lateJoinGoNoStop ? movefifoplc < lateJoinGoTick : g_player[connecthead].movefifoend > movefifoplc)
        return;  // Still have master ticks to simulate.
    if (lateJoinGoNoStop && movefifoplc != lateJoinGoTick)
        LOG_F(WARNING, "Late join: slot %d comes in at tick %d, which has run already (now %d)", lateJoinGoSlot,
              lateJoinGoTick, (int)movefifoplc);

    int32_t const slot = lateJoinGoSlot;
    lateJoinGoSlot = -1;
    if (myconnectindex == connecthead)
    {
        Net_IntegrateLateJoin(slot, true);
        // Every machine spawns the joiner into the same world with the same code.
        P_SpawnLateJoiner(slot);
        Net_DebugStateDump("host-spawn");
        Net_InitializePredictionKeepView();
        // The joiner's GUID arrives a little later (its name packet only flushes
        // once it is fully in the game), so score restoration is deferred until
        // then - see Net_MasterCheckRestore.
        g_slotAwaitingRestore[slot] = true;
        return;
    }
    // A lockstep host stopped the whole match at this tick.
    Net_ApplyConnectedMask(lateJoinGoMask);
    Net_ApplyLateJoinRNG();
    inputEpoch = lateJoinInputEpoch;
    Net_IntegrateLateJoin(slot, false);
    P_SpawnLateJoiner(slot);
    Net_DebugStateDump("peer-spawn");
    Net_InitializePrediction();
    Net_WaitForPlayers();
    G_ResetTimers();
}

// Master: tell a staged joiner what's going on, so it knows to stay out of the
// startup barriers and wait for the snapshot.
static void Net_AnnounceLateJoin(int32_t slot)
{
    nnb_writer_t w = NNB_Writer(packbuf, sizeof(packbuf));
    NNB_Put8(&w, PACKET_TYPE_LATEJOIN_ANNOUNCE);
    mmulti_sendpacket(slot, (unsigned char *)packbuf, w.len);
    Net_SendInitialSettingsTo(slot);
}

// The state of the match at the tick the host has simulated to (movefifoplc),
// as one container (glue/nnbstate.h): SAVE, the savegame the game's own writer
// makes; RNG, the RNG state at this tick, which the savegame does not fully
// hold (deathmatch late spawn placement consumes randomseed, and sync.cpp
// validates it). The container checks the joiner's build and data
// (LATEJOIN_STATE_FORMAT), size and CRC, and packs it. nullptr if it could not
// be written.

// <forRepair>: for a player already in the match (state sync,
// glue/nnbresync.h): the savegame's blocks are stored unpacked and so is the
// container, because that state goes as its difference from the last one.
static uint8_t *Net_BuildLateJoinState(int32_t *outLen, bool forRepair)
{
    *outLen = 0;
    // A repair's state is written straight to memory where that can be done
    // (savegame.cpp), with room in front for what goes before it here.
    // A newcomer's too, whole (g_netStateWhole): the container packs it.
    int32_t const memHead = NNB_STATE_HEAD + 8;
    g_dfStore = 1;
    g_netStateWhole = !forRepair;
    g_netSaveMemHead = memHead;
    int const saved = G_SavePlayer(LATEJOIN_SAVE_SPOT);
    g_dfStore = 0;
    g_netStateWhole = 0;
    g_dfSink = nullptr;
    g_netSaveMemHead = 0;
    int32_t memSize = 0, memCap = 0;
    uint8_t *const mem = G_TakeSaveMemory(&memSize, &memCap);
    if (saved)
    {
        free(mem);
        LOG_F(ERROR, "Late join: failed to write the state snapshot");
        return nullptr;
    }

    nnb_statewriter_t sw;
    int32_t saveLen = 0;
    bool haveSave = false;
    if (mem)
    {
        saveLen = memSize - memHead;
        NNB_StateBeginIn(&sw, mem, memCap, "SAVE", saveLen);
        haveSave = saveLen > 0;
    }
    else
    {
        int32_t const fil = kopen4loadfrommod("egamlj.sav", 0);
        if (fil == -1)
        {
            LOG_F(ERROR, "Late join: failed to read back the state snapshot");
            return nullptr;
        }
        saveLen = kfilelength(fil);
        NNB_StateBegin(&sw);
        uint8_t *const save = saveLen > 0 ? NNB_StateAdd(&sw, "SAVE", nullptr, saveLen) : nullptr;
        haveSave = save && kread(fil, save, saveLen) == saveLen;
        kclose(fil);
    }

    int32_t rng[LATEJOIN_RNG_COUNT];
    Net_TakeLateJoinRNG(rng);
    uint8_t rngBytes[LATEJOIN_RNG_COUNT * 4];
    nnb_writer_t rw = NNB_Writer(rngBytes, sizeof(rngBytes));
    for (int32_t i = 0; i < LATEJOIN_RNG_COUNT; i++)
        NNB_Put32(&rw, rng[i]);
    NNB_StateAdd(&sw, "RNG ", rngBytes, rw.len);

    // Game-tick counters the savegame does not hold (a load resets them):
    // everyothertime decides on which ticks walls animate and cyclers run.
    uint8_t tickBytes[4];
    nnb_writer_t tw = NNB_Writer(tickBytes, sizeof(tickBytes));
    NNB_Put32(&tw, (uint32_t)everyothertime);
    NNB_StateAdd(&sw, "TICK", tickBytes, tw.len);
    // Newcomers take the full ring. Live snapshots only need the positions
    // still reachable by a shot after a forward jump.
    if (!forRepair)
        NNB_StateAdd(&sw, "RWND", &g_dukeRewind, (int32_t)sizeof(g_dukeRewind));
    else if (myconnectindex == connecthead && g_netAsyncMode && !g_nnbNoLagComp)
        NNB_RewindWriteHistory(&sw, g_dukeRewind, movefifoplc);

    uint8_t *snap = NNB_StateFinish(&sw, NNB_GAME_DUKE, LATEJOIN_STATE_FORMAT, (uint32_t)movefifoplc, !forRepair, outLen);
    lateJoinStateCap = (snap && snap == mem) ? memCap : 0;
    if (!haveSave)
    {
        free(snap);
        snap = nullptr;
    }
    if (!snap)
        LOG_F(ERROR, "Late join: failed to put the state together");
    else if (!forRepair)
        LOG_F(INFO, "Late join: state of tick %d: %d bytes (savegame %d bytes) in %d chunks", (int)movefifoplc, *outLen,
              saveLen, (*outLen + SNAPSHOT_CHUNK_SIZE - 1) / SNAPSHOT_CHUNK_SIZE);
    return snap;
}

// Taking a newcomer in while the match goes on (NETCODE.md §2). The host
// writes the state down at the tick it has simulated to (T0) without
// stopping, and sends it a few pieces a frame. From T0 on it also sends the
// newcomer every player's input for each tick it broadcasts (LATEJOIN_INPUTS),
// and the world changes it schedules. The newcomer loads the state and
// simulates those ticks, faster than real time, telling the host how far it
// has come (LATEJOIN_CAUGHTUP). Once it is a few ticks behind, the match stops
// at the last tick the host sent; the newcomer simulates up to it, and every
// machine puts it in at that tick as before. The stop lasts about a round
// trip instead of the whole transfer.
#define LATEJOIN_STREAM_WINDOW 192  // state pieces in flight; the ring holds 512
#define LATEJOIN_INPUT_BATCH   8    // ticks in one LATEJOIN_INPUTS message
// This close behind, the match stops for it. What the newcomer says it has
// simulated is a round trip old when the host reads it (the inputs went out,
// were simulated, and the word came back), so that many ticks are allowed on
// top: without them a newcomer 200 ms away was never "near" except by luck
// (it took 6 to 56 seconds to come in, and one further away never did).
#define LATEJOIN_NEAR_TICKS    6
// From the state being written: a newcomer that has not caught up by then is
// given up (it can come again), so that one that can not keep up (a slow
// phone that simulates slower than the match runs) does not keep the place
// for good and every later newcomer waiting behind it.
#define LATEJOIN_CATCHUP_MS    120000
// Once the state is all sent, the newcomer loads it and then says how far it
// has come at least every 100 ms (LATEJOIN_CAUGHTUP). Silent this long, it is
// given up: a player that went away without a word takes the transport a
// minute or two to notice (its connection's own time-out).
#define LATEJOIN_SILENCE_MS    15000

static struct
{
    int      stage;        // 0: files; 1: write the state; 2: sending
    uint8_t *snap;
    int32_t  snapLen, snapNext, snapTotal;   // pieces: sent, in all
    int32_t  t0, fwdNext;  // the state's tick; the next tick whose input goes
    uint16_t mask;         // the players at T0
    int32_t  caughtUp;     // the tick the newcomer has simulated to (-1: none yet)
    uint32_t started;      // ms
    uint32_t stopped;      // ms: when the match stopped for it
    const char *why;
} ljs = { 0, nullptr, 0, 0, 0, 0, 0, 0, -1, 0, 0, nullptr };

static void Net_LateJoinNoteCaughtUp(int32_t slot, int32_t tick)
{
    if (slot == lateJoinPending && ljs.stage >= 2)
        ljs.caughtUp = tick;
}

// The newcomer being sent the inputs, or -1.
static int32_t Net_LateJoinStreamSlot(void)
{
    return (ljs.stage >= 2 && lateJoinPending >= 0) ? lateJoinPending : -1;
}

// Once the current map files have been offered, the snapshot and the tick
// admitting this player must still belong to that map. An async GO precedes
// the tick that adds the slot to the recipients of the next map transfer.
bool Net_MapChangeWaitingForJoin(void)
{
    return g_lateJoinFreeze || (lateJoinPending >= 0 && ljs.stage != 0) || lateJoinGoSlot >= 0;
}

static void Net_LateJoinStreamFree(void)
{
    free(ljs.snap);
    ljs.snap = nullptr;
    ljs.stage = 0;
    ljs.caughtUp = -1;
}

// Every player's input for the ticks broadcast since the last call.
static void Net_LateJoinForwardInputs(int32_t slot)
{
    while (ljs.fwdNext < movefifosendplc)
    {
        int32_t const count = min<int32_t>(LATEJOIN_INPUT_BATCH, movefifosendplc - ljs.fwdNext);
        nnb_writer_t w = NNB_Writer(packbuf, sizeof(packbuf));
        NNB_Put8(&w, PACKET_TYPE_LATEJOIN_INPUTS);
        NNB_Put32(&w, (uint32_t)ljs.fwdNext);
        NNB_Put8(&w, count);
        NNB_Put16(&w, ljs.mask);
        for (int32_t t = ljs.fwdNext; t < ljs.fwdNext + count; t++)
            for (int32_t p = 0; p < MAXPLAYERS; p++)
                if (ljs.mask & (1u << p))
                {
                    input_t const &in = inputfifo[t & (MOVEFIFOSIZ - 1)][p];
                    NNB_Put32(&w, in.bits);
                    NNB_Put32(&w, in.extbits);
                    NNB_Put16(&w, (uint16_t)in.fvel);
                    NNB_Put16(&w, (uint16_t)in.svel);
                    NNB_Put32(&w, (uint32_t)in.q16avel);
                    NNB_Put32(&w, (uint32_t)in.q16horz);
                }
        mmulti_sendpacket(slot, (unsigned char *)packbuf, w.len);
        ljs.fwdNext += count;
    }
}

// A snapshot may be in flight when an existing player leaves. Finish
// forwarding the ticks *before* the removal with the original roster,
// then put the departure and all subsequent input on the same ordered
// channel. Before a snapshot exists the save already covers the change.
static int32_t Net_LateJoinDrop(uint16_t remaining)
{
    int32_t const joiner = Net_LateJoinStreamSlot();
    if (joiner >= 0)
    {
        Net_LateJoinForwardInputs(joiner);
        ljs.mask = remaining;
    }
    return joiner;
}

// Host, every frame from the newcomer's answer to its coming in: the next
// step. 1: the newcomer is close enough to stop the match for; 0: not yet;
// -1: give up (ljs.why).
// The newcomer's connection: still there. A page that was closed, or a
// player that went away without a word (its silence ended the connection),
// leaves the place taken at the transport (mmulti_slotconnected) until the
// game lets it go (mmulti_slotgone), so both are looked at.
static bool Net_LateJoinerThere(int32_t slot)
{
    return slot >= 0 && mmulti_slotconnected(slot) && !mmulti_slotgone(slot);
}

static int Net_LateJoinStreamStep(int32_t slot)
{
    if (!Net_LateJoinerThere(slot))
    {
        ljs.why = "it went away";
        return -1;
    }

    switch (ljs.stage)
    {
    case 0:
    {
        // The current user map must be there before the state is loaded.
        // (The packs went when it was staged, before it compiled its scripts.)
        g_pumpMatchDuringTransfer = true;   // the match goes on while the files go
        if (!Net_SendGameFiles(slot))
        {
            g_pumpMatchDuringTransfer = false;
            ljs.why = "the level's files did not reach it";
            return -1;
        }
        g_pumpMatchDuringTransfer = false;
        // What the other players chose for themselves; it is not in the state.
        Net_SendPlayerInfoTo(slot);
        ljs.stage = 1;
        return 0;
    }

    case 1:
    {
        ljs.snap = Net_BuildLateJoinState(&ljs.snapLen);
        if (!ljs.snap)
        {
            ljs.why = "the state of the match could not be written down";
            return -1;
        }
        ljs.snapNext = 0;
        ljs.snapTotal = (ljs.snapLen + SNAPSHOT_CHUNK_SIZE - 1) / SNAPSHOT_CHUNK_SIZE;
        ljs.t0 = ljs.fwdNext = movefifoplc;
        ljs.mask = Net_ConnectedMask();
        ljs.caughtUp = -1;
        ljs.started = timerGetTicks();
        if (ljs.snapTotal <= 0 || ljs.snapTotal > 65535)
        {
            ljs.why = "the state of the match is too big";
            return -1;
        }
        // World changes scheduled before T0 and still to come.
        for (int32_t i = 0; i < g_hostEventCount; i++)
            Net_SendHostEventTo(slot, g_hostEvents[i]);
        ljs.stage = 2;
    }
    // fall through
    default:
        if (Net_ConnectedMask() != ljs.mask)
        {
            ljs.why = "a player left the match meanwhile";
            return -1;
        }
        if (!Net_LateJoinerThere(slot))
        {
            ljs.why = "it went away";
            return -1;
        }
        if (timerGetTicks() - ljs.started > LATEJOIN_CATCHUP_MS)
        {
            ljs.why = "it did not catch up with the match in time";
            return -1;
        }
        if (ljs.snapNext >= ljs.snapTotal && NNB_SilenceFor(&g_slotHeard, slot, timerGetTicks()) > LATEJOIN_SILENCE_MS)
        {
            ljs.why = "it stopped answering";
            return -1;
        }
        {
            int const chunk = SNAPSHOT_CHUNK_SIZE;
            uint8_t pkt[1 + NNB_CHUNK_HEAD + SNAPSHOT_CHUNK_MAX];
            while (ljs.snapNext < ljs.snapTotal && mmulti_slotwindow(slot) < LATEJOIN_STREAM_WINDOW)
            {
                int32_t const off = ljs.snapNext * chunk;
                int const len = min<int32_t>(chunk, ljs.snapLen - off);
                pkt[0] = PACKET_TYPE_SNAPSHOT_CHUNK;
                NNB_ChunkPut16(pkt + 1, (uint32_t)ljs.snapNext);
                NNB_ChunkPut16(pkt + 3, (uint32_t)ljs.snapTotal);
                NNB_ChunkPut16(pkt + 5, (uint32_t)len);
                memcpy(pkt + 1 + NNB_CHUNK_HEAD, ljs.snap + off, len);
                mmulti_sendpacket(slot, pkt, 1 + NNB_CHUNK_HEAD + len);
                ljs.snapNext++;
            }
            if (ljs.snapNext >= ljs.snapTotal && ljs.snap)
            {
                LOG_F(INFO, "Late join: state sent in %u ms", timerGetTicks() - ljs.started);
                free(ljs.snap);
                ljs.snap = nullptr;
            }
        }
        Net_LateJoinForwardInputs(slot);
        if (ljs.snapNext < ljs.snapTotal || ljs.caughtUp < 0)
            return 0;
        return movefifosendplc - ljs.caughtUp <= LATEJOIN_NEAR_TICKS + (mmulti_slotrtt(slot) * REALGAMETICSPERSEC + 999) / 1000;
    }
}

// ---------------------------------------------------------------------------
// State sync (glue/nnbresync.h): the host's state of the match is the truth.
//
// A player whose state is not the host's any more (the check of every tick
// finds it, on the host and on the player), or who has fallen far behind the
// match, gets the host's state of one tick and takes it in place: it loads
// it between two frames, runs the ticks played since again from the inputs
// it already holds (silently), and plays on. Nobody else notices and the
// match does not stop. Up to 1.0.38 that player left the match and joined it
// again. Peer-to-peer matches (/n1) have no host whose state could be sent.
//
// The state is the one a newcomer loads, written unpacked
// (Net_BuildLateJoinState with forRepair) so that the second one a player
// needs goes as its difference from the first.
//
//   NNB_RESYNC_TEST=<n>   (player) ask for the state every n ticks although
//                         nothing is wrong: every load must leave it in sync
//   NNB_RESYNC_EVERY=<ms> (host) least time between two states for a player
//   NNB_DESYNC_AT / NNB_DESYNC_EVERY  (player) spoil the game on purpose
// ---------------------------------------------------------------------------
static nnb_resynchost_t   resyncHost[MAXPLAYERS];
static nnb_resyncplayer_t resyncPlayer;
// The state stream waits for a newcomer's own input (glue/nnbstream.h,
// NNB_StreamHostNewcomer).
static void Net_StreamHeard(int slot, bool newcomer)
{
    if (newcomer)
        NNB_StreamHostNewcomer(&streamHost, slot);
    else
        NNB_StreamHostHeard(&streamHost, slot);
}

// A player taken in while the match runs (lateJoinGoNoStop): its inputs start
// at tick <tick> of the count that goes on, on every machine alike. The host's
// tick inputs carry each player's as the change from its input of the tick
// before, so that one is zero for the newcomer everywhere (its row held
// whatever an earlier player of the place left there, or nothing); the
// host numbers its inputs from <tick> (glue/nnbasync.h); and its first state
// of the stream is a key.
static void Net_StartSlotInputs(int32_t slot, int32_t tick)
{
    inputfifo[(tick - 1) & (MOVEFIFOSIZ - 1)][slot] = {};
    g_player[slot].movefifoend = tick;
    NNB_AsyncInReset(&g_asyncIn[slot]);
    g_asyncIn[slot].next = tick;
    g_asyncInLast[slot] = g_asyncInCarry[slot] = {};
    NNB_AsyncBaseReset(&g_asyncBase[slot]);
    NNB_StreamPeerReset(&streamHost.peer[slot]);
}
static void Net_StreamFloor(int32_t tick) { NNB_StreamPlayerFloor(&streamPlayer, tick); }
static int32_t            resyncSavedSound;
static hostevent_t        resyncFired[64];      // player: world changes of the last ticks (run again after a state)
static int32_t            resyncFiredCount;

bool Net_ResyncApplies(void)
{
    return numplayers > 1 && !g_networkBroadcastMode && (ud.gm & MODE_GAME) && (!g_netLateJoiner || g_netLateJoiner == 2);
}

bool Net_ResyncQuiet(void) { return NNB_ResyncPlayerQuiet(&resyncPlayer); }

static void Net_ResyncNoteHostEvent(hostevent_t const &ev)
{
    if (myconnectindex == connecthead)
        return;
    if (resyncFiredCount == (int32_t)ARRAY_SIZE(resyncFired))
        memmove(&resyncFired[0], &resyncFired[1], sizeof(resyncFired[0]) * --resyncFiredCount);
    resyncFired[resyncFiredCount++] = ev;
}

// The count of ticks starts again (a level, a newcomer taken in): a state on
// its way is of the old count. What a player holds stays the base of its next
// one; if the two ends do not agree on it any more, the player says so and
// gets a whole one.
static void Net_ResyncNewCount(void)
{
    G_DemoNewCount();
    NNB_FireFeedback() = {};
    NNB_ZpReset();
    Net_ResetEffects();
    NNB_ResyncHostNewCount(resyncHost, MAXPLAYERS);
    if (NNB_ResyncPlayerNewCount(&resyncPlayer))
        ud.config.SoundToggle = resyncSavedSound;
    resyncFiredCount = 0;
    NNB_StreamHostNewCount(&streamHost);
    NNB_StreamPlayerNewCount(&streamPlayer);
}

static void Net_ResyncGotAsk(int32_t from, int why, int32_t tick, int32_t base)
{
    if ((unsigned)from < MAXPLAYERS && from != myconnectindex && g_player[from].connected)
        NNB_ResyncHostAsked(&resyncHost[from], why, tick, base, timerGetTicks());
}

static void Net_ResyncGotDone(int32_t from, int32_t tick, int32_t at, bool ok)
{
    if ((unsigned)from >= MAXPLAYERS || from == myconnectindex)
        return;
    if (NNB_StreamHostAck(&streamHost, from, at, ok))   // (the answer to a key of the state stream)
        return;
    char text[256];
    // Its values are compared again from the tick it plays on from.
    if (NNB_ResyncHostAnswered(&resyncHost[from], g_player[from].user_name, tick, at, ok, timerGetTicks(), text, sizeof(text)))
        NNB_SyncForgive(&g_syncCheck, from, at);
    if (text[0])
        LOG_F(INFO, "%s", text);
}

static void Net_ResyncGotPiece(const uint8_t *piece, int len)
{
    NNB_ResyncPlayerPiece(&resyncPlayer, piece, len);
}

// Player: loads the host's state (an unpacked container) in place and makes
// its tick the next one to run. Returns NULL, or why it could not.
// <stream>: one of the states that come all the time (the state stream): it
// says nothing.
static const char *Net_ResyncLoad(const uint8_t *container, int32_t size, int32_t *outTick, bool stream = false, bool ahead = false)
{
    double const t0 = timerGetFractionalTicks();
    nnb_state_t state;
    if (!NNB_StateOpenEx(&state, container, size, NNB_GAME_DUKE, LATEJOIN_STATE_FORMAT, true))
        return state.error;
    int32_t saveLen = 0, rngLen = 0, tickLen = 0;
    uint8_t const *const save = NNB_StateFind(&state, "SAVE", &saveLen);
    uint8_t const *const rngBytes = NNB_StateFind(&state, "RNG ", &rngLen);
    uint8_t const *const tickBytes = NNB_StateFind(&state, "TICK", &tickLen);
    if (!save || !saveLen || !rngBytes || rngLen != LATEJOIN_RNG_COUNT * 4)
    {
        NNB_StateFree(&state);
        return "it is missing a part";
    }
    int32_t const tick = (int32_t)state.tick;

    // The match's inputs from that tick on have to be here still: the ticks
    // since are run again from them (or, when the state is ahead of this
    // computer, the match goes on from it).
    int32_t newest = 0;
    for (int32_t p = 0; p < MAXPLAYERS; p++)
        if (g_player[p].connected)
            newest = max<int32_t>(newest, g_player[p].movefifoend);
    if (g_nnbDemoMode != NNB_DEMOMODE_PLAY && (tick > g_player[connecthead].movefifoend || newest - tick > MOVEFIFOSIZ - 4))
    {
        NNB_StateFree(&state);
        return "the match's inputs since its tick are not here any more";
    }

    int32_t hostEveryOther = 0;
    if (tickBytes && tickLen >= 4)
    {
        nnb_reader_t tr = NNB_Reader(tickBytes, tickLen);
        hostEveryOther = (int32_t)NNB_Get32(&tr);
    }
    nnb_reader_t rr = NNB_Reader(rngBytes, rngLen);
    int32_t rng[LATEJOIN_RNG_COUNT];
    for (int32_t i = 0; i < LATEJOIN_RNG_COUNT; i++)
        rng[i] = (int32_t)NNB_Get32(&rr);


    // What is this computer's own and a saved game holds anyway: the menu,
    // the view, the map as far as seen, a few settings.
    auto const myGm = ud.gm;
    int32_t const myScreenpeek = screenpeek;
    auto const myAutoRun = ud.auto_run;
    auto const myCrosshair = ud.crosshair;
    // Fury's cap_screensize script announces the HUD when screen_size
    // changes. Its last observed size belongs to this display. Installing
    // the dedicated server's value makes every state look like a resize.
    bool const keepHudSize = FURY && !ahead;
    int const lastHudSize = keepHudSize ? Gv_GetVarByLabel("last_ssize", ud.screen_size, -1, -1) : 0;
    auto const myMusicEpisode = ud.music_episode;
    auto const myMusicLevel = ud.music_level;
    extern int g_restorePalette;
    int const restorePalette = g_restorePalette;
    auto const viewer = g_player[myScreenpeek].ps;
    int const viewPalette = viewer ? viewer->palette : -1;
    // The view from behind (F7): a key of this computer's, set in its own
    // copy of its player alone. (Taken from the host's state, ten times a
    // second, it went back to the view from the eyes at once.)
    auto const local = g_player[myconnectindex].ps;
    int16_t const myOverShoulder = local ? local->over_shoulder_on : 0;
    // A joining slot can have zero zoom until its first new game. Neither
    // the server's view nor a rollback should change the local map scale.
    int const myZoom = local && local->zoom > 0 ? local->zoom : PLAYER_MAP_ZOOM;
    static decltype(show2dsector) myMap;
    Bmemcpy(myMap, show2dsector, sizeof(myMap));
    if (!ahead)
        S_ResyncNoteVoices();   // what it hears goes on
    // A model's animation clock is the drawing code's, counted on this
    // computer's clock: the host's, taken ten times a second, would start
    // every model's animation again each time.
    static struct { int16_t picnum, statnum, cur; uint32_t tims; } myModels[MAXSPRITES];
    if (stream)
        for (int32_t i = 0; i < MAXSPRITES; i++)
            myModels[i] = { sprite[i].picnum, sprite[i].statnum, spriteext[i].mdanimcur, spriteext[i].mdanimtims };
    // The arrays a script's drawing events write (Ion Fury's messages on
    // screen, display_quote): the host's are of its own picture, or none
    // (a server draws nothing). Taken from it ten times a second, a message
    // was gone a tenth of a second after it came. (A run ahead puts back
    // this computer's own, as they were before it.)
    static std::vector<std::pair<int, std::vector<uint8_t>>> myDrawn;
    myDrawn.clear();
    if (!ahead)
        for (int i = 0; i < g_gameArrayCount; i++)
            if (g_gameArrayDrawn[i] && aGameArrays[i].pValues)
            {
                auto const *const from = (uint8_t const *)aGameArrays[i].pValues;
                myDrawn.emplace_back(i, std::vector<uint8_t>(from, from + Gv_GetArrayAllocSize(i)));
            }

    // The savegame is read where it lies in the state, not from a file.
    int32_t const oddBefore = g_dfStoreOdd;
    g_netResyncLoading = 1;
    g_dfStore = 1;
    g_netLoadMem = save;
    g_netLoadMemSize = saveLen;
    multiflag = 0;
    // Keep both world samples when the state replaces the same tick.
    // A speculative restore has its own saved interpolation list.
    bool const jumped = !ahead && tick > movefifoplc;
    int const failed = G_LoadPlayer(LATEJOIN_SAVE_SPOT, ahead || (stream && tick == movefifoplc));
    g_netLoadMem = nullptr;
    g_netLoadMemSize = 0;
    g_dfStore = 0;
    g_netResyncLoading = 0;
    if (!failed && jumped)
        NNB_RewindReadHistory(&state, g_dukeRewind, tick, numsectors);
    NNB_StateFree(&state);
    if (failed)
        return "the game could not load it";

    ud.gm = myGm;
    screenpeek = myScreenpeek;
    if (g_player[myconnectindex].ps)
    {
        g_player[myconnectindex].ps->over_shoulder_on = myOverShoulder;
        g_player[myconnectindex].ps->zoom = myZoom;
    }
    ud.auto_run = myAutoRun;
    ud.crosshair = myCrosshair;
    if (keepHudSize)
        Gv_SetVarByLabel("last_ssize", lastHudSize, -1, -1);
    ud.music_episode = myMusicEpisode;
    ud.music_level = myMusicLevel;
    if (g_player[screenpeek].ps && viewPalette == g_player[screenpeek].ps->palette)
        g_restorePalette = restorePalette;
    Bmemcpy(show2dsector, myMap, sizeof(myMap));
    if (!ahead)
        S_ResyncStopStrayVoices();
    for (auto const &d : myDrawn)
        if (aGameArrays[d.first].pValues && Gv_GetArrayAllocSize(d.first) == d.second.size())
            Bmemcpy(aGameArrays[d.first].pValues, d.second.data(), d.second.size());
    if (stream)
        for (int32_t i = 0; i < MAXSPRITES; i++)
            if (sprite[i].statnum != MAXSTATUS && myModels[i].statnum != MAXSTATUS && sprite[i].picnum == myModels[i].picnum)
            {
                spriteext[i].mdanimcur = myModels[i].cur;
                spriteext[i].mdanimtims = myModels[i].tims;
            }

    // What the savegame does not hold, as for a newcomer.
    Bmemcpy(lateJoinGoRNG, rng, sizeof(lateJoinGoRNG));
    Net_ApplyLateJoinRNG();
    everyothertime = hostEveryOther;
    // Play on from the state's tick: the ticks since are run again from the
    // inputs in the FIFO, by the tick loop.
    movefifoplc = tick;
    // (The match run ahead is taken back to where it was: the prediction and
    // the sync check go on as they were.)
    if (ahead)
    {
        *outTick = tick;
        return nullptr;
    }
    Net_InitializePredictionKeepView();
    NNB_SyncRewind(&g_syncCheck, tick);
    // World changes the host scheduled that had fired since.
    int32_t kept = 0;
    for (int32_t i = 0; i < resyncFiredCount; i++)
        if (resyncFired[i].tick > tick)
            Net_QueueHostEvent(resyncFired[i]);
        else
            resyncFired[kept++] = resyncFired[i];
    resyncFiredCount = kept;

    if (!stream)
        LOG_F(INFO, "State sync: the state of tick %d loaded in %.1f ms", tick, timerGetFractionalTicks() - t0);
    // Blocks the host's build keeps in another size than this one does (a
    // 64-bit host and a 32-bit player): said once, for whoever looks into a
    // difference between two such builds.
    static bool saidOdd;
    if (g_dfStoreOdd != oddBefore && !saidOdd)
    {
        saidOdd = true;
        LOG_F(INFO, "State sync: %d blocks of the host's state are of another size in this build", g_dfStoreOdd - oddBefore);
    }
    *outTick = tick;
    return nullptr;
}

// ---------------------------------------------------------------------------
// The match run ahead of itself (zero ping, glue/nnbahead.h, net_ahead.cpp):
// its state is written as for the state stream and taken back in place after
// each run. Kept beside it: what of this computer's own a tick changes and a
// load does not put back.
// ---------------------------------------------------------------------------
extern int user_quote_time[MAXUSERQUOTES];
static uint8_t *aheadState;
static int32_t aheadLen, aheadCap;
static struct
{
    interp_int32_t interps[MAXINTERPOLATIONS];
    int32_t interpolationCnt;
    int startOfDynamic;
    unsigned int moveThingsCount;
    int userQuoteTime[MAXUSERQUOTES];
    int pub, pus, showShareware;
    char rtsPlaying, earthquakeTime;
    int16_t cameraSprite;
    int32_t eog;
    // The end of a level: the mode and where it goes. A run in which a level
    // ends (this player pressed its button: zero ping, environment) sets
    // them, and the load that takes the run back keeps this computer's mode
    // as it finds it: the level ended here alone, into the level it was,
    // and this player was on another map than the others.
    int32_t gm;
    int32_t levelNumber;
    int16_t fromBonus, secretLevel;
    short globalRandom;
    randomseed_t random;
    int32_t randomSeed;
} aheadKeep;

bool Net_AheadSave(void)
{
    // The last state's block is written over (G_GiveSaveMemory).
    if (aheadState && aheadCap)
        G_GiveSaveMemory(aheadState, aheadCap);
    else
        free(aheadState);
    // The per-actor variables stay out: the run's writes to them are logged
    // and taken back (gamevars.h).
    Gv_AheadForget();
    g_localPredictionCheckpoint = true;
    aheadState = Net_BuildLateJoinState(&aheadLen, true);
    g_localPredictionCheckpoint = false;
    aheadCap = lateJoinStateCap;
    if (!aheadState)
        return false;
    auto &k = aheadKeep;
    k.interpolationCnt = g_interpolationCnt;
    Bmemcpy(k.interps, interps, sizeof(interps[0]) * g_interpolationCnt);
    k.startOfDynamic = startofdynamicinterpolations;
    k.moveThingsCount = g_moveThingsCount;
    Bmemcpy(k.userQuoteTime, user_quote_time, sizeof(k.userQuoteTime));
    k.pub = pub, k.pus = pus, k.showShareware = g_showShareware;
    k.rtsPlaying = g_RTSPlaying, k.earthquakeTime = g_earthquakeTime;
    k.cameraSprite = ud.camerasprite;
    k.eog = ud.eog;
    k.gm = ud.gm;
    k.levelNumber = ud.level_number, k.fromBonus = ud.from_bonus, k.secretLevel = ud.secretlevel;
    k.globalRandom = g_globalRandom, k.random = g_random, k.randomSeed = randomseed;
    return true;
}

bool Net_AheadRestore(void)
{
    int32_t tick = 0;
    g_localPredictionCheckpoint = true;
    const char *const err = aheadState ? Net_ResyncLoad(aheadState, aheadLen, &tick, false, true) : "nothing was kept";
    g_localPredictionCheckpoint = false;
    Gv_AheadForget();   // (if the load failed before its variables)
    auto const &k = aheadKeep;
    g_interpolationCnt = k.interpolationCnt;
    Bmemcpy(interps, k.interps, sizeof(interps[0]) * k.interpolationCnt);
    startofdynamicinterpolations = k.startOfDynamic;
    g_moveThingsCount = k.moveThingsCount;
    Bmemcpy(user_quote_time, k.userQuoteTime, sizeof(k.userQuoteTime));
    pub = k.pub, pus = k.pus, g_showShareware = k.showShareware;
    g_RTSPlaying = k.rtsPlaying, g_earthquakeTime = k.earthquakeTime;
    ud.camerasprite = k.cameraSprite;
    ud.eog = k.eog;
    ud.gm = k.gm;
    ud.level_number = k.levelNumber, ud.from_bonus = k.fromBonus, ud.secretlevel = k.secretLevel;
    g_globalRandom = k.globalRandom, g_random = k.random, randomseed = k.randomSeed;
    if (err)
        LOG_F(WARNING, "Zero ping: the match run ahead could not be taken back (%s)", err);
    return !err;
}

// A player's input in the tick being run ahead: as far as this computer has
// the player's inputs (this player's own in the run, not in the run without
// it), none after them. Nothing in it that is not the game's: pausing, saving.
void Net_AheadInput(int playerNum, input_t *out)
{
    int32_t const tick = movefifoplc;
    auto const &pl = g_player[playerNum];
    bool const own = playerNum == myconnectindex;
    // The host queues bot commands just like any other player's. Reuse
    // those already received, including while predicting a local shot.
    if ((own && g_nnbAhead != 1) || tick >= pl.movefifoend)
    {
        *out = {};
        return;
    }
    *out = inputfifo[tick & (MOVEFIFOSIZ - 1)][playerNum];
    out->bits &= ~(BIT(SK_PAUSE) | BIT(SK_MULTIFLAG));
    if (own)
        out->extbits &= ~(EXTBIT_REWIND_MASK | EXTBIT_ZPMATCH_MASK);
}

// ---------------------------------------------------------------------------
// Demos (demo.cpp, glue/nnbdemo.h): the state a demo holds is the one a player
// of the match is sent, and where everybody was in the ticks before (lag
// compensation), which a player of the match knows by itself.
// ---------------------------------------------------------------------------
uint8_t *Net_DemoState(int32_t *size)
{
    int32_t len;
    uint8_t *const state = Net_BuildLateJoinState(&len, true);
    if (!state)
        return nullptr;
    int32_t const rewind = ud.multimode > 1 ? (int32_t)sizeof(g_dukeRewind) : 0;
    auto const out = (uint8_t *)malloc((size_t)(4 + rewind + len));
    if (out)
    {
        NNB_StatePut32(out, (uint32_t)rewind);
        memcpy(out + 4, &g_dukeRewind, (size_t)rewind);
        memcpy(out + 4 + rewind, state, (size_t)len);
        *size = 4 + rewind + len;
    }
    free(state);
    return out;
}

// The world becomes a demo's state. <newLevel>: it is not of the level that is
// loaded; the state is then taken as a newcomer takes the match's.
// Returns NULL, or why it could not be.
const char *Net_DemoLoad(const uint8_t *bytes, int32_t size, bool newLevel)
{
    int32_t const rewind = size >= 4 ? (int32_t)NNB_StateGet32(bytes) : -1;
    if (rewind < 0 || rewind > size - 4 || (rewind && rewind != (int32_t)sizeof(g_dukeRewind)))
        return "its states are of another version of NNBuild";
    const uint8_t *const container = bytes + 4 + rewind;
    size -= 4 + rewind;
    resyncFiredCount = 0;
    int32_t tick = 0;
    if (!newLevel)
    {
        if (const char *const why = Net_ResyncLoad(container, size, &tick, true))
            return why;
    }
    else
    {
        nnb_state_t state;
        if (!NNB_StateOpenEx(&state, container, size, NNB_GAME_DUKE, LATEJOIN_STATE_FORMAT, true))
            return state.error;
        int32_t saveLen = 0, rngLen = 0, tickLen = 0;
        uint8_t const *const save = NNB_StateFind(&state, "SAVE", &saveLen);
        uint8_t const *const rngBytes = NNB_StateFind(&state, "RNG ", &rngLen);
        uint8_t const *const tickBytes = NNB_StateFind(&state, "TICK", &tickLen);
        if (!save || !saveLen || !rngBytes || rngLen != LATEJOIN_RNG_COUNT * 4)
        {
            NNB_StateFree(&state);
            return "a state in it is missing a part";
        }
        nnb_reader_t rr = NNB_Reader(rngBytes, rngLen);
        for (int32_t i = 0; i < LATEJOIN_RNG_COUNT; i++)
            lateJoinGoRNG[i] = (int32_t)NNB_Get32(&rr);
        int32_t hostEveryOther = 0;
        if (tickBytes && tickLen >= 4)
        {
            nnb_reader_t tr = NNB_Reader(tickBytes, tickLen);
            hostEveryOther = (int32_t)NNB_Get32(&tr);
        }
        tick = (int32_t)state.tick;

        g_netLateJoiner = 3;
        g_dfStore = 1;
        g_netLoadMem = save;
        g_netLoadMemSize = saveLen;
        multiflag = 0;
        int const failed = G_LoadPlayer(LATEJOIN_SAVE_SPOT);
        g_netLoadMem = nullptr;
        g_netLoadMemSize = 0;
        g_dfStore = 0;
        g_netLateJoiner = 0;
        NNB_StateFree(&state);
        if (failed)
            return "the game could not load a state of it";
        Net_ApplyLateJoinRNG();
        everyothertime = hostEveryOther;
    }
    if (rewind)
        memcpy(&g_dukeRewind, bytes + 4, sizeof(g_dukeRewind));
    movefifoplc = movefifosendplc = tick;
    for (int32_t p = 0; p < MAXPLAYERS; p++)
        g_player[p].movefifoend = tick;
    g_hostEventCount = 0;
    return nullptr;
}

// What the two sequencers (glue/nnbresync.h) need of this game.
struct DukeResyncHost
{
    bool there(int p) { return p != myconnectindex && g_player[p].connected && !g_player[p].isBot && mmulti_slotconnected(p); }
    const char *name(int p) { return g_player[p].user_name; }
    bool differs(int p) { return NNB_SyncPlayerDiffers(&g_syncCheck, p); }
    int32_t firstTick() { return g_syncCheck.firstTick; }
    bool mayWrite() { return !g_lateJoinFreeze && lateJoinGoSlot < 0; }
    uint8_t *write(int32_t *size, int32_t *tick)
    {
        double const t0 = timerGetFractionalTicks();
        *tick = movefifoplc;
        uint8_t *const state = Net_BuildLateJoinState(size, true);
        if (state)
            LOG_F(INFO, "State sync: the state of tick %d (%d bytes) written in %.1f ms", (int)movefifoplc, *size,
                  timerGetFractionalTicks() - t0);
        return state;
    }
    int chunk() { return SNAPSHOT_CHUNK_SIZE; }
    bool room(int p) { return mmulti_slotwindow(p) < 192; }
    int keyBudget(int p, int bytes) { return mmulti_keybudget(p, bytes); }
    void send(int p, int id, const uint8_t *piece, int len, bool key = false)
    {
        uint8_t pkt[2 + NNB_RESYNC_PIECE_HEAD + NNB_RESYNC_PIECE_MAX];
        pkt[0] = PACKET_TYPE_RESYNC_CHUNK;
        pkt[1] = (uint8_t)id;
        memcpy(pkt + 2, piece, len);
        if (key) mmulti_sendkey(p, pkt, 2 + len);
        else mmulti_sendpacket(p, pkt, 2 + len);
    }
    void say(int level, const char *text)
    {
        if (level == NNB_RESYNC_SAY_WARN)
            LOG_F(WARNING, "%s", text);
        else
            LOG_F(INFO, "%s", text);
    }
};

struct DukeResyncPlayer
{
    int32_t tick() { return movefifoplc; }
    int32_t hostEnd()
    {
        int32_t const end = peerJoins.readyEnd(g_player[connecthead].movefifoend);
        return !g_pendingDrops.empty() && g_pendingDrops.front().tick < end ? g_pendingDrops.front().tick : end;
    }
    bool differs(int32_t *tick)
    {
        if (!NNB_SyncPlayerDiffers(&g_syncCheck, connecthead))
            return false;
        *tick = g_syncCheck.firstTick;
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
        uint8_t pkt[16];
        nnb_writer_t w = NNB_Writer(pkt, sizeof(pkt));
        NNB_Put8(&w, PACKET_TYPE_RESYNC_DONE);
        NNB_Put32(&w, (uint32_t)tick);
        NNB_Put32(&w, (uint32_t)at);
        NNB_Put8(&w, ok);
        mmulti_sendpacket(connecthead, pkt, w.len);
    }
    const char *load(const uint8_t *container, int32_t size, int32_t *tick) { return Net_ResyncLoad(container, size, tick); }
    const char *take(const uint8_t *container, int32_t size, int32_t *tick) { return Net_ResyncLoad(container, size, tick, true); }
    void quiet(bool on)
    {
        if (on)
        {
            resyncSavedSound = ud.config.SoundToggle;
            ud.config.SoundToggle = 0;
        }
        else
            ud.config.SoundToggle = resyncSavedSound;
    }
    void settled() { S_ResyncSettleLoops(); }   // (glue/nnbresync.h, NNB_ResyncSettled)
    void giveUp(const char *)
    {
        // The way out of a lost sync from before: leave and join again.
        if (!g_netReconnectPending)
        {
            Bstrncpyz(g_netDesyncReason, "state", sizeof(g_netDesyncReason));
            g_netReconnectPending = 1;
        }
    }
    void say(int level, const char *text)
    {
        if (level == NNB_RESYNC_SAY_WARN)
            LOG_F(WARNING, "%s", text);
        else
            LOG_F(INFO, "%s", text);
    }
};

void Net_ResyncTestSlowTick(void) { NNB_ResyncTestSlowTick(movefifoplc); }

// The state stream's host (glue/nnbstream.h): as state sync's, and the lossy
// lane.
struct DukeStreamHost : DukeResyncHost
{
    uint8_t *write(int32_t *size, int32_t *tick)
    {
        *tick = movefifoplc;
        return Net_BuildLateJoinState(size, true);
    }
    void stream(int p, const uint8_t *datagram, int len) { mmulti_sendstream(p, datagram, len); }
};

// What came on the lossy lane: on a player, the host's snapshots.
static void Net_StreamRead(void)
{
    uint8_t buf[MMULTI_STREAM_MAX];
    int other = -1, len;
    while ((len = mmulti_getstream(&other, buf, sizeof(buf))) > 0)
        if (other == connecthead && myconnectindex != connecthead)
            NNB_StreamPlayerDatagram(&streamPlayer, buf, len);
}

// A player, before every tick it runs: the host's state of that tick, if it
// is here, replaces what this game worked out.
void Net_StreamTick(void)
{
    if (myconnectindex == connecthead || !Net_ResyncApplies() || ud.recstat == 2 || g_netReconnectPending)
        return;
    // (The inputs are read from more places than the main loop: a state that
    // came with them has to be seen before the tick they allow is run.)
    Net_StreamRead();
    DukeResyncPlayer game;
    NNB_StreamPlayerTick(&streamPlayer, &resyncPlayer, game, timerGetTicks(),
                         nnb_streampass_t::beforeTick, &g_syncCheck, &NNB_Zp().effects);
}

// The host, right after every tick it has run (and before it sends the next
// tick's inputs): the state of the match goes to the players when one is due.
void Net_StreamAfterTick(void)
{
    if (myconnectindex != connecthead || !Net_ResyncApplies() || ud.recstat == 2 || g_netReconnectPending)
        return;
    DukeStreamHost game;
    if (NNB_StreamHostState(&streamHost, MAXPLAYERS, game, timerGetTicks(), &g_syncCheck))
        mmulti_flushpackets();   // on its way now, ahead of the next tick's inputs
}

void Net_ResyncService(void)
{
    Net_StreamRead();
    if (!Net_ResyncApplies() || ud.recstat == 2 || g_netReconnectPending)
        return;
    uint32_t const now = timerGetTicks();
    if (myconnectindex == connecthead)
    {
        streamHost.hz = g_nnbStateRate;
        streamHost.kb = g_nnbStateKb;
        if (NNB_StreamHz(&streamHost) > 0)
        {
            // The state goes to every player all the time: nothing is asked
            // for and no check value is acted on.
            DukeStreamHost game;
            NNB_StreamHostPump(&streamHost, MAXPLAYERS, game, now);   // (the states themselves: Net_StreamAfterTick)
            g_syncCheck.streamMask = ~(1u << myconnectindex);
        }
        else
        {
            DukeResyncHost game;
            NNB_ResyncHostRun(resyncHost, MAXPLAYERS, game, now);
            g_syncCheck.streamMask = 0;
        }
    }
    else
    {
        DukeResyncPlayer game;
        NNB_StreamPlayerRun(&streamPlayer, &resyncPlayer, game, now, NNB_CatchUpKey);
        NNB_ResyncPlayerRun(&resyncPlayer, game, now);
        NNB_StreamPlayerTick(&streamPlayer, &resyncPlayer, game, now,
                             nnb_streampass_t::poll, &g_syncCheck, &NNB_Zp().effects);
        g_syncCheck.streamMask = streamPlayer.key.have ? 1u << connecthead : 0;
    }
}

// Host, once the match has stopped and the newcomer has simulated up to that
// tick: tell everyone to fold it in, and do so.
static int Net_FinishLateJoin(int32_t slot)
{
    // Everyone integrates the same roster; the GO carries it so the joiner
    // learns who is actually present, the RNG state (the joiner computed the
    // same one and checks it) and the tick.
    // Async: the match does not stop (lateJoinGoNoStop). The newcomer comes
    // in at the next tick the host makes, the first with its input; the host
    // takes it in right before running that tick, as every player does
    // (Net_PeerCheckLateJoin). The host runs its ticks a little after making
    // them: had it waited for every tick made to have run (the last two), its
    // own view would have leapt and then stood still. The RNG of a tick not
    // yet run is not known: nobody takes it from the GO then.
    bool const noStop = g_netAsyncMode != 0;
    int32_t const tick = noStop ? movefifosendplc : movefifoplc;
    if (!noStop)
        g_player[slot].connected = 1;

    int32_t rng[LATEJOIN_RNG_COUNT];
    Net_TakeLateJoinRNG(rng);

    nnb_writer_t w = NNB_Writer(packbuf, sizeof(packbuf));
    NNB_Put8(&w, PACKET_TYPE_LATEJOIN_GO);
    NNB_Put8(&w, slot);
    NNB_Put16(&w, Net_ConnectedMask() | (1u << slot));
    for (int32_t i = 0; i < LATEJOIN_RNG_COUNT; i++)
        NNB_Put32(&w, rng[i]);
    NNB_Put16(&w, noStop ? inputEpoch : ++inputEpoch);
    NNB_Put32(&w, (uint32_t)tick);
    NNB_Put8(&w, noStop);

    for (int32_t i = 0; i < numplayers; i++)
        if (i != myconnectindex && (g_player[i].connected || i == slot))
            mmulti_sendpacket(i, (unsigned char *)packbuf, w.len);

    LOG_F(INFO, "Late join: slot %d comes in at tick %d, %u ms after the state was written%s", slot, (int)tick,
          timerGetTicks() - ljs.started, noStop ? "; the match did not stop" : "");
    if (!noStop)
        LOG_F(INFO, "Late join: the match stopped for %u ms", timerGetTicks() - ljs.stopped);
    Net_LateJoinStreamFree();
    if (noStop)
    {
        Net_StartSlotInputs(slot, tick);
        Net_StreamHeard(slot, true);   // (nothing streamed to it before its own input)
        lateJoinGoSlot = slot;
        lateJoinGoTick = tick;
        lateJoinGoNoStop = true;
        return NNB_FINISH_IN;
    }
    Net_IntegrateLateJoin(slot, noStop);
    // Every machine spawns the joiner into the same world with the same code.
    P_SpawnLateJoiner(slot);
    Net_DebugStateDump("host-spawn");
    Net_InitializePrediction();
    // The joiner's GUID arrives a little later (its name packet only flushes
    // once it is fully in the game), so score restoration is deferred until
    // then - see Net_MasterCheckRestore.
    g_slotAwaitingRestore[slot] = true;
    Net_WaitForPlayers();
    G_ResetTimers();
    return NNB_FINISH_IN;
}

// Duke's steps of taking a newcomer in (glue/nnblatejoin.h keeps their order,
// times and giving up). The match goes on while the newcomer gets ready and
// catches up ("prepared"); it stops only at the end, at the last tick the host
// sent, for the newcomer to reach it and every machine to take it in.
static nnb_freeze_t lateJoinStop = { NNB_FREEZE_LATER };

struct DukeJoinHost
{
    const char *why() { return ljs.why ? ljs.why : "the state of the match did not reach it"; }

    // Staging sends the startup packs, which can take a while; the joiner's
    // turn (and its 25 s to answer) starts on the next frame, after them.
    int pick(uint32_t)
    {
        // One the host has named a tick for, and takes in right before it
        // (Net_PeerCheckLateJoin): nobody else until then.
        if (lateJoinGoSlot >= 0)
            return -1;
        if (lateJoinPending >= 0)
            return lateJoinPending;

        for (int32_t i = 1; i < numplayers; i++)
        {
            if (g_player[i].connected || !mmulti_slotconnected(i))
                continue;
            // Somebody who connected and went away again before its turn: the
            // place is let go, for the next one.
            if (mmulti_slotgone(i))
            {
                LOG_F(INFO, "Late join: the player waiting in slot %d went away; slot freed", i);
                mmulti_dropslot(i);
                continue;
            }
            lateJoinPending = i;
            lateJoinJoinerReady = false;
            // Heard from from now on: the place's last occupant does not count
            // (LATEJOIN_SILENCE_MS).
            NNB_SilenceForget(&g_slotHeard, i);
            Net_LateJoinStreamFree();
            ljs.why = nullptr;
            // Service this slot's reliable channel even though it isn't in
            // the connect list yet, so announce/files/snapshot deliver (with
            // retransmits) and we can hear the joiner's readiness signal.
            mmulti_setextraslot(i);
            // Forget the previous occupant's identity so score restoration
            // keys only on the GUID the NEW joiner sends (arriving during its
            // init, before we build the GO packet). A joiner that never sends
            // one simply can't reclaim a score.
            g_playerGuid[i][0] = 0;
            ++playerConnections[i];
            LOG_F(INFO, "Late joiner in slot %d; the match goes on while it gets ready", i);

            g_pumpMatchDuringTransfer = true;
            bool const sent = Net_SendStartupContent(i);
            g_pumpMatchDuringTransfer = false;
            if (!sent)
            {
                mmulti_dropslot(i);
                lateJoinPending = -1;
                mmulti_setextraslot(-1);
            }
            return -1;
        }
        return -1;
    }

    // A reconnecting client can take a variable amount of time to finish its
    // own init before it starts reading packets, so a fixed announce window is
    // a race: announce too early and every copy is lost before the joiner is
    // listening. Instead, keep re-announcing until the joiner proves it is up
    // and reading packets by sending us a READY packet (lateJoinJoinerReady).
    void offer(int slot) { Net_AnnounceLateJoin(slot); }
    int answered(int slot, uint32_t)
    {
        if (!Net_LateJoinerThere(slot))
        {
            ljs.why = "it went away";
            return -2;
        }
        return lateJoinJoinerReady;
    }

    void prepare(int) { Net_LateJoinStreamFree(); }
    int prepared(int slot, uint32_t) { return Net_LateJoinStreamStep(slot); }
    // The announce keeps the joiner's idle timer going until the state flows
    // (its pieces and the inputs do so from then on).
    void keepAlive(int slot)
    {
        if (ljs.stage < 2)
            Net_AnnounceLateJoin(slot);
    }

    // The match stops at the last tick the host sent: the freeze record every
    // game shares (glue/nnblatejoin.h). That tick is named when it is checked,
    // not when the freeze starts: ticks already on their way out still count.
    // The players need not answer: with no input from the host after that
    // tick, they stop there by themselves. The newcomer has to reach it too.
    void freeze()
    {
        ljs.stopped = timerGetTicks();
        if (g_netAsyncMode)
            return;   // async: the match does not stop (lateJoinGoNoStop)
        g_lateJoinFreeze = 1;
        NNB_FreezeStart(&lateJoinStop, NNB_FREEZE_LATER, 0);
    }
    int frozen(uint32_t)
    {
        int32_t const slot = lateJoinPending;
        if (!Net_LateJoinerThere(slot))
        {
            ljs.why = "it went away";
            return -1;
        }
        if (g_netAsyncMode)
        {
            // It comes in at the next tick the host makes (Net_FinishLateJoin);
            // it has every input before that one, ahead of the GO on the same
            // ordered channel.
            Net_LateJoinForwardInputs(slot);
            return 1;
        }
        NNB_FreezeName(&lateJoinStop, movefifosendplc);
        Net_LateJoinForwardInputs(slot);
        return NNB_FreezeReached(&lateJoinStop, movefifoplc) && NNB_FreezeAllAnswered(&lateJoinStop)
               && ljs.caughtUp == movefifosendplc;
    }

    int finish(int slot) { return Net_FinishLateJoin(slot); }

    void forget(int slot, const char *why)
    {
        Net_LateJoinStreamFree();
        if (lateJoinPending < 0)
            return;
        LOG_F(WARNING, "Late joiner in slot %d: %s; aborting join", slot, why ? why : "its turn is over");
        mmulti_dropslot(slot);
        lateJoinPending = -1;
        // A removal that is under way keeps the match stopped until it is done.
        g_lateJoinFreeze = !g_pendingKicks.empty();
        mmulti_setextraslot(-1);
    }
};

// Master only: called once per frame from the move loop. When an empty slot
// completes the mmulti handshake mid-game, pause the input flow (the
// lockstep peers stall on their own), snapshot the paused state, stream it
// to the joiner, then tell everyone to fold the new player in.
void Net_MasterCheckLateJoin(void)
{
    // A match that takes no one in while it runs (no --latejoin) tells anyone
    // who connects once it has started, instead of taking the connection and
    // leaving the player waiting for good (a player who timed out and started
    // again, say). It stays closed to the end of the match.
    if (!g_netLateJoin && myconnectindex == connecthead && numplayers > 1 && (ud.gm & MODE_GAME))
        mmulti_setclosed(1);

    if (!g_netLateJoin || myconnectindex != connecthead || numplayers < 2)
        return;

    if (!(ud.gm & MODE_GAME) || ud.recstat == 2)
        return;

    if (lateJoinPending >= 0)
        Net_KeepWaitingPlayersAlive(lateJoinPending);

    // The joiner has 25 s to answer the announce (said every 200 ms); a
    // generous limit that guards against one that dies mid-init, so we don't
    // freeze the game forever. The announce goes on every 200 ms until the
    // state is sent. Getting ready has no limit of its own (the level's files
    // can take long on a slow connection); catching up has
    // LATEJOIN_CATCHUP_MS. The match stops for the last ticks for about a
    // round trip; 20 s at most, so that a newcomer that stalls there does not
    // keep it stopped. A newcomer that went away is given up at once
    // (Net_LateJoinerThere).
    static nnb_joinlimits_t const limits = { 200, 25000, 200, 0, 20000 };
    DukeJoinHost game;
    NNB_JoinHostService(&lateJoinHost, game, limits, timerGetTicks());
}

static int32_t Net_BuildInitialSettings(void)
{
    nnb_writer_t w = NNB_Writer(packbuf, sizeof(packbuf));
    NNB_Put8(&w, PACKET_TYPE_INIT_SETTINGS);
    NNB_Put8(&w, ud.m_level_number);
    NNB_Put8(&w, ud.m_volume_number);
    NNB_Put8(&w, ud.m_player_skill);
    NNB_Put8(&w, ud.m_coop);
    NNB_Put8(&w, ud.warp_on);
    NNB_Put8(&w, ud.fraglimit);
    NNB_Put8(&w, ud.multimode);
    NNB_Put8(&w, ud.playerai);
    NNB_Put32(&w, ud.m_dmflags);
    // Reuse the former random bot name seed. Older hosts sent Unix time.
    NNB_Put32(&w, nnbots::count ? 0xb0000000u | ((ud.team & 3) << 16) | nnbots::mask() : 0);
    NNB_Put16(&w, Net_ConnectedMask());
    NNB_Put8(&w, g_netAsyncMode);

    // A dedicated host announces that slot 0 is a non-participating spectator so
    // every machine deterministically applies the same spectator state to it.
    g_netServerDedicated = g_netServerConsole ? 1 : 0;
    NNB_Put8(&w, g_netServerDedicated);

    // Whether the host rotates maps. Clients must know this so that at level
    // end they suppress their own advance and wait for the host's NEW_GAME
    // (Net_EndOfLevel); otherwise the host defers while clients advance locally
    // and the machines desync onto different levels.
    NNB_Put8(&w, g_mapRotationMode);
    NNB_Put8(&w, g_netLateJoin != 0);

    return w.len;
}

void Net_SendInitialSettings(void)
{
    if (myconnectindex != connecthead) // First player dictates initial settings.
        return;

    int32_t j = Net_BuildInitialSettings();

    int i;
    TRAVERSE_CONNECT(i)
    {
        if (i != myconnectindex)
            mmulti_sendpacket(i, (unsigned char*)packbuf, j);
        if (myconnectindex != connecthead) break; //slaves in M/S mode only send to master
    }
}

static void Net_SendInitialSettingsTo(int32_t playerNum)
{
    int32_t const j = Net_BuildInitialSettings();
    mmulti_sendpacket(playerNum, (unsigned char*)packbuf, j);
}

void Net_SendNewGame(uint32_t flags)
{
    if (numplayers < 2 || myconnectindex != connecthead) // Only hosts should be allowed to do this.
        return;

    nnb_writer_t w = NNB_Writer(packbuf, sizeof(packbuf));
    NNB_Put8(&w, PACKET_TYPE_NEW_GAME);
    NNB_Put8(&w, ud.m_level_number);
    NNB_Put8(&w, ud.m_volume_number);
    NNB_Put8(&w, ud.m_player_skill);
    NNB_Put8(&w, ud.m_coop);
    NNB_Put32(&w, ud.m_dmflags);
    NNB_Put32(&w, flags);
    NNB_Put16(&w, ++inputEpoch);
    int32_t const j = w.len;

    int i;
    TRAVERSE_CONNECT(i)
    {
        if (i != myconnectindex) mmulti_sendpacket(i, (unsigned char*)packbuf,j);
        if (myconnectindex != connecthead) break; //slaves in M/S mode only send to master
    }
}

void Net_EndOfLevel(bool secret)
{
    // (Nor in the match run ahead, glue/nnbahead.h: the match ends the level.)
    if (oldnet_predicting || g_nnbAhead || nnbround::intermission())
        return;

    // Map rotation is host-authoritative: on level end the host starts the
    // next rotation map for everyone via the NEW_GAME broadcast (the proven
    // path 'nextmap' uses). Clients suppress their own end-of-level advance
    // and wait for that broadcast, so nobody double-advances. The actual
    // rotation is deferred to main-loop context (Net_CheckMapRotation) since
    // we're deep in the movement code here.
    if (g_mapRotationMode && numplayers > 1)
    {
        if (myconnectindex == connecthead)
            Net_RequestMapRotation();
        return;
    }

    ud.gm = MODE_EOL;

    if (secret)
    {
        ud.from_bonus = ud.level_number + 1;

        if (ud.secretlevel > 0 && ud.secretlevel < MAXLEVELS)
            ud.level_number = ud.secretlevel - 1;
    }
    else
    {
        if (ud.from_bonus)
        {
            ud.level_number = ud.from_bonus;
            ud.from_bonus = 0;
        }
        else
        {
            ud.level_number++;

            if (ud.level_number > MAXLEVELS - 1)
                ud.level_number = 0;
        }
    }

#if 0 // [JM] Disabled for Duke64 TC compat. Might break other things, but here's hoping it does not.
    nnb_writer_t w = NNB_Writer(packbuf, sizeof(packbuf));
    NNB_Put8(&w, PACKET_TYPE_EOL);
    NNB_Put8(&w, ud.level_number);
    NNB_Put8(&w, ud.from_bonus);
    NNB_Put8(&w, ud.secretlevel);

    int i;
    TRAVERSE_CONNECT(i)
    {
        if (i != myconnectindex) mmulti_sendpacket(i, (unsigned char*)packbuf, w.len);
        if (myconnectindex != connecthead) break; //slaves in M/S mode only send to master
    }
#endif
}

static bool Net_ChatRecipient(int slot)
{
    return (unsigned)slot < MAXPLAYERS && slot != myconnectindex && g_player[slot].connected
        && !(slot == connecthead && g_netServerDedicated);
}

void Net_EnterMessage(void)
{
    short ch, hitstate, i, j, l;

    if (ud.gm & MODE_SENDTOWHOM)
    {
        // The configured slots include the server and places reserved
        // for late joiners. Only offer a choice for multiple recipients.
        if (g_chatPlayer == -1)
        {
            int targets = 0;
            TRAVERSE_CONNECT(i)
                targets += Net_ChatRecipient(i);
            if (targets <= 1)
                g_chatPlayer = ud.multimode;
        }
        if (g_chatPlayer != -1)
        {
            recbuf[0]  = 0;

            if (typebuf[0] == '/' && Btoupper(typebuf[1]) == 'M' && Btoupper(typebuf[2]) == 'E')
            {
                i = 3, j = Bstrlen(typebuf);
                Bstrcpy(tempbuf,typebuf);
                while (i < j)
                {
                    typebuf[i-3] = tempbuf[i];
                    i++;
                }
                typebuf[i-3] = '\0';
                Bsprintf(recbuf, "^07* %s^07", g_player[myconnectindex].user_name);
            }
            else
            {
                Bsprintf(recbuf, "%s^07: ", g_player[myconnectindex].user_name);
            }

            Bstrcat(recbuf,typebuf);
            j = Bstrlen(recbuf);
            recbuf[j] = 0;

            // [type][to 1: a player, or 255 all][text]
            uint8_t chat[2 + sizeof(recbuf)];
            nnb_writer_t w = NNB_Writer(chat, sizeof(chat));
            NNB_Put8(&w, PACKET_TYPE_MESSAGE);
            NNB_Put8(&w, g_chatPlayer >= ud.multimode ? 255 : g_chatPlayer);
            NNB_PutBytes(&w, recbuf, j);

            if (g_chatPlayer >= ud.multimode)
            {
                ChatPipe_SendMessage(typebuf);

                TRAVERSE_CONNECT(ch)
                {
                    if (ch != myconnectindex) mmulti_sendpacket(ch, chat, w.len);
                    if (myconnectindex != connecthead) break; //slaves in M/S mode only send to master
                }

                G_AddUserQuote(recbuf);
                NNBJS_FireChat("chatMessage", myconnectindex, recbuf);
                quotebot += 8;
                l = G_GameTextLen(USERQUOTE_LEFTOFFSET,OSD_StripColors(tempbuf,recbuf));
                while (l > (ud.config.ScreenWidth - USERQUOTE_RIGHTOFFSET))
                {
                    l -= (ud.config.ScreenWidth - USERQUOTE_RIGHTOFFSET);
                    quotebot += 8;
                }
                quotebotgoal = quotebot;
            }
            else if (Net_ChatRecipient(g_chatPlayer))
            {
                if (myconnectindex != connecthead)
                    g_chatPlayer = connecthead;
                mmulti_sendpacket(g_chatPlayer, chat, w.len);
                G_AddUserQuote(recbuf);
            }

            g_chatPlayer = -1;
            ud.gm &= ~(MODE_TYPE|MODE_SENDTOWHOM);
        }
        else if (g_chatPlayer == -1)
        {
            j = 50;
            gametext(320>>1,j,"SEND MESSAGE TO...",0,2+8+16);
            j += 8;
            TRAVERSE_CONNECT(i)
            {
                if (i == myconnectindex)
                {
                    minitextshade((320>>1)-40+1,j+1,"A/ENTER - ALL",26,0,2+8+16);
                    minitext((320>>1)-40,j,"A/ENTER - ALL",0,2+8+16);
                    j += 7;
                }
                else if (Net_ChatRecipient(i))
                {
                    Bsprintf(buf,"      %d - %s",i+1,g_player[i].user_name);
                    minitextshade((320>>1)-40-6+1,j+1,buf,26,0,2+8+16);
                    minitext((320>>1)-40-6,j,buf,0,2+8+16);
                    j += 7;
                }
            }
            minitextshade((320>>1)-40-4+1,j+1,"    ESC - Abort",26,0,2+8+16);
            minitext((320>>1)-40-4,j,"    ESC - Abort",0,2+8+16);
            j += 7;

            if (ud.screen_size > 0) j = 200-45;
            else j = 200-8;
            mpgametext(j,typebuf,0,2+8+16);

            if (KB_KeyWaiting())
            {
                i = KB_GetCh();

                if (i == 'A' || i == 'a' || i == 13)
                    g_chatPlayer = ud.multimode;
                else if (i >= '1' && i <= '9' && Net_ChatRecipient(i - '1'))
                    g_chatPlayer = i - '1';
                else if (i == 27)
                {
                    ud.gm &= ~(MODE_TYPE|MODE_SENDTOWHOM);
                    g_chatPlayer = -1;
                }

                KB_ClearKeyDown(sc_1);
                KB_ClearKeyDown(sc_2);
                KB_ClearKeyDown(sc_3);
                KB_ClearKeyDown(sc_4);
                KB_ClearKeyDown(sc_5);
                KB_ClearKeyDown(sc_6);
                KB_ClearKeyDown(sc_7);
                KB_ClearKeyDown(sc_8);
                KB_ClearKeyDown(sc_A);
                KB_ClearKeyDown(sc_Escape);
                KB_ClearKeyDown(sc_Enter);
            }
        }
    }
    else
    {
        hitstate = OSD_ChatResult();
        if (!hitstate) OSD_DrawChat(ydim * (ud.screen_size > 1 ? 72 : 87) / 100);

        if (hitstate == 1)
        {
            KB_ClearKeyDown(sc_Enter);
            if (Bstrlen(typebuf) == 0)
            {
                ud.gm &= ~(MODE_TYPE|MODE_SENDTOWHOM);
                return;
            }
            if (typebuf[0] == '!' && numplayers > 1 &&
                g_networkBroadcastMode == NETMODE_MASTERSLAVE)
            {
                Net_SendServerCommand(typebuf);
                g_chatPlayer = -1;
                ud.gm &= ~(MODE_TYPE | MODE_SENDTOWHOM);
                return;
            }
            if (ud.automsg)
            {
                if (SHIFTS_IS_PRESSED) g_chatPlayer = -1;
                else g_chatPlayer = ud.multimode;
            }
            ud.gm |= MODE_SENDTOWHOM;
        }
        else if (hitstate == -1)
            ud.gm &= ~(MODE_TYPE|MODE_SENDTOWHOM);
        else pub = NUMPAGES;
    }
}

#ifdef __EMSCRIPTEN__
// The web build cannot start itself again the way a native build does. Where
// those start the program anew with other launch options, the web build asks
// its page to load again with them: nnbRestart in platform/web/index.html.
//   "join" <address>   come back as a player joining that host
//   "menu" <reason>    come back at the menu, saying why the join failed
//   "again"            come back with the same options (rejoin after a desync)
//   "bits" <32|64>     come back as the 32-bit or the 64-bit web build
static void Net_WebRestart(const char *what, const char *value) { mmulti_webrestart(what, value); }
#endif

// The process's own argv, stashed at startup so a desynced client can relaunch
// itself with the identical command line to reconnect (see Net_ClientReconnect).
static int32_t g_procArgc;
static char const * const *g_procArgv;
static char g_procExePath[BMAX_PATH], g_procLaunchDir[BMAX_PATH];

void Net_StoreProcessArgs(int32_t argc, char const * const *argv)
{
    // The launcher stores its unfiltered argv before dispatch. A game entry
    // point may call us again with game-specific argv; keep the original game
    // selection and launcher options for an exact server restart.
    if (g_procArgv)
        return;

    // Keep this trivial: it runs at the very top of app_main, before the engine
    // (and, on macOS, the Cocoa/CoreFoundation app) is initialized. Resolving the
    // executable path here via Bgetappdir() would spin up NSBundle/CoreFoundation
    // too early and corrupt the later SDL/Cocoa init (a headless server crashed
    // in CoreFoundation). The path is resolved lazily instead, at reconnect time.
    // (The launcher has taken the options about recording demos out of them.)
    static std::vector<char const *> all;
    all.assign(argv, argv + min(argc, 1));
    for (auto const &a : NNB_DemoRestartArgs())
        all.push_back(a.c_str());
    all.insert(all.end(), argv + min(argc, 1), argv + argc);
    g_procArgc = (int32_t)all.size();
    all.push_back(nullptr);
    g_procArgv = all.data();
    if (!buildvfs_getcwd(g_procLaunchDir, sizeof(g_procLaunchDir)))
        Bstrcpy(g_procLaunchDir, ".");
}

// Resolve an ABSOLUTE path to our own binary, lazily and only when a reconnect
// is actually needed (long after startup, so the Cocoa app is fully up). execv()
// does not search PATH and resolves a relative argv[0] against the CURRENT
// directory - which the game may have chdir'd away from - so a bare/relative
// argv[0] would fail to relaunch. Bgetappdir() gives the real executable
// directory; join it with argv[0]'s basename.
char const *Net_ProcessExecutable(void)
{
    if (g_procExePath[0])
        return g_procExePath;

    char *dir = Bgetappdir();
    if (dir && dir[0] && g_procArgv && g_procArgv[0])
    {
        char const *base = Bstrrchr(g_procArgv[0], '/');
#ifdef _WIN32
        char const *bslash = Bstrrchr(g_procArgv[0], '\\');
        if (bslash > base) base = bslash;
#endif
        base = base ? base + 1 : g_procArgv[0];
        Bsnprintf(g_procExePath, sizeof(g_procExePath), "%s/%s", dir, base);
    }
    else if (g_procArgv && g_procArgv[0])
        Bstrncpyz(g_procExePath, g_procArgv[0], sizeof(g_procExePath));
    if (dir)
        Xfree(dir);

    return g_procExePath[0] ? g_procExePath : (g_procArgv ? g_procArgv[0] : NULL);
}

char const *Net_LaunchDirectory(void)
{
    return g_procLaunchDir;
}

#ifdef _WIN32
intptr_t Net_StartContentProcess(const char *const *args, const char *workingDirectory, bool inheritHandles)
{
    std::string command;
    for (int i = 0; args[i]; ++i)
    {
        if (i)
            command.push_back(' ');
        command.push_back('"');
        size_t backslashes = 0;
        for (auto p = args[i]; *p; ++p)
        {
            if (*p == '\\')
            {
                ++backslashes;
                continue;
            }
            command.append(*p == '"' ? 2 * backslashes + 1 : backslashes, '\\');
            backslashes = 0;
            command.push_back(*p);
        }
        command.append(2 * backslashes, '\\');
        command.push_back('"');
    }

    STARTUPINFOA startup = {};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process;
    if (!CreateProcessA(args[0], &command[0], nullptr, nullptr, inheritHandles, 0, nullptr, workingDirectory, &startup, &process))
        return -1;
    CloseHandle(process.hThread);
    return reinterpret_cast<intptr_t>(process.hProcess);
}
#endif

static void Net_ExecContent(const char *statePath)
{
    auto const exe = Net_ProcessExecutable();
    if (!exe || !g_procArgv)
        return;
    // (With the other pack another demo begins, the next part of the match.)
    g_nnbDemoCarry.goesOn = true;
    G_CloseDemoWrite();
    std::string const demoCarry = NNB_DemoCarryArg();

    std::vector<char const *> args;
    for (int i = 0; i < g_procArgc; ++i)
    {
        if (!Bstrcmp(g_procArgv[i], "--server-resume"))
        {
            ++i;
            continue;
        }
        if (!Bstrcmp(g_procArgv[i], "--content-rejoin"))
            continue;
        args.push_back(g_procArgv[i]);
    }
    if (statePath)
    {
        args.push_back("--server-resume");
        args.push_back(statePath);
    }
    else
        args.push_back("--content-rejoin");
    if (!demoCarry.empty() && !args.empty())
        args.insert(args.begin() + 1, demoCarry.c_str());
#ifdef _WIN32
    // Keep the executable path explicit even if the original argv[0] was relative.
    args[0] = exe;
    if (!G_CheckCmdSwitch(g_procArgc, g_procArgv, "-noinstancechecking"))
        args.insert(args.begin() + 1, "-noinstancechecking");
#endif
    args.push_back(nullptr);

    NNBJS_Shutdown();
    if (statePath)
        Masterserver_AdvertiseStop();
    mmulti_uninitmultiplayers();
    if (buildvfs_chdir(g_procLaunchDir) == 0)
    {
#ifdef _WIN32
        loguru::remove_callback(APPBASENAME ".log");
        auto const process = Net_StartContentProcess(args.data());
        if (process != -1)
        {
            HANDLE const child = reinterpret_cast<HANDLE>(process);
            // The replacement is a Windows GUI application. Keep our console
            // alive until it has attached, even if this is its only owner.
            DWORD mode;
            if (statePath && g_forceHeadless && GetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), &mode))
            {
                DWORD const pid = GetProcessId(child);
                for (int n = 0; n < 300 && WaitForSingleObject(child, 10) == WAIT_TIMEOUT; ++n)
                {
                    DWORD ids[16];
                    DWORD const count = GetConsoleProcessList(ids, ARRAY_SIZE(ids));
                    if (!count || count > ARRAY_SIZE(ids) || std::find(ids, ids + count, pid) != ids + count)
                        break;
                }
            }
            CloseHandle(child);
            Bexit(EXIT_SUCCESS);
        }
#else
        execv(exe, const_cast<char * const *>(args.data()));
#endif
    }

    numplayers = 1;  // The transport has already shut down.
    G_GameExit(statePath ? "Could not restart the server with the selected pack."
                         : "Could not reconnect to the server after the pack change.");
}

void Net_RestartForContent(const char *statePath)
{
    LOG_F(INFO, "Restarting the match with the selected pack; players will reconnect");
    g_lateJoinFreeze = 1;
    uint8_t packet[1];
    nnb_writer_t w = NNB_Writer(packet, sizeof(packet));
    NNB_Put8(&w, PACKET_TYPE_CONTENT_RECONNECT);
    for (int i = 1; i < numplayers; ++i)
        if (mmulti_slotconnected(i))
            mmulti_sendpacket(i, packet, w.len);

    auto const start = timerGetTicks();
    while (mmulti_getoutputcirclesize() > 0 && timerGetTicks() - start < 1800)
    {
        int sender;
        mmulti_getpacket(&sender, nullptr);
        handleevents();
    }
    Net_ExecContent(statePath);
}

void Net_RestartForUpdate(const char *exe)
{
    if (!exe || !g_procArgv || g_procArgc < 1)
    {
        LOG_F(ERROR, "Could not restart the dedicated server: its launch arguments are unavailable.");
        return;
    }

    std::vector<char const *> args(g_procArgv, g_procArgv + g_procArgc);
    args[0] = exe;
#ifdef _WIN32
    if (!G_CheckCmdSwitch(g_procArgc, g_procArgv, "-noinstancechecking"))
        args.insert(args.begin() + 1, "-noinstancechecking");
#endif
    args.push_back(nullptr);

    NNBJS_Shutdown();
    Masterserver_AdvertiseStop();
    if (buildvfs_chdir(g_procLaunchDir) != 0)
    {
        LOG_F(ERROR, "Could not return to the dedicated server launch folder before restarting.");
        Bexit(EXIT_FAILURE);
    }
#ifdef _WIN32
    loguru::remove_callback(APPBASENAME ".log");
    intptr_t const process = Net_StartContentProcess(args.data(), g_procLaunchDir);
    if (process != -1)
    {
        CloseHandle(reinterpret_cast<HANDLE>(process));
        Bexit(EXIT_SUCCESS);
    }
#else
    execv(exe, const_cast<char * const *>(args.data()));
#endif
    LOG_F(ERROR, "Could not restart the dedicated server after updating NNBuild.");
    Bexit(EXIT_FAILURE);
}

bool Net_PollContentReconnect(void)
{
    if (!contentReconnectPending)
        return false;
    if (timerGetTicks() - contentReconnectTime >= 2000)
    {
        LOG_F(INFO, "Reconnecting to load the server's selected pack");
        Net_ExecContent(nullptr);
    }
    return true;
}

// A desynced client can't safely keep simulating against the host, and there is
// no in-process rewind, so recover by relaunching ourselves with the same
// command line. That re-runs the whole proven connect+late-join path (the host
// times out our old slot and re-admits us, restoring our score by GUID), which
// is far more robust than trying to surgically re-sync a diverged live state.
void Net_ClientReconnect(void)
{
    g_netReconnectPending = 0;

    LOG_F(WARNING, "Desynchronized from host (%s); reconnecting.",
          g_netDesyncReason[0] ? g_netDesyncReason : "unknown");

    // Tell the host we're leaving so it drops our slot immediately (freeing it
    // and resetting the transport sequence) instead of waiting out the idle
    // timeout - otherwise our relaunched self would race the host and re-handshake
    // into a still-occupied slot. Pump the network a few times so the packet is
    // actually transmitted before we tear the socket down.
    if (numplayers > 1 && myconnectindex != connecthead)
    {
        nnb_writer_t w = NNB_Writer(packbuf, sizeof(packbuf));
        NNB_Put8(&w, PACKET_TYPE_PLAYER_LEAVING);
        NNB_Put8(&w, myconnectindex);
        for (int32_t rep = 0; rep < 8; rep++)
        {
            mmulti_sendpacket(connecthead, (unsigned char *)packbuf, w.len);
            int32_t o;
            mmulti_getpacket(&o, NULL);  // drive dosendpackets so it goes out now
        }
    }

    // Release our UDP socket first so the fresh image can rebind the same port.
    mmulti_uninitmultiplayers();

#ifdef __EMSCRIPTEN__
    Net_WebRestart("again", "");
#endif

    char const *exe = Net_ProcessExecutable();
    if (exe && g_procArgv)
    {
        buildvfs_chdir(g_procLaunchDir);
#ifdef _WIN32
        _execv(exe, (char * const *)g_procArgv);
#else
        execv(exe, (char * const *)g_procArgv);
#endif
    }

    // exec() only returns if it failed; fall back to a clean exit so a launcher
    // (or the player) can restart us.
    G_GameExit("Reconnect after desync failed; please rejoin.");
}

// Join a server chosen from the in-game lobby by relaunching ourselves as a
// client connecting to `hostport` ("a.b.c.d:port" or "[v6]:port"). Reuses the
// proven startup connection path rather than re-initialising mmulti mid-run.
// Preserves the original args (minus any prior -net block) so data dirs / mods
// stay configured.
void Net_LaunchAddress(const char *hostport)
{
    if (!hostport || !hostport[0])
        return;

#ifdef __EMSCRIPTEN__
    LOG_F(INFO, "Joining %s", hostport);
    Net_WebRestart("join", hostport);
#endif

    char const *exe = Net_ProcessExecutable();
    if (!exe || !g_procArgv)
    {
        G_GameExit("Cannot relaunch to join a server.");
        return;
    }

    static char const *newargv[80];
    int32_t n = 0;
    for (int32_t i = 0; g_procArgv[i] && n < 70; i++)
    {
        if (!Bstrcasecmp(g_procArgv[i], "-net"))   // drop any existing net block (it runs to end of line)
            break;
        // Drop what an earlier join left behind. A stale -joinerror would open
        // the JOIN GAME screen on top of the match that is about to start.
        if (!Bstrcasecmp(g_procArgv[i], "-joinerror") || !Bstrcasecmp(g_procArgv[i], "-punchtarget") ||
            !Bstrcasecmp(g_procArgv[i], "-masteraddr"))
        {
            if (g_procArgv[i + 1])
                i++;   // also skip its value
            continue;
        }
        newargv[n++] = g_procArgv[i];
    }
    // Remember the target so, if the direct connect stalls (server behind NAT),
    // the connection loop can request a masterserver hole-punch to it.
    newargv[n++] = "-punchtarget";
    newargv[n++] = hostport;
    // Carry the masterserver the lobby used so the connecting client punches via
    // the same one (its own cvar may be unset on a fresh launch).
    if (g_masterServerAddr[0])
    {
        newargv[n++] = "-masteraddr";
        newargv[n++] = g_masterServerAddr;
    }
    static char portArg[16];
    Bsnprintf(portArg, sizeof(portArg), "/p%d", NET_JOIN_PORT);
    newargv[n++] = "-net";
    newargv[n++] = portArg;
    newargv[n++] = "/n0";
    newargv[n++] = hostport;
    newargv[n]   = NULL;

    LOG_F(INFO, "Joining %s (relaunching as client)", hostport);
    mmulti_uninitmultiplayers();
    buildvfs_chdir(g_procLaunchDir);
#ifdef _WIN32
    _execv(exe, (char * const *)newargv);
#else
    execv(exe, (char * const *)newargv);
#endif
    G_GameExit("Join relaunch failed; please restart to join.");
}

// Relaunch back to a plain single-player session (main menu) after a join was
// aborted or failed, dropping any -net/-punchtarget block. If `errmsg` is set,
// it is forwarded via -joinerror so the JOIN GAME menu can show why.
void Net_LaunchMenu(const char *errmsg)
{
#ifdef __EMSCRIPTEN__
    LOG_F(INFO, "Returning to the menu%s%s", errmsg && errmsg[0] ? ": " : "", errmsg ? errmsg : "");
    Net_WebRestart("menu", errmsg);
#endif

    char const *exe = Net_ProcessExecutable();
    if (!exe || !g_procArgv)
    {
        G_GameExit("Could not return to the menu.");
        return;
    }

    static char const *mv[80];
    int32_t n = 0;
    for (int32_t i = 0; g_procArgv[i] && n < 74; i++)
    {
        // Drop the net block (runs to end of line) and any prior -punchtarget /
        // -joinerror so they don't accumulate across relaunches.
        if (!Bstrcasecmp(g_procArgv[i], "-net"))
            break;
        if (!Bstrcasecmp(g_procArgv[i], "-punchtarget") || !Bstrcasecmp(g_procArgv[i], "-joinerror"))
        {
            if (g_procArgv[i + 1])
                i++;   // also skip its value
            continue;
        }
        mv[n++] = g_procArgv[i];
    }
    if (errmsg && errmsg[0])
    {
        mv[n++] = "-joinerror";
        mv[n++] = errmsg;
    }
    mv[n] = NULL;

    LOG_F(INFO, "Returning to the menu%s%s", errmsg && errmsg[0] ? ": " : "", errmsg ? errmsg : "");
    mmulti_uninitmultiplayers();
    buildvfs_chdir(g_procLaunchDir);
#ifdef _WIN32
    _execv(exe, (char * const *)mv);
#else
    execv(exe, (char * const *)mv);
#endif
    G_GameExit("Could not return to the menu; please restart.");
}

// Start hosting a listen server by relaunching with host net args (4 slots,
// begins immediately; others late-join). If `advertise`, also publish to the
// masterserver so it appears in the internet lobby.
void Net_LaunchHost(int32_t advertise)
{
    char const *exe = Net_ProcessExecutable();
    if (!exe || !g_procArgv)
    {
        G_GameExit("Cannot relaunch to host.");
        return;
    }

    static char const *nv[80];
    int32_t n = 0;
    for (int32_t i = 0; g_procArgv[i] && n < 66; i++)
    {
        if (!Bstrcasecmp(g_procArgv[i], "-net"))
            break;
        nv[n++] = g_procArgv[i];
    }
    nv[n++] = "-startnow";
    static char volumeArg[16], levelArg[16];
    Bsnprintf(volumeArg, sizeof(volumeArg), "-v%d", ud.m_volume_number + 1);
    Bsnprintf(levelArg, sizeof(levelArg), "-l%d", ud.m_level_number + 1);
    nv[n++] = volumeArg;
    nv[n++] = levelArg;
    if (advertise && g_masterServerAddr[0])
    {
        nv[n++] = "-advertise";
        nv[n++] = g_masterServerAddr;
    }
    // The port chosen in the HOST GAME menu; anything out of range is the default.
    static char hostPortArg[16];
    int32_t const port = (g_netHostPort >= NET_PORT_MIN && g_netHostPort <= NET_PORT_MAX) ? g_netHostPort : NET_DEFAULT_PORT;
    Bsnprintf(hostPortArg, sizeof(hostPortArg), "/p%d", port);
    nv[n++] = "-net";
    nv[n++] = hostPortArg;
    nv[n++] = "/n0:4";
    nv[n]   = NULL;

    LOG_F(INFO, "Hosting a listen server on port %d (relaunching)%s", port, advertise ? " + advertising" : "");
    // Keep the settings (the port just chosen among them): the program that
    // starts now reads them again, and so does the menu next time.
    CONFIG_WriteSetup(0);
    mmulti_uninitmultiplayers();
    buildvfs_chdir(g_procLaunchDir);
#ifdef _WIN32
    _execv(exe, (char * const *)nv);
#else
    execv(exe, (char * const *)nv);
#endif
    G_GameExit("Host relaunch failed; please restart to host.");
}

void Net_ClearFIFO(void)
{
    netInput = {}; // Clear all networked input.

    Net_SyncReset(0);

    NNB_LagReset(&g_lag);
    movefifoplc = movefifosendplc = 0;
    NNB_PredictReset(&g_dukePredict, 0);

    // The tick counter just reset, so drop any host events still scheduled
    // against the old numbering - they'd otherwise fire at the wrong tick (or
    // never) after the restart.
    g_hostEventCount = 0;
    g_pendingDrops.clear();
    peerJoins.count = 0;
    Net_ResyncNewCount();   // and any state on its way to a player (state sync)
    NNB_RewindReset(&g_dukeRewind);   // and where everybody was (lag compensation)

    // Async: inputs are numbered from 0 again, each player's first one
    // encoded and decoded against the same zeroed base.
    g_asyncOutPrev = g_asyncOutCur = {};
    for (int32_t i = 0; i < MAXPLAYERS; i++)
    {
        NNB_AsyncInReset(&g_asyncIn[i]);
        g_asyncInLast[i] = g_asyncInCarry[i] = {};
        NNB_AsyncBaseReset(&g_asyncBase[i]);
    }
    NNB_AsyncClockReset(&g_asyncClock);
    timerSlewClockStop();   // and a move of the input clock still being made
    NNB_AsyncOwedReset(&g_asyncOwed);

    Net_InitializePrediction();

    for (int32_t i = 0; i < MAXPLAYERS; i++)
    {
        g_player[i].movefifoend = 0;
    }
}

void Net_CheckPlayerQuit(int i)
{
    if (TEST_SYNC_KEY(g_player[i].inputBits->bits, SK_GAMEQUIT) == 0)
        return;

    g_player[i].connected = 0;

    // On the host, a clean quit must reset the player's transport slot, not just
    // their game presence. Otherwise mmulti still considers the slot connected
    // (otherip stays set) and its reliable sequence counters keep the departing
    // client's values: the host would immediately treat the stale connection as
    // a fresh late joiner, and a client relaunching on the same slot would
    // deadlock against the leftover sequence state (its ocnt-0 packets look
    // "already seen"). Dropping the slot clears otherip and zeroes the counters
    // so a rejoin - however quick - starts from a clean transport.
    bool const watching = g_nnbDemoMode == NNB_DEMOMODE_PLAY;   // (a demo: nobody is there)
    if (myconnectindex == connecthead && i != connecthead && !watching)
        mmulti_dropslot(i);

    // If we're the master, keep executing until all slaves can get the packet.
    if (i == connecthead)
        return;

    if (i == myconnectindex && !watching)
    {
        G_CloseDemoWrite();
        G_GameExit(" ");
    }

    if (screenpeek == i)
    {
        screenpeek = G_GetNextPlayer(i);
        if (screenpeek < 0)
            screenpeek = g_netServerDedicated ? myconnectindex : connecthead;
    }

    if (i == connecthead)
        connecthead = connectpoint2[connecthead];
    else
    {
        int j;
        TRAVERSE_CONNECT(j)
        {
            if (connectpoint2[j] == i)
                connectpoint2[j] = connectpoint2[i];
        }
    }

    // Every peer keeps the same slot capacity in a late-join match. The
    // connect list tracks which players are currently present.
    if (!g_netLateJoin)
    {
        numplayers--;
        ud.multimode--;
    }

    pub = NUMPAGES;
    pus = NUMPAGES;
    G_UpdateScreenArea();

    P_RemovePlayerSprite(i);

    LOG_F(INFO, "Player %d (%s) left the game", i, g_player[i].user_name);
    Bsprintf(buf, "%s^00 left", g_player[i].user_name);
    G_AddUserQuote(buf);
    Bstrcpy(apStrings[QUOTE_RESERVED2], buf);

    if (vote.starter == i)
    {
        for (ALL_PLAYERS(i))
            g_player[i].gotvote = 0;

        vote = votedata_t();
    }

    g_player[myconnectindex].ps->ftq = QUOTE_RESERVED2, g_player[myconnectindex].ps->fta = 180;
}

// The level being prepared can differ from both the old board and the menu.
static void Net_DrawWaitingScreen(char const *destination = nullptr, bool loaded = false, uint32_t started = 0)
{
    videoClearScreen(0);

    rotatesprite(0, 0, 65536L, 0, BETASCREEN, 0, 0, 2 + 8 + 16 + 64, 0, 0, xdim - 1, ydim - 1);
    rotatesprite(160 << 16, (104) << 16, 60 << 10, 0, DUKENUKEM, 0, 0, 2 + 8, 0, 0, xdim - 1, ydim - 1);
    rotatesprite(160 << 16, (129) << 16, 30 << 11, 0, THREEDEE, 0, 0, 2 + 8, 0, 0, xdim - 1, ydim - 1);
    if (PLUTOPAK)   // JBF 20030804
        rotatesprite(160 << 16, (151) << 16, 30 << 11, 0, PLUTOPAKSPRITE + 1, 0, 0, 2 + 8, 0, 0, xdim - 1, ydim - 1);

    extern bool Net_FileProgress(char *, size_t);
    char status[96];
    if (!Net_FileProgress(status, sizeof(status)))
    {
        char const *name = destination ? destination : G_LoadMapTitle(ud.m_volume_number, ud.m_level_number);
        Bsnprintf(status, sizeof(status), "Entering %.40s", name && name[0] ? name : "multiplayer match");
    }
    if (destination)
        NNB_MapWaitProgress(destination, loaded, started);
    gametext(160, 182, status, 14, 2);
}

// For a player whose host starts the match directly on a level (the host was
// started with one). Every other player enters that level when the host's start
// message arrives, and the host sends it only after it has opened its window and
// its sound device. That can take longer than the same took here: until then
// there is no level to simulate or draw, so the game loop must not start. Wait
// for the level here. (A player who was through its own start-up before the
// host's message arrived used to crash in the first frame.)
//
// The message is handled inside gameHandleEvents(), which enters the level
// before it returns. Escape or closing the window leaves the game.
void Net_WaitForHostStart()
{
    if (numplayers < 2 || myconnectindex == connecthead || (ud.gm & MODE_GAME))
        return;

    LOG_F(INFO, "Waiting for the host to start the match...");
    P_SetGamePalette(g_player[myconnectindex].ps, TITLEPAL, 11);

    while (!(ud.gm & MODE_GAME))
    {
        gameHandleEvents();

        if (quitevent || KB_KeyPressed(sc_Escape))
            G_GameExit(" ");

        if (ud.gm & MODE_GAME)  // the level has set its own palette and screen
            break;

        if (!engineFPSLimit())
            continue;

        Net_DrawWaitingScreen();
        videoNextPage();
    }
}

// The wait every game shares (glue/nnblatejoin.h), on Duke's players.
struct DukeBarrier
{
    bool changingLevel;
    bool dropped = false;

    int32_t &ready(int p) { return g_player[p].playerreadyflag; }

    uint32_t players()
    {
        uint32_t mask = 0;
        for (int32_t i = connecthead; i >= 0; i = connectpoint2[i])
            mask |= 1u << i;
        return mask & ~nnbots::mask();
    }

    void send(int p, int32_t)
    {
        nnb_writer_t w = NNB_Writer(packbuf, sizeof(packbuf));
        NNB_Put8(&w, PACKET_TYPE_PLAYER_READY);
        if (p >= 0)
            mmulti_sendpacket(p, (unsigned char *)packbuf, w.len);
        else
            for (int32_t i = connecthead; i >= 0; i = connectpoint2[i])
                if (i != myconnectindex)
                    mmulti_sendpacket(i, (unsigned char *)packbuf, w.len);
    }

    // The host never waits here for good: a player who does not become ready
    // (one that dropped or stalled while joining) is let go after a while, so
    // that one bad connection can not freeze the server; it can come back. A
    // player whose connection has ended (mmulti_slotgone: a page that was
    // closed) is not waited for at all, nor a place about to be emptied (a
    // player that left and comes back into it: Net_RemovalPending), which would
    // otherwise keep the host here while the player waits for its state.
    // 45 s: everyone loads the level here, and a Windows player starting Ion
    // Fury for the first time (160 MB of data, its texture cache built on the
    // first start) got here 13 s after the host.
    bool giveUp(int p, uint32_t ms)
    {
        // A player waits for the host as long as it is there. Once the
        // host's connection has ended (it dropped this player, or it is gone),
        // nothing will come: the game ends with that said, not on a waiting
        // screen for ever.
        if (myconnectindex != connecthead)
        {
            if (p == connecthead && mmulti_slotgone(connecthead))
                G_GameExit("The connection to the server has ended.");
            return false;
        }
        if (Net_RemovalPending(p))
            return true;
        bool const silent = changingLevel && mmulti_barriersilent(p, ms, NET_CLIENT_TIMEOUT_MS);
        if (!silent && ms <= 45000 && !mmulti_slotgone(p))
            return false;
        // A running match has already announced the roster for this
        // board. Keep it identical on every machine through spawn, and
        // let the normal tick-stamped departure remove this player.
        if (g_netLateJoin && (ud.gm & MODE_GAME) && mmulti_markgone(p))
            return true;
        LOG_F(WARNING, "Player %d (%s) never became ready; disconnecting to keep the server alive.", p, g_player[p].user_name);
        g_player[p].connected = 0;
        P_RemovePlayerSprite(p);
        mmulti_dropslot(p);
        NNB_SilenceForget(&g_slotHeard, p);
        dropped = true;
        return true;
    }
};

void Net_WaitForPlayers(bool changingLevel, char const *destination, bool loaded)
{
    if (numplayers < 2)
        return;

    DukeBarrier game{changingLevel};
    nnb_barrier_t barrier;
    NNB_BarrierEnter(&barrier, game, myconnectindex, connecthead, false, timerGetTicks());

    auto oldPal = g_player[myconnectindex].ps->palette;
    P_SetGamePalette(g_player[myconnectindex].ps, TITLEPAL, 11);

    while (1)
    {
        gameHandleEvents();

        if (NNB_BarrierPoll(&barrier, game, timerGetTicks()) == NNB_BARRIER_DONE)
            break;

        if (!engineFPSLimit())
            continue;

        Net_DrawWaitingScreen(destination, loaded, barrier.start);

        if (myconnectindex == connecthead)
        {
            int ypos = 8;
            gametext(8, ypos, "^12Player Status:", -127, 2);
            for (int32_t i = connecthead; i >= 0; i = connectpoint2[i])
            {
                ypos += 8;
                gametext(8, ypos, g_player[i].user_name, -127, 2);
                gametext(107, ypos, NNB_BarrierIsReady(&barrier, game, i) ? "^7- ^8Ready!" : "^7- ^10Loading", -127, 2);
            }
        }

        videoNextPage();
    }

    if (game.dropped)
        Net_RebuildConnectList();
    P_SetGamePalette(g_player[myconnectindex].ps, oldPal, 11);
}

void allowtimetocorrecterrorswhenquitting(void)
{
    int i, j, oldtotalclock;

    ready2send = 0;

    for (j=MAXPLAYERS-1;j>=0;j--)
    {
        oldtotalclock = (int32_t)totalclock;

        while (totalclock < oldtotalclock+TICSPERFRAME)
            gameHandleEvents();

        if (KB_KeyPressed(sc_Escape))
            return;

        nnb_writer_t w = NNB_Writer(packbuf, sizeof(packbuf));
        NNB_Put8(&w, PACKET_TYPE_NULL_PACKET);
        TRAVERSE_CONNECT(i)
        {
            if (i != myconnectindex)
                mmulti_sendpacket(i, (unsigned char*)packbuf, w.len);
            if (myconnectindex != connecthead)
                break; //slaves in M/S mode only send to master
        }
    }
}

void Net_Disconnect(bool showScores)
{
    if (!mmulti_endhost())
        allowtimetocorrecterrorswhenquitting();
    mmulti_uninitmultiplayers();

    g_networkBroadcastMode = NETMODE_OFFLINE;

    if (!quickExit && !g_forceHeadless && showScores)
    {
        if (playerswhenstarted > 1 && ud.gm & MODE_GAME && GTFLAGS(GAMETYPE_SCORESHEET))
        {
            G_BonusScreen(1);
            videoSetGameMode(ud.config.ScreenMode, ud.config.ScreenWidth, ud.config.ScreenHeight, ud.config.ScreenBPP, ud.detail);
        }
    }

    numplayers = ud.multimode = playerswhenstarted = 1;
    myconnectindex = screenpeek = 0;
    oldnet_gotinitialsettings = 0;

    G_BackToMenu();
}

void Net_InitiateVote()
{
    for (int32_t ALL_PLAYERS(i))
        g_player[i].gotvote = 0;

    g_player[myconnectindex].gotvote = vote.yes_votes = 1;
    
    nnb_writer_t w = NNB_Writer(packbuf, sizeof(packbuf));
    NNB_Put8(&w, PACKET_TYPE_MAP_VOTE_INITIATE);
    NNB_Put8(&w, vote.starter           = myconnectindex);
    NNB_Put8(&w, vote.episode           = ud.m_volume_number);
    NNB_Put8(&w, vote.level             = ud.m_level_number);
    NNB_Put8(&w, vote.skill             = ud.m_player_skill);
    NNB_Put8(&w, vote.gametype          = ud.m_coop);
    NNB_Put32(&w, ud.m_dmflags);

    int32_t c = 0;
    TRAVERSE_CONNECT(c)
    {
        if (c != myconnectindex) mmulti_sendpacket(c, (unsigned char*)packbuf, w.len);
        if (myconnectindex != connecthead) break; //slaves in M/S mode only send to master
    }
}

void Net_CancelVote()
{
    OSD_Printf("Canceling vote.\n");

    vote = votedata_t();
    for (int32_t ALL_PLAYERS(i))
    {
        g_player[i].gotvote = 0;
    }

    nnb_writer_t w = NNB_Writer(packbuf, sizeof(packbuf));
    NNB_Put8(&w, PACKET_TYPE_MAP_VOTE_CANCEL);
    NNB_Put8(&w, myconnectindex);

    int32_t c = 0;
    TRAVERSE_CONNECT(c)
    {
        if (c != myconnectindex) mmulti_sendpacket(c, (unsigned char*)packbuf, w.len);
        if (myconnectindex != connecthead) break; //slaves in M/S mode only send to master
    }
}
