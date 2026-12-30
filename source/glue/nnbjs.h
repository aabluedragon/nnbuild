// NNBuild JavaScript scripting layer (QuickJS).
//
// The shared host in source/nnbuild/src/nnbjs.cpp creates one runtime per
// entry or project. Games supply their own services. File, network, chat
// and administration rights are checked against the calling runtime.
#pragma once
#ifndef NNBJS_H_
#define NNBJS_H_

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// CON struct kinds for the generic data accessors (nnb.getActor/getPlayer/...).
// Numeric members use CON's label tables with additional script-side
// bounds checks. Structural links are read-only.
enum {
    NNBJS_ACTOR = 0, NNBJS_PLAYER, NNBJS_INPUT, NNBJS_SECTOR, NNBJS_WALL,
    NNBJS_PROJECTILE, NNBJS_ACTIVEPROJ, NNBJS_TILEDATA, NNBJS_USERDEF
};

// -js handling / lifecycle.
int  NNBJS_IsEnabled(void);                 // a script was requested and the runtime is up
void NNBJS_CaptureLaunchDir(void);          // record the launch cwd early (before the game chdir's); holds autojs/
void NNBJS_SetExecutablePath(const char *path); // record argv[0] so generators can find bundled templates safely
int  NNBJS_GenerateProject(const char *name, int typescript); // create autojs/<name>/ JS or TS starter; 0 on success
void NNBJS_SetGenericMode(int enabled);     // run core JS/debugger APIs without Duke game-state bindings
void NNBJS_SetScriptPath(const char *path); // sandbox only, including legacy bare paths
// Launcher only. Never pass arguments from a mod, demo, project or server.
int NNBJS_AddLocalScript(const char *path, const char *permissions, int server);
void NNBJS_SetDevtools(int enabled);         // enable the lightweight JavaScript diagnostics overlay
int  NNBJS_DevtoolsEnabled(void);
void NNBJS_SetDebug(int enabled);            // enable the localhost debugger attach endpoint
int  NNBJS_DebugEnabled(void);
void NNBJS_SetDebugPort(int port);
int  NNBJS_DebugPort(void);
const char *NNBJS_DevtoolsLog(int index);    // oldest-first recent console log, or NULL
int  NNBJS_DevtoolsPaused(void);
void NNBJS_DevtoolsResume(void);
const char *NNBJS_DevtoolsCurrentEvent(void);
int  NNBJS_DevtoolsEvaluate(const char *expression, char *out, int outSize);
void NNBJS_DevtoolsFocus(void);             // show/focus the external DevTools surface
void NNBJS_DevtoolsStartDebuggerBridge(void);
int  NNBJS_DevtoolsSourceCount(void);
const char *NNBJS_DevtoolsSourcePath(int index);
int  NNBJS_DevtoolsReadSource(int index, char *out, int outSize);
/* Thread-safe JSON transport used by the standalone DevTools surface. */
int  NNBJS_DevtoolsDebuggerSend(const char *json);
int  NNBJS_DevtoolsDebuggerReceive(char *out, int outSize);
int  NNBJS_DevtoolsDebuggerReceiveForClient(int client, char *out, int outSize);
void NNBJS_DevtoolsPump(void);
// Give the detached DevTools window first refusal of its own SDL input event.
// `event` is an SDL_Event pointer, intentionally opaque to game-independent users.
int  NNBJS_DevtoolsProcessEvent(const void *event);
// True while the detached DevTools, rather than the game, owns keyboard or
// mouse focus.  SDL's Cocoa mouse events may not always retain a window ID
// while relative mouse mode is being disabled.
int  NNBJS_DevtoolsOwnsInput(void);
// SDL relative mouse mode is process-wide on Cocoa.  While a detached
// DevTools window is visible, the game must not recapture it or macOS routes
// the DevTools activation click back to the game window.
int  NNBJS_DevtoolsSuppressGameMouseCapture(void);
void NNBJS_DevtoolsShutdownWindow(void);
void NNBJS_Init(void);                      // build the runtime and run the script (once, after game init)
void NNBJS_BeginLevelAttachments(void);
void NNBJS_EndLevelAttachments(void);
void NNBJS_ActivateAttachment(const char *folder, const char *identity, const char *script,
                              const char *map, const char *kind, int index);
void NNBJS_ClearAttachments(void);
void NNBJS_NotifySpriteDeleted(int spriteNum);
void NNBJS_RunFixedUpdate(double deltaSeconds);
void NNBJS_Shutdown(void);                  // tear the runtime down
// Per-frame: fire "frame", update map components and pump JS jobs/timers. Pass
// nonzero while a level is being played (not paused or in a menu) so that map
// script components receive onUpdate.
#ifdef __cplusplus
void NNBJS_RunFrame(int activeLevel = 0);
#else
void NNBJS_RunFrame(int activeLevel);
#endif
void NNBJS_DispatchCommands(void);   // run the console commands scripts asked for (a safe point of the game loop)

