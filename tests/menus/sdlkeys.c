/* Feeds scripted key presses to an SDL2 program, for tests on a machine with
 * no display to give it (SDL_VIDEODRIVER=dummy).
 *
 *   gcc -shared -fPIC -o sdlkeys.so sdlkeys.c $(sdl2-config --cflags) -lSDL2 -lpthread
 *   NNB_KEYS="s4 key:Down key:Enter type:127.0.0.1:1337 key:F12" LD_PRELOAD=./sdlkeys.so program ...
 *
 * run.sh does both. Load it into the game only: a wrapper such as "timeout"
 * that gets it too takes the script for itself.
 *
 * Steps, separated by spaces:
 *   s<seconds>     wait (may be fractional)
 *   key:<Name>     press and release: Enter Escape Pause Up Down Left Right Backspace Home End Delete
 *                  Space F1 to F12 LCtrl RCtrl LShift Backslash Tab Grave (the
 *                  console key) Comma Period, or a letter or digit; Mouse1 is
 *                  the left mouse button (every game's Fire since NNBuild 1.0.33,
 *                  which leaves both Ctrl keys free)
 *   hold:<Name>:<seconds>   the same key held down for a while (to walk, to fire)
 *   down:<Name>    press a key and keep it down (until up:<Name>), for
 *   up:<Name>      example to take a screenshot (key:F12) while it is held
 *   mouse:<x>:<seconds>   the mouse moved sideways, <x> counts a second,
 *                         delivered at NNB_TEST_MOUSE_HZ (default 250 Hz)
 *   wheel:up, wheel:down  one vertical wheel detent
 *   drop:<path>           a file dropped on the game window
 *   pointer:<x>:<y>:<action> move, down or up at window coordinates
 *   waitview              wait for the first NNB_VIEWTRACE write, or the
 *                         other player's trace given by NNB_TEST_WAITVIEW
 *   type:<text>    letters, digits and . : [ ] - _ ! (a space: key:Space)
 * With NNB_KEYLOG=<file> the time of each key press and release and of each
 * mouse movement is written there (tests/sw/prediction.sh).
 * The script is taken once: a program that starts itself again does not get
 * it a second time.
 */
#define _GNU_SOURCE
#include <SDL.h>
#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static char *script;
static FILE *keylog;
static int log_motion;
static int mouse_hz = 250;

/* NNB_KEYLOG=<file>: each key pressed or let go and each start and end of a
   mouse movement, with the time (CLOCK_MONOTONIC, milliseconds):
   "K <ms> down|up <scancode>", "M <ms> start|stop <x a second>".
   NNB_LOG_MOTION adds "D <ms> motion <relative x>" after each event. */
static void logkey(const char *what, const char *how, int code)
{
    if (!keylog)
        return;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    fprintf(keylog, "%s %.3f %s %d\n", what, ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6, how, code);
    fflush(keylog);
}

/* One key, down for `seconds`, then up. */
static void shift_key(int down)
{
    /* A game that reads the keyboard itself (Blood's chat) looks at the
       shift key's own state, not at the modifier of the key event. */
    SDL_Event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = down ? SDL_KEYDOWN : SDL_KEYUP;
    ev.key.state = down ? SDL_PRESSED : SDL_RELEASED;
    ev.key.keysym.scancode = SDL_SCANCODE_LSHIFT;
    ev.key.keysym.sym = SDLK_LSHIFT;
    ev.key.keysym.mod = down ? KMOD_LSHIFT : KMOD_NONE;
    SDL_PushEvent(&ev);
    usleep(40000);
}

/* The left mouse button, named Mouse1, taken for a key by the steps. */
#define MOUSE1_SC ((SDL_Scancode)(SDL_NUM_SCANCODES + 1))
static void push_button(int down)
{
    SDL_Event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = down ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP;
    ev.button.button = SDL_BUTTON_LEFT;
    ev.button.state = down ? SDL_PRESSED : SDL_RELEASED;
    ev.button.clicks = 1;
    logkey("K", down ? "down" : "up", MOUSE1_SC);
    SDL_PushEvent(&ev);
}

