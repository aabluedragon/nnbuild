// This player's own shots, shown at once (every game): --zeroping, on unless
// the player turns it off.
//
// A shot is played by the match a round trip after the trigger was pressed
// (glue/nnbasync.h). Lag compensation (nnbrewind.h) sees to it that it hits
// what the shooter saw; this sees to it that the shooter does not have to wait
// to see and hear it. The player's computer runs its own weapon ahead of the
// match with the inputs the match has not played yet, and shows what comes out:
// the gun, its sound, and the spark or the blood where the shot lands.
//
// Nothing here is part of the match. What a shot does (damage, switches, broken
// glass, the bullet holes) stays the match's, and what is drawn here are
// sprites of the picture alone (tsprites): no sprite of the game is added, so
// every computer's game stays the same.
//
// Two parts:
//
// 1. The ledger. The same shot comes by several times: run ahead, run ahead
//    again whenever the game has moved on or took the host's state, and in the
//    end played by the match. Each thing shown (a sound, a spark) is written
//    down under the tick it belongs to and a key that says what it is.
//    NNB_ZpAhead answers whether the weapon run ahead has just done something
//    new (what comes of a new shot is written down with NNB_ZpNote);
//    NNB_ZpMatch whether what the match does now was shown before. The match
//    may play a shot a tick or two later than it was shown (an input that came
//    late), so the two are matched in order and not by the exact tick.
//
// 2. The impacts: short animations at a place, drawn on this computer's clock.
//    The match's own spark for the same shot is then left out of the picture.
//
// Include after build.h.
#pragma once
#ifndef nnbzeroping_h_
#define nnbzeroping_h_

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nnbcarframe.h"
#include "nnbzpfields.h"
#include "nnbzpledger.h"
#include "nnbtimestamp.h"

extern int g_nnbZeroPing;   // mmulti.cpp: --zeroping (glue/netargs.h)

enum
{
    NNB_ZP_IMPACTS = 512,       // a shotgun burst can make 12 trails of 24 particles
    NNB_ZP_KINDS = 32,          // kinds of sprite this module stands for
    NNB_ZP_HIDE_MS = 4000,      // no spark of the match lives longer than this
    NNB_ZP_CATCH = 64,          // projectiles drawn catching up at once
    NNB_ZP_PATH = 33,           // 120 ms of positions at up to 240 ticks a second
};

typedef struct nnb_zpimpact
{
    int32_t x, y, z;
    int16_t sect, ang;
    int16_t picnum;             // the first frame
    int16_t frames, msPerFrame;
    int16_t cstat;
    uint8_t xrepeat, yrepeat, pal, blend;
    int8_t  shade;
    int32_t zvel, zacc;         // z per second (smoke rises), and how much more each second (drops fall)
    int32_t xvel, yvel;         // and sideways
    int32_t floorz;             // where a falling one ends
    int16_t lifeMs;             // longer than the frames last: they go round (0: once through them)
    // A game whose animations are more than one tile after the other puts the
    // frame on the sprite itself.
    void (*dress)(struct nnb_zpimpact const &i, int frame, tspriteptr_t t);
    void const *what;
    int32_t data[3];            // the game's own, for dress
    uint32_t start;             // 0: free
    int shotSlot;
    uint32_t shotGroup;
    nnb_carframe_t car;         // the struck surface when the trace was made
} nnb_zpimpact_t;

// A projectile the match moved on by its shooter's lag (glue/nnbrewind.h)
// first shows up that far from the gun. It is drawn from where it left
// instead, and goes twice as fast until it is where it is (as NewNet, Unreal
// Tournament's netcode, draws it): a place it is drawn off by, going to
// nothing.
typedef struct
{
    int32_t x, y, z;
    int16_t sect;
    uint8_t snap;               // sector coordinate space changed at this point
} nnb_zppoint_t;

// Two planes of the same portal, in the coordinates of their own rooms.
struct nnb_zplink_t { int32_t dx, dy, entryZ, exitZ; };
// Return the sector across a ceiling or floor, or -1. The sample may
// already be in the destination (interpolation) or still in the source
// coordinate space (a flight carried beyond its last sample).
using nnb_zplinkfn_t = int (*)(int16_t, int, nnb_zppoint_t const &, nnb_zplink_t *);

typedef struct
{
    int32_t  tick;              // the tick it was made in
    int16_t  sprite, picnum;
    uint16_t made;              // which sprite of that number it is (nnb_zeroping_t::made)
    int32_t  dx, dy, dz;
    uint32_t start;             // 0: free
    uint32_t ms;
    bool     ease;              // slower at the start and the end (else as fast all the way)
    uint8_t  pathCount;         // 0: use dx/dy/dz; else follow these simulated positions
    nnb_zppoint_t path[NNB_ZP_PATH];
} nnb_zpcatch_t;

typedef struct
{
    nnb_zpledger_t effects;
    nnb_zpimpact_t impact[NNB_ZP_IMPACTS];
    int nextImpact;
    bool hidden[MAXSPRITES];            // the match's sprite is not drawn
    uint32_t hiddenAt[MAXSPRITES];
    int numHidden;
    nnb_zpcatch_t catchup[NNB_ZP_CATCH];
    int numCatch;
    bool made;
    // The sprites made while watched (NNB_ZpWatch): what a weapon made, in a
    // game whose weapons do not say (Shadow Warrior's missiles).
    int16_t watched[64];
    int numWatched;
    bool watching;
    // The kinds of sprite this module stands for: the tiles of the impacts it
    // drew and of the match's sprites it left out. What else a shot of this
    // player's makes (Ion Fury's spark throws bits and leaves a mark) is
    // shown from the run ahead (nnbahead.h, NNB_AheadOrigin).
    struct { int16_t first, count; } kind[NNB_ZP_KINDS];
    int numKinds;
    // How many sprites the match has made under each number (NNB_ZpSpawn): a
    // projectile drawn as catching up is the same while this is (its tile
    // may change, as it is animated).
    uint16_t madeAs[MAXSPRITES];
    // What made each of the match's sprites, plus one, where its owner names
    // nothing (0: not known): Blood's effects, which a missile's own
    // callbacks make, own nothing. Set by NNB_AheadCause, or while the game
    // runs something of a sprite's own (NNB_ZpCauseBegin).
    int16_t cause1[MAXSPRITES];
    int causeNow1;
    nnb_zplinkfn_t linkedRooms;  // games that use warp sprites instead of YAX
} nnb_zeroping_t;

