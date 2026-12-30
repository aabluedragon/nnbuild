#include "baselayer.h"

#include "a.h"
#include "build.h"
#include "nnbskin.h"
#include "cache1d.h"
#include "communityapi.h"
#include "compat.h"
#include "osd.h"
#include "polymost.h"
#include "renderlayer.h"
#include "scancodes.h"
#include "../../glue/nnbdemofeed.h"

#ifdef __EMSCRIPTEN__
bool engineBrowserFrameDue(int maxFPS);         // sdlayer.cpp
void engineBrowserUncapped(void);               // sdlayer.cpp
double engineBrowserRefreshRate(void);          // sdlayer.cpp
#endif

#define MINICORO_IMPL
#define MCO_LOG initprintf
#define MCO_ASSERT Bassert
#define MCO_MALLOC Xmalloc
#define MCO_FREE Xfree

//#include "minicoro.h"

#define LIBASYNC_IMPLEMENTATION
#include "libasync_config.h"

// video
#ifdef _WIN32
#include "winbits.h"
extern "C"
{
    __declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 0x00000001;
    __declspec(dllexport) DWORD NvOptimusEnablement                = 0x00000001;
}
#endif // _WIN32

int32_t g_numdisplays = 1;
int32_t g_displayindex;
int32_t build_allowCustomPlayerSkins = 1;

// input
char    inputdevices = 0;

char    keystatus[NUMKEYS];
char    g_keyFIFO[KEYFIFOSIZ];
char    g_keyAsciiFIFO[KEYFIFOSIZ];
uint8_t g_keyFIFOpos;
uint8_t g_keyFIFOend;
uint8_t g_keyAsciiPos;
uint8_t g_keyAsciiEnd;
char    g_keyRemapTable[NUMKEYS];
char    g_keyNameTable[NUMKEYS][24];

char    g_controllerSupportFlags;

#ifdef __EMSCRIPTEN__
// The web build draws at most 240 frames a second unless the player picks
// another limit (VIDEO SETUP, FRAME RATE), and never more than the screen shows
// (engineBrowserFrameDue).
int32_t r_maxfps = 240;
#else
int32_t r_maxfps = -1;
#endif
uint64_t g_frameDelay;


//
// initprintf() -- prints a formatted string to the initialization window
//
int initprintf(const char *f, ...)
{
    size_t size = max(PRINTF_INITIAL_BUFFER_SIZE >> 1, nextPow2(Bstrlen(f)));
    char *buf = nullptr;
    int len;

    do
    {
        va_list va;
        buf = (char *)Xrealloc(buf, (size <<= 1));
        va_start(va, f);
        len = Bvsnprintf(buf, size, f, va);
        va_end(va);
    } while ((unsigned)len >= size);

    initputs(buf);
    Xfree(buf);

    return len;
}


//
// initputs() -- prints a string to the initialization window
//
void initputs(const char *buf)
{
    if (!startwin_isopen())
        return;

    // terrible hack... the start window relies on newlines, but we don't have them at the end of the buffer anymore
    int len = Bstrlen(buf);

    if (buf[len] == '\n')
        startwin_puts(buf);
    else
    {
        auto buf2 = (char *)Balloca(len+2);
        Bmemcpy(buf2, buf, len);
        buf2[len] = '\n';
        buf2[len+1] = '\0';
        startwin_puts(buf2);
    }
}


static int osdfunc_bucketlist(osdcmdptr_t UNUSED(parm))
{
    UNREFERENCED_CONST_PARAMETER(parm);
#ifdef SMMALLOC_STATS_SUPPORT
    LOG_F(INFO, "         --- BUCKET LIST ---");

    int const numBuckets = g_sm_heap->GetBucketsCount();
    uint32_t totalBytesUsed = 0;

    for (int i = 0; i < numBuckets; i++)
    {
        uint32_t const elementSize = g_sm_heap->GetBucketElementSize(i);

        LOG_F(INFO, "bucket #%u (%d blocks of %d bytes):", i, g_sm_heap->GetBucketElementsCount(i), elementSize);

        auto stats = g_sm_heap->GetBucketStats(i);

        uint32_t const cacheHitCount = (uint32_t)stats->cacheHitCount.load();
        uint32_t const hitCount      = (uint32_t)stats->hitCount.load();
        uint32_t const missCount     = (uint32_t)stats->missCount.load();
        uint32_t const freeCount     = (uint32_t)stats->freeCount.load();

        if (cacheHitCount)
            LOG_F(INFO, "%12s: %u", "cache hit", cacheHitCount);

        if (hitCount)
            LOG_F(INFO, "%12s: %u", "hit",       hitCount);

        if (missCount)
            LOG_F(INFO, "%12s: %s%u","miss", osd->draw.errorfmt, missCount);

        if (freeCount)
            LOG_F(INFO, "%12s: %u",  "freed",     freeCount);

        uint32_t const useCount        = cacheHitCount + hitCount + missCount - freeCount;
        uint32_t const bucketBytesUsed = useCount * elementSize;
        totalBytesUsed += bucketBytesUsed;
        LOG_F(INFO, "%12s: %u (%d bytes)", "in use", useCount, bucketBytesUsed);
    }

    LOG_F(INFO, "%d total bytes in use across %d buckets.", totalBytesUsed, numBuckets);
#else
    LOG_F(ERROR, "bucketlist: missing SMMALLOC_STATS_SUPPORT!");
#endif
    return OSDCMD_OK;
}

#ifdef USE_MIMALLOC
static int osdfunc_heapinfo(osdcmdptr_t UNUSED(parm))
{
    UNREFERENCED_CONST_PARAMETER(parm);
    mi_stats_print(NULL);
    return OSDCMD_OK;
}
#endif

void engineSetupAllocator(void)
{
    engineCreateAllocator();

#ifdef SMMALLOC_STATS_SUPPORT
    OSD_RegisterFunction("bucketlist", "bucketlist: list bucket statistics", osdfunc_bucketlist);
#endif
#ifdef USE_MIMALLOC
    OSD_RegisterFunction("heapinfo", "heapinfo: memory usage statistics", osdfunc_heapinfo);
#endif
}

