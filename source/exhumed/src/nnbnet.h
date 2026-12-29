//-------------------------------------------------------------------------
//
// NNBuild multiplayer for Powerslave / Exhumed.
//
// PCExhumed shipped with its network layer stubbed out (network.cpp was empty
// bodies), so this is the whole thing: the mmulti transport glue, a
// fixed-delay deterministic lockstep input exchange, desync detection, and the
// shared NNBuild multiplayer feature set (masterserver advertise / lobby /
// NAT punch, host->joiner file transfer, dedicated headless server).
//
// The lockstep contract is the one in source/nnbuild/NETCODE.md: every
// machine runs the identical sim, tick for tick, from the shared input stream.
// Exhumed's sim is one GameMove() per tick reading sPlayerInput[0..N-1], which
// makes the exchange simple: each machine publishes its own PlayerInput for a
// tick a fixed number of ticks ahead, and no machine runs tick T until it holds
// every live player's input for T.
//
//-------------------------------------------------------------------------
#ifndef __nnbnet_h__
#define __nnbnet_h__

#include "compat.h"
#include "player.h"
struct PlayerInput;

// ---- command line / setup (called from Exhumed_app_main's arg parser) -------
void ExNet_SetPunchTarget(const char *addr);   // -punchto:   client NAT punch target
void ExNet_SetMasterAddr(const char *addr);    // -masteraddr: masterserver for the punch
void ExNet_CaptureLaunch(int argc, const char *const *argv);
void ExNet_MenuName(const char *name);
const char *ExNet_PlayerName();
bool ExNet_MenuLaunch(const char *server);
void ExNet_MenuRefresh();
int ExNet_MenuPoll(bool &failed);
const char *ExNet_MenuServer(int row, bool address);
void ExNet_SetAutoJoin(const char *addr);      // --joinlobby: query + join first advertised
void ExNet_SetAdvertise(const char *addr);     // --advertise: register with a masterserver
int  ExNet_QueryLobby(const char *addr);       // --lobbylist: log a masterserver's listing
void ExNet_AddNetFile(const char *path);       // --netfile:  offer this file to joiners
void ExNet_SetPlayerName(const char *name);    // -name
void ExNet_SetPlayerColor(int color);          // -color
void ExNet_SetStartNowPlayers(int n);          // --nplayers
void ExNet_SetStartNow(int on);                // --startnow
void ExNet_SetWait(int on);                    // --wait
void ExNet_SetLateJoin(int on);                // --latejoin (host opt-in)
void ExNet_SetAsync(int on);                   // host: --async (the default) / --lockstep
void ExNet_SetRespawn(int on);                 // host: --respawn <n>: picked up items come back on every level
extern int g_exItemsRespawn;                   // the match's choice (the host's --respawn)

