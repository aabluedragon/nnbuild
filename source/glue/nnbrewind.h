// Lag compensation for every game (Duke Nukem 3D / Ion Fury, Shadow Warrior,
// Blood, Redneck Rampage, Exhumed): a shot hits what the shooter saw.
//
// A player sees the others where they were a few ticks ago: the newest tick
// its own machine has run, while the input it makes now is played by the
// match some ticks later (the way to the host, and the little its inputs are
// sent ahead of their ticks). Without this a player has to aim ahead of a
// running target by its own latency.
//
// With it, every input says how many ticks old the view was that it was made
// in (a few bits the player's machine fills in: the number of the input minus
// the ticks it has run), and every machine keeps where each player was at the
// start of the last ticks. When a player's weapon is fired, the other players
// are put back where they were that many ticks ago, for the length of the
// shot, and returned. Every machine does the same from the same inputs, so
// the match stays the same on all of them, with its sounds and its blood.
//
// How old a view is: the round trip time, and as many ticks as the player's
// inputs reach the host ahead of their own (async netplay sends them a little
// ahead, and further ahead on a connection that loses packets or delivers
// them unevenly). Measured in Duke at 30 ticks a second: 4 to 5 ticks at a
// round trip of 40 ms, 6 at 120 ms, 10 at 200 ms, and 10 to 13 at 120 ms with
// 3% of the packets lost and 20 ms of jitter.
//
// The host knows both parts (the round trip time from the transport, and how
// far ahead of its tick each input came), so it bounds what a player may
// claim by their sum and NNB_REWIND_SLACK ticks, and by NNB_REWIND_MAX ticks
// in any case; a view older than that is tried as if it were that old. The
// bound is there against a changed program that claims an old view to shoot
// players where they no longer are, and it must not be tight: a shot tried
// one tick short misses a running target as surely as one not put back at
// all. The host clears the bits altogether when it was told --nolagcomp, and
// they are zero in lockstep, whose inputs are not the host's to change.
//
// Header-only, no engine headers needed.
#pragma once
#include "nnbslots.h"
#ifndef nnbrewind_h_
#define nnbrewind_h_

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum
{
    NNB_REWIND_TICKS = 32,      // ticks kept (a power of two; more than NNB_REWIND_MAX and a few, for a game
                                // whose shot is traced a tick or two after the input that fired it: Exhumed's bullets)
    NNB_REWIND_MAX = 15,        // the oldest view a shot is tried against, in ticks (all the bits hold)
    NNB_REWIND_BITS = 0xf,      // the bits of an input that carry it
    NNB_REWIND_PLAYERS = NNB_MAX_SLOTS,
    NNB_REWIND_SLACK = 3,       // ticks a player may claim beyond what the host works out
};

typedef struct
{
    int32_t tick;               // the tick at whose start the player was here (-1: none)
    int32_t x, y, z;
    int32_t sect;
    int32_t ok;                 // alive
    int32_t since;              // the first tick of the walk this place belongs to: the player has not died,
                                // been moved in one step (a teleporter) or begun a new life from then to <tick>
} nnb_rewindat_t;

typedef struct
{
    nnb_rewindat_t at[NNB_REWIND_PLAYERS][NNB_REWIND_TICKS];
    int32_t now;                // the tick last recorded: the one being run (-1: none)
} nnb_rewind_t;

// Nothing kept (a new count of ticks: a level, a newcomer taken in; on every
// machine at the same tick).
static inline void NNB_RewindReset(nnb_rewind_t *rw)
{
    memset(rw, 0, sizeof(*rw));
    for (auto &player : rw->at)
        for (auto &at : player)
            at.tick = -1;
    rw->now = -1;
}

// After tick <tick>-1 has run: where player <p> is at the start of tick
// <tick>. <alive>: it can be hit. <jump>: a step longer than this in x or y
// is not a walk (a teleport, a new life): a shot is not tried against a place
// the player has left that way, nor against one from before it last died.
//
// Nothing is rubbed out for that: each place says since which tick the player
// has walked without a break (<since>), and NNB_RewindAt asks the newest one.
// A machine that takes a state of an earlier tick runs the ticks since again
// (the state stream, several times a second), and those ticks must find what
// they found the first time, and what the host found: a death in a tick that
// is about to be run again has not happened yet.
static inline void NNB_RewindRecord(nnb_rewind_t *rw, int p, int32_t tick, int32_t x, int32_t y, int32_t z, int32_t sect, bool alive,
                                    int32_t jump)
{
    if ((unsigned)p >= NNB_REWIND_PLAYERS || tick < 0)
        return;
    rw->now = tick;
    nnb_rewindat_t *const slot = &rw->at[p][tick & (NNB_REWIND_TICKS - 1)];
    // The place before this one: of the tick before, or of the last tick kept
    // when ticks were left out (a machine that was behind and went straight to
    // the host's state: it has no places of the ticks it never ran).
    nnb_rewindat_t const *prev = nullptr;
    int32_t steps = 1;
    for (; steps < NNB_REWIND_TICKS && steps <= tick; steps++)
    {
        nnb_rewindat_t const *const at = &rw->at[p][(tick - steps) & (NNB_REWIND_TICKS - 1)];
        if (at->tick == tick - steps)
        {
            prev = at;
            break;
        }
    }
    int64_t const maxDisplacement = (int64_t)jump * steps;
    bool const walked = alive && prev && prev->ok
        && llabs((int64_t)x - prev->x) <= maxDisplacement
        && llabs((int64_t)y - prev->y) <= maxDisplacement;
    int32_t const since = walked ? prev->since : tick;
    slot->tick = tick;
    slot->x = x;
    slot->y = y;
    slot->z = z;
    slot->sect = sect;
    slot->ok = alive ? 1 : 0;
    slot->since = since;
}