const char*(*gameVerbosityCallback)(loguru::Verbosity verbosity) = nullptr;
void engineSetLogVerbosityCallback(const char* (*cb)(loguru::Verbosity)) { gameVerbosityCallback = cb; }

const char *engineVerbosityCallback(loguru::Verbosity verbosity)
{
    if (gameVerbosityCallback)
    {
        auto str = gameVerbosityCallback(verbosity);

        if (str != nullptr)
            return str;
    }

    char const *s[] = { nullptr, "ENG", "GFX", "GL", "ASS", "INPT", "NET", "PR", "MEM" };

    if ((unsigned)verbosity < ARRAY_SIZE(s))
        return s[verbosity];
    else if (verbosity == LOG_DEBUG)
        return "DBG";
    else return nullptr;
}

bool g_useLogCallback = true;
static bool serverConsoleOutput;

void engineLogCallback(void *user_data, const loguru::Message &message)
{
    // Dedicated hosts can be driven by a pair of pipes. Forward normal
    // output even when OSD_Printf has already written to the in-game log.
    // Keep diagnostics on stderr and leave tools' stdout protocols alone.
    if (serverConsoleOutput && message.verbosity >= loguru::Verbosity_INFO)
    {
        fprintf(stdout, "%s%s%s%s\n", message.preamble, message.indentation, message.prefix, message.message);
        fflush(stdout);
    }

    if (!g_useLogCallback)
        return;

    if (startwin_isopen())
        initputs(message.message);

    UNREFERENCED_PARAMETER(user_data);

    size_t len = osd->draw.errfmtlen;
    len += Bstrlen(message.preamble);
    len += Bstrlen(message.prefix);
    len += Bstrlen(message.message);

    auto buf = (char *)Balloca(len + 4);
    buf[0] = '\0';

    if (message.verbosity == loguru::Verbosity_WARNING && osd->draw.warnfmt)
        Bsnprintf(buf, len + 4, "%s%s%s\n", osd->draw.warnfmt, message.prefix, message.message);
    else if (message.verbosity <= loguru::Verbosity_ERROR && osd->draw.errorfmt)
        Bsnprintf(buf, len + 4, "%s%s%s\n", osd->draw.errorfmt,  message.prefix, message.message);
    else
        Bsnprintf(buf, len + 4, "%s%s\n", message.prefix, message.message);

    OSD_Puts(buf);
}

void engineSetupLogging(int &argc, char **argv, bool serverConsole)
{
    serverConsoleOutput = serverConsole;
    if (serverConsoleOutput)
        loguru::g_stderr_verbosity = loguru::Verbosity_WARNING;
    loguru::g_internal_verbosity = LOG_DEBUG;
    loguru::g_preamble_file   = false;
    //loguru::g_preamble_header = false;
    loguru::g_preamble_time   = false;
    loguru::g_preamble_date   = false;
    loguru::g_preamble_thread = false;
    loguru::set_thread_name("main");
    loguru::set_verbosity_to_name_callback(&engineVerbosityCallback);
    loguru::add_callback(CB_ENGINE, engineLogCallback, nullptr, LOG_ENGINE_MAX);
    loguru::set_fatal_handler([](const loguru::Message& UNUSED(message)){
        UNREFERENCED_CONST_PARAMETER(message);
#ifdef DEBUGGINGAIDS
        debug_break();
#endif
        app_crashhandler();
        Bexit(EXIT_FAILURE);
    });
    loguru::Options initopts;
    initopts.verbosity_flag = nullptr;
    initopts.signal_options.unsafe_signal_handler = false;
    loguru::init(argc, argv, initopts);
}

void engineSetLogFile(const char* fn, loguru::Verbosity verbosity /*= LOG_ENGINE_MAX*/, loguru::FileMode mode /*= loguru::Truncate*/)
{
    loguru::g_stderr_verbosity = serverConsoleOutput ? loguru::Verbosity_WARNING : verbosity;
    loguru::remove_callback(CB_ENGINE);
    loguru::add_callback(CB_ENGINE, engineLogCallback, nullptr, verbosity);
    loguru::add_file(fn, mode, verbosity);
}

void (*keypresscallback)(int32_t, int32_t);

void keySetCallback(void (*callback)(int32_t, int32_t)) { keypresscallback = callback; }

int32_t keyGetState(int32_t key) { return keystatus[g_keyRemapTable[key]]; }

// Menus sample Escape once per picture. A level load or a slow frame can
// put both edges in one event poll. Keep that tap visible to the menu
// without generating a second key press or delaying an explicit clear.
enum class EscapeState { Idle, Pressed, Tapped, Presented };
static EscapeState s_escape;

void keySetState(int32_t key, int32_t state)
{
    if (g_keyRemapTable[key] == sc_Escape)
        s_escape = state ? EscapeState::Pressed : EscapeState::Idle;

    keystatus[g_keyRemapTable[key]] = state;

    if (state)
    {
        g_keyFIFO[g_keyFIFOend] = g_keyRemapTable[key];
        g_keyFIFO[(g_keyFIFOend+1)&(KEYFIFOSIZ-1)] = state;
        g_keyFIFOend = ((g_keyFIFOend+2)&(KEYFIFOSIZ-1));
    }
}

void keyRelease(int32_t key)
{
    if (g_keyRemapTable[key] == sc_Escape && s_escape != EscapeState::Idle && keystatus[sc_Escape])
        s_escape = EscapeState::Tapped;
    else
        keySetState(key, 0);
}

// Some menus (PowerSlave) read the key just after presenting the frame.
// Clear the tap on the next poll, before accepting any more input.
void keyBeginPoll(void)
{
    if (s_escape == EscapeState::Presented)
    {
        keystatus[sc_Escape] = 0;
        s_escape = EscapeState::Idle;
    }
}

void keyEndFrame(void)
{
    if (s_escape == EscapeState::Tapped)
        s_escape = EscapeState::Presented;
    else if (s_escape == EscapeState::Pressed)
        s_escape = EscapeState::Idle;
}

