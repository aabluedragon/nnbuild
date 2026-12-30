// NNBuild's shared QuickJS host. Each mod and project owns a ScriptRealm.
// Native bindings use the calling JSContext to select all state and grants.
// The game provides session services and, in Duke, the gameplay bindings.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <sys/stat.h>
#include <unistd.h>
#include <algorithm>
#include <chrono>
#include <map>
#include <memory>
#include "nnbjs_sandbox.h"
#include <set>
#include <string>
#include <vector>
#ifdef _WIN32
# include <winsock2.h>
# include <ws2tcpip.h>
# include <windows.h>
# include <direct.h>
#else
# include <fcntl.h>
# include <netdb.h>
# include <sys/socket.h>
# include <netinet/in.h>
# include <netinet/tcp.h>
# include <arpa/inet.h>
#endif
#include <pthread.h>
#include "nnbhttp.h"
#include <atomic>
#include <deque>
#include <unordered_map>

// ---- Platform layer: the few places where Windows differs from POSIX.
#ifdef _WIN32
static void nnbjs_net_startup(void)
{
    static bool started;
    if (!started) { WSADATA data; started = WSAStartup(MAKEWORD(2, 2), &data) == 0; }
}
static int  nnbjs_sock_close(int fd) { return closesocket((SOCKET)fd); }
static void nnbjs_sock_nonblocking(int fd) { u_long on = 1; ioctlsocket((SOCKET)fd, FIONBIO, &on); }
static bool nnbjs_sock_would_block(void) { return WSAGetLastError() == WSAEWOULDBLOCK; }
static bool nnbjs_sock_in_progress(void) { int const e = WSAGetLastError(); return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS; }
static int  nnbjs_mkdir(const char *path) { return _mkdir(path); }
# define NNBJS_SHUT_WR SD_SEND
# define NNBJS_FD(fd) ((SOCKET)(fd))
#else
static void nnbjs_net_startup(void) {}
static int  nnbjs_sock_close(int fd) { return close(fd); }
static void nnbjs_sock_nonblocking(int fd) { fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK); }
static bool nnbjs_sock_would_block(void)
{
#if EAGAIN != EWOULDBLOCK
    if (errno == EWOULDBLOCK) return true;
#endif
    return errno == EAGAIN;
}
static bool nnbjs_sock_in_progress(void) { return errno == EINPROGRESS; }
static int  nnbjs_mkdir(const char *path) { return mkdir(path, 0755); }
# define NNBJS_SHUT_WR SHUT_WR
# define NNBJS_FD(fd) (fd)
#endif

extern "C" {
#include "quickjs.h"
#include "quickjs-debugger.h"
}
#include "nnbjs.h"
#include "serverconsole.h"
#include "nnbround.h"
#include "editorproject.h"
#include "sjson.h"
#include "baselayer.h"
#include "osd.h"

// ---- Duke game hooks (implemented at the bottom, kept together for porting) ----
namespace nnbjs_game {
    void log(const char *s);                                  // console output into the game log
    int  spawn(int tile, int x, int y, int z, int owner);     // -> spriteNum, or -1
    void sendChat(const char *text);                          // broadcast a multiplayer/console message
    bool isServer(void);
    void sendPrivate(int player, uint32_t connection, const char *text);
    int  getGamevar(const char *name, int spriteNum, int playerNum, int *ok);
    void setGamevar(const char *name, int value, int spriteNum, int playerNum);
    int  playerSprite(void);                                  // current view player's sprite, or -1
    int  gameStarted(void);
    int  skill(void), episode(void), level(void), localPlayer(void), hostPlayer(void), playerCount(void), playerAt(int ordinal), playerSpriteAt(int player);
    const char *episodeName(void), *levelName(void), *userMap(void), *playerName(int player), *connectedServer(void);
    bool validMenuTile(int tile);
    int currentMenu(void);
    void openMenu(int menu);
    int menuOpen(void);
    int menuSelection(void);
    void setMenuSelection(int selection);
    void spriteXYZ(int spriteNum, int *x, int *y, int *z, int *ok);
    // Generic CON struct access (kind = NNBJS_ACTOR/PLAYER/... from nnbjs.h).
    int  conGet(int kind, int index, const char *member, int parm2, int *ok);
    void conSet(int kind, int index, const char *member, int value, int parm2);
    int  conDefine(const char *name, int *ok);                // resolve a CON define/constant by name
    // CON action commands.
    void sound(int num, int sprite);
    int  shoot(int sprite, int tile);
    void addAmmo(int playerNum, int weapon, int amount);
    void addWeapon(int playerNum, int weapon, int switchTo);
    int  A_Spawn(int spriteNum, int tileNum);
    int  A_InsertSprite(int whatsect, int s_x, int s_y, int s_z, int s_pn, int s_s,
                        int s_xr, int s_yr, int s_a, int s_ve, int s_zv, int s_ow, int s_ss);
    // CON event (EVENT_*) name<->number, for listening to all CON events.
    int         eventNum(const char *name);   // "EVENT_SPAWN" -> id, or -1
    const char *eventName(int num);           // id -> "EVENT_SPAWN", or null
}

// Which CON event numbers have a JS listener. Exposed as a plain global so the
// engine's VM_HaveEvent() can OR it in inline (see gameexec.h): a CON event is
// dispatched when a CON handler OR a JS listener wants it.
extern "C" { unsigned char g_nnbjsConEventListened[NNBJS_MAXCONEVENTS]; }
#define s_conEventListened g_nnbjsConEventListened

// ------------------------------------------------------------------------------

// Only the first runtime is attached to the local, opt-in debugger. No
// script binding ever uses this pointer to select its authority.
static JSContext *s_debugContext;
struct ScriptComponent
{
    JSContext *ctx = nullptr;
    JSValue context = JS_UNDEFINED;
    JSValue update = JS_UNDEFINED, fixedUpdate = JS_UNDEFINED;
    JSValue detach = JS_UNDEFINED, dispose = JS_UNDEFINED;
    int sprite = -1;
    bool removed = false;
};

static std::vector<ScriptComponent> s_components;
static std::set<int> s_deletedDuringLoad;
static bool s_loadingLevel;
static std::chrono::steady_clock::time_point s_lastComponentFrame;
static int   s_enabled = 0;
static int   s_initTried = 0;            // guards a single init attempt
static int   s_startPending = 0;
static int   s_startWaitFrames = 0;
static int   s_scriptsLoaded = 0;
static int   s_gameStartedPending = 0;
static int   s_gameSessionActive = 0;
static int   s_genericMode = 0;

// ---- Game services (nnbjs.h). Duke's table lives in nnbjs_duke.cpp; another
// game installs its own with NNBJS_SetServices. In generic mode without a
// table the multiplayer/console API is unavailable rather than reading Duke.
extern const nnbjs_services_t g_nnbjsDukeServices;
const char *nnbjs_duke_gameName(void);
static const nnbjs_services_t *s_services = nullptr;
struct nnbjs_server_command_t { int player; uint32_t connection; std::string text; };
static std::deque<nnbjs_server_command_t> s_serverCommandQueue;
static const nnbjs_services_t *nnbjs_services(void)
{
    if (s_services) return s_services;
    return s_genericMode ? nullptr : &g_nnbjsDukeServices;
}
static bool nnbjs_is_server(void)
{
    auto const *sv = nnbjs_services();
    return sv && sv->isServer && sv->isServer();
}
struct nnbjs_fs_callback_t { JSValue callback, value; int error, existsStyle; };

// The shared runtime is also used by games that do not have Duke's logging
// globals.  Keep their script diagnostics on the process log instead of
// touching Duke's OSD state.
static void nnbjs_log(const char *message)
{
    if (s_genericMode)
    {
        // (initprintf only reaches the start-up window, which is closed by
        // the time a script runs.)
        LOG_F(INFO, "[js] %s", message ? message : "");
    }
    else nnbjs_game::log(message);
}

// Only the owning context touches these handles. The JS wrapper owns the
// native socket, whose reference back to that wrapper is borrowed.
struct ScriptSocket
{
    int fd = -1;
    JSValue listeners = JS_UNDEFINED, object = JS_UNDEFINED;
    void close()
    {
        if (fd >= 0) nnbjs_sock_close(fd);
        fd = -1;
    }
};
struct nnbjs_dgram_socket_t : ScriptSocket { int family = AF_INET; };
struct nnbjs_net_socket_t : ScriptSocket { bool connecting = false, closed = false; };
// Worker threads own only the response bytes. JS handles never leave the
// runtime that created them, even if a request outlives that runtime.
struct FetchResponse
{
    std::atomic<bool> ready{false};
    long status = 0;
    std::string body, error, url;
    std::unordered_map<std::string, std::string> headers;
};
struct PendingFetch { std::shared_ptr<FetchResponse> response; JSValue resolve, reject; };
struct nnbjs_fetch_request_t
{
    std::string url, method = "GET";
    std::vector<uint8_t> body;
    std::vector<std::string> headers;
    std::shared_ptr<FetchResponse> result;
};
static int   s_observedMenuOpen = -1;
static int   s_observedMenuId = -1;
static int   s_devtools = 0;
static int   s_debug = 0;
static int   s_debugPort = 8501;
enum { NNBJS_DEVTOOLS_LOGS = 12 };
static char s_devtoolsLogs[NNBJS_DEVTOOLS_LOGS][192];
static int s_devtoolsLogCount = 0;
static int s_devtoolsPaused = 0;
static char s_devtoolsCurrentEvent[64];

/* The engine pauses on the game thread, while the DevTools HTTP listener runs
 * independently.  This transport is the narrow, synchronized bridge between
 * them; no QuickJS object is ever touched from the listener thread. */
struct nnbjs_debug_transport_t
{
    pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
    pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
    std::deque<char> inbound, outbound[2]; // browser inspector, VS Code DAP bridge
    int closed = 0;
};
static nnbjs_debug_transport_t s_debugTransport;
// The debugger listener runs on its own thread.  Avoid taking the transport
// mutex in every game frame when neither the browser inspector nor VS Code has
// submitted a request.
static std::atomic<bool> s_debuggerWorkPending { false };
// Set once the VS Code adapter has polled the bridge. Until then nobody will
// send "configurationDone", so start-up only waits a few seconds for it.
static std::atomic<bool> s_debugClientSeen { false };

static uint64_t nnbjs_menu_route_key(int menu, int item)
{
    return (uint64_t)(uint32_t)menu << 32 | (uint32_t)item;
}

static size_t nnbjs_debug_read(void *opaque, char *buffer, size_t length)
{
    nnbjs_debug_transport_t *transport = (nnbjs_debug_transport_t *)opaque;
    pthread_mutex_lock(&transport->mutex);
    while (transport->inbound.empty() && !transport->closed) pthread_cond_wait(&transport->changed, &transport->mutex);
    size_t n = 0; while (n < length && !transport->inbound.empty()) { buffer[n++] = transport->inbound.front(); transport->inbound.pop_front(); }
    pthread_mutex_unlock(&transport->mutex); return n;
}
static size_t nnbjs_debug_write(void *opaque, const char *buffer, size_t length)
{
    nnbjs_debug_transport_t *transport = (nnbjs_debug_transport_t *)opaque;
    pthread_mutex_lock(&transport->mutex); for (int client = 0; client < 2; ++client) for (size_t i = 0; i < length; ++i) transport->outbound[client].push_back(buffer[i]); pthread_cond_broadcast(&transport->changed); pthread_mutex_unlock(&transport->mutex); return length;
}
static size_t nnbjs_debug_peek(void *opaque)
{
    nnbjs_debug_transport_t *transport = (nnbjs_debug_transport_t *)opaque;
    pthread_mutex_lock(&transport->mutex); size_t n = transport->inbound.size(); pthread_mutex_unlock(&transport->mutex); return n;
}
static void nnbjs_debug_close(JSRuntime *, void *opaque)
{
    nnbjs_debug_transport_t *transport = (nnbjs_debug_transport_t *)opaque;
    pthread_mutex_lock(&transport->mutex); transport->closed = 1; pthread_cond_broadcast(&transport->changed); pthread_mutex_unlock(&transport->mutex);
}

static void nnbjs_devtools_log(const char *line)
{
    if (!s_devtools) return;
    snprintf(s_devtoolsLogs[s_devtoolsLogCount % NNBJS_DEVTOOLS_LOGS], sizeof(s_devtoolsLogs[0]), "%s", line ? line : "");
    ++s_devtoolsLogCount;
}

// The set of scripts to load: -js files plus autojs/<name>/index.{ts,js}.
struct nnbjs_script_t { std::string path; unsigned grants = 0; std::string identity; };
enum { NNBJS_MAX_SCRIPTS = 64 };
static nnbjs_script_t s_scripts[NNBJS_MAX_SCRIPTS];
static int s_scriptCount = 0;
static char s_launchDir[1024];   // captured at app_main() before any chdir; holds autojs/

static int nnbjs_write_text(const char *path, const char *text)
{
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    int failed = fputs(text, f) < 0 || fclose(f) != 0;
    return failed ? -1 : 0;
}

static int nnbjs_safe_project_name(const char *in, char *out, size_t outsz)
{
    if (!in || !in[0]) return 0;
    size_t n = 0;
    for (; *in; ++in)
    {
        unsigned char c = (unsigned char)*in;
        if (!(isalnum(c) || c == '-' || c == '_')) return -1;
        if (n + 1 >= outsz) return -1;
        out[n++] = (char)c;
    }
    out[n] = 0;
    return n ? 0 : -1;
}
static char s_exeDir[1024];      // argv[0] directory; used by --gen-* template fallback.

enum class ScriptSource { Legacy, LocalArgument, Automatic };

static bool nnbjs_add_script(const char *path, ScriptSource source, unsigned grants = 0,
                             std::string const &identity = {})
{
    if (!path || !*path || (grants && source != ScriptSource::LocalArgument)) return false;
    // An automatic entry was already checked without following links.
    // Keep that exact path. Source reads recheck each component on open.
    auto const entry = source == ScriptSource::Automatic ? std::string(path) : nnbjs::entryPath(path);
    if (entry.empty())
    {
        LOG_F(ERROR, "Cannot load script '%s'. Choose a local JS/TS file outside netcache and mod storage.", path);
        return false;
    }
    // A server entry must not also be discoverable by a player launch.
    if ((grants & nnbjs::Server) && (nnbjs::isAutomatic(entry) || nnbjs::isAutomatic(path)))
    {
        LOG_F(ERROR, "Keep --server-js files outside autojs.");
        return false;
    }
    for (int i = 0; i < s_scriptCount; ++i)
        if (s_scripts[i].path == entry)
        {
            if (source == ScriptSource::LocalArgument && s_scripts[i].grants != grants)
            {
                LOG_F(ERROR, "Conflicting permissions for '%s'. Specify each script once.", path);
                return false;
            }
            return true;
        }
    if (s_scriptCount >= NNBJS_MAX_SCRIPTS) return false;
    s_scripts[s_scriptCount++] = {entry, grants, identity};
    return true;
}

static std::vector<std::string> nnbjs_other_entries(std::string const &entry, unsigned grants)
{
    std::vector<std::string> result;
    for (int i = 0; i < s_scriptCount; ++i)
    {
        auto const &other = s_scripts[i];
        if (other.path != entry && (other.grants != grants || (other.grants & nnbjs::Server)))
            result.push_back(other.path);
    }
    return result;
}

using Clock = std::chrono::steady_clock;
struct ScriptTimer
{
    Clock::time_point due;
    std::chrono::milliseconds delay;
    bool repeats;
    std::vector<JSValue> values;
};
// No shared JS values. Every explicit entry, autojs mod and project gets
// a separate QuickJS heap, global object, module graph and callback queues.
enum { NNBJS_MAX_TEXT = 64, NNBJS_MAX_MENU_CHANGES = 512 };
struct ScriptRealm
{
    ScriptRealm(std::string const &home, std::string const &entry, bool project, unsigned grants,
                std::string const &identity)
        : files(home, entry, project, grants, identity, nnbjs_other_entries(entry, grants)),
          path(entry), project(project) {}

    nnbjs::Sandbox const files;
    std::string const path;
    bool const project;
    nnbjs_text_t text[NNBJS_MAX_TEXT]{};
    int menuBackground = -1;
    std::unordered_map<std::string, std::string> menuText;
    std::unordered_map<uint64_t, int> menuRoutes;
    JSRuntime *rt = nullptr;
    JSContext *ctx = nullptr;
    JSValue events = JS_UNDEFINED, serverCommands = JS_UNDEFINED;
    JSValue componentExports = JS_UNDEFINED, requireCache = JS_UNDEFINED;
    JSClassID dgramSocketClass = 0, netSocketClass = 0;
    std::vector<nnbjs_dgram_socket_t *> dgramSockets;
    std::vector<nnbjs_net_socket_t *> netSockets;
    std::vector<PendingFetch> fetches;
    std::vector<nnbjs_fs_callback_t> fsCallbacks;
    std::map<uint32_t, ScriptTimer> timers;
    uint32_t nextTimer = 0;
    bool frameEventListened = false, disabled = false;
    std::set<int> conEvents;
    std::vector<JSValue> rejections;
    Clock::time_point deadline{};
    unsigned depth = 0;
};
static std::vector<std::unique_ptr<ScriptRealm>> s_realms;

// Apply overlays from live entries only. An entry can change or clear
// its own overlays without deleting the choices of another mod.
extern "C" const char *NNBJS_MenuText(const char *text)
{
    if (!text) return text;
    for (auto r = s_realms.rbegin(); r != s_realms.rend(); ++r)
    {
        if ((*r)->disabled || (*r)->menuText.empty()) continue;
        auto const &labels = (*r)->menuText;
        auto const it = labels.find(text);
        if (it != labels.end()) return it->second.c_str();
    }
    return text;
}

extern "C" int NNBJS_MenuBackground(void)
{
    for (auto r = s_realms.rbegin(); r != s_realms.rend(); ++r)
        if (!(*r)->disabled && (*r)->menuBackground >= 0) return (*r)->menuBackground;
    return -1;
}

extern "C" int NNBJS_MenuRoute(int fromMenu, int itemIndex, int requestedMenu)
{
    for (int item : {itemIndex, -1})
        for (auto r = s_realms.rbegin(); r != s_realms.rend(); ++r)
        {
            if ((*r)->disabled || (*r)->menuRoutes.empty()) continue;
            auto const &routes = (*r)->menuRoutes;
            auto const it = routes.find(nnbjs_menu_route_key(fromMenu, item));
            if (it != routes.end()) return it->second;
        }
    return requestedMenu;
}

static void nnbjs_update_con_flag(int event)
{
    s_conEventListened[event] = std::any_of(s_realms.begin(), s_realms.end(),
            [=](auto const &r) { return !r->disabled && r->conEvents.count(event) != 0; });
}

static ScriptRealm &realm(JSContext *ctx)
{
    return *static_cast<ScriptRealm *>(JS_GetContextOpaque(ctx));
}

static ScriptRealm &realm(JSRuntime *rt)
{
    return *static_cast<ScriptRealm *>(JS_GetRuntimeOpaque(rt));
}

// Nested game events cannot refresh a mod's time budget. A debugger session
// may pause at a breakpoint, but it does not change any access permissions.
struct ScriptCall
{
    ScriptRealm &owner;
    explicit ScriptCall(ScriptRealm &r) : owner(r)
    {
        if (!owner.depth++)
            owner.deadline = Clock::now() + std::chrono::milliseconds(250);
    }
    ~ScriptCall() { --owner.depth; }
};

static int nnbjs_interrupt(JSRuntime *, void *opaque)
{
    auto &r = *static_cast<ScriptRealm *>(opaque);
    return r.disabled || (r.depth && r.ctx != s_debugContext && Clock::now() >= r.deadline);
}

// QuickJS checks its interrupt handler periodically. Check before expensive
// file, module and log operations too, since they can dominate a short loop.
static bool nnbjs_check_budget(JSContext *ctx)
{
    auto &r = realm(ctx);
    if (!nnbjs_interrupt(r.rt, &r)) return true;
    JS_ThrowInternalError(ctx, "script time limit exceeded");
    return false;
}

static JSValue denied(JSContext *ctx, char const *permission)
{
    return JS_ThrowTypeError(ctx, "NNBuild sandbox: permission denied (%s)", permission);
}

// A request is a query against this entry's immutable launch grants. No
// prompt, manifest or script-supplied path can authorize extra capabilities.
static JSValue js_nnb_requestPermission(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    if (!argc || !JS_IsString(argv[0])) return JS_ThrowTypeError(ctx, "nnb.requestPermission(name)");
    size_t size;
    auto name = JS_ToCStringLen(ctx, &size, argv[0]);
    if (!name) return JS_EXCEPTION;
    auto const p = nnbjs::permission(std::string(name, size));
    JS_FreeCString(ctx, name);
    return JS_NewBool(ctx, p && (realm(ctx).files.grants & p) == p);
}

static void nnbjs_clear_timer(JSContext *ctx, uint32_t id)
{
    auto const timer = realm(ctx).timers.find(id);
    if (timer == realm(ctx).timers.end())
        return;
    for (auto value : timer->second.values)
        JS_FreeValue(ctx, value);
    realm(ctx).timers.erase(timer);
}

static JSValue js_set_timer(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv, int repeats)
{
    if (argc < 1 || !JS_IsFunction(ctx, argv[0]))
        return JS_ThrowTypeError(ctx, "Expected a timer callback");

    if (realm(ctx).timers.size() >= 1024) return JS_ThrowRangeError(ctx, "Too many pending timers");
    int64_t milliseconds = 0;
    if (argc >= 2 && JS_ToInt64(ctx, &milliseconds, argv[1]) < 0)
        return JS_EXCEPTION;
    auto const delay = std::chrono::milliseconds(std::min<int64_t>(INT32_MAX, std::max<int64_t>(1, milliseconds)));
    ScriptTimer timer = {Clock::now() + delay, delay, repeats != 0, {JS_DupValue(ctx, argv[0])}};
    for (int i = 2; i < argc; ++i)
        timer.values.push_back(JS_DupValue(ctx, argv[i]));

    auto const id = ++realm(ctx).nextTimer;
    realm(ctx).timers.emplace(id, std::move(timer));
    return JS_NewUint32(ctx, id);
}

static JSValue js_clear_timer(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    uint32_t id;
    if (argc > 0)
    {
        if (JS_ToUint32(ctx, &id, argv[0]) < 0)
            return JS_EXCEPTION;
        nnbjs_clear_timer(ctx, id);
    }
    return JS_UNDEFINED;
}

// ---------------------------------------------------------------- utilities ---

// The VS Code files every generated project receives (launch and task
// definitions, a short guide and the debug adapter). They are compiled in so
// the generator works from any directory.
#include "nnbjs_templates.inc"

static char *nnbjs_read_vscode_template(const char *file, size_t *out_len)
{
    for (auto const &tpl : k_nnbjsVscodeTemplates)
    {
        if (strcmp(tpl.name, file))
            continue;

        size_t const len = strlen(tpl.text);
        char *copy = (char *)malloc(len + 1);
        if (!copy) return nullptr;
        memcpy(copy, tpl.text, len + 1);
        if (out_len) *out_len = len;
        return copy;
    }

    return nullptr;
}

// TypeScript -> JavaScript (implemented in nnbjs_ts.cpp; strips type syntax so .ts runs).
extern "C" char *nnbjs_ts_to_js(const char *src, size_t *len);

// Read a source file; transpile it from TypeScript if it ends in .ts / .mts / .cts.
static bool nnbjs_load_source(nnbjs::Sandbox const &files, std::string const &path, std::string &text)
{
    if (!files.source(path, text)) return false;
    char const *ext = strrchr(path.c_str(), '.');
    if (ext && (!strcasecmp(ext, ".ts") || !strcasecmp(ext, ".mts") || !strcasecmp(ext, ".cts")))
    {
        size_t length = 0;
        char *js = nnbjs_ts_to_js(text.c_str(), &length);
        if (!js) return false;
        text.assign(js, length);
        Bfree(js);
    }
    return true;
}

// A permission error is catchable. If a mod doesn't handle an error, stop
// that mod without terminating a match or replacing the user's clipboard.
static void nnbjs_dump_error(JSContext *ctx, const char *context = "JavaScript error")
{
    auto &r = realm(ctx);
    JSValue exc = JS_GetException(ctx);
    if (!r.disabled)
    {
        r.disabled = true;
        for (auto const ev : r.conEvents) nnbjs_update_con_flag(ev);
        for (auto socket : r.dgramSockets) socket->close();
        for (auto socket : r.netSockets) { socket->close(); socket->closed = true; }
        const char *msg = JS_ToCString(ctx, exc);
        char line[3072];
        snprintf(line, sizeof(line), "%s disabled: %s: %s", r.path.c_str(), context, msg ? msg : "unknown error");
        if (msg) JS_FreeCString(ctx, msg);
        nnbjs_log(line);
        nnbjs_devtools_log(line);
        if (JS_IsError(exc))
        {
            JSValue stack = JS_GetPropertyStr(ctx, exc, "stack");
            auto text = JS_IsString(stack) ? JS_ToCString(ctx, stack) : nullptr;
            if (text) { nnbjs_log(text); nnbjs_devtools_log(text); JS_FreeCString(ctx, text); }
            JS_FreeValue(ctx, stack);
        }
    }
    JS_FreeValue(ctx, exc);
}

