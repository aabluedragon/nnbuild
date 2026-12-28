// Predicting the local player in a network game: one implementation of the
// part every game does the same way (Duke Nukem 3D / Ion Fury, Shadow Warrior,
// Blood, Redneck Rampage, PowerSlave).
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
#include <stdlib.h>
#include <string.h>
#include "nnbtickinput.h"
#include "nnbstreamtiming.h"

enum { NNB_PREDICT_RING = 256 };   // ticks of records kept (the games' input rings are 256)

// Duke-family cameras also check the actual sector at the rendered point.
// The actor's contact heights belong to the last simulated position, which
// can be a round trip behind the camera (e.g. on a lift). Before the first
// movement tick the cached bounds can both be zero, even in a tall room.
template <typename Player, typename Actor>
static inline int32_t NNB_ClampPlayerViewZ(int32_t z, Player const &player, Actor const &body, bool predicted, int margin)
{
    if (predicted || player.spritebridge || player.truecz >= player.truefz)
        return z;
    if (z < player.truecz + margin)
        return body.ceilingz + margin;
    if (z > player.truefz - margin)
        return body.floorz - margin;
    return z;
}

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

// A correct position on the confirmed tick says nothing about an opponent
// who has just moved into our outstanding inputs. Check the whole pending
// route, including a turn or a step back. Allow one more stride of approach.
static inline bool NNB_PredictContact(nnb_predict_t const &p, int32_t ran, int x, int y, int z,
                                      int oldX, int oldY, int separation)
{
    int64_t const dx = llabs((int64_t)x - oldX), dy = llabs((int64_t)y - oldY);
    int64_t const stride = dx > dy ? dx : dy;
    int64_t const range = separation + (stride < 256 ? stride : 256);
    for (int32_t t = p.cursor, n = 0; t > ran && n < NNB_PREDICT_RING; ++n)
    {
        int const slot = --t & (NNB_PREDICT_RING - 1);
        if (p.tick[slot] != t)
            continue;
        auto const &at = p.at[slot];
        if (llabs((int64_t)at.x - x) <= range && llabs((int64_t)at.y - y) <= range &&
            llabs((int64_t)at.z - z) < (64 << 8))
            return true;
    }
    return false;
}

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
// going and where it goes now is kept and fades out. A correction starts
// with the view's existing velocity, including when it was stationary. A
// difference larger than a room can be a teleport or a new life. The view
// goes there at once.
enum { NNB_PREDICT_EASE_MS = 35 };  // time constant of the critically damped correction
typedef struct
{
    double ex, ey, ez;      // the difference still to fade out
    double vx, vy, vz;      // velocity of that difference, in units per ms
    double lastMs;
} nnb_predictease_t;

static inline void NNB_PredictEaseStop(nnb_predictease_t *e)
{
    e->ex = e->ey = e->ez = 0;
    e->vx = e->vy = e->vz = 0;
}

static inline void NNB_PredictEaseAxis(double &offset, double &velocity, double dt, double decay)
{
    double const step = (velocity + offset / NNB_PREDICT_EASE_MS) * dt;
    offset = (offset + step) * decay;
    velocity = (velocity - step / NNB_PREDICT_EASE_MS) * decay;
}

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
        NNB_PredictEaseAxis(e->ex, e->vx, dt, k);
        NNB_PredictEaseAxis(e->ey, e->vy, dt, k);
        NNB_PredictEaseAxis(e->ez, e->vz, dt, k);
    }
    if (from && to)
    {
        double const dx = e->ex + ((double)from[0] - to[0]), dy = e->ey + ((double)from[1] - to[1]), dz = e->ez + ((double)from[2] - to[2]);
        if (fabs(dx) < maxXY && fabs(dy) < maxXY && fabs(dz) < maxZ)
            e->ex = dx, e->ey = dy, e->ez = dz;
        else
            NNB_PredictEaseStop(e);
    }
    *x += (int32_t)e->ex;
    *y += (int32_t)e->ey;
    *z += (int32_t)e->ez;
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
static inline bool NNB_PredictViewDelta(nnb_predictview_t const *b, nnb_predictview_t const *a, int ratio, int32_t d[3],
                                        bool sameInput = false)
{
    // The host can overtake our input cursor between two pictures.
    // The fraction then belongs to the same local input interval even
    // though its endpoints were replaced by the next confirmed pair.
    bool const next = a->tick == (int64_t)b->tick + 1;
    if (a->tick == b->tick || (next && sameInput))
        for (int k = 0; k < 3; k++)
        {
            int32_t const fromD = b->from[k] - a->from[k], toD = b->to[k] - a->to[k];
            d[k] = fromD + (int32_t)(((int64_t)(toD - fromD) * ratio) >> 16);
        }
    else if (next)
        for (int k = 0; k < 3; k++)
            d[k] = b->to[k] - a->from[k];
    else
        return false;
    return true;
}