char keyGetScan(void)
{
    if (g_keyFIFOpos == g_keyFIFOend)
        return 0;

    char const c    = g_keyFIFO[g_keyFIFOpos];
    g_keyFIFOpos = ((g_keyFIFOpos + 2) & (KEYFIFOSIZ - 1));

    return c;
}

void keyFlushScans(void)
{
    Bmemset(&g_keyFIFO,0,sizeof(g_keyFIFO));
    g_keyFIFOpos = g_keyFIFOend = 0;
}

//
// character-based input functions
//
char keyGetChar(void)
{
    if (g_keyAsciiPos == g_keyAsciiEnd)
        return 0;

    char const c    = g_keyAsciiFIFO[g_keyAsciiPos];
    g_keyAsciiPos = ((g_keyAsciiPos + 1) & (KEYFIFOSIZ - 1));

    return c;
}

void keyFlushChars(void)
{
    Bmemset(&g_keyAsciiFIFO,0,sizeof(g_keyAsciiFIFO));
    g_keyAsciiPos = g_keyAsciiEnd = 0;
}

const char *keyGetName(int32_t num) { return ((unsigned)num >= NUMKEYS) ? NULL : g_keyNameTable[num]; }

vec2_t  g_mousePos;
vec2_t  g_mouseAbs;
int32_t g_mouseBits;
int32_t g_mouseHeldBits;   // buttons held now: like g_mouseBits, but only press and release change it
int32_t g_mousePressedBits; // unsampled presses during captured gameplay
uint8_t g_mouseClickState;

bool g_mouseEnabled;
bool g_mouseGrabbed;
bool g_mouseInsideWindow   = 1;
bool g_mousePointerTouch;
int32_t (*g_mousePointerWanted)(void);
void (*g_saveSettings)(void);
bool g_mouseLockedToWindow = 1;

void (*g_mouseCallback)(int32_t, int32_t);
void mouseSetCallback(void(*callback)(int32_t, int32_t)) { g_mouseCallback = callback; }

void (*g_controllerHotplugCallback)(void);

// One release per gesture, even if an entire tap landed in one SDL poll.
// A menu may service the event queue several times between draws, or poll
// it during a draw. Keep the final coordinates until the game consumes them.
static struct
{
    bool pressed, released;
    vec2_t start, finish, startPixel, finishPixel;
} menuClick;

bool mouseMenuActive(void)
{
    return g_mousePointerWanted && g_mousePointerWanted();
}

void mouseMenuButton(int state)
{
    vec2_t point;
    if (state < 0 || !mouseMenuActive() || !mouseReadAbs(&point, &g_mouseAbs))
    {
        menuClick = {};
        g_mouseClickState = MOUSE_IDLE;
        return;
    }
    vec2_t const pixel = { scale(g_mouseAbs.x, xdim, max(1, xres)), scale(g_mouseAbs.y, ydim, max(1, yres)) };
    if (state)
    {
        menuClick = {true, false, point, {}, pixel, {}};
        g_mouseClickState = MOUSE_PRESSED;
    }
    else
    {
        menuClick.released = menuClick.pressed;
        menuClick.pressed = false;
        menuClick.finish = point;
        menuClick.finishPixel = pixel;
        g_mouseClickState = menuClick.released ? MOUSE_RELEASED : MOUSE_IDLE;
    }
}

bool mouseMenuClick(vec2_t *down, vec2_t *up)
{
    if (!menuClick.released) return false;
    menuClick.released = false;
    *down = menuClick.start;
    *up = menuClick.finish;
    return true;
}

bool mouseMenuClickPixels(vec2_t *down, vec2_t *up)
{
    if (!menuClick.released) return false;
    menuClick.released = false;
    *down = menuClick.startPixel;
    *up = menuClick.finishPixel;
    return true;
}

bool mouseMenuOrigin(vec2_t *down)
{
    if (!menuClick.pressed) return false;
    *down = menuClick.start;
    return true;
}

int32_t mouseAdvanceClickState(void)
{
    switch (g_mouseClickState)
    {
        case MOUSE_PRESSED: g_mouseClickState  = MOUSE_HELD; return 1;
        case MOUSE_RELEASED: g_mouseClickState = MOUSE_IDLE; return 1;
        case MOUSE_HELD: return 1;
    }
    return 0;
}

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
// The web page's touch controls: a finger dragged across the picture turns and
// aims as the mouse would.  A phone or tablet has no pointer to capture, so the
// mouse is never "grabbed" there and this comes in on its own way, read below
// whether or not the mouse is captured (platform/web/index.html, touch controls).
static vec2_t g_webLook;
extern "C" EMSCRIPTEN_KEEPALIVE void nnb_web_look(int dx, int dy)
{
    g_webLook.x += dx;
    g_webLook.y += dy;
}
// SDL's web backend scales even locked mouse motion by the canvas/CSS
// size ratio and rounds to whole pixels before the game sees it. A slow
// turn can lose several frames of input just by going fullscreen. Feed
// the same relative counts as on desktop, with the usual capture rules.
extern "C" EMSCRIPTEN_KEEPALIVE int nnb_web_mouse_move(int dx, int dy)
{
    if (!appactive || !g_mouseGrabbed || mouseMenuActive())
        return 0;
    mouseSetPointerTouch(false);
    g_mousePos.x += dx;
    g_mousePos.y += dy;
    return 1;
}
// The page asks whether a finger on the picture should be the mouse (a menu
// is up) or turn the view (the game is being played).
extern "C" EMSCRIPTEN_KEEPALIVE int nnb_web_pointer_wanted(void)
{
    return mouseMenuActive();
}
// The page's mouse events are a finger's (1) or a real mouse's (0). A touch
// screen never says the pointer came into the picture, so a finger brings it.
// The page is hidden or closed: the game writes its settings, which the page
// then keeps (a tab is closed, never quit, and the games write them on quitting).
extern "C" EMSCRIPTEN_KEEPALIVE void nnb_web_save_settings(void)
{
    if (g_saveSettings)
        g_saveSettings();
}
extern "C" EMSCRIPTEN_KEEPALIVE void nnb_web_pointer_touch(int touch)
{
    mouseSetPointerTouch(!!touch);
    if (touch)
        g_mouseInsideWindow = 1;
}
#endif