// One for the whole program, in the engine (engine.cpp): the engine's sprite
// hook (NNB_ZpSpawn) and the game being played have to see the same one. (A
// game's own copy, which a function-local static of an inline function is in
// a game linked in beside Duke, is not the engine's.)
extern nnb_zeroping_t g_nnbZp;

static inline nnb_zeroping_t &NNB_Zp()
{
    auto &z = g_nnbZp;
    if (!z.made)
    {
        z.made = true;
        z.effects.clear();
    }
    return z;
}

// A new count of ticks (a level, a newcomer taken in).
static inline void NNB_ZpReset(void)
{
    auto &z = NNB_Zp();
    z.effects.clear();
    memset(z.impact, 0, sizeof(z.impact));
    memset(z.hidden, 0, sizeof(z.hidden));
    z.numHidden = 0;
    memset(z.catchup, 0, sizeof(z.catchup));
    z.numCatch = 0;
}

// The match has just moved projectile <i>, made in tick <tick>, on from
// <from> by the shooter's lag, in <ms> of the match's time: it is drawn
// leaving from there. (A tick run again finds it drawn already.) <ms> 0: it
// is drawn where it is from now on.
// Sprite <i> is drawn <dx, dy, dz> away from where it is, coming nearer
// over <ms>; again for the same tick and tile: no change.
static inline void NNB_ZpCatchUpBy(int i, int32_t tick, int32_t dx, int32_t dy, int32_t dz, uint32_t ms, bool ease = false)
{
    auto &z = NNB_Zp();
    if ((unsigned)i >= MAXSPRITES)
        return;
    nnb_zpcatch_t *free = nullptr;
    uint32_t const now = timerGetTicks();
    for (auto &c : z.catchup)
    {
        if (c.start && c.sprite == i)
        {
            if (c.tick == tick)   // (the same projectile: its tick run again made it again)
            {
                c.made = z.madeAs[i];
                return;
            }
            free = &c;   // (a sprite of the same number before it)
            break;
        }
        if (!free && (!c.start || now - c.start >= c.ms))
            free = &c;
    }
    if (!free || !ms)
        return;
    if (!free->start)
        z.numCatch++;
    free->tick = tick;
    free->sprite = (int16_t)i;
    free->picnum = sprite[i].picnum;
    free->made = z.madeAs[i];
    free->dx = dx;
    free->dy = dy;
    free->dz = dz;
    free->start = NNB_ActiveTimestamp(now);
    free->ms = ms;
    free->ease = ease;
    free->pathCount = 0;
}

// Projectile <i> made again by the tick that made it, <tick> (run again
// after the host's state was taken, nnbstream.h): the slide it has goes on.
// (Else it ended there, as for another sprite of that number, and the
// projectile leapt the rest of the way.)
static inline void NNB_ZpCatchUpMadeAgain(int i, int32_t tick)
{
    auto &z = NNB_Zp();
    if ((unsigned)i >= MAXSPRITES || z.numCatch <= 0)
        return;
    for (auto &c : z.catchup)
        if (c.start && c.sprite == i && c.tick == tick)
            c.made = z.madeAs[i];
}

// Whether sprite <i> is drawn sliding in now.
static inline bool NNB_ZpCatching(int i)
{
    auto &z = NNB_Zp();
    if (z.numCatch <= 0)
        return false;
    for (auto const &c : z.catchup)
        if (c.start && c.sprite == i)
            return true;
    return false;
}

static inline void NNB_ZpCatchUp(int i, int32_t tick, int32_t fromX, int32_t fromY, int32_t fromZ, uint32_t ms)
{
    if ((unsigned)i < MAXSPRITES)
        NNB_ZpCatchUpBy(i, tick, fromX - sprite[i].x, fromY - sprite[i].y, fromZ - sprite[i].z, ms);
}

static inline bool NNB_ZpLinkedRooms(nnb_zppoint_t const &a, nnb_zppoint_t const &b, nnb_zplink_t *link)
{
    return g_nnbZp.linkedRooms && (g_nnbZp.linkedRooms(a.sect, YAX_FLOOR, b, link) == b.sect
                                || g_nnbZp.linkedRooms(a.sect, YAX_CEILING, b, link) == b.sect);
}

// A change between YAX-linked sectors changes which stacked room contains a
// projectile. Its coordinates can remain close across that boundary, so a
// distance-only portal test can mistakenly draw a straight interpolation
// through the neighboring room. Ask the engine whether the two sampled
// sectors are connected through ceiling/floor neighbors at either sample
// position, including intermediate stacked rooms crossed in one tick.
static inline bool NNB_ZpTrorTransition(nnb_zppoint_t const &a, nnb_zppoint_t const &b)
{
    if ((unsigned)a.sect >= (unsigned)numsectors || (unsigned)b.sect >= (unsigned)numsectors || a.sect == b.sect)
        return false;
    if (NNB_ZpLinkedRooms(a, b, nullptr))
        return true;
    // A fast projectile can pass through more than one stacked room during
    // one game tick, so its consecutive samples need not be direct YAX
    // neighbors. Walk the vertical chain from both sampled XY positions.
    int32_t const xy[2][2] = { { a.x, a.y }, { b.x, b.y } };
    for (auto const &point : xy)
        for (int cf = YAX_CEILING; cf <= YAX_FLOOR; ++cf)
        {
            int32_t sect = a.sect;
            for (int n = 0; n < numsectors; ++n)
            {
                sect = yax_getneighborsect(point[0], point[1], sect, cf);
                if (sect < 0)
                    break;
                if (sect == b.sect)
                    return true;
            }
        }
    return false;
}