// ---- lifecycle -------------------------------------------------------------
// Runs the mmulti connect cycle from the -net arguments (or from --joinlobby).
// <firstnet> is the argv index of the first mmulti token, 0 for none.
void ExNet_Connect(int argc, char const * const *argv, int firstnet);
char const *ExNet_CustomMapTitle(int number);
bool ExNet_Coop();
bool ExNet_Teams();
bool ExNet_Allies(int a, int b);
int  ExNet_Enabled(void);                      // nonzero once >1 player is connected
int  ExNet_IsServer(void);                     // this machine is the mmulti master
void ExNet_SendGameFiles(int slot, int level); // host: stream files, then identify the selected level
int ExNet_ReceiveGameFiles(int level);         // joiner: mount the files and return the host's level
// A client which connected after the host entered a level waits here for the
// host's EXSN image. On success the current world is restored and normal
// new-level construction must be skipped.
int  ExNet_LoadLateJoinSnapshot(void);
#ifdef __EMSCRIPTEN__
void ExNet_WebBackToMenu(const char *reason);  // the join came to nothing: the page loads again, at the menu; does not return
#endif
int  ExNet_IsLateJoiner(void);
void ExNet_LevelStart(void);                   // ready barrier + tick reset, per level
int  ExNet_WantsInput(void);                   // is a new tick's local input due? (gather gate)
int32_t ExNet_TakeTurn(void);                  // that tick's share of the accumulated turn
void ExNet_RecordVelocity(int32_t tick, int32_t x, int32_t y);
void ExNet_ClearVelocity();
int ExNet_ResumeControls(int32_t now);
void ExNet_PublishAsyncInputs(void);           // publish due client inputs without pumping the game again
void ExNet_Update(void);                       // once per game-loop pass: pump + publish
int  ExNet_MoveFrames(int wallClockFrames);    // how many ticks may run right now
int  ExNet_StreamTick(int frames);             // a player, before each tick: takes the host's state of it (the state stream); ticks this pass runs now
void ExNet_LoadTickInputs(void);               // before each GameMove(): install tick inputs
void ExNet_EndTick(void);                      // after each GameMove(): sync CRC
int32_t ExNet_PredictionTick(void);
int32_t ExNet_PresentationTick(void);          // tick currently executing weapon effects
bool ExNet_AsyncPlayer(void);                  // a player of an async match (not its host)
void ExNet_RunWeaponAhead(void);               // --zeroping: our own weapon ahead of the match (gun.cpp), for this picture
// Async netplay, a player: our own input in our view at once. Nonzero when the
// view is predicted: *ang and *horiz always; *x, *y, *z and the view and feet
// sectors when local movement inputs are pending.
int  ExNet_OwnSmooth(int smoothRatio);         // the picture between this player's two newest inputs (0..65536)
int  ExNet_OwnBob(int *vel, int *angle);       // this player's weapon sway from its own walking (0: the match's)
void ExNet_OwnBobSet(int angle);               // the sway put to <angle> (a weapon that does not sway)
struct nnb_contact_t ExNet_PlayerViewContact(int spriteIndex);
int  ExNet_PredictView(int32_t *x, int32_t *y, int32_t *z, int32_t &eyeHeight,
                       int16_t *viewSect, int16_t *feetSect, fix16_t *ang, fix16_t *horiz, bool *onFloor = nullptr);
int  ExNet_MoveAngle(int ang);                 // the direction our walking goes (the view's, predicted)
// Lag compensation (glue/nnbrewind.h, nnbnet.cpp): for the length of a trace
// player <nPlayer>'s weapon makes, the other players stand where that player
// saw them. <since>: how many ticks ago the input was that fired the shot (0:
// this tick's). ExNet_RewindOthers returns how many sprites it moved (a body
// and its double for each player at most), ExNet_RewindBack returns them.
struct exnet_rewound_t { int16_t spr, sect; uint16_t cstat; vec3_t pos; };
#define EXNET_REWOUND_MAX 16
int  ExNet_RewindOthers(int nPlayer, int since, exnet_rewound_t *out, int *players);
void ExNet_RewindBack(exnet_rewound_t const *list, int n);
int  ExNet_RewindAge(int nPlayer, int since);  // how old the player's view was in that input, in ticks
int  ExNet_RewindOthersAt(int nPlayer, int32_t tick, exnet_rewound_t *out);   // ... where they were at the start of a tick
int  ExNet_ZpMatchOf(PlayerInput const &in);   // the match's --zeroping fields an input says (glue/nnbzpfields.h)
int  ExNet_RewindBitsOf(PlayerInput const &in);   // how old the player's view was when it made the input, in ticks
// The same around one trace of a weapon, with the testing aid NNB_REWINDLOG
// (a line a shot): Begin right before the trace, Back right after it, End
// when the shot is over (nnbnet.cpp).
struct exnet_rewindshot_t
{
    exnet_rewound_t list[EXNET_REWOUND_MAX];
    int n, players;
    int log, player, what, age, nearDist, nearSeen, offNow, offBack;
    int health[kMaxPlayers];
};
void ExNet_RewindShotBegin(exnet_rewindshot_t *shot, int nPlayer, int since, int what, int32_t x, int32_t y, int32_t z, int sect, int ang);
void ExNet_RewindShotBack(exnet_rewindshot_t *shot);
void ExNet_RewindShotEnd(exnet_rewindshot_t *shot);
// The match run ahead (zero ping: glue/nnbahead.h; nnbnet.cpp, net_ahead.cpp).
extern int g_nnbAhead;                         // 1: a run with this player's inputs, 2: one without (mmulti.cpp)
extern int g_exSimDepth;                       // >0 while a tick of the match runs (exhumed.cpp)
bool ExNet_AheadSave(void);                    // the match's state kept
bool ExNet_AheadRestore(void);                 // ... and taken back in place
int32_t ExNet_AheadTickNow(void);              // the next tick the match runs
int32_t ExNet_AheadInputEnd(void);             // one past this player's newest input
bool ExNet_AheadTick(bool mine);               // one tick of a run
int ExNet_AheadIntent(int32_t from, int32_t to);
bool ExNet_AheadNotNow(void);                  // the match's reasons for no run now
bool ExNet_AheadHold(void);                    // the reasons for none for a moment (what was shown stays)
void ExNet_AheadFrame(bool beforeDraw = false);
void ExNet_AheadAfterPicture(void);            // right after it
bool ExNet_AheadTint(int r, int g, int b);      // a tint of the screen: true, not now (a run's, given once)
uint32_t ExNet_AheadSeen(void);                // the host's ticks come (a run in two parts sees whether more came)
void GameMoveAhead(void);                      // a run's tick (exhumed.cpp)
void View_AheadAnalyze(int smoothratio);       // the sprite pass on a run's tsprites (view.cpp)
void ExNet_SendQuit(void);                     // announce a clean local quit
void ExNet_CheckRound();
int  ExNet_ChangeLevel(int level);             // console changelevel in a network game (host); 0: not networked
void ExNet_Shutdown(void);