void mousePeekPos(int32_t *x, int32_t *y)
{
#ifdef __EMSCRIPTEN__
    vec2_t const look = g_webLook;
#else
    vec2_t const look = { 0, 0 };
#endif

    if (!g_mouseEnabled || !g_mouseGrabbed || !appactive)
    {
        *x = appactive ? look.x : 0;
        *y = appactive ? look.y : 0;
        return;
    }

    *x = g_mousePos.x + look.x;
    *y = g_mousePos.y + look.y;
}

void mouseReadPos(int32_t *x, int32_t *y)
{
    mousePeekPos(x, y);
#ifdef __EMSCRIPTEN__
    g_webLook.x = g_webLook.y = 0;
#endif
    if (g_mouseEnabled && g_mouseGrabbed && appactive)
        g_mousePos.x = g_mousePos.y = 0;
}

int32_t mouseReadAbs(vec2_t * const pResult, vec2_t const * const pInput)
{
    if (!g_mouseEnabled || !appactive || !g_mouseInsideWindow || (osd && osd->flags & OSD_CAPTURE))
        return 0;

    int32_t const xwidth = max(scale(240<<16, xdim, ydim), 320<<16);

    pResult->x = scale(pInput->x, xwidth, xres) - ((xwidth>>1) - (320<<15));
    pResult->y = scale(pInput->y, 200<<16, yres);

    pResult->y = divscale16(pResult->y - (200<<15), rotatesprite_yxaspect) + (200<<15) - rotatesprite_y_offset;

    return 1;
}

static bool mouseAcceptsButtons(void)
{
    return g_mouseEnabled && appactive && g_mouseInsideWindow && !(osd && (osd->flags & OSD_CAPTURE));
}

void mousePressButton(int32_t mask)
{
    // Both events of a quick tap can arrive between two input ticks.
    // Preserve the rising edge for exactly one gameplay sample. Menus
    // and drag controls still see the actual button state.
    bool const gameplay = !mouseMenuActive();
    if (g_mouseGrabbed && gameplay && mouseAcceptsButtons())
        g_mousePressedBits |= mask & ~g_mouseHeldBits;
    g_mouseBits |= mask;
    g_mouseHeldBits |= mask;
}

int32_t mouseReadButtons(void)
{
    // HUD and menu code can inspect the buttons between gameplay samples.
    // Observing a held button must not consume a queued gameplay press.
    return mouseAcceptsButtons() ? g_mouseBits : 0;
}

int32_t mouseReadControlButtons(void)
{
    int32_t const taps = g_mousePressedBits & ~g_mouseHeldBits;
    g_mousePressedBits = 0;
    return mouseAcceptsButtons() ? g_mouseBits | (g_mouseGrabbed ? taps : 0) : 0;
}

// The buttons held now (g_mouseHeldBits): what clearing a click leaves alone.
int32_t mouseReadHeldButtons(void)
{
    return mouseAcceptsButtons() ? g_mouseHeldBits : 0;
}

controllerinput_t joystick;

void joySetCallback(void (*callback)(int32_t, int32_t)) { joystick.pCallback = callback; }
void joyReadButtons(int32_t *pResult) { *pResult = appactive ? joystick.bits : 0; }
bool joyHasButton(int button) { return !!(joystick.validButtons & (1 << button)); }

void (*g_fileDropCallback)(char const *);
void (*g_fullscreenToggledCallback)(void);

#if defined __linux || defined EDUKE32_BSD || defined __APPLE__
# include <sys/mman.h>
#endif

#if !defined(NOASM) && !defined(GEKKO) && !defined(__ANDROID__)
#ifdef __cplusplus
extern "C" {
#endif
    extern intptr_t dep_begin, dep_end;
#ifdef __cplusplus
}
#endif
#endif

#if !defined(NOASM) && !defined(GEKKO) && !defined(__ANDROID__)
static int32_t nx_unprotect(intptr_t beg, intptr_t end, int prot)
{
# if defined _WIN32
#  define B_PROT_RW PAGE_READWRITE
#  define B_PROT_RX PAGE_EXECUTE_READ
#  define B_PROT_RWX PAGE_EXECUTE_READWRITE

    DWORD oldprot;

    if (!VirtualProtect((LPVOID) beg, (SIZE_T)end - (SIZE_T)beg, prot, &oldprot))
    {
        ABORT_F("VirtualProtect() error! Crashing in 3... 2... 1...");
        return 1;
    }
# elif defined __linux || defined EDUKE32_BSD || defined __APPLE__
#  define B_PROT_RW (PROT_READ|PROT_WRITE)
#  define B_PROT_RX (PROT_READ|PROT_EXEC)
#  define B_PROT_RWX (PROT_READ|PROT_WRITE|PROT_EXEC)

    int32_t pagesize;
    size_t dep_begin_page;
    pagesize = sysconf(_SC_PAGE_SIZE);
    if (pagesize == -1)
    {
        ABORT_F("Error getting system page size!");
        return 1;
    }
    dep_begin_page = ((size_t)beg) & ~(pagesize-1);
    if (mprotect((void *) dep_begin_page, (size_t)end - dep_begin_page, prot) < 0)
    {
        ABORT_F("mprotect() error %d! Crashing in 3... 2... 1...", errno);
        return 1;
    }
# else
#  error "Don't know how to unprotect the self-modifying assembly on this platform!"
# endif

    return 0;
}
#endif


// Calculate ylookup[] and call setvlinebpl()
void calc_ylookup(int32_t bpl, int32_t lastyidx)
{
    int32_t i, j=0;
    static int32_t ylookupsiz;

    Bassert(lastyidx <= MAXYDIM);

    lastyidx++;

    if (lastyidx > ylookupsiz)
    {
        Xaligned_free(ylookup);

        ylookup = (intptr_t *)Xaligned_alloc(16, lastyidx * sizeof(intptr_t));
        ylookupsiz = lastyidx;
    }

    for (i=0; i<=lastyidx-4; i+=4)
    {
        ylookup[i] = j;
        ylookup[i + 1] = j + bpl;
        ylookup[i + 2] = j + (bpl << 1);
        ylookup[i + 3] = j + (bpl * 3);
        j += (bpl << 2);
    }

    for (; i<lastyidx; i++)
    {
        ylookup[i] = j;
        j += bpl;
    }

    setvlinebpl(bpl);
}


