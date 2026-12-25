/* Optional part of prediction.sh's SDL input shim. Simulate a slow
 * software display only on the measured peer, while loading or in play.
 * The engine clamps r_maxfps to at least 30, which cannot reliably
 * exercise multiple input ticks per picture on a fast test machine. */
#define _GNU_SOURCE
#include <SDL.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

int SDLCALL SDL_UpdateWindowSurface(SDL_Window *window)
{
    static int (SDLCALL *present)(SDL_Window *);
    static const char *trace;
    static unsigned delay, loadDelay;
    static int loadLogged;
    static unsigned hitch, hitchAt = 2700;
    static const char *keys;
    static Uint32 firstKey;
    if (!present)
    {
        present = dlsym(RTLD_NEXT, "SDL_UpdateWindowSurface");
        if (!present)
        {
            fprintf(stderr, "Cannot find SDL_UpdateWindowSurface: %s\n", dlerror());
            exit(2);
        }
        trace = getenv("NNB_VIEWTRACE");
        const char *ms = getenv("NNB_TEST_FRAME_MS");
        const char *loading = getenv("NNB_TEST_LOAD_MS");
        const char *stall = getenv("NNB_TEST_HITCH_MS");
        if (stall)
        {
            hitch = (unsigned)atoi(stall);
            const char *at = getenv("NNB_TEST_HITCH_AT_MS");
            if (at)
                hitchAt = (unsigned)atoi(at);
            // sdlkeys.c unsets NNB_KEYLOG before the first present.
            keys = getenv("NNB_TEST_HITCH_KEYS");
        }
        if (ms)
            delay = (unsigned)atoi(ms);
        if (loading)
            loadDelay = (unsigned)atoi(loading);
    }

    int const result = present(window);
    // By default, suspend while the first turn and walk are held.
    // Arm it from actual test input so a slow map load cannot consume it.
    if (hitch && keys)
    {
        struct stat st;
        if (!stat(keys, &st) && st.st_size > 0)
        {
            firstKey = SDL_GetTicks();
            keys = NULL;
        }
    }
    else if (hitch && firstKey && SDL_GetTicks() - firstKey >= hitchAt)
    {
        fprintf(stderr, "SDL test single delay %u ms\n", hitch);
        SDL_Delay(hitch);
        hitch = 0;
    }
    if (trace && (delay || loadDelay) && !access(trace, F_OK))
    {
        if (delay)
            fprintf(stderr, "SDL test frame delay %u ms\n", delay);
        trace = NULL;
    }
    if (trace && loadDelay)
    {
        if (!loadLogged)
            fprintf(stderr, "SDL test load delay %u ms\n", loadDelay);
        loadLogged = 1;
        SDL_Delay(loadDelay);
    }
    else if (!trace && delay)
        SDL_Delay(delay);
    return result;
}