// ---- chat (HUD only, never simulated) --------------------------------------
int  ExNet_ChatActive(void);   // a message is being typed: ignore gameplay input
void ExNet_ChatUpdate(void);   // per frame: open the prompt, collect keystrokes
void ExNet_ChatDraw(void);     // per drawn frame: render the prompt
void ExNet_ChatSendText(const char *text);   // send a line (HUD prompt or the "say" console command)

// ---- server scripts (--js; chat only, never simulated) ----------------------
#define EXNET_SCRIPT_TEXT_MAX 200
void ExNet_ScriptInit(void);                       // the game services, then the script runtime
int  ExNet_ScriptChatCommand(const char *text);    // a typed line for the host's script? sends it
void ExNet_ScriptPacket(int from, int command, const char *text);
// ---- player list (Show_Scoreboard; HUD only, never simulated) ---------------
enum { EXNET_SCORE_NONE = 0, EXNET_SCORE_PLAYING, EXNET_SCORE_HOST, EXNET_SCORE_LEFT };
int  ExNet_ScorePlayerState(int player);   // EXNET_SCORE_*: whether, and how, to list a game player
int  ExNet_ScorePing(int player);          // milliseconds, as the host measured; -1 if unknown, -2 for a bot
int  ExNet_ScoreHostHeadless(void);        // the host has no window and does not play

// ---- a host that only watches (simulated: the same on every machine) --------
// A host without a window (--headless, a dedicated server) still has a player,
// game index 0. Every machine learns from the host that it only watches (the
// roster at the start, the state of the match for a newcomer), and its player
// is then not in the world: invisible, intangible, not hurt, no target, and it
// touches nothing (player.cpp). Nonzero for that player.
int  ExNet_PlayerSpectates(int player);
bool ExNet_ResyncQuiet(void);

// ---- masterserver / lobby --------------------------------------------------
void ExNet_HostAdvertise(void);                // host heartbeat + NAT punch service
void ExNet_ClientPunchAttempt(void);           // joiner: ask the master to punch toward the host
int  ExNet_ResolveAutoJoin(void);              // --joinlobby: pick a server; fills the address below
extern char ExNet_autoJoinServer[128];

#endif