void makeasmwriteable(void)
{
#if !defined(NOASM) && !defined(GEKKO) && !defined(__ANDROID__)
    nx_unprotect((intptr_t)&dep_begin, (intptr_t)&dep_end, B_PROT_RWX);
#endif
}

int32_t vsync=0;
int32_t r_finishbeforeswap=0;
int32_t r_glfinish=0;

struct glinfo_t glinfo =
{
    "Unknown",  // vendor
    "Unknown",  // renderer
    "0.0.0",    // version
    "",         // extensions

    1.0,        // max anisotropy
    64,         // max texture size
    0,          // structure filled
    0,          // supported extensions
};

// DEBUG OUTPUT
#ifdef USE_OPENGL
void PR_CALLBACK gl_debugOutputCallback(GLenum source,GLenum type,GLuint id,GLenum severity,GLsizei length,const GLchar *message,GLvoid *userParam)
{
    UNREFERENCED_PARAMETER(source);
    UNREFERENCED_PARAMETER(id);
    UNREFERENCED_PARAMETER(length);
    UNREFERENCED_PARAMETER(userParam);

    //char const *t;
    //switch (type)
    //{
    //    case GL_DEBUG_TYPE_ERROR_ARB: t = "ERROR"; break;
    //    case GL_DEBUG_TYPE_DEPRECATED_BEHAVIOR_ARB: t = "DEPRECATED"; break;
    //    case GL_DEBUG_TYPE_UNDEFINED_BEHAVIOR_ARB:  t = "UNDEFINED"; break;
    //    case GL_DEBUG_TYPE_PORTABILITY_ARB:  t = "PORTABILITY"; break;
    //    case GL_DEBUG_TYPE_PERFORMANCE_ARB: t = "PERFORMANCE"; break;
    //    case GL_DEBUG_TYPE_OTHER_ARB: t = "OTHER"; break;
    //    default: t = "unknown"; break;
    //}

    char const *s;
    switch (severity)
    {
        case GL_DEBUG_SEVERITY_HIGH_ARB: s = "high"; break;
        case GL_DEBUG_SEVERITY_MEDIUM_ARB: s = "medium"; break;
        default:
        case GL_DEBUG_SEVERITY_LOW_ARB: s = "low"; break;
    }
    VLOG_F(type == GL_DEBUG_TYPE_ERROR_ARB ? (int)loguru::Verbosity_ERROR : LOG_GL, "%s (%s severity)", message, s);
}

void fill_glinfo(void)
{
    glinfo.extensions = (const char *)glGetString(GL_EXTENSIONS);
    glinfo.renderer   = (const char *)glGetString(GL_RENDERER);
    glinfo.vendor     = (const char *)glGetString(GL_VENDOR);
    glinfo.version    = (const char *)glGetString(GL_VERSION);

#ifdef POLYMER
    if (!Bstrcmp(glinfo.vendor, "ATI Technologies Inc."))
    {
        pr_ati_fboworkaround = 1;
        VLOG_F(LOG_GFX, "Enabling ATI FBO color attachment workaround.");

        if (Bstrstr(glinfo.renderer, "Radeon X1"))
        {
            pr_ati_nodepthoffset = 1;
            VLOG_F(LOG_GFX, "Enabling ATI R520 polygon offset workaround.");
        }
# ifdef __APPLE__
        // See bug description at http://lists.apple.com/archives/mac-opengl/2005/Oct/msg00169.html
        if (!Bstrncmp(glinfo.renderer, "ATI Radeon 9600", 15))
        {
            pr_ati_textureformat_one = 1;
            VLOG_F(LOG_GFX, "Enabling ATI Radeon 9600 texture format workaround.");
        }
# endif
    }
#endif  // defined POLYMER

    // process the extensions string and flag stuff we recognize
    glinfo.depthtex = !!Bstrstr(glinfo.extensions, "GL_ARB_depth_texture");
    glinfo.fbos     = !!Bstrstr(glinfo.extensions, "GL_EXT_framebuffer_object") || !!Bstrstr(glinfo.extensions, "GL_OES_framebuffer_object");
    glinfo.shadow   = !!Bstrstr(glinfo.extensions, "GL_ARB_shadow");
    glinfo.texnpot  = !!Bstrstr(glinfo.extensions, "GL_ARB_texture_non_power_of_two") || !!Bstrstr(glinfo.extensions, "GL_OES_texture_npot");

    glinfo.bgra             = !!Bstrstr(glinfo.extensions, "GL_EXT_bgra");
    glinfo.bufferstorage    = !!Bstrstr(glinfo.extensions, "GL_ARB_buffer_storage");
    glinfo.debugoutput      = !!Bstrstr(glinfo.extensions, "GL_ARB_debug_output");
    glinfo.depthclamp       = !!Bstrstr(glinfo.extensions, "GL_ARB_depth_clamp") || !!Bstrstr(glinfo.extensions, "GL_EXT_depth_clamp");
    glinfo.glsl             = !!Bstrstr(glinfo.extensions, "GL_ARB_shader_objects");
    glinfo.multitex         = !!Bstrstr(glinfo.extensions, "GL_ARB_multitexture");
    glinfo.occlusionqueries = !!Bstrstr(glinfo.extensions, "GL_ARB_occlusion_query");
    glinfo.rect             = !!Bstrstr(glinfo.extensions, "GL_NV_texture_rectangle") || !!Bstrstr(glinfo.extensions, "GL_EXT_texture_rectangle");
    glinfo.reset_notification = (!!Bstrstr(glinfo.extensions, "GL_ARB_robustness") && glGetGraphicsResetStatus)
                             || (!!Bstrstr(glinfo.extensions, "GL_KHR_robustness") || glGetGraphicsResetStatusKHR);
    glinfo.samplerobjects   = !!Bstrstr(glinfo.extensions, "GL_ARB_sampler_objects");
    glinfo.sync             = !!Bstrstr(glinfo.extensions, "GL_ARB_sync");
    glinfo.texcompr         = !!Bstrstr(glinfo.extensions, "GL_ARB_texture_compression") && Bstrcmp(glinfo.vendor, "ATI Technologies Inc");
    glinfo.vsync            = !!Bstrstr(glinfo.extensions, "WGL_EXT_swap_control") || !!Bstrstr(glinfo.extensions, "GLX_EXT_swap_control");

#ifdef __EMSCRIPTEN__
    // WebGL 2 provides these as core features. Desktop BGRA uploads and
    // compressed texture readback are unavailable.
    glinfo.depthtex = glinfo.fbos = glinfo.texnpot = glinfo.glsl = glinfo.multitex = 1;
    glinfo.bgra = glinfo.texcompr = 0;
#endif

# ifdef DYNAMIC_GLEXT
    if (glinfo.texcompr && (!glCompressedTexImage2D || !glGetCompressedTexImage))
    {
        // lacking the necessary extensions to do this
        LOG_F(WARNING, "OpenGL driver lacks the necessary functions to use caching.");
        glinfo.texcompr = 0;
    }
# endif

#if defined EDUKE32_GLES
    // don't bother checking because ETC2 et al. are not listed in extensions anyway
    glinfo.texcompr = 1; // !!Bstrstr(glinfo.extensions, "GL_OES_compressed_ETC1_RGB8_texture");
#endif

    glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &glinfo.maxanisotropy);
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &glinfo.maxTextureSize);

    if (!glinfo.filled)
    {
#if !defined __APPLE__ && !defined NDEBUG
        if (glinfo.debugoutput)
        {
            glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS_ARB);

            if (glIsEnabled(GL_DEBUG_OUTPUT_SYNCHRONOUS_ARB))
            {
                buildgl_debugMessageCallback((GLDEBUGPROCARB)gl_debugOutputCallback, NULL);
                buildgl_debugMessageControl(GL_DONT_CARE, GL_DONT_CARE, GL_DONT_CARE, 0, NULL, GL_FALSE);

                buildgl_debugMessageControl(GL_DONT_CARE, GL_DONT_CARE, GL_DEBUG_SEVERITY_HIGH_ARB, 0, NULL, GL_TRUE);
                buildgl_debugMessageControl(GL_DONT_CARE, GL_DEBUG_TYPE_PERFORMANCE_ARB, GL_DONT_CARE, 0, NULL, GL_TRUE);
                buildgl_debugMessageControl(GL_DONT_CARE, GL_DEBUG_TYPE_ERROR_ARB, GL_DONT_CARE, 0, NULL, GL_TRUE);
                buildgl_debugMessageControl(GL_DONT_CARE, GL_DEBUG_TYPE_UNDEFINED_BEHAVIOR_ARB, GL_DONT_CARE, 0, NULL, GL_TRUE);
            }
        }

        if (glinfo.reset_notification)
        {
            GLint strategy;
            glGetIntegerv(GL_RESET_NOTIFICATION_STRATEGY, &strategy);
            if (strategy != GL_LOSE_CONTEXT_ON_RESET)
                glinfo.reset_notification = 0;
        }