// ---- Game services ---------------------------------------------------------
// What the shared runtime needs from the game it runs in for the multiplayer
// and console part of the `nnb` API: session(), sendMessage(), run(),
// registerCommand() and its reply(). Duke installs its own; every other game
// fills this table once (NNBJS_SetServices, before NNBJS_Init) and the runtime
// calls only these, never another game's state. A NULL member means "not
// available": the API then reports undefined or throws a JavaScript error.
//
// Players are slots 0..MAXPLAYERS-1 as the game numbers them. The runtime
// calls these on the game thread only (from NNBJS_RunFrame and from the game's
// own calls into NNBJS_*), so they may read game state directly.
typedef struct nnbjs_services_s {
    const char *game;                         // "duke", "sw", "blood", "rr", "exhumed" (Duke's table: session().game also says "ionfury", "nam", "ww2gi")
    // This machine hosts a master/slave match: player commands run here.
    int  (*isServer)(void);
    // Chat. sendChat goes to every player; sendPrivate to one player only,
    // shown as "Server: text". Both use the game's own message packets.
    // `connection` is the value playerConnection gave for that player when
    // the command arrived; the runtime has already checked that it is still
    // the same, so a game without playerConnection may ignore it.
    void (*sendChat)(const char *text);
    void (*sendPrivate)(int player, uint32_t connection, const char *text);
    // Optional: a nonzero number for the player's present connection that
    // changes when the slot is left and taken again (so an answer never
    // reaches a newcomer in the same slot). When NULL, the runtime counts
    // the slot's comings and goings itself from playerAt().
    uint32_t (*playerConnection)(int player);
    // Run a console (OSD) command. Optional: when NULL the runtime queues the
    // command and runs it through OSD_Dispatch in NNBJS_DispatchCommands.
    void (*runCommand)(const char *command);
    // The match.
    int  (*gameStarted)(void);                // a level is being played
    int  (*skill)(void), (*episode)(void), (*level)(void);   // 1-based
    const char *(*episodeName)(void), *(*levelName)(void);
    const char *(*mapFile)(void);             // file of the current map, e.g. "E1L1.MAP"
    const char *(*userMap)(void);             // a user map the match plays, or NULL
    const char *(*serverAddress)(void);       // the host a player joined, or NULL
    // The players.
    int  (*localPlayer)(void), (*hostPlayer)(void);
    int  (*playerCount)(void);
    int  (*playerAt)(int ordinal);            // ordinal 0..playerCount()-1 -> slot, or -1
    const char *(*playerName)(int player);
    int  (*playerSprite)(int player);         // optional
} nnbjs_services_t;

void NNBJS_SetServices(const nnbjs_services_t *services); // the table must stay valid
const nnbjs_services_t *NNBJS_Services(void);             // the active table, or NULL

// A player typed a "!command" (a chat line that starts with '!') and it
// reached the host. The runtime runs it from its next NNBJS_RunFrame, if the
// player is still on the same connection, and answers "Unknown server
// command." itself when no script registered it. Returns 0 when this machine
// takes no commands (no script, or not the host), so the game can show the
// line as an ordinary chat message instead.
int  NNBJS_QueueServerCommand(int player, const char *text);
// Whether a chat line is meant for the server's script ("!name ..."). Games use
// it on the sending side to send such a line to the host only.
int  NNBJS_IsServerCommandText(const char *text);

// The test itself, with no script runtime: a player's program needs it even
// when it has none (the web builds of Shadow Warrior, Blood and Redneck
// Rampage), or its "!help" would go out as ordinary chat that the host's
// script never sees. A '!' and then 1 to 32 letters, digits, '_' or '-', up to
// the first space or tab.
static inline int NNBJS_ServerCommandSyntax(const char *text)
{
    if (!text || text[0] != '!') return 0;
    int length = 0;
    for (const char *p = text + 1; *p && *p != ' ' && *p != '\t'; ++p, ++length)
    {
        unsigned char const c = (unsigned char)*p;
        int const ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok || length >= 32) return 0;
    }
    return length > 0;
}

// Event dispatch — call these from real game hook points. `event` is a short
// name the script listens for with nnb.on("name", fn).
void NNBJS_FireSimple(const char *event);                                     // e.g. "playerDied"
void NNBJS_FireMenu(const char *event, int menu, int previousMenu);
void NNBJS_FireActor(const char *event, int spriteNum, int owner, int tile);  // e.g. "actorSpawned"/"itemTaken"
void NNBJS_FireChat(const char *event, int playerNum, const char *text);  // e.g. "chatMessage"/"netMessage"
int NNBJS_RunServerCommand(int player, uint32_t connection, const char *text);

// Fire a CON event (EVENT_*) into JS. Called from the CON event dispatcher so every
// CON event is listenable as nnb.on("EVENT_NAME", e => ...). Cheap no-op when no
// script listens for that event number.
void NNBJS_FireConEvent(int eventNum, int spriteNum, int playerNum, int dist);

// Per-event-number flag: does a JS script listen for this CON event? The engine's
// VM_HaveEvent() ORs this in so the event gets dispatched even without a CON handler.
#define NNBJS_MAXCONEVENTS 1024
extern unsigned char g_nnbjsConEventListened[NNBJS_MAXCONEVENTS];

// HUD: draw all script-registered text. Call from the game's HUD/overlay pass.
void NNBJS_DrawHUD(void);

// Menu integration.  The JavaScript API can replace any string rendered by
// menutext() and select a tile used for the standard menu background.
const char *NNBJS_MenuText(const char *text);
int NNBJS_MenuBackground(void); // tile number, or -1 when not overridden
int NNBJS_MenuRoute(int fromMenu, int itemIndex, int requestedMenu);

// Script-registered HUD text, shared between the QuickJS side (which fills it)
// and the game side (which draws it). x/y are in 0..320 / 0..200 HUD space.
typedef struct { int used, id, x, y, pal, shade, z; char str[192]; } nnbjs_text_t;
const nnbjs_text_t *NNBJS_TextSlots(unsigned entry, int *count); // NULL after the last entry

#ifdef __cplusplus
}
#endif

#endif // NNBJS_H_