// QuickJS can notify us before a caller gets a chance to attach catch()
// or await a rejected promise. Check only after draining this realm's jobs.
static void nnbjs_promise_rejection_tracker(JSContext *ctx, JSValueConst promise, JSValueConst, bool handled, void *)
{
    auto &pending = realm(ctx).rejections;
    if (!handled)
    {
        pending.push_back(JS_DupValue(ctx, promise));
        return;
    }
    for (auto it = pending.begin(); it != pending.end(); ++it)
        if (JS_IsSameValue(ctx, *it, promise))
        {
            JS_FreeValue(ctx, *it);
            pending.erase(it);
            return;
        }
}

static void nnbjs_pump_timers(JSContext *ctx)
{
    if (realm(ctx).timers.empty())
        return;

    auto const now = Clock::now();
    std::vector<uint32_t> due;
    for (auto const &timer : realm(ctx).timers)
        if (timer.second.due <= now)
            due.push_back(timer.first);

    for (auto const id : due)
    {
        if (realm(ctx).disabled) break;
        auto const timer = realm(ctx).timers.find(id);
        if (timer == realm(ctx).timers.end())
            continue;
        std::vector<JSValue> values;
        for (auto value : timer->second.values)
            values.push_back(JS_DupValue(ctx, value));
        if (timer->second.repeats)
            timer->second.due = now + timer->second.delay;
        else
            nnbjs_clear_timer(ctx, id);
        JSValue result = JS_Call(ctx, values[0], JS_UNDEFINED, values.size() - 1, values.data() + 1);
        if (JS_IsException(result))
            nnbjs_dump_error(ctx);
        JS_FreeValue(ctx, result);
        for (auto value : values)
            JS_FreeValue(ctx, value);
    }
}

// ------------------------------------------------------------------ console ---

static JSValue js_console_log(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    if (!nnbjs_check_budget(ctx)) return JS_EXCEPTION;
    char line[1024]; line[0] = 0; size_t off = 0;
    for (int i = 0; i < argc; i++)
    {
        const char *s = JS_ToCString(ctx, argv[i]);
        if (s)
        {
            off += (size_t)snprintf(line + off, sizeof(line) - off, "%s%s", i ? " " : "", s);
            JS_FreeCString(ctx, s);
        }
        if (off >= sizeof(line) - 1) break;
    }
    nnbjs_log(line);
    nnbjs_devtools_log(line);
    return JS_UNDEFINED;
}

// -------------------------------------------------------------- dgram module ---

template <class T>
static JSValue socket_object(JSContext *ctx, T *socket, JSClassID id, std::vector<T *> &sockets)
{
    socket->object = JS_NewObjectClass(ctx, id);
    if (!JS_IsException(socket->object)) socket->listeners = JS_NewObjectProto(ctx, JS_NULL);
    if (JS_IsException(socket->object) || JS_IsException(socket->listeners))
    {
        JS_FreeValue(ctx, socket->object);
        socket->close();
        delete socket;
        return JS_EXCEPTION;
    }
    JS_SetOpaque(socket->object, socket);
    sockets.push_back(socket);
    return socket->object;
}

template <class T>
static void socket_finalize(JSRuntime *rt, JSValue value, JSClassID id, std::vector<T *> &sockets)
{
    auto socket = static_cast<T *>(JS_GetOpaque(value, id));
    if (!socket) return;
    auto it = std::find(sockets.begin(), sockets.end(), socket);
    if (it != sockets.end()) sockets.erase(it);
    socket->close();
    JS_FreeValueRT(rt, socket->listeners);
    delete socket;
}

static void js_dgram_socket_finalizer(JSRuntime *rt, JSValue value)
{
    socket_finalize(rt, value, realm(rt).dgramSocketClass, realm(rt).dgramSockets);
}

static void js_net_socket_finalizer(JSRuntime *rt, JSValue value)
{
    socket_finalize(rt, value, realm(rt).netSocketClass, realm(rt).netSockets);
}

static void socket_mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark)
{
    // A listener can close over its own socket. Make that cycle visible to GC.
    auto udp = static_cast<nnbjs_dgram_socket_t *>(JS_GetOpaque(value, realm(rt).dgramSocketClass));
    auto tcp = static_cast<nnbjs_net_socket_t *>(JS_GetOpaque(value, realm(rt).netSocketClass));
    if (udp) JS_MarkValue(rt, udp->listeners, mark);
    if (tcp) JS_MarkValue(rt, tcp->listeners, mark);
}

template <class T, class Poll>
static void poll_sockets(JSContext *ctx, std::vector<T *> sockets, Poll poll)
{
    // A callback may open or release any socket, including the one being
    // polled. Pin all the wrappers in this snapshot before calling into JS.
    for (auto socket : sockets) JS_DupValue(ctx, socket->object);
    for (auto socket : sockets)
    {
        if (socket->fd >= 0 && !realm(ctx).disabled) poll(socket);
        JS_FreeValue(ctx, socket->object);
    }
}

static void socket_emit(JSContext *ctx, ScriptSocket *socket, const char *event, int argc, JSValueConst *argv)
{
    if (realm(ctx).disabled) return;
    JSValue list = JS_GetPropertyStr(ctx, socket->listeners, event);
    if (JS_IsUndefined(list)) return;
    int64_t length = 0;
    JS_GetLength(ctx, list, &length);
    for (uint32_t i = 0; i < length && !realm(ctx).disabled; ++i)
    {
        JSValue listener = JS_GetPropertyUint32(ctx, list, i);
        if (JS_IsFunction(ctx, listener))
        {
            JSValue result = JS_Call(ctx, listener, JS_UNDEFINED, argc, argv);
            if (JS_IsException(result)) nnbjs_dump_error(ctx, "uncaught exception in socket handler");
            JS_FreeValue(ctx, result);
        }
        JS_FreeValue(ctx, listener);
    }
    JS_FreeValue(ctx, list);
}

static JSValue socket_on(JSContext *ctx, ScriptSocket *socket, JSValueConst object, int argc, JSValueConst *argv)
{
    if (!socket) return JS_EXCEPTION;
    if (argc < 2 || !JS_IsFunction(ctx, argv[1])) return JS_ThrowTypeError(ctx, "socket.on(event, listener)");
    const char *event = JS_ToCString(ctx, argv[0]);
    if (!event) return JS_EXCEPTION;
    JSValue list = JS_GetPropertyStr(ctx, socket->listeners, event);
    if (JS_IsUndefined(list))
    {
        list = JS_NewArray(ctx);
        JS_SetPropertyStr(ctx, socket->listeners, event, JS_DupValue(ctx, list));
    }
    int64_t length = 0;
    JS_GetLength(ctx, list, &length);
    JS_SetPropertyUint32(ctx, list, (uint32_t)length, JS_DupValue(ctx, argv[1]));
    JS_FreeValue(ctx, list);
    JS_FreeCString(ctx, event);
    return JS_DupValue(ctx, object);
}

static JSValue js_dgram_on(JSContext *ctx, JSValueConst object, int argc, JSValueConst *argv)
{
    auto socket = static_cast<nnbjs_dgram_socket_t *>(JS_GetOpaque2(ctx, object, realm(ctx).dgramSocketClass));
    return socket_on(ctx, socket, object, argc, argv);
}

static JSValue js_net_on(JSContext *ctx, JSValueConst object, int argc, JSValueConst *argv)
{
    auto socket = static_cast<nnbjs_net_socket_t *>(JS_GetOpaque2(ctx, object, realm(ctx).netSocketClass));
    return socket_on(ctx, socket, object, argc, argv);
}

static int js_dgram_resolve(JSContext *ctx, JSValueConst portValue, JSValueConst hostValue, int family, sockaddr_storage *address, socklen_t *addressLength)
{
    int32_t port = 0; if (JS_ToInt32(ctx, &port, portValue) || port < 0 || port > 65535) { JS_ThrowRangeError(ctx, "port must be between 0 and 65535"); return -1; }
    const char *host = JS_IsUndefined(hostValue) ? nullptr : JS_ToCString(ctx, hostValue);
    if (!JS_IsUndefined(hostValue) && !host) return -1;
    char service[16]; snprintf(service, sizeof(service), "%d", port);
    addrinfo hints {}; hints.ai_family = family; hints.ai_socktype = SOCK_DGRAM;
    addrinfo *result = nullptr; int const rc = getaddrinfo(host, service, &hints, &result);
    if (host) JS_FreeCString(ctx, host);
    if (rc || !result) { JS_ThrowReferenceError(ctx, "dgram: cannot resolve address"); return -1; }
    memcpy(address, result->ai_addr, result->ai_addrlen); *addressLength = (socklen_t)result->ai_addrlen; freeaddrinfo(result);
    return 0;
}

static JSValue js_dgram_bind(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    auto *socket = (nnbjs_dgram_socket_t *)JS_GetOpaque2(ctx, this_val, realm(ctx).dgramSocketClass);
    if (!socket) return JS_EXCEPTION;
    if (argc < 1) return JS_ThrowTypeError(ctx, "socket.bind(port[, address][, callback])");
    int callback = argc > 1 && JS_IsFunction(ctx, argv[argc-1]) ? argc - 1 : -1;
    JSValueConst host = argc > 1 && callback != 1 ? argv[1] : JS_UNDEFINED;
    sockaddr_storage address {}; socklen_t addressLength = 0;
    if (js_dgram_resolve(ctx, argv[0], host, socket->family, &address, &addressLength)) return JS_EXCEPTION;
    if (bind(socket->fd, (sockaddr *)&address, addressLength)) return JS_ThrowReferenceError(ctx, "dgram.bind: cannot bind socket");
    socket_emit(ctx, socket, "listening", 0, nullptr);
    if (callback >= 0) { JSValue result = JS_Call(ctx, argv[callback], JS_UNDEFINED, 0, nullptr); if (JS_IsException(result)) nnbjs_dump_error(ctx, "uncaught exception in dgram bind callback"); JS_FreeValue(ctx, result); }
    return JS_DupValue(ctx, this_val);
}

static int js_dgram_copy_bytes(JSContext *ctx, JSValueConst value, std::vector<uint8_t> *bytes)
{
    if (JS_IsString(value)) { size_t length = 0; const char *text = JS_ToCStringLen(ctx, &length, value); if (!text) return -1; bytes->assign((const uint8_t *)text, (const uint8_t *)text + length); JS_FreeCString(ctx, text); return 0; }
    size_t offset = 0, length = 0, elementSize = 0; JSValue buffer = JS_GetTypedArrayBuffer(ctx, value, &offset, &length, &elementSize);
    if (!JS_IsException(buffer)) { size_t bufferLength = 0; uint8_t *base = JS_GetArrayBuffer(ctx, &bufferLength, buffer); if (base && offset + length <= bufferLength) { bytes->assign(base + offset, base + offset + length); JS_FreeValue(ctx, buffer); return 0; } JS_FreeValue(ctx, buffer); }
    return JS_ThrowTypeError(ctx, "dgram message must be a string or Uint8Array"), -1;
}

static JSValue js_dgram_send(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    auto *socket = (nnbjs_dgram_socket_t *)JS_GetOpaque2(ctx, this_val, realm(ctx).dgramSocketClass);
    if (!socket) return JS_EXCEPTION;
    if (argc < 2) return JS_ThrowTypeError(ctx, "socket.send(message, port[, address][, callback])");
    int callback = JS_IsFunction(ctx, argv[argc-1]) ? argc - 1 : -1;
    int const addressIndex = callback == 3 ? 2 : (callback < 0 && argc > 2 ? 2 : -1);
    sockaddr_storage address {}; socklen_t addressLength = 0;
    if (js_dgram_resolve(ctx, argv[1], addressIndex >= 0 ? argv[addressIndex] : JS_UNDEFINED, socket->family, &address, &addressLength)) return JS_EXCEPTION;
    std::vector<uint8_t> data;
    if (js_dgram_copy_bytes(ctx, argv[0], &data)) return JS_EXCEPTION;
    int const sent = (int)sendto(socket->fd, (const char *)data.data(), (int)data.size(), 0, (sockaddr *)&address, addressLength);
    if (callback >= 0) { JSValue args[1] = { sent < 0 ? JS_NewError(ctx) : JS_NULL }; JSValue result = JS_Call(ctx, argv[callback], JS_UNDEFINED, 1, args); JS_FreeValue(ctx, args[0]); if (JS_IsException(result)) nnbjs_dump_error(ctx, "uncaught exception in dgram send callback"); JS_FreeValue(ctx, result); }
    if (sent < 0) return JS_ThrowReferenceError(ctx, "dgram.send: cannot send datagram");
    return JS_UNDEFINED;
}

static JSValue js_dgram_close(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    auto *socket = (nnbjs_dgram_socket_t *)JS_GetOpaque2(ctx, this_val, realm(ctx).dgramSocketClass);
    if (!socket) return JS_EXCEPTION;
    if (socket->fd >= 0) { nnbjs_sock_close(socket->fd); socket->fd = -1; socket_emit(ctx, socket, "close", 0, nullptr); }
    if (argc && JS_IsFunction(ctx, argv[0])) { JSValue result = JS_Call(ctx, argv[0], JS_UNDEFINED, 0, nullptr); if (JS_IsException(result)) nnbjs_dump_error(ctx, "uncaught exception in dgram close callback"); JS_FreeValue(ctx, result); }
    return JS_UNDEFINED;
}

static JSValue js_dgram_address(JSContext *ctx, JSValueConst this_val, int, JSValueConst *)
{
    auto *socket = (nnbjs_dgram_socket_t *)JS_GetOpaque2(ctx, this_val, realm(ctx).dgramSocketClass);
    if (!socket) return JS_EXCEPTION;
    sockaddr_storage address {}; socklen_t length = sizeof(address);
    if (socket->fd < 0 || getsockname(socket->fd, (sockaddr *)&address, &length)) return JS_ThrowReferenceError(ctx, "dgram.address: socket is closed");
    char host[NI_MAXHOST] = "", service[NI_MAXSERV] = ""; getnameinfo((sockaddr *)&address, length, host, sizeof(host), service, sizeof(service), NI_NUMERICHOST | NI_NUMERICSERV);
    JSValue result = JS_NewObject(ctx); JS_SetPropertyStr(ctx, result, "address", JS_NewString(ctx, host)); JS_SetPropertyStr(ctx, result, "port", JS_NewInt32(ctx, atoi(service))); JS_SetPropertyStr(ctx, result, "family", JS_NewString(ctx, socket->family == AF_INET6 ? "IPv6" : "IPv4")); return result;
}

static JSValue js_dgram_createSocket(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    if (!realm(ctx).files.allows(nnbjs::Network)) return denied(ctx, "network");
    if (argc < 1) return JS_ThrowTypeError(ctx, "dgram.createSocket(type[, callback])");
    const char *type = JS_ToCString(ctx, argv[0]); if (!type) return JS_EXCEPTION;
    int const family = !strcmp(type, "udp6") ? AF_INET6 : !strcmp(type, "udp4") ? AF_INET : 0; JS_FreeCString(ctx, type);
    if (!family) return JS_ThrowTypeError(ctx, "dgram.createSocket type must be 'udp4' or 'udp6'");
    nnbjs_net_startup();
    if (realm(ctx).dgramSockets.size() >= 64) return JS_ThrowRangeError(ctx, "Too many UDP sockets");
    auto *socket = new nnbjs_dgram_socket_t;
    socket->family = family;
    socket->fd = (int)::socket(socket->family, SOCK_DGRAM, 0);
    if (socket->fd < 0) { delete socket; return JS_ThrowReferenceError(ctx, "dgram.createSocket: cannot create socket"); }
    nnbjs_sock_nonblocking(socket->fd);
    auto object = socket_object(ctx, socket, realm(ctx).dgramSocketClass, realm(ctx).dgramSockets);
    if (JS_IsException(object)) return object;
    if (argc > 1 && JS_IsFunction(ctx, argv[1]))
    {
        JSValue args[2] = { JS_NewString(ctx, "message"), JS_DupValue(ctx, argv[1]) };
        JSValue result = js_dgram_on(ctx, object, 2, args);
        JS_FreeValue(ctx, result); JS_FreeValue(ctx, args[0]); JS_FreeValue(ctx, args[1]);
    }
    return object;
}

static void nnbjs_dgram_poll(JSContext *ctx)
{
    poll_sockets(ctx, realm(ctx).dgramSockets, [ctx](nnbjs_dgram_socket_t *socket) {
        for (int i = 0; i < 32 && socket->fd >= 0 && !realm(ctx).disabled; ++i)
        {
            uint8_t data[65536]; sockaddr_storage from {}; socklen_t fromLength = sizeof(from); int const received = (int)recvfrom(socket->fd, (char *)data, sizeof(data), 0, (sockaddr *)&from, &fromLength);
            if (received < 0) { if (!nnbjs_sock_would_block()) { JSValue error = JS_NewError(ctx); socket_emit(ctx, socket, "error", 1, &error); JS_FreeValue(ctx, error); } break; }
            char host[NI_MAXHOST] = "", service[NI_MAXSERV] = ""; getnameinfo((sockaddr *)&from, fromLength, host, sizeof(host), service, sizeof(service), NI_NUMERICHOST | NI_NUMERICSERV);
            JSValue args[2] = { JS_NewUint8ArrayCopy(ctx, data, (size_t)received), JS_NewObject(ctx) }; JS_SetPropertyStr(ctx, args[1], "address", JS_NewString(ctx, host)); JS_SetPropertyStr(ctx, args[1], "port", JS_NewInt32(ctx, atoi(service))); JS_SetPropertyStr(ctx, args[1], "family", JS_NewString(ctx, from.ss_family == AF_INET6 ? "IPv6" : "IPv4")); JS_SetPropertyStr(ctx, args[1], "size", JS_NewInt32(ctx, (int)received)); socket_emit(ctx, socket, "message", 2, args); JS_FreeValue(ctx, args[0]); JS_FreeValue(ctx, args[1]);
        }
    });
}

// --------------------------------------------------------------- net module ---
static void js_net_close(JSContext *ctx, nnbjs_net_socket_t *socket, int hadError)
{
    if (socket->closed) return;
    socket->closed = true;
    socket->close();
    JSValue error = JS_NewBool(ctx, hadError);
    socket_emit(ctx, socket, "close", 1, &error);
    JS_FreeValue(ctx, error);
}
static JSValue js_net_write(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    auto *socket = (nnbjs_net_socket_t *)JS_GetOpaque2(ctx, this_val, realm(ctx).netSocketClass); if (!socket) return JS_EXCEPTION;
    if (!argc) return JS_ThrowTypeError(ctx, "socket.write(data[, callback])");
    if (socket->closed) return JS_ThrowReferenceError(ctx, "net.Socket is closed");
    std::vector<uint8_t> data; if (js_dgram_copy_bytes(ctx, argv[0], &data)) return JS_EXCEPTION;
    int const written = (int)send(socket->fd, (const char *)data.data(), (int)data.size(), 0); int const failed = written < 0;
    if (argc > 1 && JS_IsFunction(ctx, argv[argc-1])) { JSValue result = JS_Call(ctx, argv[argc-1], JS_UNDEFINED, 0, nullptr); if (JS_IsException(result)) nnbjs_dump_error(ctx, "uncaught exception in net write callback"); JS_FreeValue(ctx, result); }
    if (failed) { JSValue error = JS_NewError(ctx); socket_emit(ctx, socket, "error", 1, &error); JS_FreeValue(ctx, error); return JS_FALSE; } return JS_TRUE;
}
static JSValue js_net_end(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    auto *socket = (nnbjs_net_socket_t *)JS_GetOpaque2(ctx, this_val, realm(ctx).netSocketClass); if (!socket) return JS_EXCEPTION;
    if (argc && !JS_IsFunction(ctx, argv[0])) { JSValue result = js_net_write(ctx, this_val, 1, argv); if (JS_IsException(result)) return result; JS_FreeValue(ctx, result); }
    if (!socket->closed) shutdown(socket->fd, NNBJS_SHUT_WR);
    if (argc && JS_IsFunction(ctx, argv[argc-1])) { JSValue result = JS_Call(ctx, argv[argc-1], JS_UNDEFINED, 0, nullptr); if (JS_IsException(result)) nnbjs_dump_error(ctx, "uncaught exception in net end callback"); JS_FreeValue(ctx, result); } return JS_DupValue(ctx, this_val);
}
static JSValue js_net_destroy(JSContext *ctx, JSValueConst this_val, int, JSValueConst *)
{
    auto *socket = (nnbjs_net_socket_t *)JS_GetOpaque2(ctx, this_val, realm(ctx).netSocketClass); if (!socket) return JS_EXCEPTION; js_net_close(ctx, socket, 0); return JS_DupValue(ctx, this_val);
}
static JSValue js_net_setNoDelay(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    auto *socket = (nnbjs_net_socket_t *)JS_GetOpaque2(ctx, this_val, realm(ctx).netSocketClass); if (!socket) return JS_EXCEPTION; int enabled = 1; if (argc) enabled = JS_ToBool(ctx, argv[0]); setsockopt(socket->fd, IPPROTO_TCP, TCP_NODELAY, (const char *)&enabled, sizeof(enabled)); return JS_DupValue(ctx, this_val);
}
static JSValue js_net_createConnection(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    if (!realm(ctx).files.allows(nnbjs::Network)) return denied(ctx, "network");
    if (!argc) return JS_ThrowTypeError(ctx, "net.createConnection(port[, host][, callback])");
    if (realm(ctx).netSockets.size() >= 64) return JS_ThrowRangeError(ctx, "Too many TCP sockets");
    nnbjs_net_startup();
    int callback = JS_IsFunction(ctx, argv[argc-1]) ? argc - 1 : -1;
    int32_t port = 0; if (JS_ToInt32(ctx, &port, argv[0]) || port < 1 || port > 65535) return JS_ThrowRangeError(ctx, "port must be between 1 and 65535");
    int freeHost = 0; const char *host = "127.0.0.1";
    if (argc > 1 && callback != 1) { host = JS_ToCString(ctx, argv[1]); freeHost = 1; if (!host) return JS_EXCEPTION; }
    char service[16]; snprintf(service, sizeof(service), "%d", port); addrinfo hints {}; hints.ai_socktype = SOCK_STREAM; hints.ai_family = AF_UNSPEC; addrinfo *result = nullptr; int const rc = getaddrinfo(host, service, &hints, &result); if (freeHost) JS_FreeCString(ctx, host);
    if (rc || !result) return JS_ThrowReferenceError(ctx, "net.createConnection: cannot resolve host");
    auto *socket = new nnbjs_net_socket_t; socket->fd = (int)::socket(result->ai_family, SOCK_STREAM, 0); if (socket->fd < 0) { freeaddrinfo(result); delete socket; return JS_ThrowReferenceError(ctx, "net.createConnection: cannot create socket"); }
#ifndef _WIN32
    if (socket->fd >= FD_SETSIZE)
    {
        socket->close();
        delete socket;
        freeaddrinfo(result);
        return JS_ThrowRangeError(ctx, "Socket descriptor outside select range");
    }
#endif
    nnbjs_sock_nonblocking(socket->fd);
    int const connectResult = connect(socket->fd, result->ai_addr, (int)result->ai_addrlen); int const connectPending = connectResult && nnbjs_sock_in_progress(); freeaddrinfo(result);
    if (connectResult && !connectPending) { nnbjs_sock_close(socket->fd); delete socket; return JS_ThrowReferenceError(ctx, "net.createConnection: cannot connect"); }
    // Notify a successful synchronous connect at the same safe point as
    // a pending one, after JS has had a chance to attach its listeners.
    socket->connecting = true;
    auto object = socket_object(ctx, socket, realm(ctx).netSocketClass, realm(ctx).netSockets);
    if (JS_IsException(object)) return object;
    if (callback >= 0) { JSValue args[2] = { JS_NewString(ctx, "connect"), JS_DupValue(ctx, argv[callback]) }; JSValue ignored = js_net_on(ctx, object, 2, args); JS_FreeValue(ctx, ignored); JS_FreeValue(ctx, args[0]); JS_FreeValue(ctx, args[1]); }
    return object;
}
static void nnbjs_net_poll(JSContext *ctx)
{
    poll_sockets(ctx, realm(ctx).netSockets, [ctx](nnbjs_net_socket_t *socket) {
        auto fail = [&]() {
            JSValue value = JS_NewError(ctx);
            socket_emit(ctx, socket, "error", 1, &value);
            JS_FreeValue(ctx, value);
            js_net_close(ctx, socket, 1);
        };
        if (socket->connecting)
        {
            fd_set writeSet, errorSet;
            FD_ZERO(&writeSet);
            FD_SET(NNBJS_FD(socket->fd), &writeSet);
            errorSet = writeSet;
            timeval timeout{};
            int ready = select(socket->fd + 1, nullptr, &writeSet, &errorSet, &timeout);
            if (ready <= 0) return;
            int error = 0;
            socklen_t length = sizeof(error);
            if (getsockopt(socket->fd, SOL_SOCKET, SO_ERROR, (char *)&error, &length) || error)
            {
                fail();
                return;
            }
            socket->connecting = false;
            socket_emit(ctx, socket, "connect", 0, nullptr);
        }
        for (int i = 0; i < 32 && !socket->closed && !realm(ctx).disabled; ++i)
        {
            uint8_t data[65536];
            int const received = (int)recv(socket->fd, (char *)data, sizeof(data), 0);
            if (received > 0)
            {
                JSValue value = JS_NewUint8ArrayCopy(ctx, data, (size_t)received);
                if (JS_IsException(value)) { nnbjs_dump_error(ctx); break; }
                socket_emit(ctx, socket, "data", 1, &value);
                JS_FreeValue(ctx, value);
                continue;
            }
            if (!received)
            {
                socket_emit(ctx, socket, "end", 0, nullptr);
                js_net_close(ctx, socket, 0);
            }
            else if (!nnbjs_sock_would_block()) fail();
            break;
        }
    });
}

