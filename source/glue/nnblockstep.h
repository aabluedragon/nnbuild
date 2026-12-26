// The lockstep loop every game runs (Duke Nukem 3D / Ion Fury, Shadow Warrior,
// Blood, Redneck Rampage, Exhumed): one implementation of its timing.
//
// Every machine runs the same ticks from the same input. A tick runs when every
// player's input for it is here (NNB_LockstepReady). Input comes in late and
// unevenly, so a machine keeps a small buffer: it runs its ticks up to <jitter>
// ticks behind its own input, and <jitter> follows how far behind the others'
// input has been lately (NNB_LagNote, NNB_LagUpdate). A player's clock runs
// apart from the host's; every so often the host tells each player the least
// lag it saw of that player's input, and the player moves its clock a little
// to stay in step (NNB_LagClockShift). This was the same 3D Realms code in
// every game, each copy with its own faults; this is the one copy.
//
// Header-only, no engine headers needed.
#pragma once
#include "nnbslots.h"
#ifndef nnblockstep_h_
#define nnblockstep_h_

#include <stdint.h>

enum
{
    NNB_LAG_MAXPLAYERS = NNB_MAX_SLOTS,
    NNB_LAG_MAXJITTER = 10,      // ticks of buffer at most
    NNB_LAG_NONE = 0x7fffffff,   // no lag seen since the last update
};

typedef struct
{
    int32_t jitter;                         // ticks the game runs behind this machine's own input
    int32_t maxlag;                         // most any player's input lagged this machine's since the last update
    int32_t hostminlag;                     // a player: the least lag of its input the host last told it of
    int32_t minlag[NNB_LAG_MAXPLAYERS];     // the least lag of each player's input since the last update
} nnb_lag_t;

// A new match or level: the tick counts start again.
static inline void NNB_LagReset(nnb_lag_t *l)
{
    l->jitter = 1;
    l->maxlag = l->hostminlag = 0;
    for (int i = 0; i < NNB_LAG_MAXPLAYERS; i++)
        l->minlag[i] = 0;
}

// The updates come every <every> ticks of this machine's own input (a power of
// two: the games' TIMERUPDATESIZ); <tick> is the newest of it.
static inline bool NNB_LagUpdateDue(int32_t tick, int32_t every)
{
    return (tick & (every - 1)) == 0;
}

// Player <player>'s input is <lag> ticks behind this machine's own (this
// machine's newest input tick minus that player's).
static inline void NNB_LagNote(nnb_lag_t *l, int player, int32_t lag)
{
    if ((unsigned)player < NNB_LAG_MAXPLAYERS && lag < l->minlag[player])
        l->minlag[player] = lag;
    if (lag > l->maxlag)
        l->maxlag = lag;
}

// At an update: the buffer goes towards the worst lag seen since the last one.
// A player whose input lags by <lag> ticks is covered by a buffer of lag + 1
// (a tick runs once every player's input for it is here); aiming at the lag
// itself left the buffer a tick short, and a tick waited whenever the lag was
// at its worst: the world was drawn a tick back and forward again, several
// times a second on any uneven connection. It grows by a tick or two at a
// time, never more (a single hitch, a level load or a window being dragged,
// once added a second of input lag that stayed), and always comes down by at
// least a tick when it is more than needed (the old rounding kept the last
// ticks for good).
static inline void NNB_LagUpdate(nnb_lag_t *l)
{
    int32_t const i = l->maxlag + 1 - l->jitter;
    l->maxlag = 0;
    if (i > 0)
    {
        int32_t step = (2 + i) >> 2;
        l->jitter += step < 1 ? 1 : step > 2 ? 2 : step;
    }
    else if (i < 0)
    {
        int32_t const step = (2 - i) >> 2;
        l->jitter -= step < 1 ? 1 : step;
    }
    if (l->jitter < 0)
        l->jitter = 0;
    if (l->jitter > NNB_LAG_MAXJITTER)
        l->jitter = NNB_LAG_MAXJITTER;
}

// The least lag of every player starts again (after an update was sent or used).
static inline void NNB_LagClearMins(nnb_lag_t *l)
{
    for (int i = 0; i < NNB_LAG_MAXPLAYERS; i++)
        l->minlag[i] = NNB_LAG_NONE;
}

// The host: the byte that tells <player> the least lag of its input.
static inline int8_t NNB_LagReport(const nnb_lag_t *l, int player)
{
    int32_t const v = (unsigned)player < NNB_LAG_MAXPLAYERS ? l->minlag[player] : 0;
    return (int8_t)(v < -128 ? -128 : v > 127 ? 127 : v);
}

// A player, at an update: how many ticks to move its clock back (negative:
// forward) to keep in step with the host, from the least lag of the host's
// input here and what the host last said of this player's. Small differences
// are left; up to 8 ticks it moves one, beyond that half the difference.
static inline int32_t NNB_LagClockShift(nnb_lag_t *l, int host)
{
    int32_t i = ((unsigned)host < NNB_LAG_MAXPLAYERS ? l->minlag[host] : 0) - l->hostminlag;
    if (i >= -2 && i <= 2)
        return 0;
    if (i > 8 || i < -8)
    {
        if (i < 0)
            i++;
        i >>= 1;
    }
    else
        i = i < 0 ? -1 : 1;
    l->hostminlag += i;
    return i;
}

// Whether tick <tick> can run: every player in <present> (a bit a player) has
// sent input beyond it. <end>(p) is how many ticks of player p's input are here.
template <typename End>
static inline bool NNB_LockstepReady(uint32_t present, int32_t tick, End end)
{
    for (int p = 0; p < 32; p++)
        if (((present >> p) & 1) && end(p) <= tick)
            return false;
    return true;
}

// Whether the game should run its next tick now: this machine's own input is
// more than <jitter> ticks ahead of the game (the buffer is full).
static inline bool NNB_LockstepDue(const nnb_lag_t *l, int32_t myEnd, int32_t tick)
{
    return myEnd - tick > l->jitter;
}

#endif