// YAX rooms share world coordinates. Walk only the connected planes
// crossed by this step. A teleport, including a change between unrelated
// rooms at the same XY, must never be treated as ordinary travel.
static inline bool NNB_ZpYaxSample(nnb_zppoint_t const &a, nnb_zppoint_t const &b, int fraction, nnb_zppoint_t &out)
{
    if (b.z == a.z || llabs((int64_t)b.x - a.x) > 4096 || llabs((int64_t)b.y - a.y) > 4096
        || llabs((int64_t)b.z - a.z) > (4096 << 4))
        return false;
    auto blend = [fraction](int32_t p, int32_t q) { return (int32_t)(p + ((((int64_t)q - p) * fraction) >> 16)); };
    bool const down = b.z > a.z;
    int32_t const x = blend(a.x, b.x), y = blend(a.y, b.y), z = blend(a.z, b.z);
    int32_t const px = fraction > 65536 ? b.x : x, py = fraction > 65536 ? b.y : y;
    int16_t room = a.sect;
    int16_t current = a.sect;
    for (int n = 0; n < numsectors; ++n)
    {
        int const next = yax_getneighborsect(px, py, current, down ? YAX_FLOOR : YAX_CEILING);
        if ((unsigned)next >= (unsigned)numsectors || next == current)
            break;
        int32_t const plane = down ? getflorzofslope(current, px, py) : getceilzofslope(current, px, py);
        int32_t const exit = down ? getceilzofslope(next, px, py) : getflorzofslope(next, px, py);
        if (plane != exit || (down ? plane < a.z || plane > b.z : plane > a.z || plane < b.z))
            break;
        if (down ? z >= plane : z <= plane)
            room = next;
        if (next == b.sect)
        {
            out = { x, y, z, room, 0 };
            return true;
        }
        current = next;
    }
    return false;
}

// Interpolate the actual distance to the portal in a single coordinate
// space. Convert back to the destination room only on crossing its plane.
static inline bool NNB_ZpLinkSample(nnb_zppoint_t const &a, nnb_zppoint_t const &b, int fraction, nnb_zppoint_t &out)
{
    nnb_zplink_t link;
    if (a.sect == b.sect || (unsigned)a.sect >= (unsigned)numsectors || (unsigned)b.sect >= (unsigned)numsectors)
        return false;
    if (!NNB_ZpLinkedRooms(a, b, &link))
        return NNB_ZpYaxSample(a, b, fraction, out);
    int64_t const before = (int64_t)a.z - link.entryZ, after = (int64_t)b.z - link.exitZ;
    if ((before > 0 && after > 0) || (before < 0 && after < 0))
        return false;
    auto blend = [fraction](int64_t p, int64_t q) { return p + (((q - p) * fraction) >> 16); };
    int64_t const z = blend(before, after);
    // A projectile starting exactly on the plane can travel either
    // way. Once it moves it belongs to the destination room.
    bool const crossed = before == 0 ? fraction > 0 : before > 0 ? z <= 0 : z >= 0;
    out.x = (int32_t)(blend(a.x, (int64_t)b.x - link.dx) + (crossed ? link.dx : 0));
    out.y = (int32_t)(blend(a.y, (int64_t)b.y - link.dy) + (crossed ? link.dy : 0));
    out.z = (int32_t)(z + (crossed ? link.exitZ : link.entryZ));
    out.sect = crossed ? b.sect : a.sect;
    out.snap = 0;
    return true;
}

// For teleports without an explicit transform, hold the last valid point
// until the next sample. Never blend across unrelated coordinate spaces.
static inline nnb_zppoint_t NNB_ZpPathSample(nnb_zppoint_t const *path, int count, int64_t phase)
{
    if (!path || count <= 0)
        return { 0, 0, 0, -1, 0 };
    if (phase <= 0)
        return path[0];
    int const segments = count - 1;
    if (phase >= ((int64_t)segments << 16))
        return path[segments];
    int const segment = (int)(phase >> 16);
    int64_t fraction = phase & 65535;
    nnb_zppoint_t const &a = path[segment];
    nnb_zppoint_t const &b = path[segment + 1];
    if (b.snap)
    {
        nnb_zppoint_t sample;
        return NNB_ZpLinkSample(a, b, (int)fraction, sample) ? sample : a;
    }
    return {
        a.x + (int32_t)(((int64_t)b.x - a.x) * fraction >> 16),
        a.y + (int32_t)(((int64_t)b.y - a.y) * fraction >> 16),
        a.z + (int32_t)(((int64_t)b.z - a.z) * fraction >> 16),
        (int16_t)(fraction < 32768 ? a.sect : b.sect),
        0,
    };
}

// Catch-up that crossed sectors follows the simulated route. A TROR portal
// can translate coordinates between its linked sectors, so one straight line
// from spawn to the final position would draw the missile through unrelated
// space. Mark sector changes that are too large for one normal movement step
// as portal snaps; the tolerance is relative to this projectile's actual
// per-tick movement, not a fixed map-scale distance.
// Play the recorded path at twice normal speed, then cover the remaining
// distance to this frame's moving target. Ending at the original final
// sample would add a full latency's worth of travel in one frame at expiry.
static inline nnb_zppoint_t NNB_ZpCatchPose(nnb_zpcatch_t const &c, nnb_zppoint_t target, uint32_t age)
{
    if (c.pathCount < 2 || age >= c.ms)
        return target;
    int const segments = c.pathCount - 1;
    if (age * 2 <= c.ms)
        return NNB_ZpPathSample(c.path, c.pathCount, ((int64_t)age * segments << 17) / c.ms);
    auto const &last = c.path[segments];
    if (NNB_ZpTrorTransition(last, target))
    {
        nnb_zppoint_t sample;
        int const phase = (int)(((int64_t)(age * 2 - c.ms) << 16) / age);
        return NNB_ZpLinkSample(last, target, phase, sample) ? sample : target;
    }
    nnb_zppoint_t const tail[] = { last, target };
    return NNB_ZpPathSample(tail, 2, ((int64_t)(age * 2 - c.ms) << 16) / age);
}

