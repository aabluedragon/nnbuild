// An even clock that follows a network game's ticks as they run, for drawing
// what the game moves between its last two ticks (Shadow Warrior). Duke and
// Ion Fury keep the input clock: NETCODE.md section 9, rule 6, says why.
//
// In a network game a tick runs when every player's keys for it are here,
// which is not when this computer's own clock ticks (that clock counts the
// smoothing of the predicted local view). Counted from this computer's clock,
// a tick that ran halfway through the count made everything the game moves
// jump a tick ahead and back, many times a second (at some delays, and at all
// of them on an uneven network). NNB_SimClockTick notes when each tick ran,
// on a clock that follows the ticks as they come but evenly; NNB_SimClockRatio
// counts from it (0..65536, the "smoothratio" between the last two ticks).
// When a tick is late, what the game moves stays at its last place until the
// tick comes, rather than going back. Drawing only: no tick may read it.
#pragma once
#ifndef nnbsimclock_h_
#define nnbsimclock_h_

#include <math.h>
#include "timer.h"

typedef struct
{
    double tickMs;   // when the last tick counts as having run (-1: none yet)
} nnb_simclock_t;

#define NNB_SIMCLOCK_INIT { -1.0 }

// A tick of the game has just run; tickLenMs is how long a tick lasts.
static inline void NNB_SimClockTick(nnb_simclock_t *c, double tickLenMs)
{
    double const now = timerGetFractionalTicks();

    if (c->tickMs < 0 || fabs(now - (c->tickMs + tickLenMs)) > 2 * tickLenMs)
    {
        c->tickMs = now;   // the first tick, or after a stop: start here
        return;
    }

    // Where the tick was due, moved an eighth of the way to when it came.
    double const due = c->tickMs + tickLenMs;
    c->tickMs = due + (now - due) / 8;
}

static inline int NNB_SimClockRatio(nnb_simclock_t const *c, double tickLenMs)
{
    if (c->tickMs < 0)
        return 65536;

    double const r = (timerGetFractionalTicks() - c->tickMs) / tickLenMs;
    return r <= 0 ? 0 : r >= 1 ? 65536 : (int)(r * 65536);
}

#endif
