// The desync check of every game (Duke Nukem 3D / Ion Fury, Shadow Warrior,
// Blood, Redneck Rampage, Exhumed): one implementation, one wire format.
//
// Every tick each machine works out a few check values over the game's state
// (the game's own functions: what is worth checking differs per game) and
// records them here with the tick they belong to. The values it has not sent
// yet go out with its next packet, each with its tick; the values that come in
// are compared with this machine's own for the same tick, at once if this
// machine has been there already or as soon as it gets there. Tagging every
// value with its tick is what lets a player who joins late, or one whose
// packets come in bunches, be compared at all.
//
// Who is compared with whom follows who hears from whom: in a match run by a
// host every player sends to the host and the host to everyone, so the host
// compares every player with itself and a player compares itself with the host.
//
// On the wire, appended to a game packet (the reader is told where it ends):
//   [n 1] then n times: [tick 4][check 0 .. check count-1, <width> bytes each]
// n is 0 when this machine has nothing new.
//
// Header-only, no engine headers needed.
#pragma once
#include "nnbslots.h"
#ifndef nnbsynccheck_h_
#define nnbsynccheck_h_

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum
{
    NNB_SYNC_MAXCHECKS = 16,
    NNB_SYNC_MAXPLAYERS = NNB_MAX_SLOTS,
    NNB_SYNC_RING = 256,      // ticks of this machine's own values kept
    NNB_SYNC_EARLY = 64,      // ticks a player may be ahead of this machine
};

typedef struct
{
    int32_t  tick;            // -1: empty
    uint32_t v[NNB_SYNC_MAXCHECKS];
} nnb_syncrec_t;

typedef struct
{
    int count;                // check values a tick
    int width;                // bytes of each on the wire: 1, 2 or 4
    int perPacket;            // most ticks one packet carries
    int interval;             // ticks between two recorded ones (Shadow Warrior: 64)
    const char *const *names; // names of the checks, for the messages

    int32_t start;            // ticks before this one are not compared
    int32_t from[NNB_SYNC_MAXPLAYERS];   // ... nor a player's before this one (its state was repaired)
    int32_t sent;             // newest tick of this machine's that went out
    int32_t newest;           // newest tick of this machine's recorded
    nnb_syncrec_t mine[NNB_SYNC_RING];
    nnb_syncrec_t early[NNB_SYNC_MAXPLAYERS][NNB_SYNC_EARLY];   // heard before this machine got there

    // The state stream (nnbstream.h): players whose state the host's replaces
    // all the time anyway (on a player: the host's bit). A difference with
    // one of them is counted, not reported and not kept.
    uint32_t streamMask;
    uint32_t streamDiffs;     // ticks that differed with them
    int32_t  streamDiffTick;  // the newest such tick

    uint32_t compared;        // ticks compared, all players together
    uint8_t  differs[NNB_SYNC_MAXCHECKS];    // the check has differed
    uint8_t  player[NNB_SYNC_MAXPLAYERS];    // the player has differed
    int32_t  firstTick;       // first tick that differed, -1: none
    int      firstPlayer;
} nnb_synccheck_t;

// A difference: check <check> of player <player> at <tick>; <mine> and <theirs>
// are the two values. Called once for each check, the first time it differs.
typedef void (*nnb_syncreport_t)(nnb_synccheck_t *sc, int check, int player, int32_t tick,
                                 uint32_t mine, uint32_t theirs);

static inline uint32_t NNB_SyncMask(const nnb_synccheck_t *sc)
{
    return sc->width >= 4 ? 0xffffffffu : ((1u << (8 * sc->width)) - 1);
}

// Forgets every value and difference; ticks before <start> are not compared
// (packets with the old numbering can still be on their way after a restart).
static inline void NNB_SyncReset(nnb_synccheck_t *sc, int32_t start)
{
    sc->start = start;
    sc->sent = sc->newest = start - 1;
    for (auto &f : sc->from)
        f = start;
    for (auto &r : sc->mine)
        r.tick = -1;
    for (auto &pl : sc->early)
        for (auto &r : pl)
            r.tick = -1;
    sc->compared = 0;
    memset(sc->differs, 0, sizeof(sc->differs));
    memset(sc->player, 0, sizeof(sc->player));
    sc->firstTick = -1;
    sc->firstPlayer = -1;
}

static inline void NNB_SyncSetup(nnb_synccheck_t *sc, int count, int width, int perPacket, int interval,
                                 const char *const *names)
{
    sc->count = count < NNB_SYNC_MAXCHECKS ? count : NNB_SYNC_MAXCHECKS;
    sc->width = width;
    sc->perPacket = perPacket;
    sc->interval = interval > 0 ? interval : 1;
    sc->names = names;
    NNB_SyncReset(sc, 0);
}

