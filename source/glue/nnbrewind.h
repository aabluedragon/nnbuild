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
    NNB_REWIND_PLAYERS = 16,
    NNB_REWIND_SLACK = 3,       // ticks a player may claim beyond what the host works out
};

typedef struct
{
    int32_t tick;               // the tick at whose start the player was here (-1: none)
    int32_t x, y, z;
    int32_t sect;
    int32_t ok;                 // alive, and not moved in one step since (a teleport, a new life)
} nnb_rewindat_t;

typedef struct
{
    nnb_rewindat_t at[NNB_REWIND_PLAYERS][NNB_REWIND_TICKS];
} nnb_rewind_t;

// Nothing kept (a new count of ticks: a level, a newcomer taken in; on every
// machine at the same tick).
static inline void NNB_RewindReset(nnb_rewind_t *rw)
{
    memset(rw, 0, sizeof(*rw));
    for (auto &player : rw->at)
        for (auto &at : player)
            at.tick = -1;
}

// After tick <tick>-1 has run: where player <p> is at the start of tick
// <tick>. <alive>: it can be hit. <jump>: a step longer than this in x or y
// is not a walk (a teleport, a new life): what was kept before is forgotten,
// so that nobody is shot at the place it has left that way.
static inline void NNB_RewindRecord(nnb_rewind_t *rw, int p, int32_t tick, int32_t x, int32_t y, int32_t z, int32_t sect, bool alive,
                                    int32_t jump)
{
    if ((unsigned)p >= NNB_REWIND_PLAYERS)
        return;
    nnb_rewindat_t *const slot = &rw->at[p][tick & (NNB_REWIND_TICKS - 1)];
    nnb_rewindat_t const *const prev = &rw->at[p][(tick - 1) & (NNB_REWIND_TICKS - 1)];
    bool const jumped = prev->tick == tick - 1 && prev->ok && (abs(x - prev->x) > jump || abs(y - prev->y) > jump);
    if (!alive || jumped)
        for (auto &at : rw->at[p])
            at.ok = 0;
    slot->tick = tick;
    slot->x = x;
    slot->y = y;
    slot->z = z;
    slot->sect = sect;
    slot->ok = alive ? 1 : 0;
}

// Where player <p> was at the start of tick <tick>, or NULL if that is not
// kept (too long ago, or it has teleported or died since).
static inline const nnb_rewindat_t *NNB_RewindAt(const nnb_rewind_t *rw, int p, int32_t tick)
{
    if ((unsigned)p >= NNB_REWIND_PLAYERS || tick < 0)
        return nullptr;
    nnb_rewindat_t const *const at = &rw->at[p][tick & (NNB_REWIND_TICKS - 1)];
    return at->tick == tick && at->ok ? at : nullptr;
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

#endif