// ------------------------------------- fetch (build/include/nnbhttp.h) ---

#ifdef __EMSCRIPTEN__
// The web build's fetch() reports an error to the script: scripts run on
// desktop hosts.
static void nnbjs_fetch_perform(nnbjs_fetch_request_t *request)
{
    request->result->error = "fetch: not available in the web build";
}
#else
static void nnbjs_fetch_perform(nnbjs_fetch_request_t *request)
{
    nnb_httprequest_t r;
    r.url = request->url;
    r.method = request->method;
    r.followRedirects = false;
    r.maxBytes = 8 * 1024 * 1024;
    r.headers = request->headers;
    r.body.assign(request->body.begin(), request->body.end());
    nnb_httpanswer_t answer;
    NNB_HttpRun(r, answer);
    auto &result = request->result;
    result->status = answer.status;
    result->url = answer.url;
    result->body.swap(answer.body);
    for (auto const &header : answer.headers)
        result->headers[header.first] = header.second;
    if (!answer.error.empty())
        result->error = "fetch: " + answer.error;
}
#endif

static void *nnbjs_fetch_thread(void *opaque)
{
    auto *request = (nnbjs_fetch_request_t *)opaque;
    nnbjs_fetch_perform(request);
    request->result->ready.store(true, std::memory_order_release);
    delete request;
    return nullptr;
}

static JSValue js_fetch_body(JSContext *ctx, JSValueConst this_val, int json)
{
    JSValue resolving[2], promise = JS_NewPromiseCapability(ctx, resolving);
    if (JS_IsException(promise)) return promise;
    JSValue body = JS_GetPropertyStr(ctx, this_val, "_body"), value = body;
    if (json && !JS_IsException(body)) { const char *text = JS_ToCString(ctx, body); value = text ? JS_ParseJSON(ctx, text, strlen(text), "fetch response") : JS_EXCEPTION; if (text) JS_FreeCString(ctx, text); JS_FreeValue(ctx, body); }
    JSValue callback = JS_IsException(value) ? resolving[1] : resolving[0]; JSValue argument = JS_IsException(value) ? JS_GetException(ctx) : value; JSValue ignored = JS_Call(ctx, callback, JS_UNDEFINED, 1, &argument); JS_FreeValue(ctx, ignored); JS_FreeValue(ctx, argument); JS_FreeValue(ctx, resolving[0]); JS_FreeValue(ctx, resolving[1]); return promise;
}
static JSValue js_fetch_text(JSContext *ctx, JSValueConst this_val, int, JSValueConst *) { return js_fetch_body(ctx, this_val, 0); }
static JSValue js_fetch_json(JSContext *ctx, JSValueConst this_val, int, JSValueConst *) { return js_fetch_body(ctx, this_val, 1); }
static JSValue js_fetch_arrayBuffer(JSContext *ctx, JSValueConst this_val, int, JSValueConst *)
{
    JSValue resolving[2], promise = JS_NewPromiseCapability(ctx, resolving); if (JS_IsException(promise)) return promise;
    size_t offset = 0, length = 0, elementSize = 0;
    JSValue bytes = JS_GetPropertyStr(ctx, this_val, "_bytes"), buffer = JS_GetTypedArrayBuffer(ctx, bytes, &offset, &length, &elementSize); JS_FreeValue(ctx, bytes);
    JSValue callback = JS_IsException(buffer) ? resolving[1] : resolving[0]; JSValue argument = JS_IsException(buffer) ? JS_GetException(ctx) : buffer; JSValue ignored = JS_Call(ctx, callback, JS_UNDEFINED, 1, &argument); JS_FreeValue(ctx, ignored); JS_FreeValue(ctx, argument); JS_FreeValue(ctx, resolving[0]); JS_FreeValue(ctx, resolving[1]); return promise;
}
static JSValue js_fetch_headers_get(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    if (!argc) return JS_NULL;
    const char *name = JS_ToCString(ctx, argv[0]); if (!name) return JS_EXCEPTION; std::string key(name); JS_FreeCString(ctx, name); for (char &c : key) c = (char)tolower((unsigned char)c); JSValue values = JS_GetPropertyStr(ctx, this_val, "_values"); JSValue value = JS_GetPropertyStr(ctx, values, key.c_str()); JS_FreeValue(ctx, values); if (JS_IsUndefined(value)) { JS_FreeValue(ctx, value); return JS_NULL; } return value;
}
static bool js_string(JSContext *ctx, JSValueConst value, std::string &out)
{
    if (!nnbjs_check_budget(ctx)) return false;
    size_t size;
    auto text = JS_ToCStringLen(ctx, &size, value);
    if (!text) return false;
    out.assign(text, size);
    JS_FreeCString(ctx, text);
    return true;
}

static bool js_fetch_options(JSContext *ctx, JSValueConst options, nnbjs_fetch_request_t &request)
{
    JSValue method = JS_GetPropertyStr(ctx, options, "method");
    bool ok = !JS_IsException(method) && (!JS_IsString(method) || js_string(ctx, method, request.method));
    JS_FreeValue(ctx, method);
    if (!ok) return false;

    JSValue body = JS_GetPropertyStr(ctx, options, "body");
    ok = !JS_IsException(body) && (JS_IsUndefined(body) || JS_IsNull(body) || !js_dgram_copy_bytes(ctx, body, &request.body));
    JS_FreeValue(ctx, body);
    if (!ok) return false;

    JSValue headers = JS_GetPropertyStr(ctx, options, "headers");
    if (JS_IsException(headers)) return false;
    if (JS_IsObject(headers))
    {
        JSPropertyEnum *names = nullptr;
        uint32_t count = 0;
        ok = !JS_GetOwnPropertyNames(ctx, &names, &count, headers, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY);
        for (uint32_t i = 0; ok && i < count; ++i)
        {
            auto name = JS_AtomToCString(ctx, names[i].atom);
            JSValue value = JS_GetProperty(ctx, headers, names[i].atom);
            std::string text;
            ok = name && !JS_IsException(value) && js_string(ctx, value, text);
            if (ok) request.headers.emplace_back(std::string(name) + ": " + text);
            if (name) JS_FreeCString(ctx, name);
            JS_FreeValue(ctx, value);
        }
        if (names) JS_FreePropertyEnum(ctx, names, count);
    }
    JS_FreeValue(ctx, headers);
    return ok;
}

static JSValue js_fetch(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    auto &r = realm(ctx);
    if (!r.files.allows(nnbjs::Network)) return denied(ctx, "network");
    if (!argc) return JS_ThrowTypeError(ctx, "fetch(url[, options])");
    auto request = std::make_unique<nnbjs_fetch_request_t>();
    if (!js_string(ctx, argv[0], request->url)) return JS_EXCEPTION;
    // The engine downloader also understands file://. Scripts only get HTTP
    // and HTTPS, including when a host grants network but no file access.
    if ((strncasecmp(request->url.c_str(), "http://", 7) && strncasecmp(request->url.c_str(), "https://", 8)) ||
        request->url.find('\0') != std::string::npos)
        return JS_ThrowTypeError(ctx, "fetch requires an HTTP or HTTPS URL");
    if (argc > 1 && JS_IsObject(argv[1]) && !js_fetch_options(ctx, argv[1], *request)) return JS_EXCEPTION;
    if (r.fetches.size() >= 16) return JS_ThrowRangeError(ctx, "Too many pending requests");
    JSValue resolving[2];
    JSValue promise = JS_NewPromiseCapability(ctx, resolving);
    if (JS_IsException(promise)) return promise;
    request->result = std::make_shared<FetchResponse>();
    r.fetches.push_back({request->result, resolving[0], resolving[1]});
    pthread_t thread;
    auto work = request.release();
    if (pthread_create(&thread, nullptr, nnbjs_fetch_thread, work))
    {
        work->result->error = "fetch: cannot create worker thread";
        work->result->ready = true;
        delete work;
    }
    else pthread_detach(thread);
    return promise;
}

static void nnbjs_fetch_drain(JSContext *ctx)
{
    auto &requests = realm(ctx).fetches;
    if (realm(ctx).disabled) return;
    // A promise callback may initiate a new request.
    std::vector<PendingFetch> ready;
    for (auto it = requests.begin(); it != requests.end();)
    {
        if (!it->response->ready.load(std::memory_order_acquire)) { ++it; continue; }
        ready.push_back(*it);
        it = requests.erase(it);
    }
    for (auto &pending : ready)
    {
        auto const &result = *pending.response;
        JSValue argument;
        if (!result.error.empty())
        {
            argument = JS_NewError(ctx);
            JS_SetPropertyStr(ctx, argument, "message", JS_NewString(ctx, result.error.c_str()));
        }
        else
        {
            argument = JS_NewObject(ctx);
            JS_SetPropertyStr(ctx, argument, "status", JS_NewInt32(ctx, (int)result.status));
            JS_SetPropertyStr(ctx, argument, "ok", JS_NewBool(ctx, result.status >= 200 && result.status < 300));
            JS_SetPropertyStr(ctx, argument, "url", JS_NewString(ctx, result.url.c_str()));
            JS_SetPropertyStr(ctx, argument, "_body", JS_NewStringLen(ctx, result.body.data(), result.body.size()));
            JS_SetPropertyStr(ctx, argument, "_bytes", JS_NewUint8ArrayCopy(ctx, (const uint8_t *)result.body.data(), result.body.size()));
            JS_SetPropertyStr(ctx, argument, "text", JS_NewCFunction(ctx, js_fetch_text, "text", 0));
            JS_SetPropertyStr(ctx, argument, "json", JS_NewCFunction(ctx, js_fetch_json, "json", 0));
            JS_SetPropertyStr(ctx, argument, "arrayBuffer", JS_NewCFunction(ctx, js_fetch_arrayBuffer, "arrayBuffer", 0));
            JSValue headers = JS_NewObject(ctx), values = JS_NewObjectProto(ctx, JS_NULL);
            for (auto const &header : result.headers)
                JS_SetPropertyStr(ctx, values, header.first.c_str(), JS_NewString(ctx, header.second.c_str()));
            JS_SetPropertyStr(ctx, headers, "_values", values);
            JS_SetPropertyStr(ctx, headers, "get", JS_NewCFunction(ctx, js_fetch_headers_get, "get", 1));
            JS_SetPropertyStr(ctx, argument, "headers", headers);
        }
        JSValue ignored = JS_Call(ctx, result.error.empty() ? pending.resolve : pending.reject, JS_UNDEFINED, 1, &argument);
        JS_FreeValue(ctx, ignored);
        JS_FreeValue(ctx, argument);
        JS_FreeValue(ctx, pending.resolve);
        JS_FreeValue(ctx, pending.reject);
    }
}

// ----------------------------------------------------------------- fs module ---

static int js_fs_text_encoding(JSContext *ctx, int argc, JSValueConst *argv, int optionIndex)
{
    if (argc <= optionIndex || JS_IsUndefined(argv[optionIndex])) return 0;
    if (JS_IsNull(argv[optionIndex])) return 0;
    if (JS_IsString(argv[optionIndex])) return 1;
    if (JS_IsObject(argv[optionIndex]))
    {
        JSValue encoding = JS_GetPropertyStr(ctx, argv[optionIndex], "encoding");
        int const text = JS_IsString(encoding);
        JS_FreeValue(ctx, encoding);
        return text;
    }
    return 0;
}

static JSValue fsFailure(JSContext *ctx, char const *operation)
{
    return JS_ThrowReferenceError(ctx, "fs.%s failed: check the mod's private path, permissions and storage limit", operation);
}

static JSValue js_fs_readFileSync_node(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    if (argc < 1) return JS_ThrowTypeError(ctx, "fs.readFile(path)");
    std::string path, data;
    if (!js_string(ctx, argv[0], path)) return JS_EXCEPTION;
    if (!realm(ctx).files.read(path, data)) return fsFailure(ctx, "readFile");
    return js_fs_text_encoding(ctx, argc, argv, 1)
        ? JS_NewStringLen(ctx, data.data(), data.size())
        : JS_NewUint8ArrayCopy(ctx, reinterpret_cast<uint8_t const *>(data.data()), data.size());
}

static JSValue js_fs_writeImpl(JSContext *ctx, int argc, JSValueConst *argv, bool append)
{
    if (argc < 2) return JS_ThrowTypeError(ctx, "fs.writeFile(path, data)");
    std::string path, data;
    if (!js_string(ctx, argv[0], path) || !js_string(ctx, argv[1], data)) return JS_EXCEPTION;
    return realm(ctx).files.write(path, data, append) ? JS_UNDEFINED : fsFailure(ctx, append ? "appendFile" : "writeFile");
}

