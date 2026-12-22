// Predicting the local player in a network game: one implementation of the
// part every game does the same way (Duke Nukem 3D / Ion Fury, Shadow Warrior,
// Blood, Redneck Rampage).
//
// A tick of the game runs only when every player's input for it is here, a
// round trip after this player pressed its keys. So the local player is moved
// at once on a copy (the prediction) by its own input, tick by tick, as far as
// that input goes, and drawn from the copy. When the game runs a tick for
// real, the copy is checked against the game: where the prediction had the
// player after that tick is kept for each tick it predicted; if the game put
// the player somewhere else, the copy starts again from the game's player and
// runs the ticks since then again.
//
// What a tick of prediction does and what the copy holds is each game's own
// (its player code); this keeps the count of ticks, the record of where each
// tick put the player, the check and the running again. The view drawn from
// the copy can be eased over a correction (NNB_PredictEase) and drawn by a
// clock that follows the ticks as they run (nnbsimclock.h).
//
// Header-only, no engine headers needed.
#pragma once
#ifndef nnbpredict_h_
#define nnbpredict_h_

#include <math.h>
#include <stdint.h>
#include <string.h>

enum { NNB_PREDICT_RING = 256 };   // ticks of records kept (the games' input rings are 256)

// Where a tick of prediction put the player: what the check compares.
typedef struct
{
    int32_t x, y, z, ang, horiz;
} nnb_predictat_t;

static inline bool NNB_PredictSame(const nnb_predictat_t *a, const nnb_predictat_t *b)
{
    return a->x == b->x && a->y == b->y && a->z == b->z && a->ang == b->ang && a->horiz == b->horiz;
}

typedef struct
{
    int32_t cursor;                         // the next tick to predict
    // The cursor before the copy last started again (NNB_PredictCheck,
    // NNB_PredictRestartFrom): the tick the view on show was predicted to,
    // which a game's easing compares with the new one (NNB_PredictEaseChange).
    // Read after the check, the cursor is the game's tick: Blood, Redneck
    // Rampage and Shadow Warrior took that, and no correction of theirs
    // with the prediction more than a tick ahead was ever eased.
    int32_t shown;
    int32_t tick[NNB_PREDICT_RING];         // which tick each record is of (-1: none)
    nnb_predictat_t at[NNB_PREDICT_RING];
    uint32_t corrections;                   // how many times the copy started again
    uint32_t misses;                        // how many ticks it had the player wrong
} nnb_predict_t;

// Nothing predicted; the next tick to predict is <tick> (a new level, a late
// join: the game's tick count starts again).
static inline void NNB_PredictReset(nnb_predict_t *p, int32_t tick)
{
    p->cursor = p->shown = tick;
    for (int i = 0; i < NNB_PREDICT_RING; i++)
        p->tick[i] = -1;
}

static inline void NNB_PredictRecord(nnb_predict_t *p, int32_t tick, const nnb_predictat_t *at)
{
    p->tick[tick & (NNB_PREDICT_RING - 1)] = tick;
    p->at[tick & (NNB_PREDICT_RING - 1)] = *at;
}

// Predicts the ticks up to <end> (this player's own input goes that far):
// step(tick, &at) runs tick <tick> on the copy and says where it put the player.
template <typename Step>
static inline void NNB_PredictAdvance(nnb_predict_t *p, int32_t end, Step step)
{
    while (p->cursor < end)
    {
        nnb_predictat_t at;
        memset(&at, 0, sizeof(at));
        step(p->cursor, &at);
        NNB_PredictRecord(p, p->cursor, &at);
        p->cursor++;
    }
}

// The game has run its ticks up to <ran> (tick ran-1 was the last) and put the
// player at <actual>. Returns true when the prediction has to start again from
// the game's player: it had the player somewhere else after that tick, no
// prediction of it is kept, or <always> (a game whose copy holds more than the
// player). Then the next tick to predict is <ran>: the caller puts the copy
// where the game has the player and predicts again (NNB_PredictAdvance).
static inline bool NNB_PredictCheck(nnb_predict_t *p, int32_t ran, const nnb_predictat_t *actual, bool always)
{
    int32_t const last = ran - 1;
    int const slot = last & (NNB_PREDICT_RING - 1);
    bool const right = p->tick[slot] == last && NNB_PredictSame(&p->at[slot], actual);
    if (!right)
        p->misses++;
    if (!always && right && p->cursor >= ran)
        return false;
    p->corrections++;
    p->shown = p->cursor;
    p->cursor = ran;
    return true;
}

// The copy starts again from the game at tick <tick>, for a reason of the
// game's own (NNB_PredictCheck's other way).
static inline void NNB_PredictRestartFrom(nnb_predict_t *p, int32_t tick)
{
    p->shown = p->cursor;
    p->cursor = tick;
}