#endif
        int32_t oldbpp = bpp;
        bpp = 32;
        osdcmd_glinfo(NULL);
        glinfo.filled = 1;
        bpp = oldbpp;
    }
}

// Used to register the game's / editor's osdcmd_vidmode() functions here.
int32_t (*baselayer_osdcmd_vidmode_func)(osdcmdptr_t parm);

static int osdfunc_setrendermode(osdcmdptr_t parm)
{
    static const char *const modes[] = {
#ifdef NOASM
        "software (C)",
#else
        "software (x86 ASM)",
#endif
        nullptr, nullptr, "Polymost", "Polymer (for great justice)"
    };

    if (parm->numparms != 1)
        return OSDCMD_SHOWHELP;

    int32_t m = Bstrtol(parm->parms[0], NULL, 10);

    if (m != REND_CLASSIC && m != REND_POLYMOST && m != REND_POLYMER)
        return OSDCMD_SHOWHELP;

    if (videoGetRenderMode() == m)
        return OSDCMD_OK;

    if ((m==REND_CLASSIC) != (bpp==8) && baselayer_osdcmd_vidmode_func)
    {
        // Mismatch between video mode and requested renderer, do auto switch.
        osdfuncparm_t parm;
        char arg[4];

        const char *ptrptr[1];
        ptrptr[0] = arg;

        Bmemset(&parm, 0, sizeof(parm));

        if (m==REND_CLASSIC)
            Bmemcpy(&arg, "8", 2);
        else
            Bmemcpy(&arg, "32", 3);

        // CAUTION: we assume that the osdcmd_vidmode function doesn't use any
        // other member!
        parm.numparms = 1;
        parm.parms = ptrptr;

        baselayer_osdcmd_vidmode_func(&parm);
    }

    videoSetRenderMode(m);
    VLOG_F(LOG_GFX, "Rendering method changed to %s.", modes[videoGetRenderMode()]);

    return OSDCMD_OK;
}

#ifdef DEBUGGINGAIDS
static int osdcmd_hicsetpalettetint(osdcmdptr_t parm)
{
    int32_t parms[8];

    if (parm->numparms < 1 || (int32_t)ARRAY_SIZE(parms) < parm->numparms) return OSDCMD_SHOWHELP;

    size_t i;
    for (i = 0; (int32_t)i < parm->numparms; ++i)
        parms[i] = Batol(parm->parms[i]);
    for (; i < ARRAY_SIZE(parms); ++i)
        parms[i] = 0;

    // order is intentional
    hicsetpalettetint(parms[0],parms[1],parms[2],parms[3],parms[5],parms[6],parms[7],parms[4]);

    return OSDCMD_OK;
}
#endif