static JSValue js_fs_writeFile(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{ return js_fs_writeImpl(ctx, argc, argv, false); }
static JSValue js_fs_appendFile(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{ return js_fs_writeImpl(ctx, argc, argv, true); }

using nnbjs_fs_function_t = JSValue (*)(JSContext *, JSValueConst, int, JSValueConst *);

static JSValue js_fs_exists(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    if (!argc) return JS_FALSE;
    std::string path;
    if (!js_string(ctx, argv[0], path)) return JS_EXCEPTION;
    nnbjs::Info info;
    return JS_NewBool(ctx, realm(ctx).files.info(path, info));
}

static JSValue js_fs_unlinkSync(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    if (!argc) return JS_ThrowTypeError(ctx, "fs.unlinkSync(path)");
    std::string path;
    if (!js_string(ctx, argv[0], path)) return JS_EXCEPTION;
    return realm(ctx).files.remove(path) ? JS_UNDEFINED : fsFailure(ctx, "unlink");
}

static JSValue js_fs_renameSync(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    if (argc < 2) return JS_ThrowTypeError(ctx, "fs.renameSync(oldPath, newPath)");
    std::string from, to;
    if (!js_string(ctx, argv[0], from) || !js_string(ctx, argv[1], to)) return JS_EXCEPTION;
    return realm(ctx).files.rename(from, to) ? JS_UNDEFINED : fsFailure(ctx, "rename");
}

static JSValue js_fs_mkdirSync(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    if (!argc) return JS_ThrowTypeError(ctx, "fs.mkdirSync(path[, options])");
    std::string path;
    if (!js_string(ctx, argv[0], path)) return JS_EXCEPTION;
    return realm(ctx).files.mkdir(path) ? JS_UNDEFINED : fsFailure(ctx, "mkdir");
}

static JSValue js_fs_readdirSync(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    if (!argc) return JS_ThrowTypeError(ctx, "fs.readdirSync(path[, options])");
    std::string path;
    std::vector<std::string> entries;
    if (!js_string(ctx, argv[0], path)) return JS_EXCEPTION;
    if (!realm(ctx).files.list(path, entries)) return fsFailure(ctx, "readdir");
    JSValue result = JS_NewArray(ctx);
    uint32_t i = 0;
    for (auto const &name : entries)
        JS_SetPropertyUint32(ctx, result, i++, JS_NewString(ctx, name.c_str()));
    return result;
}

static JSValue js_fs_statType(JSContext *ctx, JSValueConst, int, JSValueConst *, int value)
{
    return JS_NewBool(ctx, value);
}

static JSValue js_fs_statSync(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    if (!argc) return JS_ThrowTypeError(ctx, "fs.statSync(path[, options])");
    std::string path;
    nnbjs::Info info;
    if (!js_string(ctx, argv[0], path)) return JS_EXCEPTION;
    if (!realm(ctx).files.info(path, info)) return fsFailure(ctx, "stat");
    JSValue result = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, result, "size", JS_NewFloat64(ctx, double(info.size)));
    JS_SetPropertyStr(ctx, result, "isFile", JS_NewCFunctionMagic(ctx, js_fs_statType, "isFile", 0, JS_CFUNC_generic_magic, !info.directory));
    JS_SetPropertyStr(ctx, result, "isDirectory", JS_NewCFunctionMagic(ctx, js_fs_statType, "isDirectory", 0, JS_CFUNC_generic_magic, info.directory));
    return result;
}

// Callback APIs are queued to the next engine tick. The file operation itself
// is currently synchronous, but callbacks never run re-entrantly from the
// JavaScript call that initiated them.
static JSValue js_fs_callback_call(JSContext *ctx, int argc, JSValueConst *argv, nnbjs_fs_function_t function, int existsStyle = 0)
{
    if (argc < 2 || !JS_IsFunction(ctx, argv[argc - 1]))
        return JS_EXCEPTION;
    if (realm(ctx).fsCallbacks.size() >= 1024) return JS_ThrowRangeError(ctx, "Too many pending file callbacks");
    JSValue result = function(ctx, JS_UNDEFINED, argc - 1, argv);
    int const error = JS_IsException(result);
    JSValue value = error ? JS_GetException(ctx) : result;
    realm(ctx).fsCallbacks.push_back({ JS_DupValue(ctx, argv[argc - 1]), value, error, existsStyle });
    return JS_UNDEFINED;
}

static JSValue js_fs_readFile_node(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    if (argc > 1 && JS_IsFunction(ctx, argv[argc - 1])) return js_fs_callback_call(ctx, argc, argv, js_fs_readFileSync_node);
    return js_fs_readFileSync_node(ctx, JS_UNDEFINED, argc, argv);
}
static JSValue js_fs_writeFile_node(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    if (argc > 2 && JS_IsFunction(ctx, argv[argc - 1])) return js_fs_callback_call(ctx, argc, argv, js_fs_writeFile);
    return js_fs_writeFile(ctx, JS_UNDEFINED, argc, argv);
}
static JSValue js_fs_appendFile_node(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    if (argc > 2 && JS_IsFunction(ctx, argv[argc - 1])) return js_fs_callback_call(ctx, argc, argv, js_fs_appendFile);
    return js_fs_appendFile(ctx, JS_UNDEFINED, argc, argv);
}
static JSValue js_fs_exists_node(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    if (argc > 1 && JS_IsFunction(ctx, argv[argc - 1])) return js_fs_callback_call(ctx, argc, argv, js_fs_exists, 1);
    return js_fs_exists(ctx, JS_UNDEFINED, argc, argv);
}
static JSValue js_fs_unlink_node(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{ return argc > 1 && JS_IsFunction(ctx, argv[argc - 1]) ? js_fs_callback_call(ctx, argc, argv, js_fs_unlinkSync) : js_fs_unlinkSync(ctx, JS_UNDEFINED, argc, argv); }
static JSValue js_fs_rename_node(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{ return argc > 2 && JS_IsFunction(ctx, argv[argc - 1]) ? js_fs_callback_call(ctx, argc, argv, js_fs_renameSync) : js_fs_renameSync(ctx, JS_UNDEFINED, argc, argv); }

// The engine filesystem is synchronous, but expose it through genuine
// JavaScript Promises so `await fs.promises.*()` has normal Promise/error
// semantics and composes with the rest of a mod's async code.
static JSValue js_fs_promise_call(JSContext *ctx, int argc, JSValueConst *argv, nnbjs_fs_function_t function)
{
    JSValue resolving[2];
    JSValue promise = JS_NewPromiseCapability(ctx, resolving);
    if (JS_IsException(promise)) return promise;

    JSValue result = function(ctx, JS_UNDEFINED, argc, argv);
    int const rejected = JS_IsException(result);
    JSValue argument = rejected ? JS_GetException(ctx) : result;
    JSValue settled = JS_Call(ctx, resolving[rejected ? 1 : 0], JS_UNDEFINED, 1, &argument);
    JS_FreeValue(ctx, settled);
    JS_FreeValue(ctx, argument);
    JS_FreeValue(ctx, resolving[0]);
    JS_FreeValue(ctx, resolving[1]);
    return promise;
}

static JSValue js_fs_promises_readFile(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{ return js_fs_promise_call(ctx, argc, argv, js_fs_readFileSync_node); }
static JSValue js_fs_promises_writeFile(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{ return js_fs_promise_call(ctx, argc, argv, js_fs_writeFile); }
static JSValue js_fs_promises_appendFile(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{ return js_fs_promise_call(ctx, argc, argv, js_fs_appendFile); }
static JSValue js_fs_promises_exists(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{ return js_fs_promise_call(ctx, argc, argv, js_fs_exists); }
static JSValue js_fs_promises_unlink(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{ return js_fs_promise_call(ctx, argc, argv, js_fs_unlinkSync); }
static JSValue js_fs_promises_rename(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{ return js_fs_promise_call(ctx, argc, argv, js_fs_renameSync); }

// ----------------------------------------------------------------- nnb: events ---

static JSValue js_nnb_on(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    if (argc < 2 || !JS_IsFunction(ctx, argv[1]))
        return JS_ThrowTypeError(ctx, "nnb.on(event, handler)");
    const char *ev = JS_ToCString(ctx, argv[0]);
    if (!ev) return JS_EXCEPTION;
    // The public API accepts both `STRAFELEFT` and `EVENT_STRAFELEFT`, but
    // engine dispatch always uses the canonical EVENT_* spelling. Store under
    // that spelling so the callback (and a source breakpoint inside it) is
    // actually reachable.
    int const conEv = nnbjs_game::eventNum(ev);
    const char *eventKey = conEv >= 0 ? nnbjs_game::eventName(conEv) : ev;
    JSValue arr = JS_GetPropertyStr(ctx, realm(ctx).events, eventKey);
    if (!JS_IsArray(arr))
    {
        JS_FreeValue(ctx, arr);
        arr = JS_NewArray(ctx);
        JS_SetPropertyStr(ctx, realm(ctx).events, eventKey, JS_DupValue(ctx, arr));
    }
    JSValue lenv = JS_GetPropertyStr(ctx, arr, "length");
    uint32_t len = 0; JS_ToUint32(ctx, &len, lenv); JS_FreeValue(ctx, lenv);
    JS_SetPropertyUint32(ctx, arr, len, JS_DupValue(ctx, argv[1]));
    JS_FreeValue(ctx, arr);
    // If this is a CON event name, mark it so the CON dispatch hook fires it.
    if (conEv >= 0 && conEv < NNBJS_MAXCONEVENTS)
    {
        realm(ctx).conEvents.insert(conEv);
        s_conEventListened[conEv] = 1;
    }
    if (!strcmp(eventKey, "frame")) realm(ctx).frameEventListened = 1;
    JS_FreeCString(ctx, ev);
    return JS_UNDEFINED;
}

static JSValue js_nnb_off(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    if (argc < 1) return JS_UNDEFINED;
    const char *ev = JS_ToCString(ctx, argv[0]);
    if (ev)
    {
        int const conEv = nnbjs_game::eventNum(ev);
        const char *eventKey = conEv >= 0 ? nnbjs_game::eventName(conEv) : ev;
        JS_SetPropertyStr(ctx, realm(ctx).events, eventKey, JS_NewArray(ctx));
        if (conEv >= 0 && conEv < NNBJS_MAXCONEVENTS)
        {
            realm(ctx).conEvents.erase(conEv);
            nnbjs_update_con_flag(conEv);
        }
        if (!strcmp(eventKey, "frame")) realm(ctx).frameEventListened = 0;
        JS_FreeCString(ctx, ev);
    }
    return JS_UNDEFINED;
}

// Fire an event to every registered handler with the given args.
static void nnbjs_fire(JSContext *ctx, const char *event, int argc, JSValueConst *argv)
{
    if (realm(ctx).disabled || s_devtoolsPaused) return;
    JSValue arr = JS_GetPropertyStr(ctx, realm(ctx).events, event);
    if (JS_IsArray(arr))
    {
        JSValue lenv = JS_GetPropertyStr(ctx, arr, "length");
        uint32_t len = 0; JS_ToUint32(ctx, &len, lenv); JS_FreeValue(ctx, lenv);
        for (uint32_t i = 0; !realm(ctx).disabled && i < len; i++)
        {
            JSValue fn = JS_GetPropertyUint32(ctx, arr, i);
            if (!JS_IsFunction(ctx, fn))
            {
                JS_FreeValue(ctx, fn);
                continue;
            }
            JSValue r  = JS_Call(ctx, fn, JS_UNDEFINED, argc, (JSValueConst *)argv);
            if (JS_IsException(r))
            {
                char context[128];
                snprintf(context, sizeof(context), "uncaught exception in %s handler #%u (disabled)", event, i + 1);
                nnbjs_dump_error(ctx, context);
                // An uncaught handler must not destabilize the game or throw on
                // every subsequent frame/input event.  It remains visible in
                // the logs and can be registered again after the mod is fixed.
                JS_SetPropertyUint32(ctx, arr, i, JS_UNDEFINED);
            }
            JS_FreeValue(ctx, r);
            JS_FreeValue(ctx, fn);
        }
    }
    JS_FreeValue(ctx, arr);
}

// ----------------------------------------------------------------- nnb: HUD ---

static JSValue js_nnb_drawText(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    if (argc < 4) return JS_ThrowTypeError(ctx, "nnb.drawText(id, x, y, text[, pal[, shade]])");
    int32_t id = 0, x = 0, y = 0, pal = 0, shade = 0;
    JS_ToInt32(ctx, &id, argv[0]); JS_ToInt32(ctx, &x, argv[1]); JS_ToInt32(ctx, &y, argv[2]);
    if (argc > 4) JS_ToInt32(ctx, &pal, argv[4]);
    if (argc > 5) JS_ToInt32(ctx, &shade, argv[5]);
    const char *str = JS_ToCString(ctx, argv[3]);
    if (!str) return JS_EXCEPTION;

    nnbjs_text_t *slot = nullptr, *freeSlot = nullptr;
    for (auto &t : realm(ctx).text)
    {
        if (t.used && t.id == id) { slot = &t; break; }
        if (!t.used && !freeSlot) freeSlot = &t;
    }
    if (!slot) slot = freeSlot;
    if (slot)
    {
        slot->used = 1; slot->id = id; slot->x = x; slot->y = y; slot->pal = pal; slot->shade = shade;
        snprintf(slot->str, sizeof(slot->str), "%s", str);
    }
    JS_FreeCString(ctx, str);
    return JS_UNDEFINED;
}

static JSValue js_nnb_clearText(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    int32_t id = 0; int all = (argc < 1);
    if (!all) JS_ToInt32(ctx, &id, argv[0]);
    for (auto &t : realm(ctx).text) if (all || (t.used && t.id == id)) t.used = 0;
    return JS_UNDEFINED;
}

// Explicit source-level breakpoint. This is intentionally cooperative: QuickJS-ng
// has no debugger protocol, so the game pauses further JS dispatch at a safe frame
// boundary and the ImGui inspector can examine globals/current event and resume it.
static JSValue js_nnb_breakpoint(JSContext *ctx, JSValueConst, int, JSValueConst *)
{
    if (s_devtools && ctx == s_debugContext)
    {
        snprintf(s_devtoolsCurrentEvent, sizeof(s_devtoolsCurrentEvent), "nnb.breakpoint()");
        s_devtoolsPaused = 1;
    }
    return JS_UNDEFINED;
}

// -------------------------------------------------- nnb: gameplay bindings ---

static JSValue js_nnb_spawn(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    int32_t tile = 0, x = 0, y = 0, z = 0, owner = -1;
    if (argc > 0) JS_ToInt32(ctx, &tile, argv[0]);
    if (argc > 1) JS_ToInt32(ctx, &x, argv[1]);
    if (argc > 2) JS_ToInt32(ctx, &y, argv[2]);
    if (argc > 3) JS_ToInt32(ctx, &z, argv[3]);
    if (argc > 4) JS_ToInt32(ctx, &owner, argv[4]);
    return JS_NewInt32(ctx, nnbjs_game::spawn(tile, x, y, z, owner));
}

// Exact Duke actor APIs. Keep the native names and parameter order so scripts
// can use the same calls as engine code when they need low-level control.
static JSValue js_nnb_A_Spawn(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    if (argc < 2) return JS_ThrowTypeError(ctx, "A_Spawn(spriteNum, tileNum)");
    int32_t spriteNum = 0, tileNum = 0;
    JS_ToInt32(ctx, &spriteNum, argv[0]); JS_ToInt32(ctx, &tileNum, argv[1]);
    return JS_NewInt32(ctx, nnbjs_game::A_Spawn(spriteNum, tileNum));
}

static JSValue js_nnb_A_InsertSprite(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    if (argc < 13) return JS_ThrowTypeError(ctx, "A_InsertSprite(whatsect, s_x, s_y, s_z, s_pn, s_s, s_xr, s_yr, s_a, s_ve, s_zv, s_ow, s_ss)");
    int32_t values[13] = {};
    for (int i = 0; i < 13; ++i) JS_ToInt32(ctx, &values[i], argv[i]);
    return JS_NewInt32(ctx, nnbjs_game::A_InsertSprite(values[0], values[1], values[2], values[3], values[4], values[5], values[6],
                                                        values[7], values[8], values[9], values[10], values[11], values[12]));
}

static JSValue js_nnb_sendMessage(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    if (!realm(ctx).files.allows(nnbjs::Chat)) return denied(ctx, "chat");
    if (argc < 1) return JS_UNDEFINED;
    auto const *sv = nnbjs_services();
    if (!sv || !sv->sendChat)
        return JS_ThrowReferenceError(ctx, "nnb.sendMessage is not supported by the active game");
    const char *s = JS_ToCString(ctx, argv[0]);
    if (s) { sv->sendChat(s); JS_FreeCString(ctx, s); }
    return JS_UNDEFINED;
}

static std::string commandName(char const *text)
{
    std::string name;
    if (*text == '!')
        ++text;
    for (; *text; ++text)
    {
        unsigned char const c = *text;
        if ((!isalnum(c) && c != '_' && c != '-') || c >= 128 || name.size() >= 32)
            return {};
        name.push_back(static_cast<char>(tolower(c)));
    }
    return name;
}

static JSValue js_nnb_registerCommand(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    if (!realm(ctx).files.allows(nnbjs::Server)) return denied(ctx, "--server-js");
    if (argc < 2 || !JS_IsFunction(ctx, argv[1]))
        return JS_ThrowTypeError(ctx, "nnb.registerCommand(name, handler)");
    if (!nnbjs_is_server())
        return JS_ThrowTypeError(ctx, "Player commands must be registered on the server");

    char const *text = JS_ToCString(ctx, argv[0]);
    if (!text)
        return JS_EXCEPTION;
    auto const name = commandName(text);
    JS_FreeCString(ctx, text);
    if (name.empty())
        return JS_ThrowTypeError(ctx, "Invalid server command name");

    if (JS_SetPropertyStr(ctx, realm(ctx).serverCommands, name.c_str(), JS_DupValue(ctx, argv[1])) < 0)
        return JS_EXCEPTION;
    return JS_UNDEFINED;
}

// Which connection a player is on, so that an answer never goes to somebody
// who took the slot since. A game may number connections itself
// (services->playerConnection, Duke does); otherwise the runtime counts each
// slot's arrivals from the player list it sees every frame.
enum { NNBJS_MAX_SLOTS = 64 };
static uint32_t s_slotGeneration[NNBJS_MAX_SLOTS];
static bool s_slotPresent[NNBJS_MAX_SLOTS];
static std::string s_slotName[NNBJS_MAX_SLOTS];
static bool s_slotsObserved = false;

static uint32_t nnbjs_player_connection(int player)
{
    auto const *sv = nnbjs_services();
    if (!sv) return 0;
    if (sv->playerConnection) return sv->playerConnection(player);
    if ((unsigned)player >= NNBJS_MAX_SLOTS) return 0;
    return s_slotPresent[player] ? s_slotGeneration[player] + 1 : 0;
}

static void nnbjs_send_private(int player, uint32_t connection, const char *text)
{
    auto const *sv = nnbjs_services();
    if (!sv || !sv->sendPrivate || !text || !nnbjs_is_server()) return;
    if (!connection || nnbjs_player_connection(player) != connection) return;
    sv->sendPrivate(player, connection, text);
}

static JSValue js_server_reply(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv,
                               int, JSValueConst *data)
{
    if (!realm(ctx).files.allows(nnbjs::Server)) return denied(ctx, "--server-js");
    if (argc < 1)
        return JS_UNDEFINED;
    int32_t player;
    uint32_t connection;
    if (JS_ToInt32(ctx, &player, data[0]) < 0 || JS_ToUint32(ctx, &connection, data[1]) < 0)
        return JS_EXCEPTION;
    char const *text = JS_ToCString(ctx, argv[0]);
    if (!text)
        return JS_EXCEPTION;
    nnbjs_send_private(player, connection, text);
    JS_FreeCString(ctx, text);
    return JS_UNDEFINED;
}

static void nnbjs_bind_reply(JSContext *ctx, JSValueConst target, int player)
{
    if (!realm(ctx).files.allows(nnbjs::Server) || !nnbjs_is_server()) return;
    uint32_t const connection = nnbjs_player_connection(player);
    if (!connection) return;
    // A delayed private message belongs to this connection, even if the
    // slot and player name are subsequently reused.
    JSValue binding[] = {JS_NewInt32(ctx, player), JS_NewUint32(ctx, connection)};
    JS_SetPropertyStr(ctx, target, "reply", JS_NewCFunctionData(ctx, js_server_reply, 1, 0, 2, binding));
}

static JSValue js_nnb_getGamevar(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    if (argc < 1) return JS_ThrowTypeError(ctx, "nnb.getGamevar(name[, spriteNum[, playerNum]])");
    const char *name = JS_ToCString(ctx, argv[0]);
    if (!name) return JS_EXCEPTION;
    int32_t sp = -1, pl = -1;
    if (argc > 1) JS_ToInt32(ctx, &sp, argv[1]);
    if (argc > 2) JS_ToInt32(ctx, &pl, argv[2]);
    int ok = 0; int v = nnbjs_game::getGamevar(name, sp, pl, &ok);
    JS_FreeCString(ctx, name);
    return ok ? JS_NewInt32(ctx, v) : JS_UNDEFINED;
}

static JSValue js_nnb_setGamevar(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    if (argc < 2) return JS_ThrowTypeError(ctx, "nnb.setGamevar(name, value[, spriteNum[, playerNum]])");
    const char *name = JS_ToCString(ctx, argv[0]);
    if (!name) return JS_EXCEPTION;
    int32_t val = 0, sp = -1, pl = -1;
    JS_ToInt32(ctx, &val, argv[1]);
    if (argc > 2) JS_ToInt32(ctx, &sp, argv[2]);
    if (argc > 3) JS_ToInt32(ctx, &pl, argv[3]);
    nnbjs_game::setGamevar(name, val, sp, pl);
    JS_FreeCString(ctx, name);
    return JS_UNDEFINED;
}

// Console commands a script asks for run later, from the game loop
// (NNBJS_DispatchCommands): a command such as a level change must not run in
// the middle of a script callback.
static std::deque<std::string> s_scriptCommands;
static bool nnbjs_run_command(const char *cmd)
{
    auto const *sv = nnbjs_services();
    if (!sv || !cmd) return false;
    if (sv->runCommand) { sv->runCommand(cmd); return true; }
    while (*cmd == '/' || *cmd == ' ') cmd++;   // tolerate a leading console-style '/'
    if (*cmd) s_scriptCommands.emplace_back(cmd);
    return true;
}

// cvar.run("map E1L3") — execute any OSD console command / cvar assignment.
static JSValue js_cvar_run(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    if (!realm(ctx).files.allows(nnbjs::Console)) return denied(ctx, "console");
    if (argc < 1) return JS_ThrowTypeError(ctx, "cvar.run(command)");
    const char *cmd = JS_ToCString(ctx, argv[0]);
    if (!cmd) return JS_EXCEPTION;
    bool const ok = nnbjs_run_command(cmd);
    JS_FreeCString(ctx, cmd);
    if (!ok) return JS_ThrowReferenceError(ctx, "Console commands are not supported by the active game");
    return JS_UNDEFINED;
}

// cvar.set("r_maxfps", 60) — convenience: run "name value".
static JSValue js_cvar_set(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    if (!realm(ctx).files.allows(nnbjs::Console)) return denied(ctx, "console");
    if (argc < 2) return JS_ThrowTypeError(ctx, "cvar.set(name, value)");
    const char *name = JS_ToCString(ctx, argv[0]);
    const char *val  = JS_ToCString(ctx, argv[1]);
    if (name && val) { char buf[512]; snprintf(buf, sizeof(buf), "%s %s", name, val); nnbjs_run_command(buf); }
    if (name) JS_FreeCString(ctx, name);
    if (val)  JS_FreeCString(ctx, val);
    return JS_UNDEFINED;
}

// Generic CON struct getters/setters. `magic` is the struct kind (NNBJS_ACTOR, ...).
// Args: index-based kinds -> (index, member[, parm2]); userdef -> (member[, parm2]).
static JSValue js_con_get(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv, int magic)
{
    int32_t index = 0, parm2 = 0; int ai = 0;
    if (magic != NNBJS_USERDEF) { if (argc < 2) return JS_ThrowTypeError(ctx, "getX(index, member)"); JS_ToInt32(ctx, &index, argv[0]); ai = 1; }
    else if (argc < 1) return JS_ThrowTypeError(ctx, "getUserdef(member)");
    const char *member = JS_ToCString(ctx, argv[ai]);
    if (!member) return JS_EXCEPTION;
    if (argc > ai + 1) JS_ToInt32(ctx, &parm2, argv[ai + 1]);
    int ok = 0; int v = nnbjs_game::conGet(magic, index, member, parm2, &ok);
    JS_FreeCString(ctx, member);
    return ok ? JS_NewInt32(ctx, v) : JS_UNDEFINED;
}

static JSValue js_con_set(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv, int magic)
{
    int32_t index = 0, value = 0, parm2 = 0; int ai = 0;
    if (magic != NNBJS_USERDEF) { if (argc < 3) return JS_ThrowTypeError(ctx, "setX(index, member, value)"); JS_ToInt32(ctx, &index, argv[0]); ai = 1; }
    else if (argc < 2) return JS_ThrowTypeError(ctx, "setUserdef(member, value)");
    const char *member = JS_ToCString(ctx, argv[ai]);
    if (!member) return JS_EXCEPTION;
    JS_ToInt32(ctx, &value, argv[ai + 1]);
    if (argc > ai + 2) JS_ToInt32(ctx, &parm2, argv[ai + 2]);
    nnbjs_game::conSet(magic, index, member, value, parm2);
    JS_FreeCString(ctx, member);
    return JS_UNDEFINED;
}

static JSValue js_nnb_sound(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    int32_t num = 0, sprite = -1;
    if (argc > 0) JS_ToInt32(ctx, &num, argv[0]);
    if (argc > 1) JS_ToInt32(ctx, &sprite, argv[1]);
    nnbjs_game::sound(num, sprite);
    return JS_UNDEFINED;
}
static JSValue js_nnb_shoot(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    if (argc < 2) return JS_ThrowTypeError(ctx, "nnb.shoot(sprite, tile)");
    int32_t sprite = 0, tile = 0; JS_ToInt32(ctx, &sprite, argv[0]); JS_ToInt32(ctx, &tile, argv[1]);
    return JS_NewInt32(ctx, nnbjs_game::shoot(sprite, tile));
}
static JSValue js_nnb_addAmmo(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    if (argc < 3) return JS_ThrowTypeError(ctx, "nnb.addAmmo(player, weapon, amount)");
    int32_t pl = 0, w = 0, amt = 0; JS_ToInt32(ctx, &pl, argv[0]); JS_ToInt32(ctx, &w, argv[1]); JS_ToInt32(ctx, &amt, argv[2]);
    nnbjs_game::addAmmo(pl, w, amt);
    return JS_UNDEFINED;
}
static JSValue js_nnb_addWeapon(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    if (argc < 2) return JS_ThrowTypeError(ctx, "nnb.addWeapon(player, weapon[, switchTo])");
    int32_t pl = 0, w = 0, sw = 1; JS_ToInt32(ctx, &pl, argv[0]); JS_ToInt32(ctx, &w, argv[1]);
    if (argc > 2) JS_ToInt32(ctx, &sw, argv[2]);
    nnbjs_game::addWeapon(pl, w, sw);
    return JS_UNDEFINED;
}

static JSValue js_nnb_define(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    if (argc < 1) return JS_ThrowTypeError(ctx, "nnb.define(name)");
    const char *name = JS_ToCString(ctx, argv[0]);
    if (!name) return JS_EXCEPTION;
    int ok = 0; int v = nnbjs_game::conDefine(name, &ok);
    JS_FreeCString(ctx, name);
    return ok ? JS_NewInt32(ctx, v) : JS_UNDEFINED;
}

static JSValue js_nnb_player(JSContext *ctx, JSValueConst, int, JSValueConst *)
{
    int sp = nnbjs_game::playerSprite();
    JSValue o = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, o, "sprite", JS_NewInt32(ctx, sp));
    int x = 0, y = 0, z = 0, ok = 0;
    if (sp >= 0) nnbjs_game::spriteXYZ(sp, &x, &y, &z, &ok);
    JS_SetPropertyStr(ctx, o, "x", JS_NewInt32(ctx, x));
    JS_SetPropertyStr(ctx, o, "y", JS_NewInt32(ctx, y));
    JS_SetPropertyStr(ctx, o, "z", JS_NewInt32(ctx, z));
    return o;
}

static void nnbjs_set_string(JSContext *ctx, JSValueConst object, const char *name, const char *value)
{
    JS_SetPropertyStr(ctx, object, name, value ? JS_NewString(ctx, value) : JS_UNDEFINED);
}

// A snapshot of real engine state.  Values are intentionally copied, so a
// script can keep it without holding a pointer into mutable game structures.
static JSValue js_nnb_session(JSContext *ctx, JSValueConst, int, JSValueConst *)
{
    auto const *sv = nnbjs_services();
    if (!sv)
        return JS_ThrowReferenceError(ctx, "nnb.session is not supported by the active game");
    auto num = [](int (*f)(void), int fallback) { return f ? f() : fallback; };
    auto str = [](const char *(*f)(void)) -> const char * { return f ? f() : nullptr; };
    JSValue session = JS_NewObject(ctx);
    int const host = num(sv->hostPlayer, -1);
    int const local = num(sv->localPlayer, -1);
    nnbjs_set_string(ctx, session, "game", sv == &g_nnbjsDukeServices ? nnbjs_duke_gameName() : sv->game);
    JS_SetPropertyStr(ctx, session, "started", JS_NewBool(ctx, num(sv->gameStarted, 0)));
    JS_SetPropertyStr(ctx, session, "skill", JS_NewInt32(ctx, num(sv->skill, 0)));
    JS_SetPropertyStr(ctx, session, "episode", JS_NewInt32(ctx, num(sv->episode, 0)));
    JS_SetPropertyStr(ctx, session, "level", JS_NewInt32(ctx, num(sv->level, 0)));
    JS_SetPropertyStr(ctx, session, "localPlayer", JS_NewInt32(ctx, local));
    JS_SetPropertyStr(ctx, session, "hostPlayer", host >= 0 ? JS_NewInt32(ctx, host) : JS_UNDEFINED);
    bool const server = nnbjs_is_server();
    JS_SetPropertyStr(ctx, session, "isServer", JS_NewBool(ctx, server));
    JS_SetPropertyStr(ctx, session, "inIntermission", JS_NewBool(ctx, nnbround::intermission()));
    // Let existing rotation scripts yield to the host's clock, including
    // when the host explicitly requested no clock.
    if (server && nnbround::options.seconds >= 0)
        JS_SetPropertyStr(ctx, session, "timeLimitSeconds", JS_NewInt32(ctx, nnbround::options.seconds));
    nnbjs_set_string(ctx, session, "hostName", host >= 0 && sv->playerName ? sv->playerName(host) : nullptr);
    nnbjs_set_string(ctx, session, "episodeName", str(sv->episodeName));
    nnbjs_set_string(ctx, session, "levelName", str(sv->levelName));
    nnbjs_set_string(ctx, session, "mapFile", str(sv->mapFile));
    nnbjs_set_string(ctx, session, "userMap", str(sv->userMap));
    nnbjs_set_string(ctx, session, "serverAddress", str(sv->serverAddress));
    JSValue players = JS_NewArray(ctx);
    int const count = num(sv->playerCount, 0);
    uint32_t out = 0;
    for (int ordinal = 0; ordinal < count && sv->playerAt; ++ordinal)
    {
        int const index = sv->playerAt(ordinal);
        if (index < 0) continue;
        JSValue player = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, player, "index", JS_NewInt32(ctx, index));
        if (sv->playerSprite)
            JS_SetPropertyStr(ctx, player, "sprite", JS_NewInt32(ctx, sv->playerSprite(index)));
        JS_SetPropertyStr(ctx, player, "isLocal", JS_NewBool(ctx, index == local));
        JS_SetPropertyStr(ctx, player, "isHost", JS_NewBool(ctx, index == host));
        JS_SetPropertyStr(ctx, player, "connected", JS_NewBool(ctx, 1));
        const char *name = sv->playerName ? sv->playerName(index) : nullptr;
        JS_SetPropertyStr(ctx, player, "name", JS_NewString(ctx, name ? name : ""));
        nnbjs_bind_reply(ctx, player, index);
        JS_SetPropertyUint32(ctx, players, out++, player);
    }
    JS_SetPropertyStr(ctx, session, "players", players);
    return session;
}

static JSValue js_nnb_setMenuText(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    if (argc < 2) return JS_ThrowTypeError(ctx, "nnb.setMenuText(original, replacement)");
    std::string original, replacement;
    if (!js_string(ctx, argv[0], original) || !js_string(ctx, argv[1], replacement)) return JS_EXCEPTION;
    auto &labels = realm(ctx).menuText;
    if (original.size() > 1024 || replacement.size() > 1024 ||
        (labels.size() >= NNBJS_MAX_MENU_CHANGES && !labels.count(original)))
        return JS_ThrowRangeError(ctx, "Menu text limit exceeded");
    labels[original] = std::move(replacement);
    return JS_UNDEFINED;
}

static JSValue js_nnb_setMenuBackground(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    int32_t tile = -1;
    if (argc > 0 && !JS_IsNull(argv[0]) && !JS_IsUndefined(argv[0]) && JS_ToInt32(ctx, &tile, argv[0]))
        return JS_EXCEPTION;
    realm(ctx).menuBackground = nnbjs_game::validMenuTile(tile) ? tile : -1;
    return JS_UNDEFINED;
}

static JSValue js_nnb_currentMenu(JSContext *ctx, JSValueConst, int, JSValueConst *)
{
    return JS_NewInt32(ctx, nnbjs_game::currentMenu());
}

static JSValue js_nnb_openMenu(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    int32_t menu = 0;
    if (argc < 1 || JS_ToInt32(ctx, &menu, argv[0]))
        return JS_ThrowTypeError(ctx, "nnb.openMenu(menuId)");
    nnbjs_game::openMenu(menu);
    return JS_UNDEFINED;
}

static JSValue js_nnb_setMenuRoute(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    int32_t menu = 0, item = 0, destination = 0;
    if (argc < 3 || JS_ToInt32(ctx, &menu, argv[0]) || JS_ToInt32(ctx, &item, argv[1]))
        return JS_ThrowTypeError(ctx, "nnb.setMenuRoute(menuId, itemIndex, destination | null)");
    auto &routes = realm(ctx).menuRoutes;
    uint64_t const key = nnbjs_menu_route_key(menu, item);
    if (JS_IsNull(argv[2]) || JS_IsUndefined(argv[2]))
        routes.erase(key);
    else
    {
        if (JS_ToInt32(ctx, &destination, argv[2])) return JS_EXCEPTION;
        if (routes.size() >= NNBJS_MAX_MENU_CHANGES && !routes.count(key))
            return JS_ThrowRangeError(ctx, "Menu route limit exceeded");
        routes[key] = destination;
    }
    return JS_UNDEFINED;
}

static JSValue js_nnb_menuSelection(JSContext *ctx, JSValueConst, int, JSValueConst *)
{
    return JS_NewInt32(ctx, nnbjs_game::menuSelection());
}

static JSValue js_nnb_setMenuSelection(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    int32_t selection = 0;
    if (argc < 1 || JS_ToInt32(ctx, &selection, argv[0]))
        return JS_ThrowTypeError(ctx, "nnb.setMenuSelection(index)");
    nnbjs_game::setMenuSelection(selection);
    return JS_UNDEFINED;
}

// --------------------------------------------------- nnb/fs export helpers ---

static void nnbjs_setup_components(JSContext *ctx)
{
    // Keep this in JavaScript: user subclasses then have normal JS/TS class
    // semantics, while the lifecycle itself is driven by real engine events.
    static const char *source =
        "(function(nnb){\n"
        "  const entities = Object.create(null); let nextNodeId = 1;\n"
        "  const call = (component, name, ...args) => { const fn = component[name]; if (typeof fn === 'function') fn.apply(component, args); };\n"
        "  class NNBNode { constructor(){ this.id = nextNodeId++; this.name = 'Node ' + this.id; this.tag = 'Untagged'; this.destroyed = false; this._activeSelf = true; Object.defineProperty(this, 'activeSelf', { enumerable: true, get: () => this._activeSelf, set: active => setNodeActive(this, active) }); this.transform = { position: { x: 0, y: 0, z: 0 }, rotation: { x: 0, y: 0, z: 0 }, scale: { x: 1, y: 1, z: 1 } }; }\n"
        "    get activeInHierarchy(){ return !this.destroyed && this._activeSelf; } SetActive(active){ return setNodeActive(this, active); } AddComponent(type){ return attach(this, type); } GetComponent(type){ return getComponent(this, type); } GetComponents(type){ return getComponents(this, type); } Destroy(){ return destroyNode(this); } }\n"
        "  const key = entity => entity instanceof NNBNode ? 'node:' + entity.id : 'sprite:' + entity;\n"
        "  const list = entity => entities[key(entity)] || (entities[key(entity)] = []);\n"
        "  const active = component => component.enabled && (!component.node || component.node.activeInHierarchy);\n"
        "  const entityOf = component => component.sprite >= 0 ? component.sprite : component.node;\n"
        "  const release = component => { if (active(component)) call(component, 'onDisable'); call(component, 'onDestroy'); trackUpdates(component, -1); component.sprite = -1; component.node = null; };\n"
        "  class NNBComponent { constructor(){ this.sprite = -1; this.node = null; this._enabled = true; Object.defineProperty(this, 'enabled', { enumerable: true, get: () => this._enabled, set: value => setComponentEnabled(this, value) }); Object.defineProperty(this, 'transform', { enumerable: true, get: () => this.node ? this.node.transform : undefined }); }\n"
        "    get gameObject(){ return this.node; } get isActiveAndEnabled(){ return active(this); } GetComponent(type){ const entity = entityOf(this); return entity === null ? undefined : getComponent(entity, type); } GetComponents(type){ const entity = entityOf(this); return entity === null ? [] : getComponents(entity, type); } AddComponent(type){ const entity = entityOf(this); return entity === null ? undefined : attach(entity, type); } Destroy(){ const entity = entityOf(this); return entity === null ? false : detach(entity, this); }\n"
        "    awake(){} start(){} onSpawn(){} fixedUpdate(dt){} update(dt){} lateUpdate(dt){} onDestroy(){} onEnable(){} onDisable(){} }\n"
        "  class NNBPrefab { constructor(tile, ...components){ this.tile = tile; this.components = components; } }\n"
        "  const updateNames = ['fixedUpdate', 'update', 'lateUpdate']; const updateCounts = { fixedUpdate: 0, update: 0, lateUpdate: 0 };\n"
        "  const trackUpdates = (component, delta) => { for (const name of updateNames) if (component[name] !== NNBComponent.prototype[name]) updateCounts[name] += delta; };\n"
        "  function attach(entity, componentOrType) {\n"
        "    if (!(entity instanceof NNBNode) && (!Number.isInteger(entity) || entity < 0)) throw new TypeError('nnb.attach(entity, component) requires a sprite or NNBNode');\n"
        "    if (entity instanceof NNBNode && entity.destroyed) throw new Error('Cannot attach to a destroyed NNBNode');\n"
        "    const component = typeof componentOrType === 'function' ? new componentOrType() : componentOrType;\n"
        "    if (!(component instanceof NNBComponent)) throw new TypeError('Components must extend NNBComponent');\n"
        "    if (component.sprite >= 0 || component.node) throw new Error('Component is already attached');\n"
        "    ensureComponentLifecycle(); component.sprite = entity instanceof NNBNode ? -1 : entity; component.node = entity instanceof NNBNode ? entity : null; trackUpdates(component, 1); if (updateNames.some(name => updateCounts[name])) ensureComponentLoop(); list(entity).push(component); call(component, 'awake'); if (active(component)) call(component, 'onEnable'); call(component, 'onSpawn'); call(component, 'start'); return component;\n"
        "  }\n"
        "  function detach(entity, component) { const entityKey = key(entity), components = entities[entityKey]; if (!components) return false; const index = components.indexOf(component); if (index < 0) return false; components.splice(index, 1); release(component); if (!components.length) delete entities[entityKey]; return true; }\n"
        "  function destroyComponents(entity) { const entityKey = key(entity), components = entities[entityKey]; if (!components) return; delete entities[entityKey]; for (const component of components.slice()) release(component); }\n"
        "  function getComponent(entity, type) { const components = entities[key(entity)] || []; return components.find(component => component instanceof type); }\n"
        "  function getComponents(entity, type) { const components = (entities[key(entity)] || []).slice(); return type ? components.filter(component => component instanceof type) : components; }\n"
        "  function setComponentEnabled(component, enabled) { enabled = !!enabled; if (component._enabled === enabled) return; const wasActive = active(component); component._enabled = enabled; if (wasActive && !active(component)) call(component, 'onDisable'); else if (!wasActive && active(component)) call(component, 'onEnable'); }\n"
        "  function createPrefab(tile, ...components) { return new NNBPrefab(tile, ...components); }\n"
        "  function spawnPrefab(prefab, x, y, z, owner) { if (!(prefab instanceof NNBPrefab)) throw new TypeError('spawnPrefab expects an NNBPrefab'); const sprite = nnb.spawn(prefab.tile, x, y, z, owner); if (sprite >= 0) for (const type of prefab.components) attach(sprite, type); return sprite; }\n"
        "  function createNode(...components) { const node = new NNBNode(); for (const type of components) attach(node, type); return node; }\n"
        "  function setNodeActive(node, enabled) { if (!(node instanceof NNBNode) || node.destroyed) return false; enabled = !!enabled; if (node._activeSelf === enabled) return true; const components = (entities[key(node)] || []).slice(); const wasActive = node.activeInHierarchy; node._activeSelf = enabled; for (const component of components) if (component.enabled) call(component, wasActive && !enabled ? 'onDisable' : !wasActive && enabled ? 'onEnable' : 'awake'); return true; }\n"
        "  function destroyNode(node) { if (!(node instanceof NNBNode) || node.destroyed) return false; destroyComponents(node); node.destroyed = true; return true; }\n"
        "  const eachUpdate = (name, dt) => { const base = NNBComponent.prototype[name]; for (const key of Object.keys(entities)) for (const component of entities[key].slice()) { const fn = component[name]; if (active(component) && fn !== base) fn.call(component, dt); } };\n"
        "  let componentLifecycleInstalled = false, componentLoopInstalled = false;\n"
        "  function ensureComponentLifecycle() { if (componentLifecycleInstalled) return; componentLifecycleInstalled = true; nnb.on('actorDestroyed', event => destroyComponents(event.sprite)); }\n"
        "  function ensureComponentLoop() { if (componentLoopInstalled) return; componentLoopInstalled = true; let lastTime = 0, fixedAccum = 0;\n"
        "    nnb.on('frame', () => { const now = Date.now(), dt = lastTime ? Math.min((now - lastTime) / 1000, .25) : 0; lastTime = now;\n"
        "      if (updateCounts.fixedUpdate) { fixedAccum = Math.min(fixedAccum + dt, .25); for (let steps = 0; fixedAccum >= 1 / 60 && steps < 4; ++steps) { eachUpdate('fixedUpdate', 1 / 60); fixedAccum -= 1 / 60; } }\n"
        "      if (updateCounts.update) eachUpdate('update', dt); if (updateCounts.lateUpdate) eachUpdate('lateUpdate', dt);\n"
        "    });\n"
        "  }\n"
        "  return { NNBComponent, NNBNode, NNBPrefab, attach, detach, getComponent, getComponents, setComponentEnabled, createNode, destroyNode, createPrefab, spawnPrefab };\n"
        "})(nnb)";
    JSValue value = JS_Eval(ctx, source, strlen(source), "<nnb-components>", JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(value)) { nnbjs_dump_error(ctx); return; }
    realm(ctx).componentExports = value;
}

// Attach every nnb function to the given object (used for both the module and the global).
static void nnbjs_define_vb(JSContext *ctx, JSValue target)
{
    JS_SetPropertyStr(ctx, target, "requestPermission", JS_NewCFunction(ctx, js_nnb_requestPermission, "requestPermission", 1));
    JS_SetPropertyStr(ctx, target, "on",          JS_NewCFunction(ctx, js_nnb_on,          "on", 2));
    JS_SetPropertyStr(ctx, target, "off",         JS_NewCFunction(ctx, js_nnb_off,         "off", 1));
    JS_SetPropertyStr(ctx, target, "log",         JS_NewCFunction(ctx, js_console_log,    "log", 1));
    JS_SetPropertyStr(ctx, target, "drawText",    JS_NewCFunction(ctx, js_nnb_drawText,    "drawText", 4));
    JS_SetPropertyStr(ctx, target, "clearText",   JS_NewCFunction(ctx, js_nnb_clearText,   "clearText", 1));
    JS_SetPropertyStr(ctx, target, "breakpoint",  JS_NewCFunction(ctx, js_nnb_breakpoint,  "breakpoint", 0));
    JS_SetPropertyStr(ctx, target, "spawn",       JS_NewCFunction(ctx, js_nnb_spawn,       "spawn", 4));
    JS_SetPropertyStr(ctx, target, "A_Spawn",     JS_NewCFunction(ctx, js_nnb_A_Spawn,     "A_Spawn", 2));
    JS_SetPropertyStr(ctx, target, "A_InsertSprite", JS_NewCFunction(ctx, js_nnb_A_InsertSprite, "A_InsertSprite", 13));
    JS_SetPropertyStr(ctx, target, "sendMessage", JS_NewCFunction(ctx, js_nnb_sendMessage, "sendMessage", 1));
    JS_SetPropertyStr(ctx, target, "registerCommand", JS_NewCFunction(ctx, js_nnb_registerCommand, "registerCommand", 2));
    JS_SetPropertyStr(ctx, target, "getGamevar",  JS_NewCFunction(ctx, js_nnb_getGamevar,  "getGamevar", 1));
    JS_SetPropertyStr(ctx, target, "setGamevar",  JS_NewCFunction(ctx, js_nnb_setGamevar,  "setGamevar", 2));
    JS_SetPropertyStr(ctx, target, "player",      JS_NewCFunction(ctx, js_nnb_player,      "player", 0));
    JS_SetPropertyStr(ctx, target, "session",     JS_NewCFunction(ctx, js_nnb_session,     "session", 0));
    JS_SetPropertyStr(ctx, target, "setMenuText", JS_NewCFunction(ctx, js_nnb_setMenuText, "setMenuText", 2));
    JS_SetPropertyStr(ctx, target, "setMenuBackground", JS_NewCFunction(ctx, js_nnb_setMenuBackground, "setMenuBackground", 1));
    JS_SetPropertyStr(ctx, target, "currentMenu", JS_NewCFunction(ctx, js_nnb_currentMenu, "currentMenu", 0));
    JS_SetPropertyStr(ctx, target, "openMenu", JS_NewCFunction(ctx, js_nnb_openMenu, "openMenu", 1));
    JS_SetPropertyStr(ctx, target, "setMenuRoute", JS_NewCFunction(ctx, js_nnb_setMenuRoute, "setMenuRoute", 3));
    JS_SetPropertyStr(ctx, target, "menuSelection", JS_NewCFunction(ctx, js_nnb_menuSelection, "menuSelection", 0));
    JS_SetPropertyStr(ctx, target, "setMenuSelection", JS_NewCFunction(ctx, js_nnb_setMenuSelection, "setMenuSelection", 1));
    JS_SetPropertyStr(ctx, target, "run",         JS_NewCFunction(ctx, js_cvar_run,       "run", 1));   // alias of cvar.run
    JS_SetPropertyStr(ctx, target, "define",      JS_NewCFunction(ctx, js_nnb_define,      "define", 1));
    JS_SetPropertyStr(ctx, target, "sound",       JS_NewCFunction(ctx, js_nnb_sound,      "sound", 1));
    JS_SetPropertyStr(ctx, target, "shoot",       JS_NewCFunction(ctx, js_nnb_shoot,      "shoot", 2));
    JS_SetPropertyStr(ctx, target, "addAmmo",     JS_NewCFunction(ctx, js_nnb_addAmmo,    "addAmmo", 3));
    JS_SetPropertyStr(ctx, target, "addWeapon",   JS_NewCFunction(ctx, js_nnb_addWeapon,  "addWeapon", 2));

    // Generic CON struct data access — every member CON exposes, by name.
    struct { const char *get, *set; int kind; } const acc[] = {
        { "getActor","setActor", NNBJS_ACTOR }, { "getPlayer","setPlayer", NNBJS_PLAYER },
        { "getInput","setInput", NNBJS_INPUT }, { "getSector","setSector", NNBJS_SECTOR },
        { "getWall","setWall", NNBJS_WALL }, { "getProjectile","setProjectile", NNBJS_PROJECTILE },
        { "getActiveProjectile","setActiveProjectile", NNBJS_ACTIVEPROJ },
        { "getTileData","setTileData", NNBJS_TILEDATA }, { "getUserdef","setUserdef", NNBJS_USERDEF },
    };
    for (auto const &a : acc)
    {
        JS_SetPropertyStr(ctx, target, a.get, JS_NewCFunctionMagic(ctx, js_con_get, a.get, 2, JS_CFUNC_generic_magic, a.kind));
        JS_SetPropertyStr(ctx, target, a.set, JS_NewCFunctionMagic(ctx, js_con_set, a.set, 3, JS_CFUNC_generic_magic, a.kind));
    }
    if (JS_IsObject(realm(ctx).componentExports))
    {
        static const char *names[] = { "NNBComponent", "NNBNode", "NNBPrefab", "attach", "detach", "getComponent", "getComponents", "setComponentEnabled", "createNode", "destroyNode", "createPrefab", "spawnPrefab" };
        for (auto name : names) JS_SetPropertyStr(ctx, target, name, JS_GetPropertyStr(ctx, realm(ctx).componentExports, name));
    }

    // The other games share the JS host/debugger and the services they
    // register (session, sendMessage, run, registerCommand: see nnbjs.h), but
    // not Duke's game-state bindings. Report unsupported calls to the mod.
    if (s_genericMode)
    {
        static const char *unsupported[] = {
            "drawText", "clearText", "spawn", "A_Spawn", "A_InsertSprite",
            "getGamevar", "setGamevar", "player", "setMenuText", "setMenuBackground",
            "currentMenu", "openMenu", "setMenuRoute", "menuSelection", "setMenuSelection",
            "define", "sound", "shoot", "addAmmo", "addWeapon", "getActor", "setActor", "getPlayer",
            "setPlayer", "getInput", "setInput", "getSector", "setSector", "getWall", "setWall",
            "getProjectile", "setProjectile", "getActiveProjectile", "setActiveProjectile", "getTileData",
            "setTileData", "getUserdef", "setUserdef", "NNBComponent", "NNBNode", "NNBPrefab", "attach",
            "detach", "getComponent", "getComponents", "setComponentEnabled", "createNode", "destroyNode",
            "createPrefab", "spawnPrefab"
        };
        for (auto name : unsupported)
            JS_SetPropertyStr(ctx, target, name, JS_NewCFunction(ctx,
                [](JSContext *context, JSValueConst, int, JSValueConst *) -> JSValue {
                    return JS_ThrowReferenceError(context, "This nnb API is not supported by the active game");
                }, name, 0));
    }
}
static void nnbjs_define_cvar(JSContext *ctx, JSValue target)
{
    JS_SetPropertyStr(ctx, target, "run", JS_NewCFunction(ctx, js_cvar_run, "run", 1));
    JS_SetPropertyStr(ctx, target, "set", JS_NewCFunction(ctx, js_cvar_set, "set", 2));
}
static void nnbjs_define_fs(JSContext *ctx, JSValue target)
{
    JS_SetPropertyStr(ctx, target, "readFile",   JS_NewCFunction(ctx, js_fs_readFile_node,   "readFile", 3));
    JS_SetPropertyStr(ctx, target, "writeFile",  JS_NewCFunction(ctx, js_fs_writeFile_node,  "writeFile", 4));
    JS_SetPropertyStr(ctx, target, "appendFile", JS_NewCFunction(ctx, js_fs_appendFile_node, "appendFile", 4));
    JS_SetPropertyStr(ctx, target, "exists",     JS_NewCFunction(ctx, js_fs_exists_node,     "exists", 2));
    JS_SetPropertyStr(ctx, target, "unlink", JS_NewCFunction(ctx, js_fs_unlink_node, "unlink", 2));
    JS_SetPropertyStr(ctx, target, "rename", JS_NewCFunction(ctx, js_fs_rename_node, "rename", 3));
    JS_SetPropertyStr(ctx, target, "readFileSync", JS_NewCFunction(ctx, js_fs_readFileSync_node, "readFileSync", 2));
    JS_SetPropertyStr(ctx, target, "writeFileSync", JS_NewCFunction(ctx, js_fs_writeFile, "writeFileSync", 2));
    JS_SetPropertyStr(ctx, target, "appendFileSync", JS_NewCFunction(ctx, js_fs_appendFile, "appendFileSync", 2));
    JS_SetPropertyStr(ctx, target, "existsSync", JS_NewCFunction(ctx, js_fs_exists, "existsSync", 1));
    JS_SetPropertyStr(ctx, target, "unlinkSync", JS_NewCFunction(ctx, js_fs_unlinkSync, "unlinkSync", 1));
    JS_SetPropertyStr(ctx, target, "renameSync", JS_NewCFunction(ctx, js_fs_renameSync, "renameSync", 2));
    JS_SetPropertyStr(ctx, target, "mkdirSync", JS_NewCFunction(ctx, js_fs_mkdirSync, "mkdirSync", 2));
    JS_SetPropertyStr(ctx, target, "readdirSync", JS_NewCFunction(ctx, js_fs_readdirSync, "readdirSync", 2));
    JS_SetPropertyStr(ctx, target, "statSync", JS_NewCFunction(ctx, js_fs_statSync, "statSync", 2));
    JSValue promises = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, promises, "readFile", JS_NewCFunction(ctx, js_fs_promises_readFile, "readFile", 1));
    JS_SetPropertyStr(ctx, promises, "writeFile", JS_NewCFunction(ctx, js_fs_promises_writeFile, "writeFile", 2));
    JS_SetPropertyStr(ctx, promises, "appendFile", JS_NewCFunction(ctx, js_fs_promises_appendFile, "appendFile", 2));
    JS_SetPropertyStr(ctx, promises, "exists", JS_NewCFunction(ctx, js_fs_promises_exists, "exists", 1));
    JS_SetPropertyStr(ctx, promises, "unlink", JS_NewCFunction(ctx, js_fs_promises_unlink, "unlink", 1));
    JS_SetPropertyStr(ctx, promises, "rename", JS_NewCFunction(ctx, js_fs_promises_rename, "rename", 2));
    JS_SetPropertyStr(ctx, target, "promises", promises);
}
static void nnbjs_define_dgram(JSContext *ctx, JSValue target)
{
    JS_SetPropertyStr(ctx, target, "createSocket", JS_NewCFunction(ctx, js_dgram_createSocket, "createSocket", 2));
}
static void nnbjs_define_net(JSContext *ctx, JSValue target)
{
    JSValue connect = JS_NewCFunction(ctx, js_net_createConnection, "createConnection", 3);
    JS_SetPropertyStr(ctx, target, "createConnection", JS_DupValue(ctx, connect));
    JS_SetPropertyStr(ctx, target, "connect", connect);
}

// ES-module init for `import ... from 'nnb'` / 'fs' (default + named exports).
static const char *k_nnb_exports[] = {
    "requestPermission","on","off","log","drawText","clearText","breakpoint","spawn","A_Spawn","A_InsertSprite","sendMessage","registerCommand","getGamevar","setGamevar","player","session","setMenuText","setMenuBackground","currentMenu","openMenu","setMenuRoute","menuSelection","setMenuSelection","run","define",
    "sound","shoot","addAmmo","addWeapon",
    "getActor","setActor","getPlayer","setPlayer","getInput","setInput","getSector","setSector","getWall","setWall",
    "getProjectile","setProjectile","getActiveProjectile","setActiveProjectile","getTileData","setTileData","getUserdef","setUserdef",
    "NNBComponent","NNBNode","NNBPrefab","attach","detach","getComponent","getComponents","setComponentEnabled","createNode","destroyNode","createPrefab","spawnPrefab",
};
static const char *k_fs_exports[] = { "readFile","writeFile","appendFile","exists","unlink","rename","readFileSync","writeFileSync","appendFileSync","existsSync","unlinkSync","renameSync","mkdirSync","readdirSync","statSync","promises" };
static const char *k_fs_promises_exports[] = { "readFile","writeFile","appendFile","exists","unlink","rename" };
static const char *k_dgram_exports[] = { "createSocket" };
static const char *k_net_exports[] = { "createConnection", "connect" };
static const char *k_cvar_exports[] = { "run","set" };

static int nnb_module_init(JSContext *ctx, JSModuleDef *m)
{
    JSValue o = JS_NewObject(ctx); nnbjs_define_vb(ctx, o);
    for (auto n : k_nnb_exports) JS_SetModuleExport(ctx, m, n, JS_GetPropertyStr(ctx, o, n));
    JS_SetModuleExport(ctx, m, "default", o);
    return 0;
}
static int fs_module_init(JSContext *ctx, JSModuleDef *m)
{
    JSValue o = JS_NewObject(ctx); nnbjs_define_fs(ctx, o);
    for (auto n : k_fs_exports) JS_SetModuleExport(ctx, m, n, JS_GetPropertyStr(ctx, o, n));
    JS_SetModuleExport(ctx, m, "default", o);
    return 0;
}
static int dgram_module_init(JSContext *ctx, JSModuleDef *m)
{
    JSValue o = JS_NewObject(ctx); nnbjs_define_dgram(ctx, o);
    for (auto n : k_dgram_exports) JS_SetModuleExport(ctx, m, n, JS_GetPropertyStr(ctx, o, n));
    JS_SetModuleExport(ctx, m, "default", o);
    return 0;
}
static int net_module_init(JSContext *ctx, JSModuleDef *m)
{
    JSValue o = JS_NewObject(ctx); nnbjs_define_net(ctx, o);
    for (auto n : k_net_exports) JS_SetModuleExport(ctx, m, n, JS_GetPropertyStr(ctx, o, n));
    JS_SetModuleExport(ctx, m, "default", o);
    return 0;
}
static int fs_promises_module_init(JSContext *ctx, JSModuleDef *m)
{
    JSValue fs = JS_NewObject(ctx); nnbjs_define_fs(ctx, fs);
    JSValue promises = JS_GetPropertyStr(ctx, fs, "promises");
    for (auto n : k_fs_promises_exports) JS_SetModuleExport(ctx, m, n, JS_GetPropertyStr(ctx, promises, n));
    JS_SetModuleExport(ctx, m, "default", promises);
    JS_FreeValue(ctx, fs);
    return 0;
}
static int cvar_module_init(JSContext *ctx, JSModuleDef *m)
{
    JSValue o = JS_NewObject(ctx); nnbjs_define_cvar(ctx, o);
    for (auto n : k_cvar_exports) JS_SetModuleExport(ctx, m, n, JS_GetPropertyStr(ctx, o, n));
    JS_SetModuleExport(ctx, m, "default", o);
    return 0;
}

// ------------------------------------------------------- CommonJS require() ---


static JSValue js_require(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    if (!nnbjs_check_budget(ctx)) return JS_EXCEPTION;
    if (argc < 1) return JS_ThrowTypeError(ctx, "require(path)");
    size_t nameSize;
    const char *name = JS_ToCStringLen(ctx, &nameSize, argv[0]);
    if (!name) return JS_EXCEPTION;
    if (strlen(name) != nameSize)
    {
        JS_FreeCString(ctx, name);
        return denied(ctx, "invalid module name");
    }

    // Builtins are also require-able.
    if (!strcmp(name, "nnb") || !strcmp(name, "fs") || !strcmp(name, "node:fs") || !strcmp(name, "fs/promises") || !strcmp(name, "node:fs/promises") || !strcmp(name, "dgram") || !strcmp(name, "node:dgram") || !strcmp(name, "net") || !strcmp(name, "node:net") || !strcmp(name, "cvar"))
    {
        JSValue o = JS_NewObject(ctx);
        if (!strcmp(name, "nnb")) nnbjs_define_vb(ctx, o);
        else if (!strcmp(name, "fs") || !strcmp(name, "node:fs")) nnbjs_define_fs(ctx, o);
        else if (!strcmp(name, "fs/promises") || !strcmp(name, "node:fs/promises")) { nnbjs_define_fs(ctx, o); JSValue promises = JS_GetPropertyStr(ctx, o, "promises"); JS_FreeValue(ctx, o); o = promises; }
        else if (!strcmp(name, "dgram") || !strcmp(name, "node:dgram")) nnbjs_define_dgram(ctx, o);
        else if (!strcmp(name, "net") || !strcmp(name, "node:net")) nnbjs_define_net(ctx, o);
        else nnbjs_define_cvar(ctx, o);
        JS_FreeCString(ctx, name);
        return o;
    }

    auto const caller = JS_GetScriptOrModuleName(ctx, 1);
    auto base = caller == JS_ATOM_NULL ? nullptr : JS_AtomToCString(ctx, caller);
    auto const resolved = realm(ctx).files.resolve(base ? base : "", name);
    if (base) JS_FreeCString(ctx, base);
    JS_FreeAtom(ctx, caller);
    JS_FreeCString(ctx, name);
    if (resolved.empty()) return denied(ctx, "module outside script source tree");
    auto const path = resolved.c_str();
    JSValue cached = JS_GetPropertyStr(ctx, realm(ctx).requireCache, path);
    if (!JS_IsUndefined(cached)) return cached;
    JS_FreeValue(ctx, cached);

    std::string source;
    if (!nnbjs_load_source(realm(ctx).files, resolved, source))
        return JS_ThrowReferenceError(ctx, "require: cannot load module '%s'", path);
    auto const wrap = "(function(exports, module, require){" + source + "\n});";
    JSValue fn = JS_Eval(ctx, wrap.c_str(), wrap.size(), path, JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(fn)) return fn;

    JSValue module  = JS_NewObject(ctx);
    JSValue exports  = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, module, "exports", JS_DupValue(ctx, exports));
    JSValue reqfn = JS_NewCFunction(ctx, js_require, "require", 1);
    JSValueConst args[3] = { exports, module, reqfn };
    JSValue r = JS_Call(ctx, fn, JS_UNDEFINED, 3, args);
    JS_FreeValue(ctx, fn); JS_FreeValue(ctx, reqfn);
    if (JS_IsException(r)) { JS_FreeValue(ctx, exports); JS_FreeValue(ctx, module); return r; }
    JS_FreeValue(ctx, r);

    JSValue result = JS_GetPropertyStr(ctx, module, "exports");  // module.exports may have been replaced
    JS_FreeValue(ctx, exports);
    JS_FreeValue(ctx, module);
    JS_SetPropertyStr(ctx, realm(ctx).requireCache, path, JS_DupValue(ctx, result));
    return result;
}

// ------------------------------------------------------- ES module loader ---

static char *nnbjs_normalize(JSContext *ctx, const char *base, const char *name, void *)
{
    if (!strcmp(name, "nnb") || !strcmp(name, "fs") || !strcmp(name, "node:fs") || !strcmp(name, "fs/promises") || !strcmp(name, "node:fs/promises") || !strcmp(name, "dgram") || !strcmp(name, "node:dgram") || !strcmp(name, "net") || !strcmp(name, "node:net") || !strcmp(name, "cvar"))
        return js_strdup(ctx, name);
    auto const path = realm(ctx).files.resolve(base ? base : "", name);
    if (path.empty())
    {
        denied(ctx, "module outside script source tree");
        return nullptr;
    }
    return js_strdup(ctx, path.c_str());
}

static JSModuleDef *nnbjs_module_loader(JSContext *ctx, const char *module_name, void *)
{
    std::string source;
    if (!nnbjs_check_budget(ctx)) return nullptr;
    if (!nnbjs_load_source(realm(ctx).files, module_name, source))
    {
        JS_ThrowReferenceError(ctx, "could not load module '%s'", module_name);
        return nullptr;
    }
    JSValue fv = JS_Eval(ctx, source.c_str(), source.size(), module_name, JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
    if (JS_IsException(fv)) return nullptr;
    JSModuleDef *m = (JSModuleDef *)JS_VALUE_GET_PTR(fv);
    JS_FreeValue(ctx, fv);
    return m;
}

// ----------------------------------------------------------------- runtime ---

static void nnbjs_setup_context(JSContext *ctx)
{
    realm(ctx).events       = JS_NewObjectProto(ctx, JS_NULL);
    realm(ctx).requireCache = JS_NewObjectProto(ctx, JS_NULL);
    realm(ctx).serverCommands = JS_NewObjectProto(ctx, JS_NULL);

    JS_NewClassID(realm(ctx).rt, &realm(ctx).dgramSocketClass);
    JSClassDef dgramSocketClass {};
    dgramSocketClass.class_name = "Socket";
    dgramSocketClass.finalizer = js_dgram_socket_finalizer;
    dgramSocketClass.gc_mark = socket_mark;
    JS_NewClass(realm(ctx).rt, realm(ctx).dgramSocketClass, &dgramSocketClass);
    JSValue dgramPrototype = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, dgramPrototype, "on", JS_NewCFunction(ctx, js_dgram_on, "on", 2));
    JS_SetPropertyStr(ctx, dgramPrototype, "bind", JS_NewCFunction(ctx, js_dgram_bind, "bind", 3));
    JS_SetPropertyStr(ctx, dgramPrototype, "send", JS_NewCFunction(ctx, js_dgram_send, "send", 4));
    JS_SetPropertyStr(ctx, dgramPrototype, "close", JS_NewCFunction(ctx, js_dgram_close, "close", 1));
    JS_SetPropertyStr(ctx, dgramPrototype, "address", JS_NewCFunction(ctx, js_dgram_address, "address", 0));
    JS_SetClassProto(ctx, realm(ctx).dgramSocketClass, dgramPrototype);
    JS_NewClassID(realm(ctx).rt, &realm(ctx).netSocketClass);
    JSClassDef netSocketClass {}; netSocketClass.class_name = "Socket"; netSocketClass.finalizer = js_net_socket_finalizer;
    netSocketClass.gc_mark = socket_mark;
    JS_NewClass(realm(ctx).rt, realm(ctx).netSocketClass, &netSocketClass);
    JSValue netPrototype = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, netPrototype, "on", JS_NewCFunction(ctx, js_net_on, "on", 2));
    JS_SetPropertyStr(ctx, netPrototype, "write", JS_NewCFunction(ctx, js_net_write, "write", 2));
    JS_SetPropertyStr(ctx, netPrototype, "end", JS_NewCFunction(ctx, js_net_end, "end", 2));
    JS_SetPropertyStr(ctx, netPrototype, "destroy", JS_NewCFunction(ctx, js_net_destroy, "destroy", 0));
    JS_SetPropertyStr(ctx, netPrototype, "setNoDelay", JS_NewCFunction(ctx, js_net_setNoDelay, "setNoDelay", 1));
    JS_SetClassProto(ctx, realm(ctx).netSocketClass, netPrototype);

    JSValue g = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, g, "fetch", JS_NewCFunction(ctx, js_fetch, "fetch", 2));

    // console
    JSValue console = JS_NewObject(ctx);
    JSValue logfn = JS_NewCFunction(ctx, js_console_log, "log", 1);
    JS_SetPropertyStr(ctx, console, "log",   JS_DupValue(ctx, logfn));
    JS_SetPropertyStr(ctx, console, "error", JS_DupValue(ctx, logfn));
    JS_SetPropertyStr(ctx, console, "warn",  JS_DupValue(ctx, logfn));
    JS_SetPropertyStr(ctx, console, "info",  logfn);
    JS_SetPropertyStr(ctx, g, "console", console);
    JS_SetPropertyStr(ctx, g, "setTimeout", JS_NewCFunctionMagic(ctx, js_set_timer, "setTimeout", 2, JS_CFUNC_generic_magic, 0));
    JS_SetPropertyStr(ctx, g, "setInterval", JS_NewCFunctionMagic(ctx, js_set_timer, "setInterval", 2, JS_CFUNC_generic_magic, 1));
    JS_SetPropertyStr(ctx, g, "clearTimeout", JS_NewCFunction(ctx, js_clear_timer, "clearTimeout", 1));
    JS_SetPropertyStr(ctx, g, "clearInterval", JS_NewCFunction(ctx, js_clear_timer, "clearInterval", 1));

    // Global require + a global `nnb` object for compatibility with simple scripts.
    // The preferred API is the explicit `nnb` ES module.
    JS_SetPropertyStr(ctx, g, "require", JS_NewCFunction(ctx, js_require, "require", 1));
    JSValue nnb = JS_NewObject(ctx); nnbjs_define_vb(ctx, nnb);
    JS_SetPropertyStr(ctx, g, "nnb", nnb);
    nnbjs_setup_components(ctx);
    // The global object was created before the component kernel.  Decorate it
    // once the kernel has supplied the shared class/function identities.
    JSValue globalNnb = JS_GetPropertyStr(ctx, g, "nnb");
    nnbjs_define_vb(ctx, globalNnb);
    JS_FreeValue(ctx, globalNnb);
    JSValue cvar = JS_NewObject(ctx); nnbjs_define_cvar(ctx, cvar);
    JS_SetPropertyStr(ctx, g, "cvar", cvar);

    JS_FreeValue(ctx, g);

    // native ES modules
    JS_SetModuleLoaderFunc(realm(ctx).rt, nnbjs_normalize, nnbjs_module_loader, nullptr);
    JSModuleDef *mnnb = JS_NewCModule(ctx, "nnb", nnb_module_init);
    for (auto n : k_nnb_exports) JS_AddModuleExport(ctx, mnnb, n);
    JS_AddModuleExport(ctx, mnnb, "default");
    JSModuleDef *mfs = JS_NewCModule(ctx, "fs", fs_module_init);
    for (auto n : k_fs_exports) JS_AddModuleExport(ctx, mfs, n);
    JS_AddModuleExport(ctx, mfs, "default");
    JSModuleDef *mnodefs = JS_NewCModule(ctx, "node:fs", fs_module_init);
    for (auto n : k_fs_exports) JS_AddModuleExport(ctx, mnodefs, n);
    JS_AddModuleExport(ctx, mnodefs, "default");
    JSModuleDef *mfsp = JS_NewCModule(ctx, "fs/promises", fs_promises_module_init);
    for (auto n : k_fs_promises_exports) JS_AddModuleExport(ctx, mfsp, n);
    JS_AddModuleExport(ctx, mfsp, "default");
    JSModuleDef *mnodefsp = JS_NewCModule(ctx, "node:fs/promises", fs_promises_module_init);
    for (auto n : k_fs_promises_exports) JS_AddModuleExport(ctx, mnodefsp, n);
    JS_AddModuleExport(ctx, mnodefsp, "default");
    JSModuleDef *mdgram = JS_NewCModule(ctx, "dgram", dgram_module_init);
    for (auto n : k_dgram_exports) JS_AddModuleExport(ctx, mdgram, n);
    JS_AddModuleExport(ctx, mdgram, "default");
    JSModuleDef *mnodedgram = JS_NewCModule(ctx, "node:dgram", dgram_module_init);
    for (auto n : k_dgram_exports) JS_AddModuleExport(ctx, mnodedgram, n);
    JS_AddModuleExport(ctx, mnodedgram, "default");
    JSModuleDef *mnet = JS_NewCModule(ctx, "net", net_module_init);
    for (auto n : k_net_exports) JS_AddModuleExport(ctx, mnet, n);
    JS_AddModuleExport(ctx, mnet, "default");
    JSModuleDef *mnodenet = JS_NewCModule(ctx, "node:net", net_module_init);
    for (auto n : k_net_exports) JS_AddModuleExport(ctx, mnodenet, n);
    JS_AddModuleExport(ctx, mnodenet, "default");
    JSModuleDef *mcvar = JS_NewCModule(ctx, "cvar", cvar_module_init);
    for (auto n : k_cvar_exports) JS_AddModuleExport(ctx, mcvar, n);
    JS_AddModuleExport(ctx, mcvar, "default");
}

// ------------------------------------------------------------- public C API ---

extern "C" {

int NNBJS_IsEnabled(void) { return s_enabled; }

void NNBJS_CaptureLaunchDir(void) { if (!s_launchDir[0]) getcwd(s_launchDir, sizeof(s_launchDir)); }

void NNBJS_SetExecutablePath(const char *path)
{
    if (!path || !path[0] || s_exeDir[0]) return;

    char full[2048] = {};
#ifdef _WIN32
    if (_fullpath(full, path, sizeof(full)) == NULL)
#else
    if (realpath(path, full) == NULL)
#endif
    {
        if (path[0] == '/')
            snprintf(full, sizeof(full), "%s", path);
        else if (strchr(path, '/'))
        {
            char cwd[1024];
            if (getcwd(cwd, sizeof(cwd)))
                snprintf(full, sizeof(full), "%s/%s", cwd, path);
        }
    }

    if (!full[0]) return;
    char *slash = strrchr(full, '/');
#ifdef _WIN32
    char *backslash = strrchr(full, '\\');
    if (!slash || (backslash && backslash > slash)) slash = backslash;
#endif
    if (!slash) return;

    if (slash == full)
        Bstrncpyz(s_exeDir, "/", sizeof(s_exeDir));
    else
    {
        *slash = 0;
        Bstrncpyz(s_exeDir, full, sizeof(s_exeDir));
    }
}

void NNBJS_SetGenericMode(int enabled) { s_genericMode = enabled != 0; }
void NNBJS_SetServices(const nnbjs_services_t *services) { s_services = services; }
const nnbjs_services_t *NNBJS_Services(void) { return nnbjs_services(); }

static std::string nnbjs_launch_path(const char *path)
{
    std::string source = path ? path : "";
    std::replace(source.begin(), source.end(), '\\', '/');
    if (!source.empty() && source[0] != '/' && (source.size() < 2 || source[1] != ':') && s_launchDir[0])
        source = std::string(s_launchDir) + "/" + source;
    return source;
}

void NNBJS_SetScriptPath(const char *path)
{
    nnbjs_add_script(nnbjs_launch_path(path).c_str(), ScriptSource::Legacy);
}

int NNBJS_AddLocalScript(const char *path, const char *permissions, int server)
{
    unsigned grants = 0;
#ifdef __EMSCRIPTEN__
    if (permissions || server)
    {
        LOG_F(ERROR, "The web build does not accept privileged scripts.");
        return 0;
    }
#endif
    if (permissions && !nnbjs::parsePermissions(permissions, grants))
    {
        LOG_F(ERROR, "--js-allow requires a comma-separated list of fs-read, fs, network, console or chat.");
        return 0;
    }
    if (server) grants |= nnbjs::Server | nnbjs::Chat;
    return nnbjs_add_script(nnbjs_launch_path(path).c_str(), ScriptSource::LocalArgument, grants);
}

void NNBJS_SetDevtools(int enabled) { s_devtools = enabled != 0; if (s_devtools) s_debug = 1; }
int NNBJS_DevtoolsEnabled(void) { return s_devtools; }
void NNBJS_SetDebug(int enabled) { s_debug = enabled != 0; }
int NNBJS_DebugEnabled(void) { return s_debug; }
void NNBJS_SetDebugPort(int port) { if (port > 0 && port <= 65535) s_debugPort = port; }
int NNBJS_DebugPort(void) { return s_debugPort; }
void NNBJS_DevtoolsPump(void)
{
    if (!s_debugContext || !s_debuggerWorkPending.exchange(false, std::memory_order_acq_rel)) return;
    js_debugger_cooperate(s_debugContext);
    // QuickJS processes one protocol message per cooperate call. Keep the
    // existing pacing when a client queued multiple requests, but stay idle
    // on the common no-debugger path.
    if (nnbjs_debug_peek(&s_debugTransport)) s_debuggerWorkPending.store(true, std::memory_order_release);
}
int NNBJS_DevtoolsDebuggerSend(const char *json)
{
    if (!json || !json[0]) return 0;
    size_t length = strlen(json); char header[10]; snprintf(header, sizeof(header), "%08x\n", (unsigned)(length + 1));
    pthread_mutex_lock(&s_debugTransport.mutex);
    for (int i = 0; i < 9; ++i) s_debugTransport.inbound.push_back(header[i]);
    for (size_t i = 0; i < length; ++i) s_debugTransport.inbound.push_back(json[i]);
    s_debugTransport.inbound.push_back('\n'); pthread_cond_broadcast(&s_debugTransport.changed); pthread_mutex_unlock(&s_debugTransport.mutex);
    s_debuggerWorkPending.store(true, std::memory_order_release);
    return 1;
}
int NNBJS_DevtoolsDebuggerReceiveForClient(int client, char *out, int outSize)
{
    if (!out || outSize < 2) return 0;
    client = client == 1 ? 1 : 0;
    if (client) s_debugClientSeen.store(true, std::memory_order_release);
    pthread_mutex_lock(&s_debugTransport.mutex);
    if (s_debugTransport.outbound[client].size() < 9) { pthread_mutex_unlock(&s_debugTransport.mutex); return 0; }
    char header[10]; for (int i = 0; i < 9; ++i) header[i] = s_debugTransport.outbound[client][i]; header[8] = 0;
    unsigned length = 0; if (sscanf(header, "%x", &length) != 1 || !length || s_debugTransport.outbound[client].size() < 9u + length) { pthread_mutex_unlock(&s_debugTransport.mutex); return 0; }
    size_t copied = length > (unsigned)outSize - 1 ? (unsigned)outSize - 1 : length - 1;
    for (int i = 0; i < 9; ++i) s_debugTransport.outbound[client].pop_front();
    for (unsigned i = 0; i < length; ++i) { char c = s_debugTransport.outbound[client].front(); s_debugTransport.outbound[client].pop_front(); if (i < copied) out[i] = c; }
    out[copied] = 0; pthread_mutex_unlock(&s_debugTransport.mutex); return (int)copied;
}
int NNBJS_DevtoolsDebuggerReceive(char *out, int outSize) { return NNBJS_DevtoolsDebuggerReceiveForClient(0, out, outSize); }
const char *NNBJS_DevtoolsLog(int index)
{
    if (index < 0 || index >= NNBJS_DEVTOOLS_LOGS || index >= s_devtoolsLogCount) return nullptr;
    int first = s_devtoolsLogCount > NNBJS_DEVTOOLS_LOGS ? s_devtoolsLogCount - NNBJS_DEVTOOLS_LOGS : 0;
    if (index + first >= s_devtoolsLogCount) return nullptr;
    return s_devtoolsLogs[(first + index) % NNBJS_DEVTOOLS_LOGS];
}
int NNBJS_DevtoolsPaused(void) { return s_devtoolsPaused; }
void NNBJS_DevtoolsResume(void) { s_devtoolsPaused = 0; }
const char *NNBJS_DevtoolsCurrentEvent(void) { return s_devtoolsCurrentEvent[0] ? s_devtoolsCurrentEvent : nullptr; }
int NNBJS_DevtoolsEvaluate(const char *expression, char *out, int outSize)
{
    if (!out || outSize <= 0) return -1;
    out[0] = 0;
    if (!s_debugContext || realm(s_debugContext).disabled || !expression || !expression[0]) return -1;
    ScriptCall scope(realm(s_debugContext));
    JSValue value;
    if (!strcmp(expression, "$event")) value = JS_UNDEFINED;
    else value = JS_Eval(s_debugContext, expression, strlen(expression), "<devtools>", JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(value)) { nnbjs_dump_error(s_debugContext); snprintf(out, (size_t)outSize, "<exception>"); return -1; }
    JSValue json = JS_JSONStringify(s_debugContext, value, JS_NULL, JS_UNDEFINED);
    const char *text = JS_IsException(json) || JS_IsUndefined(json) ? JS_ToCString(s_debugContext, value) : JS_ToCString(s_debugContext, json);
    snprintf(out, (size_t)outSize, "%s", text ? text : "undefined");
    if (text) JS_FreeCString(s_debugContext, text);
    JS_FreeValue(s_debugContext, json);
    JS_FreeValue(s_debugContext, value);
    return 0;
}

int NNBJS_DevtoolsSourceCount(void)
{
    return int(std::count_if(s_scripts, s_scripts + s_scriptCount, [](auto const &s) { return !s.grants; }));
}
const char *NNBJS_DevtoolsSourcePath(int index)
{
    if (index >= 0)
        for (int i = 0; i < s_scriptCount; ++i)
            if (!s_scripts[i].grants && !index--) return s_scripts[i].path.c_str();
    return nullptr;
}
int NNBJS_DevtoolsReadSource(int index, char *out, int outSize)
{
    auto const path = NNBJS_DevtoolsSourcePath(index);
    if (!out || outSize < 1 || !path) return 0;
    std::string source;
    if (!nnbjs_load_source(nnbjs::Sandbox({}, path, false, 0), path, source)) { out[0] = 0; return 0; }
    snprintf(out, outSize, "%s", source.c_str());
    return 1;
}

int NNBJS_GenerateProject(const char *requestedName, int typescript)
{
    NNBJS_CaptureLaunchDir();
    if (!s_launchDir[0]) return -1;

    char name[96] = {0};
    if (requestedName)
    {
        if (nnbjs_safe_project_name(requestedName, name, sizeof(name)) != 0) return -1;
    }
    else
    {
        for (unsigned int n = 1; n < 10000; ++n)
        {
            snprintf(name, sizeof(name), "mod-%u", n);
            char candidate[1200]; struct stat st;
            snprintf(candidate, sizeof(candidate), "%s/autojs/%s", s_launchDir, name);
            if (stat(candidate, &st) != 0 && errno == ENOENT) break;
        }
    }

    char autojs[1100], project[1200];
    snprintf(autojs, sizeof(autojs), "%s/autojs", s_launchDir);
    if (nnbjs_mkdir(autojs) != 0 && errno != EEXIST) return -1;
    snprintf(project, sizeof(project), "%s/%s", autojs, name);
    if (nnbjs_mkdir(project) != 0) return -1; // never overwrite a project

    char path[1400];
    const char *packageTs =
        "{\n"
        "  \"name\": \"nnbjs-mod\",\n"
        "  \"private\": true,\n"
        "  \"version\": \"0.1.0\",\n"
        "  \"description\": \"NNBuild auto-loaded JavaScript mod\",\n"
        "  \"types\": \"./nnb.d.ts\",\n"
        "  \"scripts\": { \"check\": \"tsc --noEmit -p tsconfig.json\" },\n"
        "  \"devDependencies\": { \"typescript\": \"^5.0.0\" }\n"
        "}\n";
    const char *packageJs =
        "{\n"
        "  \"name\": \"nnbjs-mod\",\n"
        "  \"private\": true,\n"
        "  \"version\": \"0.1.0\",\n"
        "  \"description\": \"NNBuild auto-loaded JavaScript mod\",\n"
        "  \"types\": \"./nnb.d.ts\",\n"
        "  \"scripts\": { \"check\": \"tsc --noEmit -p jsconfig.json\" },\n"
        "  \"devDependencies\": { \"typescript\": \"^5.0.0\" }\n"
        "}\n";
    const char *tsconfig =
        "{\n"
        "  \"compilerOptions\": {\n"
        "    \"target\": \"ES2020\", \"lib\": [\"ES2020\"], \"module\": \"ESNext\",\n"
        "    \"moduleResolution\": \"Bundler\", \"allowImportingTsExtensions\": true, \"strict\": true,\n"
        "    \"noEmit\": true, \"skipLibCheck\": true\n"
        "  },\n"
        "  \"include\": [\"*.ts\", \"nnb.d.ts\"]\n"
        "}\n";
    const char *indexTs =
        "// NNBuild auto-loads only index.ts (or index.js) from this project.\n"
        "// Optional debug-only launch args, for example:\n"
        "// /// nnbd.params=\"-gm duke -g ~/games/duke3da/duke3d.grp -sc\"\n"
        "import { on, log } from 'nnb';\n\n"
        "let frames = 0;\n"
        "on('start', () => {\n"
        "  log('TypeScript mod loaded.');\n"
        "});\n\n"
        "on('frame', () => {\n"
        "  const breakpointProbe = `TypeScript frame ${++frames}`;\n"
        "  if (frames % 60 === 0) log(breakpointProbe);\n"
        "});\n";
    const char *indexJs =
        "// NNBuild auto-loads only index.js (or index.ts) from this project.\n"
        "// Optional debug-only launch args, for example:\n"
        "// /// nnbd.params=\"-gm duke -g ~/games/duke3da/duke3d.grp -sc\"\n"
        "// @ts-check\n"
        "/** @type {typeof import('nnb').default} */\n"
        "const nnb = require('nnb');\n"
        "\n"
        "let frames = 0;\n"
        "nnb.on('start', () => {\n"
        "  nnb.log('JavaScript mod loaded.');\n"
        "});\n\n"
        "nnb.on('frame', () => {\n"
        "  const breakpointProbe = `JavaScript frame ${++frames}`;\n"
        "  if (frames % 60 === 0) nnb.log(breakpointProbe);\n"
        "});\n";
    const char *jsconfig =
        "{\n"
        "  \"compilerOptions\": { \"target\": \"ES2020\", \"lib\": [\"ES2020\"], \"checkJs\": true, \"allowJs\": true, \"noEmit\": true, \"strict\": true },\n"
        "  \"include\": [\"*.js\", \"nnb.d.ts\"]\n"
        "}\n";
    const char *types =
        "// NNBuild embedded JavaScript API declarations.\n"
        "declare type ActorEvent = { sprite: number; owner: number; tile: number };\n"
        "declare type NNBVector3 = { x: number; y: number; z: number };\n"
        "declare type NNBTransform = { position: NNBVector3; rotation: NNBVector3; scale: NNBVector3 };\n"
        "declare class NNBNode { readonly id: number; name: string; tag: string; readonly destroyed: boolean; readonly activeSelf: boolean; readonly activeInHierarchy: boolean; transform: NNBTransform; SetActive(active: boolean): boolean; AddComponent<T extends NNBComponent>(type: NNBComponentConstructor<T>): T; GetComponent<T extends NNBComponent>(type: NNBComponentConstructor<T>): T | undefined; GetComponents<T extends NNBComponent>(type?: NNBComponentConstructor<T>): T[]; Destroy(): boolean; }\n"
        "declare abstract class NNBComponent { sprite: number; node: NNBNode | null; readonly gameObject: NNBNode | null; readonly transform: NNBTransform | undefined; enabled: boolean; readonly isActiveAndEnabled: boolean; GetComponent<T extends NNBComponent>(type: NNBComponentConstructor<T>): T | undefined; GetComponents<T extends NNBComponent>(type?: NNBComponentConstructor<T>): T[]; AddComponent<T extends NNBComponent>(type: NNBComponentConstructor<T>): T | undefined; Destroy(): boolean; awake(): void; start(): void; onSpawn(): void; fixedUpdate(dt: number): void; update(dt: number): void; lateUpdate(dt: number): void; onDestroy(): void; onEnable(): void; onDisable(): void; }\n"
        "declare type NNBComponentConstructor<T extends NNBComponent = NNBComponent> = new () => T;\n"
        "declare class NNBPrefab { readonly tile: number; readonly components: readonly NNBComponentConstructor[]; }\n"
        "declare type ChatEvent = { player: number; text: string };\n"
        "declare type MenuEvent = { menu: number; previousMenu?: number };\n"
        "declare type ConEvent = { sprite: number; player: number; dist: number };\n"
        "declare type Player = { sprite: number; x: number; y: number; z: number };\n"
        "/** sprite is Duke-only; connected is always true for a listed player. */\n"
        "declare type SessionPlayer = { index: number; name: string; sprite?: number; isLocal: boolean; isHost: boolean; connected: boolean; reply?: (text: string) => void };\n"
        "/** game: 'duke' | 'sw' | 'blood' | 'rr' | 'exhumed'. episode/level are 1-based (Shadow Warrior and Powerslave: episode 1, level = the level number). */\n"
        "declare type GameSession = { game: string; started: boolean; skill: number; episode: number; level: number; episodeName?: string; levelName?: string; mapFile?: string; userMap?: string; localPlayer: number; hostPlayer?: number; hostName?: string; isServer: boolean; inIntermission: boolean; timeLimitSeconds?: number; serverAddress?: string; players: SessionPlayer[]; };\n"
        "declare type PlayerEvent = { player: number; name: string };\n"
        "declare type ConValue = number | undefined;\n"
        "declare interface NNBConsole { log(...args: unknown[]): void; error(...args: unknown[]): void; warn(...args: unknown[]): void; info(...args: unknown[]): void; }\n"
        "declare interface NNBHeaders { get(name: string): string | null; }\n"
        "declare interface NNBFetchResponse { readonly status: number; readonly ok: boolean; readonly url: string; readonly headers: NNBHeaders; text(): Promise<string>; json<T = unknown>(): Promise<T>; arrayBuffer(): Promise<ArrayBuffer>; }\n"
        "declare interface NNBFetchOptions { method?: string; body?: string | Uint8Array; headers?: Record<string, string>; }\n"
        "declare function fetch(url: string, options?: NNBFetchOptions): Promise<NNBFetchResponse>;\n"
        "// Every CON EVENT_* name accepted by nnb.on(). The prefix is optional at runtime.\n"
        "declare type ConEventShortName =\n"
        "  | 'ACTIVATESWITCH' | 'AIMDOWN' | 'AIMUP' | 'ALTFIRE' | 'ALTWEAPON' | 'ANIMATESPRITES'\n"
        "  | 'BOTGETSPRITESCORE' | 'CHANGEWEAPON' | 'CHEATGETBOOT' | 'CHEATGETFIRSTAID' | 'CHEATGETHEAT'\n"
        "  | 'CHEATGETHOLODUKE' | 'CHEATGETJETPACK' | 'CHEATGETSCUBA' | 'CHEATGETSHIELD' | 'CHEATGETSTEROIDS'\n"
        "  | 'CHECKTOUCHDAMAGE' | 'CROUCH' | 'DAMAGECEILING' | 'DAMAGEFLOOR' | 'DAMAGESPRITE'\n"
        "  | 'DISPLAYACCESS' | 'DISPLAYBONUSSCREEN' | 'DISPLAYCROSSHAIR' | 'DISPLAYLEVELSTATS'\n"
        "  | 'DISPLAYLOADINGSCREEN' | 'DISPLAYMENU' | 'DISPLAYMENUREST' | 'DISPLAYREST' | 'DISPLAYROOMS'\n"
        "  | 'DISPLAYSBAR' | 'DISPLAYSTART' | 'DISPLAYTIP' | 'DISPLAYWEAPON' | 'DOFIRE' | 'DOQUAKE'\n"
        "  | 'DRAWWEAPON' | 'EGS' | 'ENTERLEVEL' | 'FAKEDOMOVETHINGS' | 'FIRE' | 'FIREWEAPON'\n"
        "  | 'FRAGGED' | 'GAME' | 'GETAUTOAIMANGLE' | 'GETLOADTILE' | 'GETMENUTILE' | 'GETSHOTRANGE'\n"
        "  | 'HOLODUKEOFF' | 'HOLODUKEON' | 'HOLSTER' | 'INCURDAMAGE' | 'INIT' | 'INVENTORY'\n"
        "  | 'INVENTORYLEFT' | 'INVENTORYRIGHT' | 'JUMP' | 'KILLIT' | 'LASTWEAPON' | 'LOADACTOR'\n"
        "  | 'LOGO' | 'LOOKDOWN' | 'LOOKLEFT' | 'LOOKRIGHT' | 'LOOKUP' | 'MOVEBACKWARD' | 'MOVEFORWARD'\n"
        "  | 'NEWGAME' | 'NEXTWEAPON' | 'POSTDAMAGESPRITE' | 'POSTWEAPONSHOOT' | 'PREGAME' | 'PRELEVEL'\n"
        "  | 'PRESSEDFIRE' | 'PREVIOUSWEAPON' | 'PREWEAPONSHOOT' | 'PREWORLD' | 'PROCESSINPUT'\n"
        "  | 'QUICKKICK' | 'RESETINVENTORY' | 'RESETPLAYER' | 'RESETWEAPONS' | 'RETURNTOCENTER'\n"
        "  | 'SELECTWEAPON' | 'SETDEFAULTS' | 'SOARDOWN' | 'SOARUP' | 'SOUND' | 'SPAWN'\n"
        "  | 'STRAFELEFT' | 'STRAFERIGHT' | 'SWIMDOWN' | 'SWIMUP' | 'TURNAROUND' | 'TURNLEFT'\n"
        "  | 'TURNRIGHT' | 'USE' | 'USEJETPACK' | 'USEMEDKIT' | 'USENIGHTVISION' | 'USESTEROIDS'\n"
        "  | 'WEAPKEY1' | 'WEAPKEY2' | 'WEAPKEY3' | 'WEAPKEY4' | 'WEAPKEY5' | 'WEAPKEY6'\n"
        "  | 'WEAPKEY7' | 'WEAPKEY8' | 'WEAPKEY9' | 'WEAPKEY10' | 'WORLD';\n"
        "declare type ConEventName = ConEventShortName | `EVENT_${ConEventShortName}`;\n"
        "declare type NNBLifecycleEventName = 'start' | 'shutdown' | 'frame' | 'playerDied' | 'gameStarted' | 'levelChanged' | 'levelFinished' | 'leftGame' | 'beforeQuit';\n"
        "declare type NNBEventName = NNBLifecycleEventName | 'menuOpened' | 'menuClosed' | 'menuChanged' | 'escapeMenuOpened' | 'actorSpawned' | 'actorDestroyed' | 'chatMessage' | 'playerJoined' | 'playerLeft' | ConEventName;\n"
        "declare type NNBEventMap = {\n"
        "  start: void; shutdown: void; frame: void; playerDied: void; gameStarted: void; levelChanged: void; levelFinished: void; leftGame: void; beforeQuit: void;\n"
        "  menuOpened: MenuEvent; menuClosed: MenuEvent; menuChanged: MenuEvent; escapeMenuOpened: MenuEvent;\n"
        "  actorSpawned: ActorEvent; actorDestroyed: ActorEvent; chatMessage: ChatEvent; playerJoined: PlayerEvent & { reply?: (text: string) => void }; playerLeft: PlayerEvent;\n"
        "} & { [K in ConEventName]: ConEvent };\n"
        "declare interface NNB {\n"
        "  on<K extends NNBEventName>(name: K, handler: (event: NNBEventMap[K]) => void): void;\n"
        "  /** Supports engine/plugin events that are not part of the built-in event list. */\n"
        "  requestPermission(name: 'fs-read' | 'fs' | 'network' | 'chat' | 'console'): boolean;\n"
        "  on(name: string, handler: (event?: unknown) => void): void;\n"
        "  off<K extends NNBEventName>(name?: K): void;\n"
        "  off(name?: string): void;\n"
        "  log(...args: unknown[]): void; drawText(id: number, x: number, y: number, text: string, pal?: number, shade?: number): void; clearText(id?: number): void; breakpoint(): void;\n"
        "  spawn(tile: number, x?: number, y?: number, z?: number, owner?: number): number;\n"
        "  A_Spawn(spriteNum: number, tileNum: number): number;\n"
        "  A_InsertSprite(whatsect: number, s_x: number, s_y: number, s_z: number, s_pn: number, s_s: number, s_xr: number, s_yr: number, s_a: number, s_ve: number, s_zv: number, s_ow: number, s_ss: number): number;\n"
        "  NNBComponent: typeof NNBComponent; NNBNode: typeof NNBNode; NNBPrefab: typeof NNBPrefab; attach<T extends NNBComponent>(entity: number | NNBNode, component: T | NNBComponentConstructor<T>): T; detach(entity: number | NNBNode, component: NNBComponent): boolean; getComponent<T extends NNBComponent>(entity: number | NNBNode, type: NNBComponentConstructor<T>): T | undefined; getComponents<T extends NNBComponent>(entity: number | NNBNode, type?: NNBComponentConstructor<T>): T[]; setComponentEnabled(component: NNBComponent, enabled: boolean): void; createNode(...components: NNBComponentConstructor[]): NNBNode; destroyNode(node: NNBNode): boolean; createPrefab(tile: number, ...components: NNBComponentConstructor[]): NNBPrefab; spawnPrefab(prefab: NNBPrefab, x?: number, y?: number, z?: number, owner?: number): number;\n"
        "  sendMessage(text: string): void; player(): Player; session(): GameSession; setMenuText(original: string, replacement: string): void; setMenuBackground(tile: number | null): void; currentMenu(): number; openMenu(menuId: number): void; setMenuRoute(menuId: number, itemIndex: number, destination: number | null): void; menuSelection(): number; setMenuSelection(index: number): void;\n"
        "  getGamevar(name: string, sprite?: number, player?: number): ConValue; setGamevar(name: string, value: number, sprite?: number, player?: number): void;\n"
        "  getActor(i: number, member: string, parm2?: number): ConValue; setActor(i: number, member: string, value: number, parm2?: number): void;\n"
        "  getPlayer(i: number, member: string, parm2?: number): ConValue; setPlayer(i: number, member: string, value: number, parm2?: number): void;\n"
        "  getInput(i: number, member: string): ConValue; setInput(i: number, member: string, value: number): void;\n"
        "  getSector(i: number, member: string, parm2?: number): ConValue; setSector(i: number, member: string, value: number, parm2?: number): void; getWall(i: number, member: string, parm2?: number): ConValue; setWall(i: number, member: string, value: number, parm2?: number): void;\n"
        "  getProjectile(i: number, member: string, parm2?: number): ConValue; setProjectile(i: number, member: string, value: number, parm2?: number): void; getActiveProjectile(i: number, member: string, parm2?: number): ConValue; setActiveProjectile(i: number, member: string, value: number, parm2?: number): void; getTileData(i: number, member: string, parm2?: number): ConValue; setTileData(i: number, member: string, value: number, parm2?: number): void;\n"
        "  getUserdef(member: string, parm2?: number): ConValue; setUserdef(member: string, value: number, parm2?: number): void; define(name: string): ConValue;\n"
        "  sound(num: number, sprite?: number): void; shoot(sprite: number, tile: number): number; addAmmo(player: number, weapon: number, amount: number): void; addWeapon(player: number, weapon: number, switchTo?: number): void; run(command: string): void;\n"
        "}\n"
        "declare interface FSPromises { readFile(path: string, options?: unknown): Promise<string | Uint8Array>; writeFile(path: string, data: string, options?: unknown): Promise<void>; appendFile(path: string, data: string, options?: unknown): Promise<void>; exists(path: string): Promise<boolean>; unlink(path: string): Promise<void>; rename(oldPath: string, newPath: string): Promise<void>; }\n"
        "declare interface FS { readFile(path: string, options?: unknown): string | Uint8Array; readFile(path: string, options: unknown, callback: (error: Error | null, data?: string | Uint8Array) => void): void; readFile(path: string, callback: (error: Error | null, data?: string | Uint8Array) => void): void; writeFile(path: string, data: string): void; writeFile(path: string, data: string, options: unknown, callback: (error: Error | null) => void): void; writeFile(path: string, data: string, callback: (error: Error | null) => void): void; appendFile(path: string, data: string): void; appendFile(path: string, data: string, options: unknown, callback: (error: Error | null) => void): void; appendFile(path: string, data: string, callback: (error: Error | null) => void): void; exists(path: string): boolean; exists(path: string, callback: (exists: boolean) => void): void; readFileSync(path: string, options?: unknown): string | Uint8Array; writeFileSync(path: string, data: string, options?: unknown): void; appendFileSync(path: string, data: string, options?: unknown): void; existsSync(path: string): boolean; readonly promises: FSPromises; }\n"
        "declare interface CVar { run(command: string): void; set(name: string, value: unknown): void; }\n"
        "declare const console: NNBConsole; declare const nnb: NNB; declare const cvar: CVar;\n"
        "declare interface DgramRemoteInfo { address: string; family: 'IPv4' | 'IPv6'; port: number; size: number; }\n"
        "declare interface DgramSocket { on(event: 'message', listener: (message: Uint8Array, rinfo: DgramRemoteInfo) => void): this; on(event: 'error', listener: (error: Error) => void): this; on(event: 'listening' | 'close', listener: () => void): this; bind(port: number, callback?: () => void): this; bind(port: number, address: string, callback?: () => void): this; send(message: string | Uint8Array, port: number, callback?: (error: Error | null) => void): void; send(message: string | Uint8Array, port: number, address: string, callback?: (error: Error | null) => void): void; close(callback?: () => void): void; address(): { address: string; family: 'IPv4' | 'IPv6'; port: number }; }\n"
        "declare interface Dgram { createSocket(type: 'udp4' | 'udp6', callback?: (message: Uint8Array, rinfo: DgramRemoteInfo) => void): DgramSocket; }\n"
        "declare interface NetSocket { on(event: 'connect' | 'end', listener: () => void): this; on(event: 'data', listener: (data: Uint8Array) => void): this; on(event: 'error', listener: (error: Error) => void): this; on(event: 'close', listener: (hadError: boolean) => void): this; write(data: string | Uint8Array, callback?: () => void): boolean; end(data?: string | Uint8Array, callback?: () => void): this; destroy(): this; setNoDelay(noDelay?: boolean): this; }\n"
        "declare interface Net { createConnection(port: number, callback?: () => void): NetSocket; createConnection(port: number, host: string, callback?: () => void): NetSocket; connect: Net['createConnection']; }\n"
        "declare function require(name: 'nnb'): NNB; declare function require(name: 'fs'): FS; declare function require(name: 'dgram'): Dgram; declare function require(name: 'net'): Net; declare function require(name: 'cvar'): CVar; declare function require(name: string): unknown;\n"
        "declare module 'nnb' { export { NNBComponent, NNBNode, NNBPrefab }; export type { ActorEvent, ChatEvent, ConEvent, ConEventName, ConEventShortName, ConValue, Player, NNBComponentConstructor, NNBEventMap, NNBEventName, NNBLifecycleEventName, NNBConsole, NNBTransform, NNBVector3 }; const api: NNB; export default api; export const on: NNB['on']; export const off: NNB['off']; export const log: NNB['log']; export const drawText: NNB['drawText']; export const clearText: NNB['clearText']; export const breakpoint: NNB['breakpoint']; export const spawn: NNB['spawn']; export const A_Spawn: NNB['A_Spawn']; export const A_InsertSprite: NNB['A_InsertSprite']; export const attach: NNB['attach']; export const detach: NNB['detach']; export const getComponent: NNB['getComponent']; export const getComponents: NNB['getComponents']; export const setComponentEnabled: NNB['setComponentEnabled']; export const createNode: NNB['createNode']; export const destroyNode: NNB['destroyNode']; export const createPrefab: NNB['createPrefab']; export const spawnPrefab: NNB['spawnPrefab']; export const sendMessage: NNB['sendMessage']; export const player: NNB['player']; export const getGamevar: NNB['getGamevar']; export const setGamevar: NNB['setGamevar']; export const run: NNB['run']; export const define: NNB['define']; export const sound: NNB['sound']; export const shoot: NNB['shoot']; export const addAmmo: NNB['addAmmo']; export const addWeapon: NNB['addWeapon']; export const getActor: NNB['getActor']; export const setActor: NNB['setActor']; export const getPlayer: NNB['getPlayer']; export const setPlayer: NNB['setPlayer']; export const getInput: NNB['getInput']; export const setInput: NNB['setInput']; export const getSector: NNB['getSector']; export const setSector: NNB['setSector']; export const getWall: NNB['getWall']; export const setWall: NNB['setWall']; export const getProjectile: NNB['getProjectile']; export const setProjectile: NNB['setProjectile']; export const getActiveProjectile: NNB['getActiveProjectile']; export const setActiveProjectile: NNB['setActiveProjectile']; export const getTileData: NNB['getTileData']; export const setTileData: NNB['setTileData']; export const getUserdef: NNB['getUserdef']; export const setUserdef: NNB['setUserdef']; }\n"
        "declare module 'nnb' { export const requestPermission: NNB['requestPermission']; export type { SessionPlayer, GameSession, MenuEvent }; export const session: NNB['session']; export const setMenuText: NNB['setMenuText']; export const setMenuBackground: NNB['setMenuBackground']; export const currentMenu: NNB['currentMenu']; export const openMenu: NNB['openMenu']; export const setMenuRoute: NNB['setMenuRoute']; export const menuSelection: NNB['menuSelection']; export const setMenuSelection: NNB['setMenuSelection']; }\n"
        "declare module 'fs' { export type { FSPromises }; const api: FS; export default api; export const readFile: FS['readFile']; export const writeFile: FS['writeFile']; export const appendFile: FS['appendFile']; export const exists: FS['exists']; export const readFileSync: FS['readFileSync']; export const writeFileSync: FS['writeFileSync']; export const appendFileSync: FS['appendFileSync']; export const existsSync: FS['existsSync']; export const promises: FS['promises']; }\n"
        "declare module 'node:fs' { export * from 'fs'; import api from 'fs'; export default api; }\n"
        "declare module 'fs/promises' { import api from 'fs'; const promises: FSPromises; export default promises; export const readFile: FSPromises['readFile']; export const writeFile: FSPromises['writeFile']; export const appendFile: FSPromises['appendFile']; export const exists: FSPromises['exists']; export const unlink: FSPromises['unlink']; export const rename: FSPromises['rename']; }\n"
        "declare module 'node:fs/promises' { export * from 'fs/promises'; import api from 'fs/promises'; export default api; }\n"
        "declare module 'dgram' { export type { DgramRemoteInfo, DgramSocket }; const api: Dgram; export default api; export const createSocket: Dgram['createSocket']; }\n"
        "declare module 'node:dgram' { export * from 'dgram'; import api from 'dgram'; export default api; }\n"
        "declare module 'net' { export type { NetSocket }; const api: Net; export default api; export const createConnection: Net['createConnection']; export const connect: Net['connect']; }\n"
        "declare module 'node:net' { export * from 'net'; import api from 'net'; export default api; }\n"
        "declare module 'fs' { export const unlink: (path: string, callback?: (error: Error | null) => void) => void; export const rename: (oldPath: string, newPath: string, callback?: (error: Error | null) => void) => void; export const unlinkSync: (path: string) => void; export const renameSync: (oldPath: string, newPath: string) => void; }\n"
        "declare interface FS { unlink(path: string, callback?: (error: Error | null) => void): void; rename(oldPath: string, newPath: string, callback?: (error: Error | null) => void): void; unlinkSync(path: string): void; renameSync(oldPath: string, newPath: string): void; }\n"
        "declare type CommandRequest = { player: number; command: string; args: string; reply(text: string): void };\n"
        "declare interface NNB { registerCommand(name: string, handler: (request: CommandRequest) => string | void): void; }\n"
        "declare module 'nnb' { export type { CommandRequest, PlayerEvent }; export const registerCommand: NNB['registerCommand']; }\n"
        "declare function setTimeout(callback: (...args: any[]) => void, delay?: number, ...args: any[]): number;\n"
        "declare function setInterval(callback: (...args: any[]) => void, delay?: number, ...args: any[]): number;\n"
        "declare function clearTimeout(id?: number): void;\n"
        "declare function clearInterval(id?: number): void;\n"
        "declare interface FSStats { size: number; isDirectory(): boolean; isFile(): boolean; }\n"
        "declare interface FS { mkdirSync(path: string, options?: unknown): void; readdirSync(path: string, options?: unknown): string[]; statSync(path: string, options?: unknown): FSStats; }\n"
        "declare module 'fs' { export type { FSStats }; export const mkdirSync: FS['mkdirSync']; export const readdirSync: FS['readdirSync']; export const statSync: FS['statSync']; }\n"
        "declare type MapComponentContext = { kind: 'sprite' | 'sector' | 'wall'; index: number; map: string; state: Record<string, any> };\n"
        "declare type MapComponentModule = { onAttach?(component: MapComponentContext): void | (() => void); onUpdate?(component: MapComponentContext, deltaSeconds: number): void; onFixedUpdate?(component: MapComponentContext, deltaSeconds: number): void; onDetach?(component: MapComponentContext): void; };\n"
        "declare module 'cvar' { const api: CVar; export default api; export const run: CVar['run']; export const set: CVar['set']; }\n";
    snprintf(path, sizeof(path), "%s/package.json", project); if (nnbjs_write_text(path, typescript ? packageTs : packageJs)) return -1;
    snprintf(path, sizeof(path), "%s/%sconfig.json", project, typescript ? "ts" : "js");
    if (nnbjs_write_text(path, typescript ? tsconfig : jsconfig)) return -1;
    snprintf(path, sizeof(path), "%s/index.%s", project, typescript ? "ts" : "js");
    if (nnbjs_write_text(path, typescript ? indexTs : indexJs)) return -1;
    snprintf(path, sizeof(path), "%s/nnb.d.ts", project); if (nnbjs_write_text(path, types)) return -1;
    // Bootstrap the exact VS Code DAP setup used by the bundled starter mod.
    // It works for either index.ts or index.js because the adapter receives
    // source paths directly from VS Code.
    char vscode[1400]; snprintf(vscode, sizeof(vscode), "%s/.vscode", project);
    if (nnbjs_mkdir(vscode) != 0) return -1;
    // The adapter is a single-use background task.  It exits when the DAP
    // client or the game exits, so a later VS Code launch never attaches to
    // stale state from an earlier run.
    const char *vscodeFiles[] = { "launch.json", "tasks.json", "README.md", "nnbuild-debug-adapter.js", "nnbuild-start-debug-adapter.js" };
    for (auto file : vscodeFiles)
    {
        char target[1400]; size_t length = 0;
        char *contents = nnbjs_read_vscode_template(file, &length);
        if (!contents) return -1;
        snprintf(target, sizeof(target), "%s/%s", vscode, file);
        int failed = nnbjs_write_text(target, contents); free(contents);
        if (failed) return -1;
    }
    fprintf(stdout, "Created %s project: %s\n", typescript ? "TypeScript" : "JavaScript", project);
    return 0;
}

static void nnbjs_scan_autojs(void)
{
    for (auto const &path : nnbjs::autoEntries(s_launchDir))
        nnbjs_add_script(path.c_str(), ScriptSource::Automatic);

    // Standalone projects switch to their asset folder before game start.
    // A ZIP needs explicit opt-in and a stable identity across extractions.
    auto const cwd = nnbjs::canonicalPath(".");
    if (!DukeEditor::ProjectAllowsAutoScripts() || cwd.empty() || cwd == nnbjs::canonicalPath(s_launchDir))
        return;
    auto const &archive = DukeEditor::LaunchProjectArchive();
    for (auto const &path : nnbjs::autoEntries(cwd))
    {
        std::string identity;
        if (!archive.empty() && cwd == nnbjs::canonicalPath(DukeEditor::LaunchProjectFolder()))
            identity = archive + path.substr(cwd.size());
        nnbjs_add_script(path.c_str(), ScriptSource::Automatic, 0, identity);
    }
}

static ScriptRealm *nnbjs_create_context(std::string const &path, unsigned grants,
                                         bool project = false, std::string const &identity = {})
{
#ifdef __EMSCRIPTEN__
    std::string const home = s_launchDir; // Build247 mounts each game at a distinct IDBFS path.
#else
    char *dir = Bgethomedir();
    std::string const home = dir ? dir : "";
    if (dir) Xfree(dir);
#endif
    auto instance = std::make_unique<ScriptRealm>(home, path, project, grants, identity);
    ScriptRealm &r = *instance;
    if (r.files.root().empty() || r.files.grants != grants) return nullptr;
    r.rt = JS_NewRuntime();
    if (!r.rt) { nnbjs_log("Failed to create script runtime"); return nullptr; }
    JS_SetRuntimeOpaque(r.rt, &r);
    JS_SetMemoryLimit(r.rt, 64 * 1024 * 1024);
    JS_SetInterruptHandler(r.rt, nnbjs_interrupt, &r);
    JS_SetHostPromiseRejectionTracker(r.rt, nnbjs_promise_rejection_tracker, nullptr);
    r.ctx = JS_NewContext(r.rt);
    if (!r.ctx) { JS_FreeRuntime(r.rt); nnbjs_log("Failed to create script context"); return nullptr; }
    JS_SetContextOpaque(r.ctx, &r);
    nnbjs_setup_context(r.ctx);

    // The debugger can evaluate arbitrary expressions. Do not expose a
    // privileged entry or an operator script through the debug bridge.
    if (s_debug && !grants && !s_debugContext)
    {
        s_debugContext = r.ctx;
        pthread_mutex_lock(&s_debugTransport.mutex);
        s_debugTransport.closed = 0;
        s_debugTransport.inbound.clear();
        s_debugTransport.outbound[0].clear();
        s_debugTransport.outbound[1].clear();
        pthread_mutex_unlock(&s_debugTransport.mutex);
        s_debuggerWorkPending.store(false, std::memory_order_release);
        js_debugger_attach(r.ctx, nnbjs_debug_read, nnbjs_debug_write, nnbjs_debug_peek, nnbjs_debug_close, &s_debugTransport);
        NNBJS_DevtoolsStartDebuggerBridge();
    }
    if (s_realms.empty())
    {
        s_scriptsLoaded = 0;
        s_observedMenuOpen = s_observedMenuId = -1;
        s_startPending = 1;
        s_startWaitFrames = 0;
    }
    s_realms.emplace_back(std::move(instance));
    return &r;
}

static void nnbjs_free_context(ScriptRealm &r)
{
    auto ctx = r.ctx;
    if (s_debugContext == ctx) s_debugContext = nullptr;
    while (!r.timers.empty()) nnbjs_clear_timer(ctx, r.timers.begin()->first);
    for (auto &call : r.fsCallbacks) { JS_FreeValue(ctx, call.callback); JS_FreeValue(ctx, call.value); }
    for (auto &call : r.fetches) { JS_FreeValue(ctx, call.resolve); JS_FreeValue(ctx, call.reject); }
    for (auto promise : r.rejections) JS_FreeValue(ctx, promise);
    JS_FreeValue(ctx, r.serverCommands);
    JS_FreeValue(ctx, r.events);
    JS_FreeValue(ctx, r.requireCache);
    JS_FreeValue(ctx, r.componentExports);
    JS_FreeContext(ctx);
    JS_FreeRuntime(r.rt);
}

void NNBJS_Init(void)
{
    if (s_initTried) return;
    s_initTried = 1;
    NNB_RegisterServerConsole();
    nnbjs_scan_autojs();
    for (int i = 0; i < s_scriptCount; ++i)
        nnbjs_create_context(s_scripts[i].path, s_scripts[i].grants, false, s_scripts[i].identity);
}

static void nnbjs_load_scripts(void)
{
    for (auto const &instance : s_realms)
    {
        auto &r = *instance;
        if (r.project || r.disabled) continue;
        if (r.files.allows(nnbjs::Server) && !nnbjs_is_server())
        {
            nnbjs_log("Skipping --server-js outside a multiplayer host");
            r.disabled = true;
            continue;
        }
        std::string source;
        if (!nnbjs_load_source(r.files, r.path, source))
        {
            nnbjs_log(("Could not load script " + r.path).c_str());
            r.disabled = true;
            continue;
        }
        ScriptCall scope(r);
        JSValue result = JS_Eval(r.ctx, source.c_str(), source.size(), r.path.c_str(), JS_EVAL_TYPE_MODULE);
        if (JS_IsException(result) || JS_PromiseState(r.ctx, result) == JS_PROMISE_REJECTED)
        {
            if (!JS_IsException(result)) JS_Throw(r.ctx, JS_PromiseResult(r.ctx, result));
            nnbjs_dump_error(r.ctx, "failed to load script");
        }
        else
            nnbjs_log(("loaded " + r.path + (r.files.allows(nnbjs::Server) ? " (server administration)" :
                r.files.grants ? " (local grants)" : " (sandbox)")).c_str());
        JS_FreeValue(r.ctx, result);
    }
    s_scriptsLoaded = 1;
    s_enabled = 1;
}

void NNBJS_BeginLevelAttachments(void)
{
    NNBJS_ClearAttachments();
    s_loadingLevel = true;
}

void NNBJS_EndLevelAttachments(void) { s_loadingLevel = false; }

static JSValue componentFunction(JSContext *ctx, JSValueConst module, const char *name)
{
    auto const fn = JS_GetPropertyStr(ctx, module, name);
    if (JS_IsFunction(ctx, fn))
        return fn;
    JS_FreeValue(ctx, fn);
    return JS_UNDEFINED;
}

void NNBJS_ActivateAttachment(const char *folder, const char *identity, const char *script,
                              const char *map, const char *kind, int index)
{
    auto const spriteIndex = strcmp(kind, "sprite") == 0 ? index : -1;
    if (spriteIndex >= 0 && s_deletedDuringLoad.count(spriteIndex))
    {
        nnbjs_game::log(("Component skipped for a sprite removed during map setup: " + std::to_string(index)).c_str());
        return;
    }
    if (!s_initTried) NNBJS_Init();
    auto const root = nnbjs::canonicalPath(folder);
    if (root.empty() || nnbjs::isReserved(root)) return;
    ScriptRealm *project = nullptr;
    for (auto const &r : s_realms)
        if (r->project && r->path == root) { project = r.get(); break; }
    if (!project) project = nnbjs_create_context(root, 0, true, identity ? identity : "");
    if (!project || project->disabled) return;
    // Components share one project realm for the level, never the realm
    // of a command-line script, even if they refer to the very same file.
    auto const path = project->files.resolve({}, script);
    if (path.empty()) { nnbjs_log("Refused project script outside its source tree"); return; }
    s_enabled = 1;
    auto ctx = project->ctx;
    ScriptCall scope(*project);
    auto const json = sjson_create_context(0, 0, nullptr);
    auto const quoted = sjson_stringify(json, sjson_mkstring(json, path.c_str()), nullptr);
    auto const body = std::string("export * as component from ") + quoted + ";";
    sjson_free_string(json, quoted);
    sjson_destroy_context(json);
    static unsigned sequence;
    auto const name = "<map-object-" + std::to_string(++sequence) + ">";
    auto const compiled = JS_Eval(ctx, body.c_str(), body.size(), name.c_str(), JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
    if (JS_IsException(compiled))
    {
        nnbjs_dump_error(ctx);
        return;
    }
    auto const module = static_cast<JSModuleDef *>(JS_VALUE_GET_PTR(compiled));
    auto const result = JS_EvalFunction(ctx, compiled);
    if (JS_IsException(result) || JS_PromiseState(ctx, result) == JS_PROMISE_REJECTED)
    {
        if (!JS_IsException(result))
            JS_Throw(ctx, JS_PromiseResult(ctx, result));
        nnbjs_dump_error(ctx);
        JS_FreeValue(ctx, result);
        return;
    }
    if (JS_PromiseState(ctx, result) != JS_PROMISE_FULFILLED)
    {
        nnbjs_game::log((std::string("Component module must initialize synchronously: ") + script).c_str());
        JS_FreeValue(ctx, result);
        return;
    }
    auto const exports = JS_GetModuleNamespace(ctx, module);
    JS_FreeValue(ctx, result);
    auto const component = JS_GetPropertyStr(ctx, exports, "component");
    JS_FreeValue(ctx, exports);

    ScriptComponent instance;
    instance.ctx = ctx;
    instance.sprite = spriteIndex;
    instance.context = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, instance.context, "kind", JS_NewString(ctx, kind));
    JS_SetPropertyStr(ctx, instance.context, "index", JS_NewInt32(ctx, index));
    JS_SetPropertyStr(ctx, instance.context, "map", JS_NewString(ctx, map));
    JS_SetPropertyStr(ctx, instance.context, "state", JS_NewObject(ctx));
    auto const attach = componentFunction(ctx, component, "onAttach");
    if (!JS_IsUndefined(attach))
    {
        auto const cleanup = JS_Call(ctx, attach, JS_UNDEFINED, 1, &instance.context);
        JS_FreeValue(ctx, attach);
        if (JS_IsException(cleanup))
        {
            nnbjs_dump_error(ctx);
            JS_FreeValue(ctx, instance.context);
            JS_FreeValue(ctx, component);
            return;
        }
        if (JS_IsFunction(ctx, cleanup))
            instance.dispose = cleanup;
        else
            JS_FreeValue(ctx, cleanup);
    }
    instance.update = componentFunction(ctx, component, "onUpdate");
    instance.fixedUpdate = componentFunction(ctx, component, "onFixedUpdate");
    instance.detach = componentFunction(ctx, component, "onDetach");
    JS_FreeValue(ctx, component);
    s_components.push_back(instance);
}

static void disposeComponent(ScriptComponent &instance)
{
    auto ctx = instance.ctx;
    ScriptCall scope(realm(ctx));
    auto call = [ctx](JSValueConst fn, int argc, JSValueConst *args) {
        if (realm(ctx).disabled || JS_IsUndefined(fn))
            return;
        auto const result = JS_Call(ctx, fn, JS_UNDEFINED, argc, args);
        if (JS_IsException(result))
            nnbjs_dump_error(ctx);
        JS_FreeValue(ctx, result);
    };
    call(instance.dispose, 0, nullptr);
    call(instance.detach, 1, &instance.context);
    for (auto const value : {instance.context, instance.update, instance.fixedUpdate, instance.detach, instance.dispose})
        JS_FreeValue(ctx, value);
}

void NNBJS_ClearAttachments(void)
{
    auto components = std::move(s_components);
    s_components.clear();
    for (auto it = components.rbegin(); it != components.rend(); ++it)
        disposeComponent(*it);
    s_deletedDuringLoad.clear();
    s_loadingLevel = false;
    s_lastComponentFrame = {};
    // Clearing a project also cancels all of its outstanding timers, event
    // listeners and module state, including on an editor playtest restart.
    for (auto it = s_realms.begin(); it != s_realms.end();)
    {
        if (!(*it)->project) { ++it; continue; }
        auto const events = std::move((*it)->conEvents);
        nnbjs_free_context(**it);
        it = s_realms.erase(it);
        for (auto const ev : events) nnbjs_update_con_flag(ev);
    }
}

void NNBJS_NotifySpriteDeleted(int spriteNum)
{
    if (s_loadingLevel)
        s_deletedDuringLoad.insert(spriteNum);
    for (auto &instance : s_components)
        if (instance.sprite == spriteNum)
            instance.removed = true;
}

static void updateComponents(JSValue ScriptComponent::*hook, double deltaSeconds)
{
    for (auto &instance : s_components)
    {
        auto &fn = instance.*hook;
        auto ctx = instance.ctx;
        if (instance.removed || realm(ctx).disabled || JS_IsUndefined(fn))
            continue;
        ScriptCall scope(realm(ctx));
        JSValueConst args[] = {instance.context, JS_NewFloat64(ctx, deltaSeconds)};
        auto const result = JS_Call(ctx, fn, JS_UNDEFINED, 2, args);
        if (JS_IsException(result))
        {
            nnbjs_dump_error(ctx);
            JS_FreeValue(ctx, fn);
            fn = JS_UNDEFINED;
        }
        JS_FreeValue(ctx, result);
    }
    auto const removed = std::remove_if(s_components.begin(), s_components.end(), [](ScriptComponent &instance) {
        if (!instance.removed) return false;
        disposeComponent(instance);
        return true;
    });
    s_components.erase(removed, s_components.end());
}

void NNBJS_RunFixedUpdate(double deltaSeconds)
{
    if (!s_components.empty() && !s_devtoolsPaused)
        updateComponents(&ScriptComponent::fixedUpdate, deltaSeconds);
}

void NNBJS_Shutdown(void)
{
    if (s_realms.empty()) return;
    NNBJS_FireSimple("shutdown");
    NNBJS_ClearAttachments();
#ifdef __APPLE__
    extern void NNBJS_CocoaDevtoolsShutdown(void);
    NNBJS_CocoaDevtoolsShutdown();
#endif
    NNBJS_DevtoolsShutdownWindow();
    for (auto &r : s_realms) nnbjs_free_context(*r);
    s_realms.clear();
    memset(g_nnbjsConEventListened, 0, sizeof(g_nnbjsConEventListened));
    s_enabled = s_scriptsLoaded = s_startPending = s_gameStartedPending = s_gameSessionActive = 0;
    s_scriptCommands.clear();
    s_observedMenuOpen = -1; s_observedMenuId = -1;
    s_serverCommandQueue.clear(); s_slotsObserved = false;
}

// ---- Player commands that reached the host, and who comes and goes --------

int NNBJS_IsServerCommandText(const char *text)
{
    return NNBJS_ServerCommandSyntax(text);
}

int NNBJS_QueueServerCommand(int player, const char *text)
{
    if (!nnbjs_is_server() || !NNBJS_IsServerCommandText(text) ||
        std::none_of(s_realms.begin(), s_realms.end(), [](auto const &r) {
            return !r->disabled && r->files.allows(nnbjs::Server);
        }))
        return 0;
    size_t const length = strlen(text);
    uint32_t const connection = nnbjs_player_connection(player);
    if (length > 120 || !connection || s_serverCommandQueue.size() >= 64)
        return 1;   // a command, but not one to run: drop it rather than show it
    s_serverCommandQueue.push_back({player, connection, std::string(text, length)});
    return 1;
}

static void nnbjs_run_queued_server_commands(void)
{
    if (!s_scriptsLoaded || s_serverCommandQueue.empty()) return;
    auto commands = std::move(s_serverCommandQueue);
    s_serverCommandQueue.clear();
    for (auto const &command : commands)
    {
        if (nnbjs_player_connection(command.player) != command.connection)
            continue;   // the player left meanwhile
        if (!NNBJS_RunServerCommand(command.player, command.connection, command.text.c_str()))
            nnbjs_send_private(command.player, command.connection, "Unknown server command.");
    }
}

static void nnbjs_fire_player(bool joined, int player, const char *name)
{
    if (!s_scriptsLoaded) return;
    for (auto const &r : s_realms)
    {
        if (r->disabled) continue;
        ScriptCall scope(*r);
        auto ctx = r->ctx;
        JSValue o = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, o, "player", JS_NewInt32(ctx, player));
        JS_SetPropertyStr(ctx, o, "name", JS_NewString(ctx, name ? name : ""));
        if (joined) nnbjs_bind_reply(ctx, o, player);
        JSValueConst args[1] = { o };
        nnbjs_fire(ctx, joined ? "playerJoined" : "playerLeft", 1, args);
        JS_FreeValue(ctx, o);
    }
}

// Looks at the player list once a frame: counts each slot's arrivals (the
// connection number when the game has none) and fires playerJoined and
// playerLeft. The players present when the scripts start are not announced.
static void nnbjs_observe_players(void)
{
    auto const *sv = nnbjs_services();
    if (!sv || !sv->playerCount || !sv->playerAt) return;
    bool present[NNBJS_MAX_SLOTS] = {};
    int const count = sv->playerCount();
    for (int i = 0; i < count; ++i)
    {
        int const slot = sv->playerAt(i);
        if ((unsigned)slot < NNBJS_MAX_SLOTS) present[slot] = true;
    }
    bool const announce = s_slotsObserved && s_scriptsLoaded;
    for (int slot = 0; slot < NNBJS_MAX_SLOTS; ++slot)
    {
        if (present[slot] == s_slotPresent[slot])
        {
            if (present[slot] && sv->playerName)
            {
                const char *name = sv->playerName(slot);
                if (name) s_slotName[slot] = name;
            }
            continue;
        }
        s_slotPresent[slot] = present[slot];
        if (present[slot])
        {
            ++s_slotGeneration[slot];
            const char *name = sv->playerName ? sv->playerName(slot) : nullptr;
            s_slotName[slot] = name ? name : "";
            if (announce) nnbjs_fire_player(true, slot, s_slotName[slot].c_str());
        }
        else if (announce)
            nnbjs_fire_player(false, slot, s_slotName[slot].c_str());
    }
    if (s_scriptsLoaded) s_slotsObserved = true;
}

void NNBJS_DispatchCommands(void)
{
    auto commands = std::move(s_scriptCommands);
    s_scriptCommands.clear();
    for (auto const &command : commands)
        OSD_Dispatch(command.c_str());
}

void NNBJS_RunFrame(int activeLevel)
{
    if (s_realms.empty())
    {
        if (s_initTried) return;
        NNBJS_Init();          // lazy: first frame is a safe point (game/engine are up)
        if (s_realms.empty()) return;   // no scripts, or init failed; NNBJS_Init set s_initTried so we won't retry
    }
    NNBJS_DevtoolsPump();
    if (s_startPending)
    {
        // A VS Code client installs source breakpoints before sending
        // configurationDone.  In -dbg/-dt mode, do not race that handshake:
        // top-level statements and one-shot `start` handlers must remain
        // breakable even on a slow editor/task startup.
        if (s_debugContext && !js_debugger_configuration_done(s_debugContext))
        {
            // With a debugger enabled, wait for VS Code once it has shown up;
            // if it never does (a plain --debug or --devtools launch), start
            // the scripts after a few seconds anyway.
            int const limit = s_debugClientSeen.load(std::memory_order_acquire) ? INT32_MAX : 300;
            if (s_startWaitFrames < limit) { ++s_startWaitFrames; return; }
        }
        s_startPending = 0;
        // Some hosts wait for a player before loading their scripts. Bind
        // session().players replies even during module initialization.
        nnbjs_observe_players();
        nnbjs_load_scripts();
        NNBJS_FireSimple("start");
        if (s_gameStartedPending)
        {
            s_gameStartedPending = 0;
            for (auto const &r : s_realms)
            {
                ScriptCall scope(*r);
                nnbjs_fire(r->ctx, "gameStarted", 0, nullptr);
            }
        }
    }
    // Network events remain live while the visual debugger is paused, just as
    // they do in Node while a debugger is attached.
    for (auto const &r : s_realms)
    {
        if (r->disabled || !r->files.allows(nnbjs::Network)) continue;
        ScriptCall scope(*r);
        nnbjs_dgram_poll(r->ctx);
        nnbjs_net_poll(r->ctx);
        nnbjs_fetch_drain(r->ctx);
    }
    if (!activeLevel || s_devtoolsPaused)
        s_lastComponentFrame = {};
    if (s_devtoolsPaused) return;
    nnbjs_observe_players();
    nnbjs_run_queued_server_commands();
    if (activeLevel && !s_components.empty())
    {
        auto const now = Clock::now();
        auto const dt = s_lastComponentFrame == Clock::time_point{} ? 0. :
            std::min(.25, std::chrono::duration<double>(now - s_lastComponentFrame).count());
        s_lastComponentFrame = now;
        updateComponents(&ScriptComponent::update, dt);
    }
    if (!s_genericMode)
    {
        int const menuOpen = nnbjs_game::menuOpen();
        if (s_observedMenuOpen >= 0 && s_observedMenuOpen != menuOpen)
            NNBJS_FireMenu(menuOpen ? "menuOpened" : "menuClosed", nnbjs_game::currentMenu(), s_observedMenuId);
        s_observedMenuOpen = menuOpen;
        s_observedMenuId = nnbjs_game::currentMenu();
    }
    for (auto const &r : s_realms)
    {
        if (r->disabled) continue;
        auto ctx = r->ctx;
        ScriptCall scope(*r);
        // Callbacks registered by a callback are for the next frame.
        std::vector<nnbjs_fs_callback_t> calls;
        calls.swap(r->fsCallbacks);
        for (auto &call : calls)
        {
            if (!r->disabled)
            {
                JSValue args[2];
                int argc = 0;
                if (call.existsStyle) args[argc++] = call.value;
                else
                {
                    args[argc++] = call.error ? call.value : JS_NULL;
                    if (!call.error) args[argc++] = call.value;
                }
                JSValue result = JS_Call(ctx, call.callback, JS_UNDEFINED, argc, args);
                if (JS_IsException(result)) nnbjs_dump_error(ctx, "uncaught exception in fs callback");
                JS_FreeValue(ctx, result);
            }
            JS_FreeValue(ctx, call.callback);
            JS_FreeValue(ctx, call.value);
        }
        if (r->frameEventListened) nnbjs_fire(ctx, "frame", 0, nullptr);
        if (!r->disabled) nnbjs_pump_timers(ctx);
        while (!r->disabled && JS_IsJobPending(r->rt))
        {
            JSContext *c = nullptr;
            int result = JS_ExecutePendingJob(r->rt, &c);
            if (result < 0) nnbjs_dump_error(c ? c : ctx, "promise job");
            if (result <= 0) break;
            if (nnbjs_interrupt(r->rt, r.get()))
            {
                JS_ThrowInternalError(ctx, "promise job time limit exceeded");
                nnbjs_dump_error(ctx);
                break;
            }
        }
        if (!r->disabled && !r->rejections.empty())
        {
            JS_Throw(ctx, JS_PromiseResult(ctx, r->rejections.front()));
            nnbjs_dump_error(ctx, "unhandled promise rejection");
        }
    }
}

void NNBJS_FireSimple(const char *event)
{
    if (event && !strcmp(event, "gameStarted"))
    {
        if (s_gameSessionActive) return;
        s_gameSessionActive = 1;
    }
    else if (event && !strcmp(event, "leftGame"))
        s_gameSessionActive = 0;
    if (s_realms.empty() || !s_scriptsLoaded)
    {
        if (event && !strcmp(event, "gameStarted")) s_gameStartedPending = 1;
        if (event && !strcmp(event, "leftGame")) s_gameStartedPending = 0;
        return;
    }
    for (auto const &r : s_realms)
    {
        ScriptCall scope(*r);
        nnbjs_fire(r->ctx, event, 0, nullptr);
    }
}

void NNBJS_FireMenu(const char *event, int menu, int previousMenu)
{
    for (auto const &r : s_realms)
    {
        if (r->disabled) continue;
        ScriptCall scope(*r);
        auto ctx = r->ctx;
        JSValue value = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, value, "menu", JS_NewInt32(ctx, menu));
        JS_SetPropertyStr(ctx, value, "previousMenu", previousMenu >= 0 ? JS_NewInt32(ctx, previousMenu) : JS_UNDEFINED);
        JSValueConst args[1] = { value };
        nnbjs_fire(ctx, event, 1, args);
        JS_FreeValue(ctx, value);
    }
}

void NNBJS_FireActor(const char *event, int spriteNum, int owner, int tile)
{
    for (auto const &r : s_realms)
    {
        if (r->disabled) continue;
        ScriptCall scope(*r);
        auto ctx = r->ctx;
        JSValue o = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, o, "sprite", JS_NewInt32(ctx, spriteNum));
        JS_SetPropertyStr(ctx, o, "owner",  JS_NewInt32(ctx, owner));
        JS_SetPropertyStr(ctx, o, "tile",   JS_NewInt32(ctx, tile));   // picnum, for filtering
        JSValueConst args[1] = { o };
        nnbjs_fire(ctx, event, 1, args);
        JS_FreeValue(ctx, o);
    }
}

void NNBJS_FireChat(const char *event, int playerNum, const char *text)
{
    for (auto const &r : s_realms)
    {
        if (r->disabled) continue;
        ScriptCall scope(*r);
        auto ctx = r->ctx;
        JSValue o = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, o, "player", JS_NewInt32(ctx, playerNum));
        JS_SetPropertyStr(ctx, o, "text",   JS_NewString(ctx, text ? text : ""));
        JSValueConst args[1] = { o };
        nnbjs_fire(ctx, event, 1, args);
        JS_FreeValue(ctx, o);
    }
}