static inline bool NNB_SyncFoundDifference(const nnb_synccheck_t *sc) { return sc->firstTick >= 0; }

static inline nnb_syncrec_t *NNB_SyncMine(nnb_synccheck_t *sc, int32_t tick)
{
    return &sc->mine[(tick / sc->interval) & (NNB_SYNC_RING - 1)];
}

static inline nnb_syncrec_t *NNB_SyncEarly(nnb_synccheck_t *sc, int player, int32_t tick)
{
    return &sc->early[player][(tick / sc->interval) & (NNB_SYNC_EARLY - 1)];
}

static inline void NNB_SyncCompare(nnb_synccheck_t *sc, int player, const nnb_syncrec_t *mine, const uint32_t *theirs,
                                   nnb_syncreport_t report)
{
    sc->compared++;
    if (player >= 0 && player < NNB_SYNC_MAXPLAYERS && ((sc->streamMask >> player) & 1))
    {
        for (int c = 0; c < sc->count; c++)
            if (mine->v[c] != theirs[c])
            {
                sc->streamDiffs++;
                sc->streamDiffTick = mine->tick;
                break;
            }
        return;
    }
    for (int c = 0; c < sc->count; c++)
    {
        if (mine->v[c] == theirs[c])
            continue;
        if (sc->firstTick < 0)
        {
            sc->firstTick = mine->tick;
            sc->firstPlayer = player;
        }
        if (player >= 0 && player < NNB_SYNC_MAXPLAYERS)
            sc->player[player] = 1;
        if (!sc->differs[c])
        {
            sc->differs[c] = 1;
            if (report)
                report(sc, c, player, mine->tick, mine->v[c], theirs[c]);
        }
    }
}

// This machine's values for <tick> (count of them); compares them with what
// players sent for this tick before this machine got here.
static inline void NNB_SyncRecord(nnb_synccheck_t *sc, int32_t tick, const uint32_t *values, nnb_syncreport_t report)
{
    if (tick < sc->start)
        return;
    nnb_syncrec_t *const r = NNB_SyncMine(sc, tick);
    r->tick = tick;
    uint32_t const mask = NNB_SyncMask(sc);
    for (int c = 0; c < sc->count; c++)
        r->v[c] = values[c] & mask;
    if (tick > sc->newest)
        sc->newest = tick;
    if (sc->sent < tick - NNB_SYNC_RING * sc->interval)
        sc->sent = tick - NNB_SYNC_RING * sc->interval;

    for (int p = 0; p < NNB_SYNC_MAXPLAYERS; p++)
    {
        nnb_syncrec_t *const e = NNB_SyncEarly(sc, p, tick);
        if (e->tick == tick)
        {
            if (tick >= sc->from[p])
                NNB_SyncCompare(sc, p, r, e->v, report);
            e->tick = -1;
        }
    }
}

// State sync (nnbresync.h). The differences found so far are settled: either
// player <player>'s state was repaired, and its values are compared again
// from tick <from> on, or (player < 0) this machine's own was.
static inline void NNB_SyncForgive(nnb_synccheck_t *sc, int player, int32_t from)
{
    if (player >= 0 && player < NNB_SYNC_MAXPLAYERS)
    {
        sc->player[player] = 0;
        if (from > sc->from[player])
            sc->from[player] = from;
        for (auto &e : sc->early[player])
            if (e.tick >= 0 && e.tick < from)
                e.tick = -1;
    }
    else
        memset(sc->player, 0, sizeof(sc->player));
    bool any = false;
    for (int p = 0; p < NNB_SYNC_MAXPLAYERS; p++)
        any = any || sc->player[p];
    if (!any)
    {
        memset(sc->differs, 0, sizeof(sc->differs));
        sc->firstTick = -1;
        sc->firstPlayer = -1;
    }
}

// This machine took the host's state of tick <tick> and runs on from it: its
// own values of that tick and later are of the state it had before, and will
// be recorded again as it runs those ticks.
static inline void NNB_SyncRewind(nnb_synccheck_t *sc, int32_t tick)
{
    for (auto &r : sc->mine)
        if (r.tick >= tick)
            r.tick = -1;
    if (sc->newest >= tick)
        sc->newest = tick - 1;
    for (auto &f : sc->from)
        if (f < tick)
            f = tick;
    NNB_SyncForgive(sc, -1, 0);
}

static inline bool NNB_SyncPlayerDiffers(const nnb_synccheck_t *sc, int player)
{
    return player >= 0 && player < NNB_SYNC_MAXPLAYERS && sc->player[player];
}

static inline int NNB_SyncEntryBytes(const nnb_synccheck_t *sc) { return 4 + sc->count * sc->width; }