int osdcmd_glinfo(osdcmdptr_t UNUSED(parm))
{
    UNREFERENCED_CONST_PARAMETER(parm);

    VLOG_F(LOG_GFX, "OpenGL driver: %s %s", glinfo.renderer, glinfo.version);

    if (GLVersion.major)
        VLOG_F(LOG_GFX, "OpenGL context: version %d.%d", GLVersion.major, GLVersion.minor);

    if (!glinfo.filled)
        return OSDCMD_OK;

    constexpr char const *s[] = { "supported", "not supported" };

#define SUPPORTED(x) (s[!x])

    LOG_F(INFO, " BGRA textures:           %s", SUPPORTED(glinfo.bgra));
    LOG_F(INFO, " Buffer storage:          %s", SUPPORTED(glinfo.bufferstorage));
    LOG_F(INFO, " Debug output:            %s", SUPPORTED(glinfo.debugoutput));
    LOG_F(INFO, " Depth textures:          %s", SUPPORTED(glinfo.depthtex));
    LOG_F(INFO, " Frame buffer objects:    %s", SUPPORTED(glinfo.fbos));
    LOG_F(INFO, " GLSL:                    %s", SUPPORTED(glinfo.glsl));
    LOG_F(INFO, " Maximum anisotropy:      %.1f%s", glinfo.maxanisotropy, glinfo.maxanisotropy > 1.0 ? "" : " (no anisotropic filtering)");
    LOG_F(INFO, " Maximum texture size:    %dpx", glinfo.maxTextureSize);
    LOG_F(INFO, " Multi-texturing:         %s", SUPPORTED(glinfo.multitex));
    LOG_F(INFO, " Non-power-of-2 textures: %s", SUPPORTED(glinfo.texnpot));
    LOG_F(INFO, " Occlusion queries:       %s", SUPPORTED(glinfo.occlusionqueries));
    LOG_F(INFO, " Rectangle textures:      %s", SUPPORTED(glinfo.rect));
    LOG_F(INFO, " Reset notifications:     %s", SUPPORTED(glinfo.reset_notification));
    LOG_F(INFO, " Sampler objects:         %s", SUPPORTED(glinfo.samplerobjects));
    LOG_F(INFO, " Shadow textures:         %s", SUPPORTED(glinfo.shadow));
    LOG_F(INFO, " Sync:                    %s", SUPPORTED(glinfo.sync));
    LOG_F(INFO, " Texture compression:     %s", SUPPORTED(glinfo.texcompr));

#undef SUPPORTED

    LOG_F(INFO, " Extensions:\n%s", glinfo.extensions);

    return OSDCMD_OK;
}
#endif

static int osdcmd_displayindex(osdcmdptr_t parm)
{
    int d = 0;

    if (parm->numparms != 1 || (unsigned)(d = Bstrtol(parm->parms[0], NULL, 10)) >= (unsigned)g_numdisplays)
    {
        LOG_F(INFO, "r_displayindex: change video display.");
        LOG_F(INFO, "Detected displays:");

        for (d = 0; d < g_numdisplays; d++)
            LOG_F(INFO, " %s", videoGetDisplayName(d));

        return OSDCMD_OK;
    }

    LOG_F(INFO, "%s %d", parm->name, d);
    r_displayindex = d;
    OSD_Dispatch("restartvid");   // (the running game's own: osd.cpp)

    return OSDCMD_OK;
}

static int osdcmd_cvar_set_baselayer(osdcmdptr_t parm)
{
    int32_t r = osdcmd_cvar_set(parm);

    if (r != OSDCMD_OK) return r;

    if (!Bstrcasecmp(parm->name, "vid_gamma") || !Bstrcasecmp(parm->name, "vid_contrast") || !Bstrcasecmp(parm->name, "vid_saturation"))
    {
        videoSetPalette(GAMMA_CALC,0,0);
        return r;
    }
    else if (!Bstrcasecmp(parm->name, "r_maxfps"))
    {
        if (r_maxfps > 0) r_maxfps = clamp(r_maxfps, 30, 1000);
        g_frameDelay = calcFrameDelay(r_maxfps);
    }
    return r;
}