static inline bool NNB_PredictEaseChange(nnb_predictease_t *e, double now, nnb_predictview_t const *b, nnb_predictview_t const *a,
                                         int ratio, int32_t maxXY, int32_t maxZ, bool sameInput = false)
{
    int32_t d[3];
    if (!NNB_PredictViewDelta(b, a, ratio, d, sameInput))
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

// The input clock can complete several cycles while one predicted tick stays
// on screen. Interpolate that pair of poses once, then hold its endpoint.
struct nnb_drawfraction_t
{
    int32_t tick = -1, clock = 0, ratio = 0;
    bool replaced = false;

    bool sameInput(int32_t confirmed) const { return replaced && tick == confirmed; }
};

static inline int NNB_PredictDrawRatio(nnb_drawfraction_t &f, int32_t tick, int32_t clock, int ratio)
{
    if (tick != f.tick || clock != f.clock)
        f.replaced = f.tick >= 0 && tick == (int64_t)f.tick + 1 && clock == f.clock;
    if (f.tick == tick)
        ratio = clock != f.clock ? 65536 : (ratio < f.ratio ? f.ratio : ratio);
    f.tick = tick;
    f.clock = clock;
    f.ratio = ratio;
    return ratio;
}

#ifdef build_h_
// Position of the confirmed player, before local prediction or camera bob.
struct nnb_confirmedplayer_t
{
    int32_t tick = -1, sprite = -1, x = 0, y = 0, z = 0;

    bool continuous(nnb_confirmedplayer_t const &previous, int ticks = 1) const
    {
        return sprite >= 0 && sprite == previous.sprite && tick >= previous.tick &&
               fabs((double)x - previous.x) <= 512. * ticks && fabs((double)y - previous.y) <= 512. * ticks &&
               fabs((double)z - previous.z) < (64 << 8);
    }
};

// A point exactly on a shared edge may resolve to the next sector,
// although Build stops the sight line just before the endpoint. Resolve
// from the camera's side first. If that still gives the other sector,
// try one map unit towards the camera and check visibility again. Never
// accept an unchecked position or look through a solid wall.
static inline bool NNB_PredictVisiblePoint(int32_t x, int32_t y, int32_t z, int16_t from,
                                           int32_t &tx, int32_t &ty, int32_t tz, int16_t &to)
{
    if (from < 0)
        return false;
    auto visible = [&](int32_t px, int32_t py) {
        to = from;
        updatesectorz(px, py, tz, &to);
        return to >= 0 && cansee(x, y, z, from, px, py, tz, to);
    };
    if (visible(tx, ty))
        return true;
    if (to < 0 || to == from || (x == tx && y == ty))
        return false;
    int32_t const nearX = tx + (x > tx) - (x < tx), nearY = ty + (y > ty) - (y < ty);
    if (!visible(nearX, nearY))
        return false;
    tx = nearX;
    ty = nearY;
    return true;
}

struct nnb_camerastep_t
{
    double x, y;
    int ratio = 0;
};

// Linear interpolation around a circle changes direction only at the
// simulation rate. At 60 fps in Duke, the view alternates between a
// straight step and the entire 30 Hz turn. Fit the small lateral bend
// from consecutive strides. Both tick endpoints remain exact.
struct nnb_cameraarc_t
{
    double dx = 0., dy = 0., bend = 0.;
    bool turning = false;

    void draw(int32_t tick, int32_t last, nnb_camerastep_t step, int32_t &x, int32_t &y, int32_t z, int16_t sect)
    {
        if (tick != last || dx != step.x || dy != step.y)
        {
            double const length2 = step.x * step.x + step.y * step.y;
            double const forward = dx * step.x + dy * step.y;
            double turn = 0.;
            // Require similar speeds, a shallow angle and two consecutive
            // bends in the same direction. A snap, stop or slide along a
            // wall should use the original straight segment.
            if (tick == (int64_t)last + 1 && length2 > 0. && forward > .8 * length2 && forward < 1.2 * length2)
            {
                double const side = (dx * step.y - dy * step.x) / length2;
                if (fabs(side) <= .25 && side * side * length2 <= 64. * 64.)
                    turn = side;
            }
            turning = turn * bend > 0.;
            bend = turn;
            dx = step.x;
            dy = step.y;
        }
        if (!turning || step.ratio <= 0 || step.ratio >= 65536 || sect < 0)
            return;

        // Interpolate the perpendicular part of acceleration only.
        // t(1-t)/2 peaks at 1/8, at most eight units off the chord.
        double const t = step.ratio / 65536.;
        double const k = .5 * t * (1. - t) * bend;
        // The game has already drawn the integer part of each straight
        // step (mulscale16). Round the combined path once. Rounding the
        // bend separately introduces another one-unit jump at high FPS.
        auto offset = [t](double stride, double adjustment) {
            double const along = t * stride;
            return (int32_t)floor(along - floor(along) + adjustment);
        };
        int64_t const nx = (int64_t)x + offset(dx, k * dy), ny = (int64_t)y + offset(dy, -k * dx);
        if ((nx == x && ny == y) || nx < INT32_MIN || nx > INT32_MAX || ny < INT32_MIN || ny > INT32_MAX)
            return;
        int16_t to = sect;
        updatesectorz((int32_t)nx, (int32_t)ny, z, &to);
        if (to == sect && cansee(x, y, z, sect, (int32_t)nx, (int32_t)ny, z, to))
        {
            x = (int32_t)nx;
            y = (int32_t)ny;
        }
    }
};

// A snapshot can skip both ends of the interpolation. Bridge that gap from
// the last displayed camera while continuing to apply the player's new input.
// Normal successive ticks and ordinary late frames keep their normal timing.
struct nnb_drawgap_t
{
    int32_t tick = -1, last[5]{}, offset[5]{}, previous[3]{};
    nnb_confirmedplayer_t confirmed{};
    int32_t eyeX = 0, eyeY = 0;
    double frameMs = -1;
    bool aroundPlayer = false;
    double sampleMs = 0, startMs = 0, duration = 0;
    double vx = 0, vy = 0, yawRate = 0;
    nnb_cameraarc_t arc{};
};

// At a corner, the line from the corrected player to the eye can graze
// a door even when both endpoints are in the same room. Dropping the
// remaining offset there can move the camera almost a room in one frame.
// Project it onto a nearby clear ray. Require an unobstructed step from
// the last picture as well, so a shut door cannot be crossed this way.
static inline bool NNB_PredictCameraOffset(nnb_drawgap_t &g, double k, int32_t x, int32_t y, int32_t z, int16_t from,
                                            int32_t &sx, int32_t &sy, int32_t sz, int16_t &to)
{
    if (from < 0)
        return false;
    int16_t previous = -1;
    if (g.confirmed.sprite >= 0)
    {
        previous = from;
        updatesectorz(g.last[0], g.last[1], g.last[2], &previous);
    }
    auto visible = [&](int32_t &px, int32_t &py, int16_t &room) {
        return NNB_PredictVisiblePoint(x, y, z, from, px, py, sz, room) &&
            (previous < 0 || cansee(g.last[0], g.last[1], g.last[2], previous, px, py, sz, room));
    };
    if (visible(sx, sy, to))
        return true;
    if (previous < 0 || (sx == x && sy == y))
        return false;

    // At an outside wall, shorten the offset. At an inside corner,
    // project it onto a ray to either side. Both reduce its length
    // without extending the correction's deadline.
    double const dx = g.offset[0], dy = g.offset[1];
    auto place = [&](double amount, int side) {
        double const slope = side * amount;
        double const scale = side ? 1. / (1. + slope * slope) : 1. - amount;
        int32_t const ox = (int32_t)round((dx - slope * dy) * scale);
        int32_t const oy = (int32_t)round((dy + slope * dx) * scale);
        int64_t const tx = (int64_t)x + (int32_t)(k * ox), ty = (int64_t)y + (int32_t)(k * oy);
        if (tx < INT32_MIN || tx > INT32_MAX || ty < INT32_MIN || ty > INT32_MAX)
            return false;
        int32_t px = (int32_t)tx, py = (int32_t)ty;
        int16_t room;
        if (!visible(px, py, room))
            return false;
        sx = px; sy = py; to = room;
        g.offset[0] = ox;
        g.offset[1] = oy;
        return true;
    };
    // Search only after a failed sight line. A small deflection is
    // often enough, even when the offset is hundreds of units long.
    double blocked = 0.;
    int const sides[] = { 0, 1, -1 };
    for (double clear = 1. / 32.; clear <= 1.; clear *= 2.)
    {
        for (int side : sides)
        {
            if (!place(clear, side))
                continue;
            for (int i = 0; i < 7 && (clear - blocked) * fmax(fabs(dx), fabs(dy)) > 1.; ++i)
            {
                double const mid = (clear + blocked) * .5;
                if (place(mid, side))
                    clear = mid;
                else
                    blocked = mid;
            }
            return true;
        }
        blocked = clear;
    }
    return false;
}

// On the first picture of a bridge, advance by the motion already
// observed along the new path. Standing still or reversing direction
// contributes nothing. Never pay more than the elapsed part of the gap.
static inline double NNB_GapProgress(double dx, double dy, double vx, double vy, double elapsed, double duration)
{
    double const motion = vx * dx + vy * dy;
    if (motion <= 0)
        return 0;
    return fmin(1., elapsed * fmin(1. / duration, motion / (dx * dx + dy * dy)));
}

// A new snapshot can put the whole predicted path behind the last picture
// even while the player keeps walking forward. In that case the displacement
// to the corrected position says nothing about the next walking step. Keep
// only motion shared by the old view and the new prediction. A stop, reversal
// or blocked step leaves the ordinary correction in place.
static inline void NNB_ContinueCameraStep(nnb_drawgap_t &g, nnb_camerastep_t step, double elapsed, double tickMs,
                                          int32_t x, int32_t y, int32_t z, int16_t sect)
{
    double const length2 = step.x * step.x + step.y * step.y;
    double const forward = step.x * g.vx + step.y * g.vy;
    // Use the same per-axis walking limit as the confirmed player. A
    // diagonal stride can exceed a length of 512 without teleporting.
    if (forward <= 0 || fabs(step.x) > 512. || fabs(step.y) > 512.)
        return;
    // At most half a walking tick and 64 units before easing toward the
    // authoritative path. Keep the same bounds as the original correction.
    double const part = fmin(fmin(.5, 64. / sqrt(length2)), elapsed * fmin(1. / tickMs, forward / length2));
    double const px = g.last[0] + round(step.x * part), py = g.last[1] + round(step.y * part);
    if (px < INT32_MIN || px > INT32_MAX || py < INT32_MIN || py > INT32_MAX ||
        fabs(px - x) > 4096 || fabs(py - y) > 4096 || (px == g.last[0] && py == g.last[1]))
        return;
    int32_t nx = (int32_t)px, ny = (int32_t)py;
    int16_t from = sect, to, previous = sect;
    updatesectorz(x, y, z, &from);
    updatesectorz(g.last[0], g.last[1], g.last[2], &previous);
    if (previous >= 0 && NNB_PredictVisiblePoint(x, y, z, from, nx, ny, g.last[2], to) &&
        cansee(g.last[0], g.last[1], g.last[2], previous, nx, ny, g.last[2], to))
    {
        g.offset[0] = nx - x;
        g.offset[1] = ny - y;
    }
}

template <typename Sect>
static inline void NNB_PredictDrawGap(nnb_drawgap_t &g, int32_t tick, double tickMs,
                                     int32_t &x, int32_t &y, int32_t &z, int32_t &ang, int32_t &horiz,
                                     Sect &sect, bool easeAim = true, int recoveryTicks = 0,
                                     nnb_confirmedplayer_t confirmed = {}, nnb_camerastep_t step = {})
{
    int32_t pose[] = { x, y, z, ang, horiz };
    // Measure tick progress between the clock samples used by the pictures.
    // If drawing stalls after sampling, the next input covers that time.
    // Comparing the late draw timestamps treated normal overdue input as a
    // snapshot jump, held it still and then replayed the movement too fast.
    // Fade on that same clock. A later draw must not advance the
    // correction while the player's interpolated step is still frozen.
    double const now = timerGetClockSampleMs();
    double const elapsed = now - g.sampleMs;
    // A snapshot can skip the entire unconfirmed path without skipping
    // the input cursor. Blood advanced from 658 to 667 while prediction
    // went from 666 to 667. Its new position was 1349 units from the last
    // picture, just 8 ms earlier. Bridge large corrections in this case
    // too. Ordinary motion and live aim keep their original timing.
    int32_t const advanced = g.confirmed.tick >= 0 && confirmed.tick > g.confirmed.tick ? confirmed.tick - g.confirmed.tick : 0;
    // A correction can also exceed the ordinary 1024-unit easing limit.
    // Only bridge it if the confirmed player continued walking. Compare
    // the two *unblended* samples so the remaining distance in an active
    // blend never restarts it. Ignore steps consistent with elapsed time.
    double const travel = fmax(fabs((double)x - g.previous[0]), fabs((double)y - g.previous[1]));
    // A respawn or an actual instantaneous move can also land halfway
    // through an earlier correction. Its offset and velocity belong to
    // the old camera. Multiple host ticks can cover this much ground
    // normally, so only infer a teleport on adjacent confirmed samples.
    bool const relocated = confirmed.sprite >= 0 && g.confirmed.sprite >= 0 &&
        (confirmed.sprite != g.confirmed.sprite || confirmed.tick < g.confirmed.tick ||
         (advanced <= 1 && (travel > 768. || fabs((double)z - g.previous[2]) >= (64 << 8)) &&
          !confirmed.continuous(g.confirmed)));
    bool const replacement = advanced >= NNB_STREAM_JUMP_TICKS && advanced > (int64_t)tick - g.tick;
    // A snapshot can skip a stride diagonally, with neither axis
    // crossing the threshold on its own. Check the horizontal distance.
    double const jump = fmax(256., 12. * elapsed);
    double const dx = x - (double)g.previous[0], dy = y - (double)g.previous[1];
    // PowerSlave can also run out of local inputs while several host
    // ticks arrive together. A 21 ms picture went from predicting tick
    // 760 to showing 762 directly, moving the eye 525 units. Use the
    // actual number of ticks for this shorter correction. Exclude changes
    // of player and moves larger than walking those ticks could account for.
    bool const stepped = tick >= (int64_t)g.tick + 2;
    bool const overtaken = advanced >= 2 && advanced < NNB_STREAM_JUMP_TICKS && stepped &&
        tick == confirmed.tick && confirmed.continuous(g.confirmed, advanced) &&
        fabs((double)z - g.previous[2]) < (64 << 8) && dx * dx + dy * dy > jump * jump;
    // The host can reach the last predicted tick without moving the
    // player. A partial predicted stride then snaps back to the same
    // standing body. One fresh input may already be visible. In that case
    // require a continued stride or a stop after losing several predictions.
    // A real reversal must stay responsive.
    bool const oneLeft = stepped && tick == (int64_t)confirmed.tick + 1 &&
        (step.x * g.vx + step.y * g.vy > 0 ||
         (g.tick > (int64_t)g.confirmed.tick + 1 && step.x == 0 && step.y == 0));
    bool const retracted = advanced > 0 && (tick == confirmed.tick || oneLeft) && g.tick > g.confirmed.tick &&
        confirmed.x == g.confirmed.x && confirmed.y == g.confirmed.y && travel > 16. &&
        (x - (double)g.last[0]) * g.vx + (y - (double)g.last[1]) * g.vy < 0;
    bool const longCorrection = (replacement && dx * dx + dy * dy > jump * jump) ||
        ((retracted || travel > fmax(768., 12. * elapsed)) && confirmed.continuous(g.confirmed) &&
         fabs((double)z - g.previous[2]) < (64 << 8));
    // A shorter correction can disappear between two pictures of the
    // same input (e.g. when a wall clips the eased eye). Detect it on
    // the unblended path only, while still predicting a continuous body.
    // Allow one unit of rounding on a normal stride, including fast vehicles.
    double const stride = fmax(12., fmax(fabs(step.x), fabs(step.y)) / tickMs);
    bool const interrupted = !stepped && tick >= g.tick && tick > confirmed.tick && g.tick > g.confirmed.tick &&
        travel > fmax(128., 1. + stride * elapsed) && confirmed.continuous(g.confirmed, advanced ? advanced : 1) &&
        fabs((double)z - g.previous[2]) < (64 << 8);
    bool const correction = longCorrection || overtaken || interrupted;
    g.previous[0] = x; g.previous[1] = y; g.previous[2] = z;
    g.confirmed = confirmed;
    if (relocated || elapsed < 0 || elapsed > 150 || now < g.startMs)
        g.duration = 0;
    else if (g.tick >= 0 && (recoveryTicks > 0 || correction || tick < g.tick || (int64_t)tick - g.tick > 1.5 + elapsed / tickMs))
    {
        for (int i = 0; i < 5; ++i)
            g.offset[i] = (int32_t)((uint32_t)g.last[i] - (uint32_t)pose[i]);
        g.offset[3] = NNB_AimDifference(g.last[3], ang);
        // Never save a live turn as a correction to replay when the
        // mouse stops or the next prediction row becomes available.
        if (!easeAim || correction)
            g.offset[3] = g.offset[4] = 0;
        g.startMs = now;
        double const span = fmax(recoveryTicks, longCorrection ? (double)NNB_STREAM_JUMP_TICKS : fabs((double)tick - g.tick));
        g.duration = fmin(250., fmax(2., span) * tickMs);
        if (fabs((double)g.offset[0]) > 4096 || fabs((double)g.offset[1]) > 4096 || fabs((double)g.offset[2]) > (96 << 8))
            g.duration = 0;
        else if (tick >= g.tick && elapsed > 0 && !recoveryTicks)
        {
            if (tick > g.tick)
            {
                double const move = NNB_GapProgress(-g.offset[0], -g.offset[1], g.vx, g.vy, elapsed, g.duration);
                double const turn = NNB_GapProgress(-g.offset[3], 0, g.yawRate, 0, elapsed, g.duration);
                g.offset[0] -= (int32_t)round(move * g.offset[0]);
                g.offset[1] -= (int32_t)round(move * g.offset[1]);
                g.offset[3] -= (int32_t)round(turn * g.offset[3]);
            }
            if (correction && (int64_t)x + g.offset[0] == g.last[0] && (int64_t)y + g.offset[1] == g.last[1])
                NNB_ContinueCameraStep(g, step, elapsed, tickMs, x, y, z, (int16_t)sect);
        }
    }
    if (g.duration > 0 && now - g.startMs < g.duration)
    {
        g.arc = {};
        double const t = (now - g.startMs) / g.duration;
        double const k = 1 - t * t * (3 - 2 * t);
        int32_t sx = x + (int32_t)(k * g.offset[0]), sy = y + (int32_t)(k * g.offset[1]), sz = z + (int32_t)(k * g.offset[2]);
        int16_t from = (int16_t)sect;
        updatesectorz(x, y, z, &from);
        int16_t to;
        if (NNB_PredictCameraOffset(g, k, x, y, z, from, sx, sy, sz, to))
        {
            x = sx; y = sy; z = sz; sect = (Sect)to;
            ang += (int32_t)(k * g.offset[3]);
            horiz += (int32_t)(k * g.offset[4]);
        }
        else
            g.duration = 0;
    }
    else if (relocated || elapsed < 0 || elapsed > 150)
        g.arc = {};
    else
        g.arc.draw(tick, g.tick, step, x, y, z, (int16_t)sect);
    double const rate = !relocated && g.tick >= 0 && elapsed >= 1 && elapsed <= 150 ? 1. / elapsed : 0.;
    // Retain the last displayed position for close contact. Never
    // connect the old and new views across teleports or long pauses.
    g.eyeX = g.last[0];
    g.eyeY = g.last[1];
    g.frameMs = rate && fabs((double)z - g.last[2]) < (64 << 8) ? elapsed : -1;
    g.vx = (x - (double)g.last[0]) * rate;
    g.vy = (y - (double)g.last[1]) * rate;
    g.yawRate = NNB_AimDifference(ang, g.last[3]) * rate;
    g.tick = tick;
    g.sampleMs = now;
    g.last[0] = x; g.last[1] = y; g.last[2] = z; g.last[3] = ang; g.last[4] = horiz;
}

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
    int16_t fromSector = (int16_t)*sectnum;
    updatesector(*x, *y, &fromSector);
    int16_t toSector;
    if (!NNB_PredictVisiblePoint(*x, *y, *z, fromSector, ex, ey, ez, toSector))
    {
        NNB_PredictEaseStop(e);
        return;
    }
    *x = ex, *y = ey, *z = ez;
    *sectnum = (Sect)toSector;
}
#endif

#endif
