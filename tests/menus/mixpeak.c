/* Peak-only probe for music.sh. Only the dummy output driver is observed.
 * It never opens a capture device, changes a sample, or writes audio. */
#define _GNU_SOURCE
#include <SDL.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static FILE *logfile;
static SDL_AudioCallback original;

static void measure(void *data, Uint8 *samples, int bytes)
{
    original(data, samples, bytes);
    const Sint16 *p = (const Sint16 *)samples;
    int peak = 0;
    for (int i = 0; i < bytes / 2; ++i)
        if (abs(p[i]) > peak)
            peak = abs(p[i]);

    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    fprintf(logfile, "%.3f %d\n", 1e3 * now.tv_sec + 1e-6 * now.tv_nsec, peak);
}

SDL_AudioDeviceID SDL_OpenAudioDevice(const char *device, int capture, const SDL_AudioSpec *want,
                                     SDL_AudioSpec *got, int flags)
{
    __typeof__(SDL_OpenAudioDevice) *next = dlsym(RTLD_NEXT, "SDL_OpenAudioDevice");
    SDL_AudioSpec spec = *want;
    const char *driver = SDL_GetCurrentAudioDriver();
    if (!capture && driver && !SDL_strcmp(driver, "dummy") && spec.callback && spec.format == AUDIO_S16SYS)
    {
        if (!logfile)
        {
            logfile = fopen("peaks.txt", "w");
            if (!logfile)
                abort();
            setvbuf(logfile, NULL, _IOLBF, 0);
        }
        original = spec.callback;
        spec.callback = measure;
    }
    return next(device, capture, &spec, got, flags);
}