int32_t baselayer_init(void)
{
#ifdef _WIN32
// on Windows, don't save the "r_screenaspect" cvar because the physical screen size is
// determined at startup
# define SCREENASPECT_CVAR_TYPE (CVAR_UINT|CVAR_NOSAVE)
#else
# define SCREENASPECT_CVAR_TYPE (CVAR_UINT)
#endif
    static osdcvardata_t cvars_engine[] =
    {
        { "lz4compressionlevel","adjust LZ4 compression level used for savegames",(void *) &lz4CompressionLevel, CVAR_INT, 1, 32 },
        { "r_borderless", "borderless windowed mode: 0: never  1: always  2: if resolution matches desktop", (void *) &r_borderless, CVAR_INT|CVAR_RESTARTVID, 0, 2 },
        { "r_pillarbox", "pillarbox: a 4:3 picture with black bars beside it on a wider screen", (void *) &r_pillarbox, CVAR_BOOL|CVAR_RESTARTVID, 0, 1 },
        { "r_usenewaspect","enable/disable new screen aspect ratio determination code",(void *) &r_usenewaspect, CVAR_BOOL, 0, 1 },
        { "r_screenaspect","if using r_usenewaspect and in fullscreen, screen aspect ratio in the form XXYY, e.g. 1609 for 16:9",
          (void *) &r_screenxy, SCREENASPECT_CVAR_TYPE, 0, 9999 },
        { "r_fpgrouscan","use floating-point numbers for slope rendering",(void *) &r_fpgrouscan, CVAR_BOOL, 0, 1 },
        { "r_hightile","enable/disable hightile texture rendering",(void *) &usehightile, CVAR_BOOL, 0, 1 },
        { "r_maxspritesonscreen","maximum number of sprites to draw per frame",(void *) &maxspritesonscreen, CVAR_INT, 0, MAXSPRITESONSCREEN },
        { "r_novoxmips","turn off/on the use of mipmaps when rendering 8-bit voxels",(void *) &novoxmips, CVAR_BOOL, 0, 1 },
        { "r_rotatespriteinterp", "interpolate repeated rotatesprite calls", (void *)&r_rotatespriteinterp, CVAR_BOOL, 0, 1 },
        { "cl_customskin", "Player ART pack or builtin:enemy (listskins shows available names, default restores native art)",
          nnb_customSkin, CVAR_STRING, 0, sizeof(nnb_customSkin) - 1 },
        { "cl_oneliners", "Play player quips and taunts when the skin allows them",
          &nnb_playerOneLiners, CVAR_BOOL, 0, 1 },
        { "sv_allow_custom_skins", "allow custom player skins in multiplayer (dedicated server: 0 disables, 1 allows)",
          (void *)&build_allowCustomPlayerSkins, CVAR_BOOL, 0, 1 },
        { "r_voxels","enable/disable automatic sprite->voxel rendering",(void *) &usevoxels, CVAR_BOOL, 0, 1 },
        { "r_maxfps", "limit the frame rate", (void *)&r_maxfps, CVAR_INT | CVAR_FUNCPTR, -2, 1000 },
#ifdef YAX_ENABLE
        { "r_tror_nomaskpass", "enable/disable additional pass in TROR software rendering", (void *)&r_tror_nomaskpass, CVAR_BOOL, 0, 1 },
#endif
        { "vid_gamma","gamma/brightness correction",(void *) &g_videoGamma, CVAR_FLOAT|CVAR_FUNCPTR, (int)floor(MIN_GAMMA), (int)ceil(MAX_GAMMA) },
        { "vid_contrast","contrast correction",(void *) &g_videoContrast, CVAR_FLOAT|CVAR_FUNCPTR, (int)floor(MIN_CONTRAST), (int)ceil(MAX_CONTRAST) },
        { "vid_saturation","saturation correction",(void *) &g_videoSaturation, CVAR_FLOAT|CVAR_FUNCPTR, (int)floor(MIN_SATURATION), (int)ceil(MAX_SATURATION) },
        { "screenshot_dir", "Screenshot save path",  (void*)screenshot_dir, CVAR_STRING, 0, sizeof(screenshot_dir) - 1 },
#ifdef DEBUGGINGAIDS
        { "debug1","debug counter",(void *) &debug1, CVAR_FLOAT, -100000, 100000 },
        { "debug2","debug counter",(void *) &debug2, CVAR_FLOAT, -100000, 100000 },
#endif
#ifdef DEBUG_MASK_DRAWING
        { "debug_maskdrawmode", "Show mask draw orders", (void *)&g_maskDrawMode, CVAR_BOOL, 0, 1 },
#endif
    };

    NNB_RegisterSkinCommands();

    for (auto & i : cvars_engine)
        OSD_RegisterCvar(&i, (i.flags & CVAR_FUNCPTR) ? osdcmd_cvar_set_baselayer : osdcmd_cvar_set);

    static osdcvardata_t displayindex = { "r_displayindex","index of output display",(void*)&r_displayindex, CVAR_INT | CVAR_FUNCPTR, 0, 8 };
    OSD_RegisterCvar(&displayindex, osdcmd_displayindex);

#ifdef USE_OPENGL
    OSD_RegisterFunction("setrendermode","setrendermode <number>: sets the engine's rendering mode.\n"
                         "Mode numbers are:\n"
                         "   0 - Classic Build software\n"
                         "   3 - Polygonal OpenGL\n"
#ifdef POLYMER
                         "   4 - Great justice renderer (Polymer)\n"
#endif
                         ,
                         osdfunc_setrendermode);

# ifdef DEBUGGINGAIDS
    OSD_RegisterFunction("hicsetpalettetint","hicsetpalettetint: sets palette tinting values",osdcmd_hicsetpalettetint);
# endif

    OSD_RegisterFunction("glinfo","glinfo: shows OpenGL information about the current OpenGL mode",osdcmd_glinfo);

    polymost_initosdfuncs();
#endif

    for (native_t i = 0; i < NUMKEYS; i++)
        if (g_keyRemapTable[i] == 0)
            g_keyRemapTable[i] = i;

    NNB_DemoCommands();

    return 0;
}

void maybe_redirect_outputs(void)
{
#if !defined(__EMSCRIPTEN__) && !(defined __APPLE__ && defined __BIG_ENDIAN__)
    char *argp;

    // pipe standard outputs to files
    if ((argp = Bgetenv("EDUKE32_LOGSTDOUT")) == NULL || Bstrcasecmp(argp, "TRUE"))
        return;

    FILE *fp = freopen("stdout.txt", "w", stdout);

    if (!fp)
        fp = fopen("stdout.txt", "w");

    if (fp)
    {
        setvbuf(fp, 0, _IONBF, 0);
        *stdout = *fp;
        *stderr = *fp;
    }
#endif
}

int engineFPSLimit(bool const throttle)
{
    if (r_maxfps == -2)
        return true;

#ifdef __EMSCRIPTEN__
    // The web build, with the default setting: a frame each time the browser
    // is about to show one, as many as the screen shows (sdlayer.cpp). The
    // browser's measure of the refresh rate also stands in for the one the
    // system would give, which a browser does not tell.
    {
        double const rate = engineBrowserRefreshRate();
        if (rate > 0)
            refreshfreq = rate;
    }
    if (r_maxfps != 0)
        return engineBrowserFrameDue(r_maxfps);
    engineBrowserUncapped();
    return true;
#else
    static uint64_t lastFrameTicks;
    static uint64_t lastDelay;

    g_frameDelay = calcFrameDelay(!throttle || ((unsigned)(r_maxfps-1) < (unsigned)refreshfreq) ? r_maxfps : -1);

    uint64_t const frameTicks = timerGetNanoTicks();
    if (g_frameDelay != lastDelay || frameTicks < lastFrameTicks)
        lastFrameTicks = frameTicks, lastDelay = g_frameDelay;

    uint64_t const elapsed = frameTicks - lastFrameTicks;
    if (elapsed >= g_frameDelay)
    {
        // Keep the cadence, skipping any missed deadlines in one step.
        lastFrameTicks = g_frameDelay ? frameTicks - elapsed % g_frameDelay : frameTicks;
        return true;
    }

    // Busy polling a capped client consumes a core while the host and the
    // renderer need it. Poll again after at most one requested millisecond,
    // leaving the last two milliseconds for input, packets and drawing.
    if (!g_forceHeadless && g_frameDelay - elapsed > timerGetNanoTickRate() / 500)
        idle(1);
    return false;
#endif
}