static inline void NNB_ZpCatchUpPath(int i, int32_t tick, nnb_zppoint_t const *path, int count, uint32_t ms)
{
    if ((unsigned)i >= MAXSPRITES || !path || count < 2 || count > NNB_ZP_PATH || !ms)
        return;
    NNB_ZpCatchUp(i, tick, path[0].x, path[0].y, path[0].z, ms);
    auto &z = NNB_Zp();
    nnb_zpcatch_t *catchup = nullptr;
    for (auto &c : z.catchup)
        if (c.start && c.sprite == i && c.tick == tick)
        {
            catchup = &c;
            break;
        }
    if (!catchup || catchup->pathCount)
        return;

    int64_t sameSectorMax = 0;
    for (int n = 1; n < count; n++)
        if (path[n].sect == path[n - 1].sect)
        {
            int64_t const dx = (int64_t)path[n].x - path[n - 1].x;
            int64_t const dy = (int64_t)path[n].y - path[n - 1].y;
            int64_t const dz = ((int64_t)path[n].z - path[n - 1].z) >> 4;
            int64_t const ax = llabs(dx), ay = llabs(dy), az = llabs(dz);
            int64_t const distance = (ax > ay ? ax : ay) + (ax > ay ? ay : ax) / 2 + az;
            if (distance > sameSectorMax)
                sameSectorMax = distance;
        }
    int64_t const threshold = sameSectorMax + (sameSectorMax >> 1) + 256 > 512
        ? sameSectorMax + (sameSectorMax >> 1) + 256
        : 512;
    memcpy(catchup->path, path, count * sizeof(*path));
    for (int n = 1; n < count; n++)
        if (catchup->path[n].sect != catchup->path[n - 1].sect)
        {
            int64_t const dx = (int64_t)catchup->path[n].x - catchup->path[n - 1].x;
            int64_t const dy = (int64_t)catchup->path[n].y - catchup->path[n - 1].y;
            int64_t const dz = ((int64_t)catchup->path[n].z - catchup->path[n - 1].z) >> 4;
            int64_t const ax = llabs(dx), ay = llabs(dy), az = llabs(dz);
            int64_t const distance = (ax > ay ? ax : ay) + (ax > ay ? ay : ax) / 2 + az;
            catchup->path[n].snap = NNB_ZpTrorTransition(catchup->path[n - 1], catchup->path[n]) || distance > threshold;
        }
    catchup->pathCount = (uint8_t)count;
}

static inline int NNB_AheadTsMaker(int j, bool *fromRun = nullptr);   // nnbahead.h
static inline bool NNB_AheadTsMade(int j);   // nnbahead.h

// Both local flight playback and remote catch-up can draw a missile
// behind its simulation. Its trail must follow the visible tip. Keep
// tsprite indices stable until both passes have used the ownership data.
// A trail actor can move or animate while a rocket is still catching up.
// The game knows how to draw that actor at its age behind the visible tip.
// Supply an actual one-tick step, never a correction or a portal jump.
struct nnb_zptrail_t
{
    int pic;
    vec3_t tip, step;
    int flight; // local trajectory slot, or -1 for a remote catch-up
    double started;
    int head; // the displayed projectile's tsprite, -1 if outside the view or after impact
};

struct nnb_zpcull_t;
using nnb_zptrailfn_t = void (*)(nnb_zpcull_t &, nnb_zptrail_t const &, int16_t *, int);

struct nnb_zpcull_t
{
    uint8_t hidden[bitmap_size(MAXSPRITESONSCREEN)];
    bool any = false;
    nnb_zptrailfn_t alignTrail = nullptr;

    bool isHidden(int j) const { return any && bitmap_test(hidden, j); }

    void hide(int j)
    {
        if (!any)
            memset(hidden, 0, sizeof(hidden));
        any = true;
        bitmap_set(hidden, j);
    }

    void show(int j)
    {
        if (any)
            bitmap_clear(hidden, j);
    }

    void trail(int predicted, int match, nnb_zptrail_t const &route, int64_t wx, int64_t wy, int64_t wz)
    {
        bool const finished = route.flight >= 0 && route.head < 0;
        if (!(wx || wy || wz) && !finished)
            return;
        auto const &tip = route.tip;
        // A mod's smoke alone can fill 32 slots before its attached light
        // is encountered. Collect every visible child once. The renderer
        // can compact this scratch list in place when drawing the trail.
        int16_t pieces[MAXSPRITESONSCREEN];
        int count = 0;
        for (int j = 0; j < spritesortcnt; ++j)
        {
            // Until confirmation, the preview can share its slot with
            // an unrelated sprite in the match. The two can also assign
            // different slots to the same missile.
            bool fromRun;
            int const maker = NNB_AheadTsMaker(j, &fromRun);
            int const parent = fromRun ? predicted : match;
            auto const &t = tsprite[j];
            if (parent < 0 || t.owner == parent || maker != parent)
                continue;
            if (alignTrail && !isHidden(j))
                pieces[count++] = (int16_t)j;
            if (((int64_t)t.x - tip.x) * wx + ((int64_t)t.y - tip.y) * wy + (((int64_t)t.z - tip.z) >> 4) * wz > 0)
                hide(j);
        }
        // The last live child may be gone while the displayed projectile
        // is still in flight. Its attached effects still need a draw pass.
        if (alignTrail && (finished || route.step.x || route.step.y))
            alignTrail(*this, route, pieces, count);
    }

    void apply() const
    {
        if (any)
            for (int j = spritesortcnt - 1; j >= 0; --j)
                if (bitmap_test(hidden, j))
                    tsprite[j] = tsprite[--spritesortcnt];
    }
};