// Easing the view over a correction. When the prediction is made again, or the
// view goes over from the copy to the game's own player (or back), the place
// the view is drawn at would jump. The difference between where the view was
// going and where it goes now is kept and fades out (70 ms to a third of it,
// about a fifth of a second in all), so the view slides over instead. A
// difference larger than a room (a teleport, a new life) is not kept: the view
// goes there at once. (It faded in 40 ms to a third: a correction of a hundred
// units, as a line that stalls a moment makes one, still showed as a leap.)
enum { NNB_PREDICT_EASE_MS = 70 };
typedef struct
{
    double ex, ey, ez;      // the difference still to fade out
    double lastMs;
} nnb_predictease_t;

// Called once a frame; when the view jumped this frame, <from> is where it was
// going and <to> where it goes now (3 values each). Adds the difference still
// left to the view at <x, y, z>. <now> in milliseconds; <maxXY>, <maxZ>:
// larger than a room.
static inline void NNB_PredictEase(nnb_predictease_t *e, double now, const int32_t *from, const int32_t *to,
                                   int32_t maxXY, int32_t maxZ, int32_t *x, int32_t *y, int32_t *z)
{
    double const dt = now - e->lastMs;
    e->lastMs = now;
    if (dt > 0)
    {
        double const k = exp(-dt / (double)NNB_PREDICT_EASE_MS);
        e->ex *= k;
        e->ey *= k;
        e->ez *= k;
    }
    if (from && to)
    {
        double const dx = e->ex + (from[0] - to[0]), dy = e->ey + (from[1] - to[1]), dz = e->ez + (from[2] - to[2]);
        if (fabs(dx) < maxXY && fabs(dy) < maxXY && fabs(dz) < maxZ)
            e->ex = dx, e->ey = dy, e->ez = dz;
        else
            e->ex = e->ey = e->ez = 0;
    }
    *x += (int32_t)e->ex;
    *y += (int32_t)e->ey;
    *z += (int32_t)e->ez;
}

static inline void NNB_PredictEaseStop(nnb_predictease_t *e)
{
    e->ex = e->ey = e->ez = 0;
}

// The view of the copy as a game draws it: between where its tick before the
// last (<from>) and its last tick <tick> (<to>) put the player (3 values each).
typedef struct
{
    int32_t tick;
    int32_t from[3], to[3];
} nnb_predictview_t;

// Before (<b>) and after (<a>) a correction: what it moved of the place the
// view is drawn at, <ratio> (0..65536) of the way from <from> to <to>, is
// eased. A correction often comes as the copy takes a tick more (the game ran
// the host's tick as this player made its next input): then the place of the
// tick both have (b's last, a's one before) says what moved. (That case went
// uneased: the view leapt by the whole correction.) Other ticks (a level, a
// new life): no easing. Returns whether anything moved.
static inline bool NNB_PredictEaseChange(nnb_predictease_t *e, double now, nnb_predictview_t const *b, nnb_predictview_t const *a,
                                         int ratio, int32_t maxXY, int32_t maxZ)
{
    int32_t d[3];
    if (a->tick == b->tick)
        for (int k = 0; k < 3; k++)
        {
            int32_t const fromD = b->from[k] - a->from[k], toD = b->to[k] - a->to[k];
            d[k] = fromD + (int32_t)(((int64_t)(toD - fromD) * ratio) >> 16);
        }
    else if (a->tick == b->tick + 1)
        for (int k = 0; k < 3; k++)
            d[k] = b->to[k] - a->from[k];
    else
    {
        NNB_PredictEaseStop(e);
        return false;
    }
    if (!d[0] && !d[1] && !d[2])
        return false;
    int32_t const zero[3] = { 0, 0, 0 };
    int32_t ux = 0, uy = 0, uz = 0;
    NNB_PredictEase(e, now, d, zero, maxXY, maxZ, &ux, &uy, &uz);
    return true;
}

static inline bool NNB_PredictEasing(nnb_predictease_t const *e)
{
    return e->ex != 0 || e->ey != 0 || e->ez != 0;
}

#ifdef build_h_
// With the engine (every game's view): adds what is still to fade of a
// correction to the camera at <x, y, z> in <sectnum>. Only where that place
// is seen from the camera's own (a correction that would put the camera
// behind a wall or through a portal shows at once instead).
template <typename Sect>
static inline void NNB_PredictEaseCamera(nnb_predictease_t *e, double now, int32_t *x, int32_t *y, int32_t *z, Sect *sectnum)
{
    if (!NNB_PredictEasing(e))
        return;
    int32_t ex = *x, ey = *y, ez = *z;
    NNB_PredictEase(e, now, nullptr, nullptr, 0, 0, &ex, &ey, &ez);
    if (ex == *x && ey == *y && ez == *z)
    {
        NNB_PredictEaseStop(e);
        return;
    }
    int16_t fromSector = (int16_t)*sectnum, toSector = (int16_t)*sectnum;
    updatesector(*x, *y, &fromSector);
    updatesectorz(ex, ey, ez, &toSector);
    if (fromSector < 0 || toSector < 0 || !cansee(*x, *y, *z, fromSector, ex, ey, ez, toSector))
    {
        NNB_PredictEaseStop(e);
        return;
    }
    *x = ex, *y = ey, *z = ez;
    *sectnum = (Sect)toSector;
}
#endif

#endif