static void hold_key(SDL_Scancode sc, SDL_Keycode sym, int shift, const char *text, double seconds)
{
    SDL_Event ev;
    if (sc == MOUSE1_SC) {
        push_button(1);
        usleep((useconds_t)(seconds * 1e6));
        push_button(0);
        usleep(130000);
        return;
    }
    if (shift)
        shift_key(1);
    memset(&ev, 0, sizeof(ev));
    ev.type = SDL_KEYDOWN;
    ev.key.state = SDL_PRESSED;
    ev.key.keysym.scancode = sc;
    ev.key.keysym.sym = sym;
    ev.key.keysym.mod = shift ? KMOD_LSHIFT : KMOD_NONE;
    logkey("K", "down", sc);
    SDL_PushEvent(&ev);

    if (text && SDL_IsTextInputActive()) {
        SDL_Event t;
        memset(&t, 0, sizeof(t));
        t.type = SDL_TEXTINPUT;
        strncpy(t.text.text, text, sizeof(t.text.text) - 1);
        SDL_PushEvent(&t);
    }

    usleep((useconds_t)(seconds * 1e6));
    ev.type = SDL_KEYUP;
    ev.key.state = SDL_RELEASED;
    logkey("K", "up", sc);
    SDL_PushEvent(&ev);
    if (shift) {
        usleep(40000);
        shift_key(0);
    }
    usleep(130000);
}

static void push_key(SDL_Scancode sc, SDL_Keycode sym, int shift, const char *text)
{
    hold_key(sc, sym, shift, text, 0.12);
}

/* A key by its name in a script: one of the names below, or a letter or digit. */
static int named_key(const char *name, SDL_Scancode *sc, SDL_Keycode *sym)
{
    static const struct { const char *name; SDL_Scancode sc; SDL_Keycode sym; } keys[] = {
        { "Enter", SDL_SCANCODE_RETURN, SDLK_RETURN }, { "Escape", SDL_SCANCODE_ESCAPE, SDLK_ESCAPE },
        { "Up", SDL_SCANCODE_UP, SDLK_UP }, { "Down", SDL_SCANCODE_DOWN, SDLK_DOWN },
        { "Left", SDL_SCANCODE_LEFT, SDLK_LEFT }, { "Right", SDL_SCANCODE_RIGHT, SDLK_RIGHT },
        { "Backspace", SDL_SCANCODE_BACKSPACE, SDLK_BACKSPACE }, { "Space", SDL_SCANCODE_SPACE, SDLK_SPACE },
        { "Home", SDL_SCANCODE_HOME, SDLK_HOME }, { "End", SDL_SCANCODE_END, SDLK_END },
        { "Delete", SDL_SCANCODE_DELETE, SDLK_DELETE },
        { "F12", SDL_SCANCODE_F12, SDLK_F12 }, { "LCtrl", SDL_SCANCODE_LCTRL, SDLK_LCTRL },
        { "RCtrl", SDL_SCANCODE_RCTRL, SDLK_RCTRL }, { "LShift", SDL_SCANCODE_LSHIFT, SDLK_LSHIFT },
        { "Backslash", SDL_SCANCODE_BACKSLASH, SDLK_BACKSLASH }, { "Tab", SDL_SCANCODE_TAB, SDLK_TAB },
        { "Grave", SDL_SCANCODE_GRAVE, SDLK_BACKQUOTE }, { "Pause", SDL_SCANCODE_PAUSE, SDLK_PAUSE },
        { "Comma", SDL_SCANCODE_COMMA, SDLK_COMMA }, { "Period", SDL_SCANCODE_PERIOD, SDLK_PERIOD },
    };
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++)
        if (!strcmp(name, keys[i].name)) { *sc = keys[i].sc; *sym = keys[i].sym; return 1; }
    if (!strcmp(name, "Mouse1")) { *sc = MOUSE1_SC; *sym = SDLK_UNKNOWN; return 1; }
    /* F1 to F12 */
    if (name[0] == 'F' && name[1] >= '1' && name[1] <= '9') {
        int n = atoi(name + 1);
        if (n >= 1 && n <= 12) {
            *sc = (SDL_Scancode)(SDL_SCANCODE_F1 + (n - 1));
            *sym = SDL_SCANCODE_TO_KEYCODE(*sc);
            return 1;
        }
    }
    if (name[0] && !name[1]) {
        char c = name[0];
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        if (c >= 'a' && c <= 'z') { *sc = (SDL_Scancode)(SDL_SCANCODE_A + (c - 'a')); *sym = c; return 1; }
        if (c >= '1' && c <= '9') { *sc = (SDL_Scancode)(SDL_SCANCODE_1 + (c - '1')); *sym = c; return 1; }
        if (c == '0') { *sc = SDL_SCANCODE_0; *sym = c; return 1; }
    }
    return 0;
}