// For the picture: the projectiles catching up drawn where they are on their
// way (after the game has put its sprites in the tsprites, smoothed).
// What such a projectile made (a rocket's smoke, a fireball's flames) is
// where the projectile is, not where it is drawn: the smoke the match made
// as it moved the rocket on by its shooter's lag, or the run made as it ran
// the match's rocket on to this player's time, lay ahead of the rocket drawn
// sliding in (Duke's rocket: its smoke up to 1284 units ahead of it, and
// the rocket caught up with it). It is left out of the picture until the
// projectile drawn has passed it: it shows behind it, where it stays.
static inline void NNB_ZpCatchTsprites(uint32_t now, nnb_zpcull_t &cull)
{
    auto &z = NNB_Zp();
    if (z.numCatch <= 0)
        return;
    for (auto &c : z.catchup)
    {
        if (!c.start)
            continue;
        uint32_t const age = now - c.start;
        if (age >= c.ms || sprite[c.sprite].statnum == MAXSTATUS || z.madeAs[c.sprite] != c.made)
        {
            static bool const log = getenv("NNB_FIRELOG") && atoi(getenv("NNB_FIRELOG")) >= 2;   // testing aid
            if (log)
                fprintf(stderr, "projectile drawn as caught up: sprite %d tile %d for %u of %u ms (%s)\n", c.sprite, c.picnum, age, c.ms,
                        age >= c.ms ? "done" : sprite[c.sprite].statnum == MAXSTATUS ? "gone" : "another sprite");
            c.start = 0;
            z.numCatch--;
            continue;
        }
        // What is left of the way, of 65536: as much as the time left, or
        // eased (smoothstep: no change of speed to see where it starts or
        // ends).
        int64_t left = ((int64_t)(c.ms - age) << 16) / c.ms;
        if (c.ease)
            left = (left * left >> 16) * (3 * 65536 - 2 * left) >> 16;
        int32_t ox = (int32_t)(c.dx * left >> 16), oy = (int32_t)(c.dy * left >> 16), oz = (int32_t)(c.dz * left >> 16);
        int16_t drawSect = sprite[c.sprite].sectnum;
        if (c.pathCount > 1)
        {
            for (int j = 0; j < spritesortcnt; ++j)
                if (tsprite[j].owner == c.sprite && !NNB_AheadTsMade(j))
                {
                    auto const &t = tsprite[j];
                    auto const point = NNB_ZpCatchPose(c, { t.x, t.y, t.z, t.sectnum, 0 }, age);
                    drawSect = point.sect;
                    ox = point.x - t.x;
                    oy = point.y - t.y;
                    oz = point.z - t.z;
                    break;
                }
        }
        // Where it is drawn: its first tsprite, or (not in the picture) the
        // sprite where it is, as far off.
        int32_t dx = sprite[c.sprite].x + ox, dy = sprite[c.sprite].y + oy, dz = sprite[c.sprite].z + oz;
        // The first of its tsprites is the sprite. One the game adds for it
        // that lies on the floor (Duke's and Ion Fury's shadow under a
        // projectile) stays there: lifted with the sprite, a grenade's
        // shadow hung in the air beside it.
        // (Not one the run ahead made of that number: another projectile.
        // A star thrown just now was drawn with the slide of the one before
        // it, stuck in a wall, and leapt 1150 units when that ended.)
        int head = -1;
        for (int j = 0; j < spritesortcnt; j++)
            if (tsprite[j].owner == c.sprite && !NNB_AheadTsMade(j))
            {
                tsprite[j].x += ox;
                tsprite[j].y += oy;
                if (head < 0 || (unsigned)tsprite[j].sectnum >= (unsigned)numsectors
                    || tsprite[j].z < getflorzofslope(tsprite[j].sectnum, tsprite[j].x, tsprite[j].y) - 256)
                    tsprite[j].z += oz;
                if (head < 0)
                {
                    head = j;
                    // The interpolated projectile belongs to the sector it
                    // occupied at this point on the simulated route. Keeping
                    // the authoritative final sector here makes TROR sprites
                    // render in the wrong stacked layer during catch-up; the
                    // x/y/z can then appear to jump to a different room.
                    dx = tsprite[j].x, dy = tsprite[j].y, dz = tsprite[j].z;
                    if (!c.pathCount)
                        drawSect = tsprite[j].sectnum;
                    int16_t actual = drawSect;
                    updatesectorz(dx, dy, dz, &actual);
                    if ((unsigned)actual < (unsigned)numsectors)
                        drawSect = actual;
                    if ((unsigned)drawSect < (unsigned)numsectors)
                        tsprite[j].sectnum = drawSect;
                }
                if ((unsigned)drawSect < (unsigned)numsectors && !bitmap_test(gotsector, drawSect))
                    cull.hide(j);
            }
        // The way still to go, from where it is drawn (z as x and y).
        int64_t const wx = -(int64_t)ox, wy = -(int64_t)oy, wz = -(int64_t)oz >> 4;
        if (wx * wx + wy * wy + wz * wz < 32 * 32)
            continue;
        vec3_t step = {};
        if (cull.alignTrail && c.pathCount > 1 && !c.path[1].snap)
            step = { c.path[1].x - c.path[0].x, c.path[1].y - c.path[0].y, c.path[1].z - c.path[0].z };
        cull.trail(c.sprite, c.sprite, { c.picnum, { dx, dy, dz }, step, -1, 0., head }, wx, wy, wz);
    }
}

// The weapon is about to be run ahead from where the match is now: <tick> is
// the first tick the match has not run.
static inline void NNB_ZpBegin(int32_t tick)
{
    NNB_Zp().effects.pass++;
    NNB_Zp().effects.from = tick;
}

static inline void NNB_AheadMatchTick(void);   // nnbahead.h

// The match is about to run a tick (for the first time, or again).
static inline void NNB_ZpTick(void)
{
    NNB_Zp().effects.run++;
    NNB_AheadMatchTick();
}