int NNBJS_RunServerCommand(int player, uint32_t connection, const char *text)
{
    if (!nnbjs_is_server())
        return 0;

    auto const length = strcspn(text, " \t");
    auto const name = commandName(std::string(text, length).c_str());
    if (name.empty())
        return 0;
    for (auto const &r : s_realms)
    {
        if (r->disabled || !r->files.allows(nnbjs::Server)) continue;
        ScriptCall scope(*r);
        auto ctx = r->ctx;
        JSValue handler = JS_GetPropertyStr(ctx, r->serverCommands, name.c_str());
        if (!JS_IsFunction(ctx, handler))
        {
            JS_FreeValue(ctx, handler);
            continue;
        }

        char const *args = text + length;
        args += strspn(args, " \t");
        JSValue binding[] = {JS_NewInt32(ctx, player), JS_NewUint32(ctx, connection)};
        JSValue request = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, request, "player", binding[0]);
        JS_SetPropertyStr(ctx, request, "command", JS_NewString(ctx, name.c_str()));
        JS_SetPropertyStr(ctx, request, "args", JS_NewString(ctx, args));
        JS_SetPropertyStr(ctx, request, "reply", JS_NewCFunctionData(ctx, js_server_reply, 1, 0, 2, binding));
        JSValue result = JS_Call(ctx, handler, JS_UNDEFINED, 1, &request);
        if (JS_IsException(result))
            nnbjs_dump_error(ctx);
        else if (JS_IsString(result))
            js_server_reply(ctx, JS_UNDEFINED, 1, &result, 0, binding);
        JS_FreeValue(ctx, result);
        JS_FreeValue(ctx, request);
        JS_FreeValue(ctx, handler);
        return 1;
    }
    return 0;
}