static void type_char(char c)
{
    char text[2] = { c, 0 };
    if (c >= '1' && c <= '9') push_key(SDL_SCANCODE_1 + (c - '1'), c, 0, text);
    else if (c == '0') push_key(SDL_SCANCODE_0, c, 0, text);
    else if (c >= 'a' && c <= 'z') push_key(SDL_SCANCODE_A + (c - 'a'), c, 0, text);
    else if (c >= 'A' && c <= 'Z') push_key(SDL_SCANCODE_A + (c - 'A'), c - 'A' + 'a', 1, text);
    else if (c == '.') push_key(SDL_SCANCODE_PERIOD, '.', 0, text);
    else if (c == ':') push_key(SDL_SCANCODE_SEMICOLON, ';', 1, text);
    else if (c == '[') push_key(SDL_SCANCODE_LEFTBRACKET, '[', 0, text);
    else if (c == ']') push_key(SDL_SCANCODE_RIGHTBRACKET, ']', 0, text);
    else if (c == '-') push_key(SDL_SCANCODE_MINUS, '-', 0, text);
    else if (c == '_') push_key(SDL_SCANCODE_MINUS, '-', 1, text);
    else if (c == '!') push_key(SDL_SCANCODE_1, '1', 1, text);
}

static void *run(void *unused)
{
    (void)unused;
    for (char *save = NULL, *step = strtok_r(script, " ", &save); step; step = strtok_r(NULL, " ", &save)) {
        if (step[0] == 's' && (step[1] == '.' || (step[1] >= '0' && step[1] <= '9')))
            usleep((useconds_t)(atof(step + 1) * 1e6));
        else if (!strcmp(step, "waitview")) {
            const char *path = getenv("NNB_TEST_WAITVIEW");
            if (!path) path = getenv("NNB_VIEWTRACE");
            while (path && access(path, F_OK) != 0)
                usleep(10000);
        }
        else if (!strncmp(step, "drop:", 5)) {
            SDL_Event e = {0};
            e.type = SDL_DROPFILE;
            e.drop.file = SDL_strdup(step + 5);
            if (SDL_PushEvent(&e) != 1) SDL_free(e.drop.file);
        }
        else if (!strncmp(step, "pointer:", 8)) {
            int x, y;
            char action[8];
            if (sscanf(step + 8, "%d:%d:%7s", &x, &y, action) != 3) continue;
            SDL_Event e = {0};
            e.type = SDL_MOUSEMOTION;
            e.motion.x = x;
            e.motion.y = y;
            SDL_PushEvent(&e);
            if (!strcmp(action, "move")) continue;
            memset(&e, 0, sizeof(e));
            int down = !strcmp(action, "down");
            e.type = down ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP;
            e.button.x = x;
            e.button.y = y;
            e.button.button = SDL_BUTTON_LEFT;
            e.button.state = down ? SDL_PRESSED : SDL_RELEASED;
            SDL_PushEvent(&e);
        }
        else if (!strncmp(step, "type:", 5))
            for (const char *p = step + 5; *p; p++) type_char(*p);
        else if (!strncmp(step, "key:", 4)) {
            SDL_Scancode sc; SDL_Keycode sym;
            if (named_key(step + 4, &sc, &sym))
                push_key(sc, sym, 0, !strcmp(step + 4, "Space") ? " " : NULL);
        }
        else if (!strncmp(step, "down:", 5) || !strncmp(step, "up:", 3)) {
            int const down = step[0] == 'd';
            SDL_Scancode sc; SDL_Keycode sym;
            if (named_key(step + (down ? 5 : 3), &sc, &sym) && sc == MOUSE1_SC) {
                push_button(down);
                usleep(130000);
            }
            else if (named_key(step + (down ? 5 : 3), &sc, &sym)) {
                SDL_Event ev;
                memset(&ev, 0, sizeof(ev));
                ev.type = down ? SDL_KEYDOWN : SDL_KEYUP;
                ev.key.state = down ? SDL_PRESSED : SDL_RELEASED;
                ev.key.keysym.scancode = sc;
                ev.key.keysym.sym = sym;
                logkey("K", down ? "down" : "up", sc);
                SDL_PushEvent(&ev);
                usleep(130000);
            }
        }
        else if (!strcmp(step, "wheel:up") || !strcmp(step, "wheel:down")) {
            SDL_Event e = {0};
            e.type = SDL_MOUSEWHEEL;
            e.wheel.y = step[6] == 'u' ? 1 : -1;
            SDL_PushEvent(&e);
        }
        else if (!strncmp(step, "mouse:", 6)) {
            /* mouse:<x>:<seconds>: the mouse moved sideways <x> counts a second
               (negative: to the left). */
            double const rate = atof(step + 6);
            const char *colon = strchr(step + 6, ':');
            double const seconds = colon ? atof(colon + 1) : 1;
            int const steps = (int)(seconds * mouse_hz);
            double owed = 0;
            struct timespec deadline;
            clock_gettime(CLOCK_MONOTONIC, &deadline);
            logkey("M", "start", (int)rate);
            for (int i = 0; i < steps; i++) {
                owed += rate / mouse_hz;
                int const dx = (int)owed;
                owed -= dx;
                if (dx) {
                    SDL_Event ev;
                    memset(&ev, 0, sizeof(ev));
                    ev.type = SDL_MOUSEMOTION;
                    ev.motion.xrel = dx;
                    if (SDL_PushEvent(&ev) == 1 && log_motion)
                        logkey("D", "motion", dx);
                }
                // A late wake should batch the corresponding counts just
                // as real mouse events would. Relative sleeps made a 4 s
                // gesture last up to 16 s under scheduler pressure.
                deadline.tv_nsec += 1000000000 / mouse_hz;
                if (deadline.tv_nsec >= 1000000000) {
                    deadline.tv_nsec -= 1000000000;
                    deadline.tv_sec++;
                }
                while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &deadline, NULL) == EINTR) {}
            }
            logkey("M", "stop", (int)rate);
        }
        else if (!strncmp(step, "hold:", 5)) {
            char name[16] = "";
            double seconds = 1;
            const char *colon = strchr(step + 5, ':');
            size_t length = colon ? (size_t)(colon - (step + 5)) : strlen(step + 5);
            if (length < sizeof(name)) memcpy(name, step + 5, length);
            if (colon) seconds = atof(colon + 1);
            SDL_Scancode sc; SDL_Keycode sym;
            if (named_key(name, &sc, &sym))
                hold_key(sc, sym, 0, NULL, seconds);
        }
    }
    return NULL;
}

__attribute__((constructor)) static void start(void)
{
    const char *keys = getenv("NNB_KEYS");
    if (!keys || !keys[0])
        return;
    script = strdup(keys);
    unsetenv("NNB_KEYS");
    const char *log = getenv("NNB_KEYLOG");
    if (log && log[0])
        keylog = fopen(log, "w");
    unsetenv("NNB_KEYLOG");
    log_motion = getenv("NNB_LOG_MOTION") != NULL;
    unsetenv("NNB_LOG_MOTION");
    const char *hz = getenv("NNB_TEST_MOUSE_HZ");
    if (hz) {
        long const value = strtol(hz, NULL, 10);
        if (value >= 1 && value <= 8000)
            mouse_hz = (int)value;
        unsetenv("NNB_TEST_MOUSE_HZ");
    }
    pthread_t thread;
    if (pthread_create(&thread, NULL, run, NULL) == 0)
        pthread_detach(thread);
}
