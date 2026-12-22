// NNBuild: the looping sounds the game logic has on (a door's grind, a lift's
// hum, a train's rumble), as a part of the state of the match, in the games
// whose own sounds are not (Shadow Warrior, Blood, PowerSlave; Duke Nukem 3D,
// Ion Fury and Redneck Rampage keep a record of their own, g_simSounds).
//
// A loop is the game logic's to start and to stop: a door starts its grind
// when it starts to move and stops it when it stops. A player that took the
// host's state of a later tick without running the ones between (the state
// stream's jump when far behind, glue/nnbstream.h) never ran the tick that
// stopped it, and heard the grind for the rest of the match; one that jumped
// over a start heard nothing. So the game logic notes here each loop it starts
// and stops, on every computer alike (whether this computer plays sound or
// not: a host without sound sends the same record), the record goes with the
// state (section "LOOP", NNB_SimLoopsWrite / NNB_SimLoopsRead), and once the
// state is the present's again (glue/nnbresync.h, NNB_ResyncSettled) the game
// makes what it plays agree with it (NNB_SimLoopsSettle).
//
// Not in the match run ahead (glue/nnbahead.h): what it does is not the
// match's, and its state is taken back after it.
#pragma once
#ifndef nnbsimloops_h_
#define nnbsimloops_h_

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nnbahead.h"   // g_nnbAhead
#include "nnbstate.h"

#define NNB_SIMLOOPS_MAX 64

struct nnb_simloop_t
{
    int16_t owner;   // a sprite
    int16_t sound;
    int16_t chan;    // the game's channel of that sprite, or 0
    int16_t extra;   // the game's own (Shadow Warrior: the flags it was played with)
};

struct nnb_simloops_t
{
    int32_t count;
    nnb_simloop_t e[NNB_SIMLOOPS_MAX];
};

static inline void NNB_SimLoopsReset(nnb_simloops_t *r)
{
    memset(r, 0, sizeof(*r));
}

// Testing aid: NNB_LOOPLOG=1 tells each change of the record.
static inline bool NNB_SimLoopsLog(void)
{
    static int const log = getenv("NNB_LOOPLOG") ? atoi(getenv("NNB_LOOPLOG")) : 0;
    return log != 0;
}

// The game logic started loop <sound> on <owner>'s channel <chan> (it takes
// the place of whatever that channel had).
static inline void NNB_SimLoopOn(nnb_simloops_t *r, int owner, int sound, int chan, int extra = 0)
{
    if (g_nnbAhead || owner < 0)
        return;
    if (NNB_SimLoopsLog())
        fprintf(stderr, "loop record: on, sprite %d sound %d channel %d\n", owner, sound, chan);
    for (int i = 0; i < r->count; i++)
        if (r->e[i].owner == owner && r->e[i].chan == chan)
        {
            r->e[i].sound = (int16_t)sound;
            r->e[i].extra = (int16_t)extra;
            return;
        }
    if (r->count >= NNB_SIMLOOPS_MAX)
    {
        memmove(&r->e[0], &r->e[1], sizeof(r->e[0]) * (NNB_SIMLOOPS_MAX - 1));
        r->count--;
    }
    r->e[r->count++] = { (int16_t)owner, (int16_t)sound, (int16_t)chan, (int16_t)extra };
}

// The game logic stopped what <owner> had on channel <chan> (-1: on every
// channel), or played something there that does not loop.
static inline void NNB_SimLoopOff(nnb_simloops_t *r, int owner, int chan)
{
    if (g_nnbAhead)
        return;
    int out = 0;
    for (int i = 0; i < r->count; i++)
        if (!(r->e[i].owner == owner && (chan < 0 || r->e[i].chan == chan)))
            r->e[out++] = r->e[i];
    if (NNB_SimLoopsLog() && out != r->count)
        fprintf(stderr, "loop record: off, sprite %d channel %d\n", owner, chan);
    r->count = out;
}

static inline bool NNB_SimLoopIs(nnb_simloops_t const *r, int owner, int sound, int chan)
{
    for (int i = 0; i < r->count; i++)
        if (r->e[i].owner == owner && r->e[i].sound == sound && (chan < 0 || r->e[i].chan == chan))
            return true;
    return false;
}

// The record as a section of the state (one size always: a state stream
// difference finds it in the same place).
static inline void NNB_SimLoopsWrite(nnb_statewriter_t *sw, nnb_simloops_t const *r)
{
    NNB_StateAdd(sw, "LOOP", r, (int32_t)sizeof(*r));
}

// From a state that has the section; false (the record as it was) if it has
// none (a state of a program without it: then nothing is to be settled).
static inline bool NNB_SimLoopsRead(nnb_simloops_t *r, uint8_t const *section, int32_t size)
{
    if (!section || size != (int32_t)sizeof(*r))
        return false;
    memcpy(r, section, sizeof(*r));
    if (r->count < 0 || r->count > NNB_SIMLOOPS_MAX)
        r->count = 0;
    return true;
}

// Makes what this computer plays agree with the record. The game gives
//   void eachPlaying(F f)   calls f(owner, sound, chan) for each loop it plays
//                           on a sprite of the world (not a player's own, not
//                           an ambience the game keeps up by itself)
//   void stop(int owner, int sound, int chan)
//   void start(nnb_simloop_t const &e)   (the owner still there)
//   bool there(int owner)   the sprite is in the world
// Loops played that the record has not are stopped; those the record has and
// nothing plays are started.
template <typename Game>
static inline void NNB_SimLoopsSettle(nnb_simloops_t const *r, Game &g)
{
    struct Stop
    {
        int16_t owner, sound, chan;
    };
    Stop stops[NNB_SIMLOOPS_MAX];
    int numStops = 0;
    g.eachPlaying([&](int owner, int sound, int chan) {
        if (!NNB_SimLoopIs(r, owner, sound, chan) && numStops < NNB_SIMLOOPS_MAX)
            stops[numStops++] = { (int16_t)owner, (int16_t)sound, (int16_t)chan };
    });
    for (int i = 0; i < numStops; i++)
        g.stop(stops[i].owner, stops[i].sound, stops[i].chan);

    for (int i = 0; i < r->count; i++)
    {
        nnb_simloop_t const e = r->e[i];
        if (!g.there(e.owner))
            continue;
        bool playing = false;
        g.eachPlaying([&](int owner, int sound, int chan) {
            if (owner == e.owner && sound == e.sound && chan == e.chan)
                playing = true;
        });
        if (!playing)
            g.start(e);
    }
}

#endif
