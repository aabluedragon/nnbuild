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

extern int g_nnbZeroPing;   // mmulti.cpp: --zeroping (glue/netargs.h)

enum
{
    NNB_ZP_SHOWN = 512,         // things shown that are remembered (a shotgun alone makes some 20 at once)
    NNB_ZP_NEAR = 8,            // the match may play what was shown this many ticks before or after
    NNB_ZP_LATE = 3,
    NNB_ZP_IMPACTS = 96,        // impacts in the picture at once
    NNB_ZP_HIDE_MS = 4000,      // no spark of the match lives longer than this
};

// What was shown. The low 24 bits are the game's own (a sound's number, a tile).
enum
{
    NNB_ZP_SHOT  = 1 << 24,     // a shot: its trace was run
    NNB_ZP_SOUND = 2 << 24,
    NNB_ZP_PUFF  = 3 << 24,     // a spark or smoke where a shot hit something solid
    NNB_ZP_BLOOD = 4 << 24,     // where it hit somebody
    NNB_ZP_FLASH = 5 << 24,
};

typedef struct
{
    int32_t tick;               // the tick it was shown for (-1: none)
    int32_t key;
    int32_t match;              // the tick in which the match did it (-1: not yet)
    uint32_t pass;              // the last run ahead in which it came by
    uint32_t run;               // the last run of a tick of the match in which it came by
} nnb_zpshown_t;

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
    uint32_t start;             // 0: free
} nnb_zpimpact_t;

typedef struct
{
    nnb_zpshown_t shown[NNB_ZP_SHOWN];
    int nextShown;
    uint32_t pass, run;
    int32_t from;                       // the first tick of the run ahead
    nnb_zpimpact_t impact[NNB_ZP_IMPACTS];
    int nextImpact;
    bool hidden[MAXSPRITES];            // the match's sprite is not drawn
    uint32_t hiddenAt[MAXSPRITES];
    int numHidden;
} nnb_zeroping_t;

inline nnb_zeroping_t &NNB_Zp()
{
    static nnb_zeroping_t z;
    static bool made;
    if (!made)
    {
        made = true;
        for (auto &s : z.shown)
            s.tick = -1;
    }
    return z;
}

// A new count of ticks (a level, a newcomer taken in).
static inline void NNB_ZpReset(void)
{
    auto &z = NNB_Zp();
    for (auto &s : z.shown)
        s.tick = -1;
    memset(z.impact, 0, sizeof(z.impact));
    memset(z.hidden, 0, sizeof(z.hidden));
    z.numHidden = 0;
}

// The weapon is about to be run ahead from where the match is now: <tick> is
// the first tick the match has not run.
static inline void NNB_ZpBegin(int32_t tick)
{
    NNB_Zp().pass++;
    NNB_Zp().from = tick;
}

// The match is about to run a tick (for the first time, or again).
static inline void NNB_ZpTick(void)
{
    NNB_Zp().run++;
}

// A seed for a tick of the weapon run ahead: the same each time that tick is
// run, so that a sword does not change its swing from one run to the next.
static inline int32_t NNB_ZpSeed(int32_t tick)
{
    uint32_t h = (uint32_t)tick * 2654435761u + 0x9e3779b9u;
    h ^= h >> 15;
    return (int32_t)(h * 2246822519u ^ h >> 13);
}

static inline bool NNB_ZpBetter(nnb_zpshown_t const &s, nnb_zpshown_t const *best, int32_t tick)
{
    return !best || (best->tick != tick && (s.tick == tick || s.tick < best->tick));
}

static inline void NNB_ZpLog(char const *what, int32_t tick, int32_t key, int32_t shownTick)
{
    static char const *const on = getenv("NNB_FIRELOG");
    if (on && atoi(on) > 0)
        fprintf(stderr, "zeroping %s: tick %d key %d:%d shown for %d at %u ms\n", what, (int)tick, (int)(key >> 24),
                (int)(key & 0xffffff), (int)shownTick, (unsigned)timerGetTicks());
}

// <key> has just been shown for <tick>.
static inline void NNB_ZpNote(int32_t tick, int32_t key)
{
    auto &z = NNB_Zp();
    z.shown[z.nextShown] = { tick, key, -1, z.pass, 0 };
    z.nextShown = (z.nextShown + 1) & (NNB_ZP_SHOWN - 1);
    NNB_ZpLog("shown", tick, key, tick);
}

// The weapon run ahead did <key> in <tick>. True: for the first time, show it.
static inline bool NNB_ZpAhead(int32_t tick, int32_t key)
{
    auto &z = NNB_Zp();
    nnb_zpshown_t *best = nullptr;
    for (auto &s : z.shown)
    {
        // What the match has done already is not done again. Something shown
        // for a tick the match has gone past without doing it is either a
        // little late or will never come; only then is this a new one.
        int const closest = s.tick < z.from ? NNB_ZP_LATE : NNB_ZP_NEAR;
        if (s.tick < 0 || s.key != key || s.match >= 0 || s.pass == z.pass || abs(s.tick - tick) > closest)
            continue;
        if (NNB_ZpBetter(s, best, tick))
            best = &s;
    }
    if (best)
    {
        best->pass = z.pass;
        best->tick = tick;
        return false;
    }
    NNB_ZpNote(tick, key);
    return true;
}

// The match does <key> in <tick> for this player. True: it was shown before.
// A tick the match runs a second time (it took the host's state) finds what
// its first run found.
static inline bool NNB_ZpMatch(int32_t tick, int32_t key)
{
    auto &z = NNB_Zp();
    nnb_zpshown_t *best = nullptr;
    for (auto &s : z.shown)
    {
        if (s.tick < 0 || s.key != key || s.run == z.run)
            continue;
        if (s.match == tick)
        {
            s.run = z.run;
            return true;
        }
        if (s.match < 0 && abs(s.tick - tick) <= NNB_ZP_NEAR && NNB_ZpBetter(s, best, tick))
            best = &s;
    }
    if (!best)
    {
        NNB_ZpLog("missed", tick, key, -1);
        return false;
    }
    NNB_ZpLog("matched", tick, key, best->tick);
    best->match = tick;
    best->run = z.run;
    return true;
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

// Show an impact: a short animation at a place, from now on.
static inline void NNB_ZpImpact(nnb_zpimpact_t const &what)
{
    if (what.sect < 0 || what.frames < 1)
        return;
    auto &z = NNB_Zp();
    auto &i = z.impact[z.nextImpact];
    z.nextImpact = (z.nextImpact + 1) % NNB_ZP_IMPACTS;
    i = what;
    i.start = timerGetTicks() | 1;
}

// The match's own sprite <i> shows what this computer has shown already.
static inline void NNB_ZpHide(int i)
{
    if ((unsigned)i >= MAXSPRITES)
        return;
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
    auto &z = NNB_Zp();
    if (z.numHidden <= 0 || (unsigned)i >= MAXSPRITES || !z.hidden[i])
        return;
    z.hidden[i] = false;
    z.numHidden--;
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
    auto &z = NNB_Zp();
    if (z.numHidden <= 0)
        return;
    uint32_t const now = timerGetTicks();
    for (int j = spritesortcnt - 1; j >= 0; j--)
        if (NNB_ZpHidden(z, tsprite[j].owner, now))
            tsprite[j] = tsprite[--spritesortcnt];
}

// And last thing in it: the impacts are added, finished as they are.
static inline void NNB_ZpAddTsprites(void)
{
    auto &z = NNB_Zp();
    uint32_t const now = timerGetTicks();
    int owner = -1;
    for (auto &i : z.impact)
    {
        if (!i.start)
            continue;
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
    }
}

#endif
