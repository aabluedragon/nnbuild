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
 *   key:<Name>     Enter Escape Up Down Left Right Backspace Space F12
 *   type:<text>    letters, digits and . : [ ] -
 * The script is taken once: a program that starts itself again does not get
 * it a second time.
 */
#define _GNU_SOURCE
#include <SDL.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static char *script;

static void push_key(SDL_Scancode sc, SDL_Keycode sym, int shift, const char *text)
{
    SDL_Event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = SDL_KEYDOWN;
    ev.key.state = SDL_PRESSED;
    ev.key.keysym.scancode = sc;
    ev.key.keysym.sym = sym;
    ev.key.keysym.mod = shift ? KMOD_LSHIFT : KMOD_NONE;
    SDL_PushEvent(&ev);

    if (text && SDL_IsTextInputActive()) {
        SDL_Event t;
        memset(&t, 0, sizeof(t));
        t.type = SDL_TEXTINPUT;
        strncpy(t.text.text, text, sizeof(t.text.text) - 1);
        SDL_PushEvent(&t);
    }

    usleep(120000);
    ev.type = SDL_KEYUP;
    ev.key.state = SDL_RELEASED;
    SDL_PushEvent(&ev);
    usleep(130000);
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
}

static void *run(void *unused)
{
    (void)unused;
    for (char *save = NULL, *step = strtok_r(script, " ", &save); step; step = strtok_r(NULL, " ", &save)) {
        if (step[0] == 's' && (step[1] == '.' || (step[1] >= '0' && step[1] <= '9')))
            usleep((useconds_t)(atof(step + 1) * 1e6));
        else if (!strncmp(step, "type:", 5))
            for (const char *p = step + 5; *p; p++) type_char(*p);
        else if (!strncmp(step, "key:", 4)) {
            const char *name = step + 4;
            if (!strcmp(name, "Enter")) push_key(SDL_SCANCODE_RETURN, SDLK_RETURN, 0, NULL);
            else if (!strcmp(name, "Escape")) push_key(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, 0, NULL);
            else if (!strcmp(name, "Up")) push_key(SDL_SCANCODE_UP, SDLK_UP, 0, NULL);
            else if (!strcmp(name, "Down")) push_key(SDL_SCANCODE_DOWN, SDLK_DOWN, 0, NULL);
            else if (!strcmp(name, "Left")) push_key(SDL_SCANCODE_LEFT, SDLK_LEFT, 0, NULL);
            else if (!strcmp(name, "Right")) push_key(SDL_SCANCODE_RIGHT, SDLK_RIGHT, 0, NULL);
            else if (!strcmp(name, "Backspace")) push_key(SDL_SCANCODE_BACKSPACE, SDLK_BACKSPACE, 0, NULL);
            else if (!strcmp(name, "Space")) push_key(SDL_SCANCODE_SPACE, SDLK_SPACE, 0, " ");
            else if (!strcmp(name, "F12")) push_key(SDL_SCANCODE_F12, SDLK_F12, 0, NULL);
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
    pthread_t thread;
    if (pthread_create(&thread, NULL, run, NULL) == 0)
        pthread_detach(thread);
}