// A seed for a tick of the weapon run ahead: the same each time that tick is
// run, so that a sword does not change its swing from one run to the next.
static inline int32_t NNB_ZpSeed(int32_t tick)
{
    uint32_t h = (uint32_t)tick * 2654435761u + 0x9e3779b9u;
    h ^= h >> 15;
    return (int32_t)(h * 2246822519u ^ h >> 13);
}

static inline void NNB_ZpLog(char const *what, int32_t tick, int32_t key, int32_t shownTick)
{
    static char const *const on = getenv("NNB_FIRELOG");
    if (on && atoi(on) > 0)
        fprintf(stderr, "zeroping %s: tick %d key %d:%d shown for %d at %u ms\n", what, (int)tick, (int)(key >> 24),
                (int)(key & 0xffffff), (int)shownTick, (unsigned)timerGetTicks());
}

// Testing aid (NNB_WEAPONLOG=1): the frame of this player's weapon that is
// drawn, each time it changes, and whether it is the run ahead's. How long a
// frame stays and whether one comes back is what shows a weapon that stops
// for the ping.
static inline void NNB_ZpDrawnLog(int weapon, int state, int frame, bool ahead)
{
    static bool const on = getenv("NNB_WEAPONLOG") && atoi(getenv("NNB_WEAPONLOG")) > 0;
    static int last[4] = { -1, -1, -1, -1 };
    static unsigned pictures;   // drawn since the last change: many means the weapon stood still on the screen
    if (!on)
        return;
    pictures++;
    if (last[0] == weapon && last[1] == state && last[2] == frame && last[3] == (int)ahead)
        return;
    last[0] = weapon, last[1] = state, last[2] = frame, last[3] = ahead;
    fprintf(stderr, "weapon drawn: %d %d %d %s at %u ms after %u pictures\n", weapon, state, frame, ahead ? "ahead" : "match", (unsigned)timerGetTicks(), pictures);
    pictures = 0;
}

// <key> has just been shown for <tick>.
static inline void NNB_ZpNote(int32_t tick, int32_t key, int32_t press = -1)
{
    NNB_Zp().effects.note(tick, key, press);
    NNB_ZpLog("shown", tick, key, tick);
}

static inline bool NNB_ZpShownBefore(int32_t tick, int32_t key, int32_t press = -1)
{
    return NNB_Zp().effects.replay(tick, key, press);
}

// The weapon run ahead did <key> in <tick>. True: for the first time, show it.
static inline bool NNB_ZpAhead(int32_t tick, int32_t key, int32_t press = -1)
{
    if (NNB_ZpShownBefore(tick, key, press))
        return false;
    NNB_ZpNote(tick, key, press);
    return true;
}

// For a game whose prediction of this player plays the player's own sounds
// itself (Duke Nukem 3D, Ion Fury), beside the match run ahead (nnbahead.h),
// which hears the same shot in its run: whether <key> was shown for <tick>
// itself and the match has not done it yet. The prediction notes what it
// plays (NNB_ZpNote), so the run ahead does not give it again, and asks this
// before it plays, for what the run ahead gave first. Each of its ticks comes
// once, in a pass of its own: the near ticks of NNB_ZpShownBefore would take
// a pistol's next shot for the one before it.
static inline bool NNB_ZpShownAt(int32_t tick, int32_t key, int32_t press = -1)
{
    return NNB_Zp().effects.shownAt(tick, key, press);
}

// The match does <key> in <tick> for this player. True: it was shown before.
// A tick the match runs a second time (it took the host's state) finds what
// its first run found.
static inline bool NNB_ZpMatch(int32_t tick, int32_t key, int32_t press = -1)
{
    int32_t first;
    bool const found = NNB_Zp().effects.match(tick, key, first, press);
    if (!found || first >= 0)
        NNB_ZpLog(found ? "matched" : "missed", tick, key, first);
    return found;
}

// The match makes a spark or smoke (or, <blood>, blood) for a shot of this
// player's in <tick>. True: it is not to be drawn, the shot was seen already.
// The two can differ: the match spreads its shots by its own random numbers.
// Blood that was shown as a spark is drawn; a spark that comes a round trip
// after the blood of the same shot would only look like another shot.
static inline bool NNB_ZpMatchHit(int32_t tick, bool blood)
{
    return NNB_ZpMatch(tick, blood ? NNB_ZP_BLOOD : NNB_ZP_PUFF) || (!blood && NNB_ZpMatch(tick, NNB_ZP_BLOOD));
}

// As NNB_ZpMatch; and when no run showed it first, it is noted as the
// match's own: a run behind the match (one in two parts, a frame apart, that
// started before the match ran <tick>) does not show it again when it gets
// to <tick> (NNB_ZpShownBefore, s.match). For messages, shown twice in plain
// sight (Ion Fury's list counted a pickup "x2"). (Not for sounds: the near
// ticks would take a pistol's next shot for this one.)
static inline bool NNB_ZpMatchOrOwn(int32_t tick, int32_t key, int32_t press = -1)
{
    if (NNB_ZpMatch(tick, key, press))
        return true;
    NNB_Zp().effects.note(tick, key, press, true);
    return false;
}

// A kind of sprite this module stands for: <count> tiles from <first>.
static inline void NNB_ZpKind(int first, int count)
{
    auto &z = NNB_Zp();
    if (first < 0 || first >= MAXTILES || count < 1)
        return;
    for (int k = 0; k < z.numKinds; k++)
        if (first >= z.kind[k].first && first + count <= z.kind[k].first + z.kind[k].count)
            return;
    auto &k = z.kind[z.numKinds < NNB_ZP_KINDS ? z.numKinds++ : NNB_ZP_KINDS - 1];
    k.first = (int16_t)first, k.count = (int16_t)count;
}

static inline bool NNB_ZpIsKind(int pic)
{
    auto const &z = NNB_Zp();
    for (int k = 0; k < z.numKinds; k++)
        if (pic >= z.kind[k].first && pic < z.kind[k].first + z.kind[k].count)
            return true;
    return false;
}

