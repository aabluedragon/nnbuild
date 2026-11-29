// Preloaded into the game by latejoin.sh (LJ_UPTIME): adds NNB_CLOCK_OFFSET
// seconds to the clocks that count from the computer's start, so that the
// game runs as on a computer that has been on for that long.  The game's
// millisecond clock is 32 bits: past 24.8 days it is negative as a signed
// number, past 49.7 days it starts again at 0.
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdlib.h>
#include <time.h>
int clock_gettime(clockid_t id, struct timespec *ts)
{
    static int (*real)(clockid_t, struct timespec *);
    if (!real) real = (int (*)(clockid_t, struct timespec *))dlsym(RTLD_NEXT, "clock_gettime");
    int const r = real(id, ts);
    if (r == 0 && (id == CLOCK_MONOTONIC || id == CLOCK_MONOTONIC_RAW || id == CLOCK_BOOTTIME))
    {
        char const *e = getenv("NNB_CLOCK_OFFSET");
        if (e) ts->tv_sec += atol(e);
    }
    return r;
}