// Where player <p> was at the start of tick <tick>, or NULL if that is not
// kept (too long ago, or it has teleported or died between then and the tick
// being run).
static inline const nnb_rewindat_t *NNB_RewindAt(const nnb_rewind_t *rw, int p, int32_t tick)
{
    if ((unsigned)p >= NNB_REWIND_PLAYERS || tick < 0 || tick > rw->now)
        return nullptr;
    nnb_rewindat_t const *const at = &rw->at[p][tick & (NNB_REWIND_TICKS - 1)];
    if (at->tick != tick || !at->ok)
        return nullptr;
    // The newest place of the player up to the tick being run says whether
    // its walk reaches back as far as <tick>. (Places of later ticks, left
    // from before a state of an earlier tick was taken, do not count.)
    if (rw->now - tick >= NNB_REWIND_TICKS)
        return nullptr;
    for (int32_t t = rw->now; t > tick; t--)
    {
        nnb_rewindat_t const *const newest = &rw->at[p][t & (NNB_REWIND_TICKS - 1)];
        if (newest->tick == t)
            return newest->ok && newest->since <= tick ? at : nullptr;
    }
    return at;
}

// What a player's machine puts into the input numbered <input> when it has
// run <ran> ticks: how many ticks old its view is.
static inline uint32_t NNB_RewindOwn(int32_t input, int32_t ran)
{
    int32_t const d = input - ran;
    return (uint32_t)(d < 0 ? 0 : d > NNB_REWIND_MAX ? NNB_REWIND_MAX : d);
}

// The host: what it lets a player's input claim. <rttMs>: that player's round
// trip time; <ticksASecond>: the game's; <lead>: how many ticks ahead of the
// tick the host was about to send that player's last input came (its number
// less the host's count of ticks sent); <off>: the host was told --nolagcomp.
static inline uint32_t NNB_RewindAllowed(uint32_t claimed, int rttMs, int ticksASecond, int32_t lead, bool off)
{
    if (off)
        return 0;
    int32_t most = ((rttMs < 0 ? 0 : rttMs) * ticksASecond + 999) / 1000 + (lead > 0 ? lead : 0) + NNB_REWIND_SLACK;
    if (most > NNB_REWIND_MAX)
        most = NNB_REWIND_MAX;
    claimed &= NNB_REWIND_BITS;
    return claimed > (uint32_t)most ? (uint32_t)most : claimed;
}

// ---------------------------------------------------------------------------
// Projectiles (--zeroping projectiles on the host: glue/nnbzpfields.h).
//
// A rocket, a grenade, a fireball is not tried against the past like a
// bullet: it flies. What a player saw when it fired is that player's view, a
// few ticks old (above); the match makes the projectile those ticks later. So
// the match makes it and at once moves it on by that many ticks (the game's
// own move of one tick, again and again), each step with the others put back
// where they stood at that step's tick (NNB_RewindAt), and returned after it.
// It then is where the shooter's own copy of it is (glue/nnbahead.h), and it
// hits what the shooter saw it hit, also one standing right in front.
//
// As QuakeWorld's KTX (2026) and the Unreal Tournament 4 netcode mods do, it is
// moved on by at most NNB_FF_CAP_MS: a projectile from far ahead would hit
// players who could not see it coming, and others see it leave the gun late.
// Beyond that the shooter leads its shots by the rest, as without it. The
// shooter is not put back (the projectile flies from where it stands), and
// what it hits during those steps is hit at once.
// ---------------------------------------------------------------------------
enum { NNB_FF_CAP_MS = 120 };

// How many ticks a projectile fired by an input whose view was <age> ticks old
// is moved on (0: none).
static inline int NNB_FfSteps(uint32_t age, int ticksASecond)
{
    int const cap = (NNB_FF_CAP_MS * ticksASecond + 500) / 1000;
    return (int)age < cap ? (int)age : cap;
}

// The tick at whose start the others stand for step <k> (1..steps) of a
// projectile made in tick <tick>: the step the projectile would have made in
// tick tick-steps+k-1 of the shooter's view.
static inline int32_t NNB_FfStepTick(int32_t tick, int steps, int k) { return tick - steps + k - 1; }

// The steps, the same in every game: for each, <rewind>(tick) puts the others
// where they stood at that tick, <move>() is one tick of the projectile,
// <back>() puts the others where they are; <flying>() false after a step: it
// hit something. Returns the step it hit something at, 0 when it made all of
// them.
template <class Rewind, class Move, class Back, class Flying>
static inline int NNB_FfMove(int32_t tick, int steps, Rewind rewind, Move move, Back back, Flying flying)
{
    for (int k = 1; k <= steps; k++)
    {
        rewind(NNB_FfStepTick(tick, steps, k));
        move();
        back();
        if (!flying())
            return k;
    }
    return 0;
}

#endif