// The most bytes NNB_SyncPack writes.
static inline int NNB_SyncPackMax(const nnb_synccheck_t *sc) { return 1 + sc->perPacket * NNB_SyncEntryBytes(sc); }

// Appends the values this machine has not sent yet (oldest first, perPacket at
// most); returns the bytes written.
static inline int NNB_SyncPack(nnb_synccheck_t *sc, uint8_t *out)
{
    int n = 0, j = 1;
    while (sc->sent < sc->newest && n < sc->perPacket)
    {
        int32_t const tick = ++sc->sent;
        const nnb_syncrec_t *const r = NNB_SyncMine(sc, tick);
        if (r->tick != tick)
            continue;
        for (int b = 0; b < 4; b++)
            out[j++] = (uint8_t)((uint32_t)tick >> (8 * b));
        for (int c = 0; c < sc->count; c++)
            for (int b = 0; b < sc->width; b++)
                out[j++] = (uint8_t)(r->v[c] >> (8 * b));
        n++;
    }
    out[0] = (uint8_t)n;
    return j;
}

// Bytes NNB_SyncPack wrote at <buf> (len bytes left in the packet), -1 if it
// does not fit.
static inline int NNB_SyncSize(const nnb_synccheck_t *sc, const uint8_t *buf, int len)
{
    if (len < 1)
        return -1;
    int const size = 1 + buf[0] * NNB_SyncEntryBytes(sc);
    return size <= len ? size : -1;
}

// Reads what player <from> appended with NNB_SyncPack and compares it; returns
// the bytes read, -1 if they do not fit in the <len> left. With <compare>
// false it only steps over them.
static inline int NNB_SyncUnpack(nnb_synccheck_t *sc, int from, const uint8_t *buf, int len, bool compare,
                                 nnb_syncreport_t report)
{
    int const size = NNB_SyncSize(sc, buf, len);
    if (size < 0 || !compare || from < 0 || from >= NNB_SYNC_MAXPLAYERS)
        return size;
    int j = 1;
    for (int n = buf[0]; n > 0; n--)
    {
        uint32_t t = 0;
        for (int b = 0; b < 4; b++)
            t |= (uint32_t)buf[j++] << (8 * b);
        uint32_t theirs[NNB_SYNC_MAXCHECKS];
        for (int c = 0; c < sc->count; c++)
        {
            theirs[c] = 0;
            for (int b = 0; b < sc->width; b++)
                theirs[c] |= (uint32_t)buf[j++] << (8 * b);
        }
        int32_t const tick = (int32_t)t;
        if (tick < sc->start || tick < sc->from[from])
            continue;
        const nnb_syncrec_t *const r = NNB_SyncMine(sc, tick);
        if (r->tick == tick)
            NNB_SyncCompare(sc, from, r, theirs, report);
        else if (tick > sc->newest && tick - sc->newest <= sc->interval * NNB_SYNC_EARLY)
        {
            // (Further ahead than that it is from before a restart.)
            nnb_syncrec_t *const e = NNB_SyncEarly(sc, from, tick);
            e->tick = tick;
            memcpy(e->v, theirs, sizeof(uint32_t) * sc->count);
        }
        // else: older than this machine keeps; not compared
    }
    return size;
}

// For the tests: the tick at which this machine spoils its own game on purpose
// (NNB_DESYNC_AT=<n>, or the game's older name for it), 0: never. A check that
// can not fail proves nothing; each game adds to its random seed there.
static inline int NNB_SyncTestFaultTick(const char *olderName)
{
    const char *e = getenv("NNB_DESYNC_AT");
    if (!e && olderName)
        e = getenv(olderName);
    return e ? atoi(e) : 0;
}

// NNB_DESYNC_EVERY=<n>: the machine spoils its game again every n ticks (a
// game that keeps going its own way: other data, a faulty mod), 0: never.
static inline int NNB_SyncTestFaultEvery(void)
{
    const char *e = getenv("NNB_DESYNC_EVERY");
    return e ? atoi(e) : 0;
}

// "Engine, Random" (the names of the checks that differ), for messages.
static inline void NNB_SyncDescribe(const nnb_synccheck_t *sc, char *out, size_t size)
{
    size_t len = 0;
    out[0] = 0;
    for (int c = 0; c < sc->count && len + 1 < size; c++)
    {
        if (!sc->differs[c])
            continue;
        char name[16];
        const char *n = sc->names ? sc->names[c] : nullptr;
        if (!n)
        {
            snprintf(name, sizeof(name), "%d", c);
            n = name;
        }
        len += snprintf(out + len, size - len, "%s%s", len ? ", " : "", n);
        if (len >= size)
            len = size - 1;
    }
}

#endif
