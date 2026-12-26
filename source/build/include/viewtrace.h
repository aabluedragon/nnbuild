// A record of the view the game draws, for tests only (tests/sw/prediction.sh).
//
// With NNB_VIEWTRACE=<file> in its environment the game writes one line for
// each frame it draws:
//
//   F <ms> <keys> <x> <y> <z> <ang> <horiz> <tic> <predtic>
//
// <ms> is the time in milliseconds (CLOCK_MONOTONIC on Linux), <keys> the movement keys
// the game sees held at that frame (VIEWTRACE_* bits), <ang> and <horiz> are
// 16.16 fixed point, <tic> the last game tick run and <predtic> the last tick
// the local player's prediction ran to.  Other lines start with another
// letter: "C <ms> <tic>" a prediction that was wrong and was done again;
// "T <ms> <sample>" the same frame's timestamp and the last input clock
// sample in ms. Compare intervals, since the clocks can use different origins;
// "O <ms> <x> <y> <z>" where another player (the first one) is drawn in the
// same frame, which the game moves, not the prediction;
// "V <ms> <tick> <vx> <vy>" a local movement vector in world coordinates
// when sending the input (Blood converts relative input during prediction);
// "L <ms> <sector> <floorz> <eyez>" the interpolated lift and the rider's
// vertical camera position at the same instant, in Build z coordinates;
// "W <ms> <dx> <dy> <gdx> <gdy> <id>" how far the weapon in the player's hand
// is drawn from its place of rest (sway, bob, raising, firing), in pixels of
// the 320x200 screen, where the game itself has it (<gdx> <gdy>; the same
// unless the drawing moves it), and which weapon sprite that is.
//
// Without the variable nothing is written and the cost is one test of a
// pointer.  Nothing here changes the game.

#pragma once

#include "compat.h"
#include "timer.h"
#ifdef __linux__
# include <time.h>
#endif

#define VIEWTRACE_FORWARD     1
#define VIEWTRACE_BACKWARD    2
#define VIEWTRACE_STRAFELEFT  4
#define VIEWTRACE_STRAFERIGHT 8
#define VIEWTRACE_TURNLEFT    16
#define VIEWTRACE_TURNRIGHT   32
#define VIEWTRACE_JUMP        64
#define VIEWTRACE_CROUCH      128

// The same clock as the key script's log (tests/menus/sdlkeys.c), so that a
// key's time and a frame's time can be compared.
static inline double viewtrace_ms(void)
{
#ifdef __linux__
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
#else
    return (double)timerGetNanoTicks() * 1000.0 / (double)timerGetNanoTickRate();
#endif
}

// Not static: one file for the whole program, whichever source file writes.
inline FILE *viewtrace_file(void)
{
    static FILE *fp;
    static int  opened;
    if (!opened)
    {
        opened = 1;
        char const *name = getenv("NNB_VIEWTRACE");
        if (name && name[0])
        {
            fp = fopen(name, "w");
            if (fp)
                setvbuf(fp, NULL, _IOFBF, 1 << 16);
        }
    }
    return fp;
}

static inline void viewtrace_frame(int keys, int x, int y, int z, int32_t ang, int32_t horiz, int tic, int predtic)
{
    FILE *fp = viewtrace_file();
    if (fp)
    {
        double const ms = viewtrace_ms();
        fprintf(fp, "F %.3f %d %d %d %d %d %d %d %d\nT %.3f %.3f\n", ms, keys, x, y, z, (int)ang, (int)horiz,
                tic, predtic, ms, timerGetClockSampleMs());
    }
}

// One sample per grounded picture, in Build z units. The relative eye
// height matters here even when the camera is moving continuously.
static inline void viewtrace_floor(int sect, int floorZ, int cameraZ)
{
    FILE *fp = viewtrace_file();
    if (fp)
        fprintf(fp, "L %.3f %d %d %d\n", viewtrace_ms(), sect, floorZ, cameraZ);
}

static inline void viewtrace_correction(int tic)
{
    FILE *fp = viewtrace_file();
    if (fp)
        fprintf(fp, "C %.3f %d\n", viewtrace_ms(), tic);
}

static inline void viewtrace_move(int tick, int vx, int vy)
{
    FILE *fp = viewtrace_file();
    if (fp)
        fprintf(fp, "V %.3f %d %d %d\n", viewtrace_ms(), tick, vx, vy);
}

static inline void viewtrace_other(int x, int y, int z)
{
    FILE *fp = viewtrace_file();
    if (fp)
        fprintf(fp, "O %.3f %d %d %d\n", viewtrace_ms(), x, y, z);
}

static inline void viewtrace_weapon(int dx, int dy, int gdx, int gdy, int id)
{
    FILE *fp = viewtrace_file();
    if (fp)
        fprintf(fp, "W %.3f %d %d %d %d %d\n", viewtrace_ms(), dx, dy, gdx, gdy, id);
}