void NNBJS_FireConEvent(int eventNum, int spriteNum, int playerNum, int dist)
{
    if ((unsigned)eventNum >= NNBJS_MAXCONEVENTS || !s_conEventListened[eventNum]) return;
    const char *name = nnbjs_game::eventName(eventNum);
    if (!name) return;
    for (auto const &r : s_realms)
    {
        if (r->disabled || !r->conEvents.count(eventNum)) continue;
        ScriptCall scope(*r);
        auto ctx = r->ctx;
        JSValue o = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, o, "sprite", JS_NewInt32(ctx, spriteNum));
        JS_SetPropertyStr(ctx, o, "player", JS_NewInt32(ctx, playerNum));
        JS_SetPropertyStr(ctx, o, "dist",   JS_NewInt32(ctx, dist));
        JSValueConst args[1] = { o };
        nnbjs_fire(ctx, name, 1, args);
        JS_FreeValue(ctx, o);
    }
}

// NNBJS_DrawHUD() and the nnbjs_game::* bindings are implemented in nnbjs_duke.cpp
// (they need the Duke game headers, which conflict with quickjs.h in one TU).

// Expose the HUD text store to the game-side draw code.
const nnbjs_text_t *NNBJS_TextSlots(unsigned entry, int *count)
{
    if (entry >= s_realms.size()) return nullptr;
    auto const &r = *s_realms[entry];
    *count = r.disabled ? 0 : NNBJS_MAX_TEXT;
    return r.text;
}

} // extern "C"
