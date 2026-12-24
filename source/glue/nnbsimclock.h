// An even clock that follows a network game's ticks as they run, for drawing
// what the game moves between its last two ticks (Shadow Warrior, Blood). Duke and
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
#include <stdint.h>

typedef struct
{
    double tickMs;   // when the last tick counts as having run (-1: none yet)
} nnb_simclock_t;

#define NNB_SIMCLOCK_INIT { -1.0 }

// A tick of the game has just run; tickLenMs is how long a tick lasts.
static inline void NNB_SimClockTick(nnb_simclock_t *c, double tickLenMs, double now)
{
    if (c->tickMs < 0 || fabs(now - (c->tickMs + tickLenMs)) > 2 * tickLenMs)
    {
        c->tickMs = now;   // the first tick, or after a stop: start here
        return;
    }

    // Let small fluctuations move the clock by an eighth of the error.
    // After a late packet the estimate can be a whole tick in the past.
    // In that case the blend finished before the first picture, sometimes
    // for the next ten ticks. A burst can also push it into the future.
    double const due = c->tickMs + tickLenMs;
    double const estimate = due + (now - due) / 8;
    c->tickMs = fmax(now - tickLenMs * 0.25, fmin(estimate, now));
}

static inline int NNB_SimClockRatio(nnb_simclock_t const *c, double tickLenMs, double now)
{
    if (c->tickMs < 0)
        return 65536;

    double const r = (now - c->tickMs) / tickLenMs;
    return r <= 0 ? 0 : r >= 1 ? 65536 : (int)(r * 65536);
}

// Time along the last two confirmed positions of a moving effect. The
// simulation tick and the clock fraction can advance on different frames.
// In particular an input clock can wrap while the same endpoints are still
// in use. Follow elapsed time across that boundary and ease back to the
// game's fraction. Only short flights may use the extra part of a tick.
struct nnb_flightclock_t
{
    double ms, fraction;
    int32_t tick;
    bool valid;
};

// Travel outside the current segment, in 16.16 fractions of one tick.
enum { NNB_FLIGHT_BEFORE = 65536, NNB_FLIGHT_AFTER = 57344 };

static inline int NNB_FlightStep(nnb_flightclock_t &c, int32_t tick, double now, double tickMs, int ratio)
{
    double const dt = (now - c.ms) / tickMs;
    int64_t const advance = (int64_t)tick - c.tick;
    double fraction = ratio / 65536.0;
    if (c.valid && dt >= 0 && dt < 3 && advance >= 0 && advance <= 4)
    {
        double const due = c.fraction + dt - advance;
        double const change = (fraction - due) * (dt * 0.35);
        double const step = dt * 0.30;
        fraction = fmax(-NNB_FLIGHT_BEFORE / 65536., fmin(1. + NNB_FLIGHT_AFTER / 65536.,
                                                          due + fmax(-step, fmin(change, step))));
    }
    else if (c.valid && dt >= 3 && (advance == 0 || advance == 1))
        // After a long graphics stall the fractional clock may have
        // wrapped without a new world position. Never retrace the path.
        fraction = fmax(fraction, c.fraction - advance);
    c = {now, fraction, tick, true};
    return (int)(fraction * 65536);
}

#endif