static inline nnb_carframe_t NNB_AheadTrainFrame(int sect);

// Show an impact: a short animation at a place, from now on.
static inline void NNB_ZpImpact(nnb_zpimpact_t const &what, bool ownTile = true)
{
    if ((unsigned)what.sect >= (unsigned)numsectors || what.frames < 1)
        return;
    // A general-purpose particle tile can also be used for unrelated effects.
    if (ownTile)
        NNB_ZpKind(what.picnum, what.dress ? 1 : what.frames);
    auto &z = NNB_Zp();
    auto &i = z.impact[z.nextImpact];
    z.nextImpact = (z.nextImpact + 1) % NNB_ZP_IMPACTS;
    i = what;
    // Sample the hit sector, never the shooter's. A shot out of a window
    // can hit the stationary tunnel while the player rides past it.
    i.car = NNB_AheadTrainFrame(i.sect);
    i.shotSlot = z.effects.lastShot;
    i.shotGroup = z.effects.currentShot();
    i.start = NNB_ActiveTimestamp(timerGetTicks());
}

// The run ahead of what this player does to the world (nnbahead.h, included
// at the end).
extern int g_nnbAhead;
static inline void NNB_AheadSpawned(int i);
static inline void NNB_AheadCause(int i, int cause);
static inline void NNB_AheadHideTsprites(void);
static inline void NNB_AheadAddTsprites(nnb_zpcull_t &cull);

// Only match ticks belong in the host/client hit comparison. The two
// prediction passes can each replay a remote shot several times, with the
// other players in their displayed positions and no history rewind.
static inline bool NNB_LogMatchShot()
{
    static bool const enabled = getenv("NNB_REWINDLOG") && atoi(getenv("NNB_REWINDLOG")) != 0;
    return enabled && !g_nnbAhead;
}

// The match's own sprite <i> shows what this computer has shown already.
static inline void NNB_ZpHide(int i, bool ownTile = true)
{
    if ((unsigned)i >= MAXSPRITES)
        return;
    if (ownTile)
        NNB_ZpKind(sprite[i].picnum, 1);
    auto &z = NNB_Zp();
    if (!z.hidden[i])
        z.numHidden++;
    z.hidden[i] = true;
    z.hiddenAt[i] = timerGetTicks();
}

// The game has just made sprite <i>: its place may have held one that was not
// drawn. (In the one function of each game that makes sprites.)
static inline void NNB_ZpSpawn(int i)
{
    NNB_AheadSpawned(i);
    auto &z = NNB_Zp();
    if (!g_nnbAhead && (unsigned)i < MAXSPRITES)
    {
        z.madeAs[i]++;
        z.cause1[i] = 0;
    }
    if (z.causeNow1 > 0)
        NNB_AheadCause(i, z.causeNow1 - 1);
    if (z.watching && z.numWatched < (int)(sizeof(z.watched) / sizeof(z.watched[0])))
        z.watched[z.numWatched++] = (int16_t)i;
    // A speculative allocation is rolled back. It cannot replace the hidden
    // match sprite whose slot the speculative world temporarily reused.
    if (g_nnbAhead || z.numHidden <= 0 || (unsigned)i >= MAXSPRITES || !z.hidden[i])
        return;
    z.hidden[i] = false;
    z.numHidden--;
}

// The game is about to run something of sprite <i>'s own (a callback of
// Blood's for it): what that makes is of <i>'s making, where its owner names
// nothing (NNB_AheadOwner). Returns what to give NNB_ZpCauseEnd after it.
static inline int NNB_ZpCauseBegin(int i)
{
    auto &z = NNB_Zp();
    int const was = z.causeNow1;
    z.causeNow1 = (unsigned)i < MAXSPRITES ? i + 1 : 0;
    return was;
}
static inline void NNB_ZpCauseEnd(int was) { NNB_Zp().causeNow1 = was; }

// The sprites made between NNB_ZpWatch() and NNB_ZpWatched(): what one call
// of the game made (a player's weapon firing), however it made them. Up to
// <max> of them in <out>; returns how many.
static inline void NNB_ZpWatch(void)
{
    auto &z = NNB_Zp();
    z.watching = true;
    z.numWatched = 0;
}

static inline int NNB_ZpWatched(int16_t *out, int max)
{
    auto &z = NNB_Zp();
    z.watching = false;
    int const n = z.numWatched < max ? z.numWatched : max;
    for (int k = 0; k < n; k++)
        out[k] = z.watched[k];
    z.numWatched = 0;
    return n;
}

static inline bool NNB_ZpIsHidden(int i)
{
    return (unsigned)i < MAXSPRITES && NNB_Zp().hidden[i];
}

static inline bool NNB_ZpHidden(nnb_zeroping_t &z, int i, uint32_t now)
{
    if ((unsigned)i >= MAXSPRITES || !z.hidden[i])
        return false;
    if (sprite[i].statnum != MAXSTATUS && now - z.hiddenAt[i] < NNB_ZP_HIDE_MS)
        return true;
    NNB_ZpSpawn(i);
    return false;
}

// For the picture: first thing in the game's function that looks through the
// tsprites (between renderDrawRoomsQ16 and renderDrawMasks).
static inline void NNB_ZpHideTsprites(void)
{
    if (g_nnbAhead)   // (the game's sprite pass on a run's sprites)
        return;
    auto &z = NNB_Zp();
    // The engine collects sprites in visible sectors. The muzzle may
    // still be visible through a portal after the real missile has left
    // the room. Offer it to the normal game sprite pass once.
    if (z.numCatch)
    {
        uint32_t const now = timerGetTicks();
        for (auto const &c : z.catchup)
        {
            if (!c.start || c.pathCount < 2 || now - c.start >= c.ms || spritesortcnt >= maxspritesonscreen - 1
                || z.madeAs[c.sprite] != c.made)
                continue;
            auto const &s = sprite[c.sprite];
            if (s.statnum == MAXSTATUS || (s.cstat & 32768) || (unsigned)s.sectnum >= (unsigned)numsectors
                || bitmap_test(gotsector, s.sectnum))
                continue;
            auto const p = NNB_ZpCatchPose(c, { s.x, s.y, s.z, s.sectnum, 0 }, now - c.start);
            if ((unsigned)p.sect < (unsigned)numsectors && bitmap_test(gotsector, p.sect))
            {
                int j = 0;
                while (j < spritesortcnt && tsprite[j].owner != c.sprite) ++j;
                if (j == spritesortcnt)
                    renderAddTSpriteFromSprite(c.sprite);
            }
        }
    }
    NNB_AheadHideTsprites();
    if (z.numHidden <= 0)
        return;
    uint32_t const now = timerGetTicks();
    for (int j = spritesortcnt - 1; j >= 0; j--)
        if (NNB_ZpHidden(z, tsprite[j].owner, now))
            tsprite[j] = tsprite[--spritesortcnt];
}

// And last thing in it: the projectiles catching up are put on their way, and
// the impacts are added, finished as they are.
static inline void NNB_ZpAddTsprites(nnb_zptrailfn_t alignTrail = nullptr,
                                     void (*alignMatch)(nnb_zpcull_t const &, int) = nullptr)
{
    auto &z = NNB_Zp();
    if (g_nnbAhead)
        return;
    uint32_t const now = timerGetTicks();
    nnb_zpcull_t cull;
    cull.alignTrail = alignTrail;
    int const matchCount = spritesortcnt;
    NNB_AheadAddTsprites(cull);
    NNB_ZpCatchTsprites(now, cull);
    // At this point even a remote projectile has its final position.
    // Keep the original range separate from predicted copies of its slot.
    if (alignMatch)
        alignMatch(cull, matchCount);

    // Testing aid: NNB_TSWATCH=<tile>[,<tiles>] prints where each sprite of
    // that tile (or of the seven after it, or of <tiles> from it: the views of
    // one that turns, the frames of an animation) is drawn, picture by
    // picture (a projectile that stops or jumps on its way).
    static int tsWatch = -2, tsTiles = 8;
    if (tsWatch == -2)
    {
        char const *const w = getenv("NNB_TSWATCH");
        tsWatch = w ? atoi(w) : -1;
        if (w && strchr(w, ','))
            tsTiles = max(atoi(strchr(w, ',') + 1), 1);
    }
    // Timestamp once per picture. An old puff can still be rising when a
    // different shot hits. Identify a projected sprite by the original shot
    // even when both use the same free sprite number.
    double const picture = tsWatch >= 0 ? timerGetFractionalTicks() : 0.;
    auto watch = [&](int j, int preview, int maker) {
        auto const &t = tsprite[j];
        if ((unsigned)(t.picnum - tsWatch) < (unsigned)tsTiles)
            fprintf(stderr, "tswatch: at %.1f ms sprite %d at %d %d %d tile %d (%d) stat %d type %d preview %d maker %d\n",
                    picture, t.owner, t.x, t.y, t.z, t.picnum, j, t.statnum, t.lotag, preview, maker);
    };
    if (tsWatch >= 0)
        for (int j = 0; j < spritesortcnt; ++j)
            if (!cull.isHidden(j))
                watch(j, -1, NNB_AheadTsMaker(j));
    cull.apply();

    int owner = -1;
    for (auto &i : z.impact)
    {
        if (!i.start)
            continue;
        if (z.effects.skipped(i.shotSlot, i.shotGroup))
        {
            i.start = 0;
            continue;
        }
        int const age = (int)(now - i.start);
        int const frame = age / (i.msPerFrame > 0 ? i.msPerFrame : 1);
        int32_t const z = i.z + (int32_t)((i.zvel + (int64_t)i.zacc * age / 2000) * age / 1000);
        if (age < 0 || (i.lifeMs ? age >= i.lifeMs : frame >= i.frames) || (i.zacc > 0 && z > i.floorz))
        {
            i.start = 0;
            continue;
        }
        if (!bitmap_test(gotsector, i.sect) || spritesortcnt >= maxspritesonscreen)
            continue;
        if (owner < 0)
        {
            // The renderers look up what is attached to a sprite by its number:
            // one that is not in use has nothing attached.
            for (owner = MAXSPRITES - 1; owner > 0 && sprite[owner].statnum != MAXSTATUS;)
                owner--;
            spriteext[owner] = {};
            spritesmooth[owner] = {};
        }
        auto &t = tsprite[spritesortcnt++];
        memset(&t, 0, sizeof(t));
        t.x = i.x + (int32_t)((int64_t)i.xvel * age / 1000);
        t.y = i.y + (int32_t)((int64_t)i.yvel * age / 1000);
        t.z = z;
        t.sectnum = i.sect;
        t.ang = i.ang;
        t.picnum = i.picnum + frame % i.frames;
        t.cstat = i.cstat;
        t.xrepeat = i.xrepeat;
        t.yrepeat = i.yrepeat;
        t.pal = i.pal;
        t.blend = i.blend;
        t.shade = i.shade;
        t.clipdist = 0;
        t.owner = owner;
        t.statnum = 0;
        t.extra = -1;
        if (i.dress)
            i.dress(i, frame % i.frames, &t);
        // Include the smoke's rise and the spark's own velocity, then
        // follow the rendered walls from the original sample on every draw.
        i.car.placeSprite(t);
        if (tsWatch >= 0)
        {
            auto const &ledger = NNB_Zp().effects;
            auto const *s = i.shotGroup && (unsigned)i.shotSlot < NNB_ZP_SHOWN ? &ledger.shown[i.shotSlot] : nullptr;
            watch(spritesortcnt - 1, s && s->group == i.shotGroup ? s->first : -1, -1);
        }
    }
}

#include "nnbahead.h"

#endif
