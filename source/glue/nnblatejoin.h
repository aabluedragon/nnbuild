// Taking a player into a running match, and the waits around it: one
// implementation for every game (Duke Nukem 3D / Ion Fury, Shadow Warrior,
// Blood, Redneck Rampage, Exhumed).
//
// Every game takes a player in the same way: the host offers the newcomer a
// place and says so again until it answers (NNB_Retry); the match stops at a
// tick every machine agrees on; the host writes the state of the match down
// and sends it in pieces, without overrunning the reliable window
// (NNB_ChunkSend; the newcomer puts them together with nnb_chunkin_t); then
// every machine puts the newcomer into the match at that tick, starts its tick
// count again and waits until all are there (nnb_barrier_t). A player who
// stops answering is noticed by nnb_silence_t. What the state of the match is,
// how a player is put in and how a game's packets look stay each game's own.
//
// Header-only, no engine headers needed.
#pragma once
#include "nnbslots.h"
#ifndef nnblatejoin_h_
#define nnblatejoin_h_

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#ifdef __EMSCRIPTEN__
# include "nnbwebjoin.h"
#endif

enum { NNB_LJ_MAXPLAYERS = NNB_MAX_SLOTS };

// A running match announces spawns on the reliable game channel, in tick
// order. A client can receive several before it simulates the first one.
// Reserve each slot once, keep its input start tick and profile together,
// and run *all* due spawns, including after a jump to a newer snapshot.
template <typename Join, int Slots>
struct nnb_pendingjoins_t
{
    Join entries[Slots];
    int count = 0;

    Join *find(int slot)
    {
        for (int i = 0; i < count; ++i)
            if (entries[i].slot == slot)
                return &entries[i];
        return nullptr;
    }

    bool add(Join const &go)
    {
        if ((unsigned)go.slot >= Slots || count >= Slots || find(go.slot))
            return false;
        entries[count++] = go;
        return true;
    }

    // A snapshot can skip gameplay ticks, but it doesn't run the join
    // callbacks. Finish the next roster change before jumping past it.
    int32_t readyEnd(int32_t end) const
    {
        if (count && (int32_t)entries[0].tick < end)
            return (int32_t)entries[0].tick;
        return end;
    }

    template <typename Tick>
    bool take(Tick tick, Join &go)
    {
        if (!count || tick < entries[0].tick)
            return false;
        go = entries[0];
        --count;
        for (int i = 0; i < count; ++i)
            entries[i] = entries[i+1];
        return true;
    }
};

// ---------------------------------------------------------------------------
// Saying something again until it is answered, and giving up.
// ---------------------------------------------------------------------------
typedef struct
{
    uint32_t start, next;      // ms: since when, and when it is said again
    uint32_t every, limit;     // ms between two, ms in all before giving up (0: never)
} nnb_retry_t;

static inline void NNB_RetryStart(nnb_retry_t *r, uint32_t now, uint32_t every, uint32_t limit)
{
    r->start = now;
    r->next = now;      // said at once
    r->every = every;
    r->limit = limit;
}

// True when it is time to say it (again).
static inline bool NNB_RetryDue(nnb_retry_t *r, uint32_t now)
{
    if ((int32_t)(now - r->next) < 0)
        return false;
    r->next = now + r->every;
    return true;
}

static inline bool NNB_RetryExpired(const nnb_retry_t *r, uint32_t now)
{
    return r->limit && now - r->start > r->limit;
}

// ---------------------------------------------------------------------------
// Who has gone quiet.
// ---------------------------------------------------------------------------
typedef struct
{
    uint32_t heard[NNB_LJ_MAXPLAYERS];   // ms; 0: nothing to wait for
} nnb_silence_t;

static inline void NNB_SilenceHeard(nnb_silence_t *s, int player, uint32_t now)
{
    if ((unsigned)player < NNB_LJ_MAXPLAYERS)
        s->heard[player] = now ? now : 1;
}

static inline void NNB_SilenceForget(nnb_silence_t *s, int player)
{
    if ((unsigned)player < NNB_LJ_MAXPLAYERS)
        s->heard[player] = 0;
}

// Milliseconds since <player> was last heard from; 0 if it is not watched.
static inline uint32_t NNB_SilenceFor(const nnb_silence_t *s, int player, uint32_t now)
{
    if ((unsigned)player >= NNB_LJ_MAXPLAYERS || !s->heard[player])
        return 0;
    return now - s->heard[player];
}

// Moves every watched player's time on by <ms>: a stop of this machine's own
// (a level load, a hitch) is not held against the others. Never past <now>: a
// packet read just after the stop has already set it to now, and a time in
// the future would read as an endless silence.
static inline void NNB_SilenceExcuse(nnb_silence_t *s, uint32_t ms, uint32_t now)
{
    for (auto &h : s->heard)
        if (h)
        {
            h += ms;
            if ((int32_t)(now - h) < 0)
                h = now;
        }
}

// ---------------------------------------------------------------------------
// The state of the match, in pieces:
//   [the game's head bytes][piece 2][pieces 2][bytes 2][data]
// (16-bit numbers low byte first). The head is the game's packet type.
// ---------------------------------------------------------------------------
enum { NNB_CHUNK_HEAD = 6 };

static inline void NNB_ChunkPut16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static inline uint32_t NNB_ChunkGet16(const uint8_t *p) { return p[0] | ((uint32_t)p[1] << 8); }

// Sends <size> bytes in pieces of <chunk> at most: send(packet, length) sends
// one; drain() waits until the reliable window has room (false: the other end
// stopped taking them; the transfer is given up). Returns false if given up.
template <typename Send, typename Drain>
static inline bool NNB_ChunkSend(const uint8_t *head, int headLen, const void *data, int32_t size, int chunk,
                                 Send send, Drain drain)
{
    int32_t const total = (size + chunk - 1) / chunk;
    if (total <= 0 || total > 65535)
        return false;
    uint8_t *const pkt = (uint8_t *)malloc(headLen + NNB_CHUNK_HEAD + chunk);
    if (!pkt)
        return false;
    memcpy(pkt, head, headLen);
    bool ok = true;
    for (int32_t seq = 0; seq < total && ok; seq++)
    {
        int32_t const len = (size - seq * chunk) < chunk ? (size - seq * chunk) : chunk;
        NNB_ChunkPut16(pkt + headLen, (uint32_t)seq);
        NNB_ChunkPut16(pkt + headLen + 2, (uint32_t)total);
        NNB_ChunkPut16(pkt + headLen + 4, (uint32_t)len);
        memcpy(pkt + headLen + NNB_CHUNK_HEAD, (const uint8_t *)data + seq * chunk, len);
        send(pkt, headLen + NNB_CHUNK_HEAD + len);
        ok = drain();
    }
    free(pkt);
    return ok;
}

// The newcomer's side: the pieces put together.
typedef struct
{
    uint8_t *data, *seen;
    int32_t  total, got, chunk, lastLen;
} nnb_chunkin_t;

static inline void NNB_ChunkInFree(nnb_chunkin_t *in)
{
    free(in->data);
    free(in->seen);
    memset(in, 0, sizeof(*in));
}

// One piece (<p> after the game's head, <len> bytes); pieces of <chunk> bytes,
// <maxTotal> of them at most. 1: taken; 0: not a piece that fits.
static inline int NNB_ChunkIn(nnb_chunkin_t *in, const uint8_t *p, int len, int chunk, int32_t maxTotal)
{
    if (len < NNB_CHUNK_HEAD)
        return 0;
    int32_t const seq = NNB_ChunkGet16(p), total = NNB_ChunkGet16(p + 2), bytes = NNB_ChunkGet16(p + 4);
    if (total <= 0 || total > maxTotal || seq >= total || bytes <= 0 || bytes > chunk || len < NNB_CHUNK_HEAD + bytes)
        return 0;
    if (!in->data || in->total != total || in->chunk != chunk)
    {
        NNB_ChunkInFree(in);
        in->data = (uint8_t *)malloc((size_t)total * chunk);
        in->seen = (uint8_t *)calloc(total, 1);
        if (!in->data || !in->seen)
        {
            NNB_ChunkInFree(in);
            return 0;
        }
        in->total = total;
        in->chunk = chunk;
    }
    memcpy(in->data + (size_t)seq * chunk, p + NNB_CHUNK_HEAD, bytes);
    if (seq == total - 1)
        in->lastLen = bytes;
    if (!in->seen[seq])
    {
        in->seen[seq] = 1;
        in->got++;
#ifdef __EMSCRIPTEN__
        if (100 * in->got / total != 100 * (in->got - 1) / total || in->got == 1)
            nnb_webJoinProgress(100 * in->got / total);
#endif
    }
    return 1;
}

static inline bool NNB_ChunkInComplete(const nnb_chunkin_t *in) { return in->data && in->got == in->total && in->lastLen > 0; }
static inline int32_t NNB_ChunkInSize(const nnb_chunkin_t *in) { return in->total ? (in->total - 1) * in->chunk + in->lastLen : 0; }
static inline int NNB_ChunkInPercent(const nnb_chunkin_t *in) { return in->total ? 100 * in->got / in->total : 0; }

// ---------------------------------------------------------------------------
// Waiting until every machine is there (a level starts, a newcomer was put in).
//
// Each player counts the times it got to such a wait (its "ready" count, in
// the game's own player record). A player that gets there counts one more and
// says so: to the host when a host runs the match, to everyone when the
// players all hear each other. The host goes on when every player's count has
// come up to its own, and then tells everyone; a player goes on when the
// host's count has. When the players all hear each other, each goes on when
// every count has come up to its own.
//
// The game passes how to reach its counts and players:
//   int32_t &ready(int p)       the count of player p
//   uint32_t players()          the players in the match, a bit each
//   void send(int p, int32_t n) say "ready" to player p (p < 0: to everyone);
//                               n is this machine's count, for a game whose
//                               message carries it (it can then be said again)
//   bool giveUp(int p, ms)      whether to stop waiting for player p after
//                               waiting ms (the host: it was dropped, or its
//                               connection ended; a player: for the host);
//                               its count is then taken as up
// ---------------------------------------------------------------------------
typedef struct
{
    int32_t  target;      // this machine's count while it waits
    uint32_t start;       // ms
    uint32_t resend;      // ms between two "ready"s for a game that says it again (0: once)
    uint32_t sent;        // ms: the last one
    int      me, host;
    bool     peers;       // every player hears every other (no host in between)
} nnb_barrier_t;

enum { NNB_BARRIER_WAIT, NNB_BARRIER_DONE };

template <typename Game>
static inline void NNB_BarrierSay(nnb_barrier_t *b, Game &g, uint32_t now)
{
    b->sent = now;
    if (b->peers)
        g.send(-1, b->target);
    else if (b->me != b->host)
        g.send(b->host, b->target);
}

// <resend>: ms between two "ready"s for a game whose message carries the count
// (0: said once, for a game whose message only adds one).
template <typename Game>
static inline void NNB_BarrierEnter(nnb_barrier_t *b, Game &g, int me, int host, bool peers, uint32_t now,
                                    uint32_t resend = 0)
{
    b->me = me;
    b->host = host;
    b->peers = peers;
    b->start = now;
    b->resend = resend;
    b->target = ++g.ready(me);
    NNB_BarrierSay(b, g, now);
}

template <typename Game>
static inline int NNB_BarrierPoll(nnb_barrier_t *b, Game &g, uint32_t now)
{
    // A player still loading when the first one went out hears it again.
    if (b->resend && now - b->sent >= b->resend)
        NNB_BarrierSay(b, g, now);

    uint32_t const players = g.players();
    bool const waitAll = b->peers || b->me == b->host;
    for (int p = 0; p < NNB_LJ_MAXPLAYERS; p++)
    {
        if (!((players >> p) & 1) || p == b->me || g.ready(p) >= b->target)
            continue;
        if (!waitAll && p != b->host)
            continue;
        if (g.giveUp(p, now - b->start))
        {
            g.ready(p) = b->target;
            continue;
        }
        return NNB_BARRIER_WAIT;
    }
    if (!b->peers && b->me == b->host)
        g.send(-1, b->target);     // the host tells everyone to go on
    return NNB_BARRIER_DONE;
}

// How many players' counts are up (for a "waiting for players" screen).
template <typename Game>
static inline bool NNB_BarrierIsReady(const nnb_barrier_t *b, Game &g, int p)
{
    return g.ready(p) >= b->target;
}

// ---------------------------------------------------------------------------
// Stopping the match at a tick every machine agrees on (the FREEZE step of
// taking a newcomer in). The host names the tick, or names it later
// (NNB_FREEZE_LATER) once it knows where everyone's input ends; the players it
// asks to say they have stopped (<need>, a bit a player) answer with the
// freeze's number, so an answer to an earlier freeze is not taken for this
// one. The match is stopped when every player asked has answered and this
// machine has run up to the tick. How a game asks and answers is its own
// packets; which tick it names is its own choice (the last tick it sent, a
// tick a little ahead, the last one everybody's input is here for).
// ---------------------------------------------------------------------------
enum { NNB_FREEZE_LATER = -1 };

typedef struct
{
    int32_t  tick;          // the tick the match stops at; NNB_FREEZE_LATER: not named yet
    uint8_t  number;        // this freeze's number (answers carry it)
    uint32_t need, acked;   // players asked to answer; those that have
    bool     on;
} nnb_freeze_t;

static inline void NNB_FreezeStart(nnb_freeze_t *f, int32_t tick, uint32_t need)
{
    f->tick = tick;
    f->number++;
    f->need = need;
    f->acked = 0;
    f->on = true;
}

static inline void NNB_FreezeStop(nnb_freeze_t *f)
{
    f->on = false;
    f->tick = NNB_FREEZE_LATER;
    f->need = f->acked = 0;
}

static inline void NNB_FreezeName(nnb_freeze_t *f, int32_t tick) { f->tick = tick; }

// Player <p> says it has stopped, for freeze <number>.
static inline void NNB_FreezeAck(nnb_freeze_t *f, int p, uint8_t number)
{
    if (f->on && number == f->number && (unsigned)p < 32)
        f->acked |= 1u << p;
}

// Player <p> is not waited for any more (it was given up).
static inline void NNB_FreezeExcuse(nnb_freeze_t *f, int p)
{
    if ((unsigned)p < 32)
        f->need &= ~(1u << p);
}

static inline bool NNB_FreezeHasAck(const nnb_freeze_t *f, int p) { return (unsigned)p < 32 && ((f->acked >> p) & 1); }
static inline bool NNB_FreezeAllAnswered(const nnb_freeze_t *f) { return (f->need & ~f->acked) == 0; }

// This machine has run every tick before the freeze tick (<ran>: ticks run).
static inline bool NNB_FreezeReached(const nnb_freeze_t *f, int32_t ran)
{
    return f->on && f->tick != NNB_FREEZE_LATER && ran >= f->tick;
}

// ---------------------------------------------------------------------------
// The host's side of taking a newcomer in, one step at a time. The game
// passes its own actions; this keeps the order, the times and the giving up.
//
//   IDLE     pick(now) names a newcomer to take (a connected place that is
//            not a player), -1: nobody.
//   OFFER    offer(slot) is said every offerEvery ms until answered(slot, ms)
//            is 1 (it listens). 0: not yet; -1: let another newcomer have its
//            turn (this one's comes again: forget(slot, nullptr)); -2: give
//            it up (why()). After offerLimit ms without an answer it is
//            given up.
//   PREPARE  prepare(slot) once (the files it needs, the level), then
//            prepared(slot, now): 1 ready to come in, 0 not yet, -1 give up
//            (why()). keepAlive(slot) every keepAliveEvery ms meanwhile;
//            after prepareLimit ms it is given up.
//   FREEZE   freeze() once: the match is to stop at a tick every machine
//            agrees on. frozen(ms): 1 every machine has stopped there, 0 not
//            yet, -1 give up (why()); after freezeLimit ms it is given up.
//            Then finish(slot): the state goes to it and every machine is
//            told to take it in. NNB_FINISH_IN: it is in; NNB_FINISH_AGAIN:
//            not this time, prepare again (the level ended on the way, the
//            state could not be written down just now); NNB_FINISH_FAILED:
//            give it up (why()).
// Given up: forget(slot, why) lets go of it. The game can give up from
// outside with NNB_JoinHostAbort (the newcomer left, connected again).
// ---------------------------------------------------------------------------
enum { NNB_ADMIT_IDLE, NNB_ADMIT_OFFER, NNB_ADMIT_PREPARE, NNB_ADMIT_FREEZE };
enum { NNB_FINISH_IN, NNB_FINISH_AGAIN, NNB_FINISH_FAILED };

typedef struct
{
    uint32_t offerEvery, offerLimit, keepAliveEvery, prepareLimit, freezeLimit;   // ms (0: no limit)
} nnb_joinlimits_t;

typedef struct
{
    int         phase, slot;
    uint32_t    since;          // ms: when the newcomer's current step began
    nnb_retry_t say;            // the offer or the keep-alive, said again
    const char *abort;          // given up from outside: why
} nnb_joinhost_t;

static inline void NNB_JoinHostReset(nnb_joinhost_t *j)
{
    memset(j, 0, sizeof(*j));
    j->slot = -1;
}

static inline void NNB_JoinHostAbort(nnb_joinhost_t *j, const char *why)
{
    if (j->phase != NNB_ADMIT_IDLE)
        j->abort = why;
}

template <typename Game>
static inline void NNB_JoinHostForget(nnb_joinhost_t *j, Game &g, const char *why)
{
    int const slot = j->slot;
    NNB_JoinHostReset(j);
    g.forget(slot, why);
}

template <typename Game>
static inline void NNB_JoinHostPrepare(nnb_joinhost_t *j, Game &g, nnb_joinlimits_t const &lim, uint32_t now)
{
    j->phase = NNB_ADMIT_PREPARE;
    j->since = now;
    NNB_RetryStart(&j->say, now, lim.keepAliveEvery, 0);
    j->say.next = now + lim.keepAliveEvery;
}

template <typename Game>
static inline void NNB_JoinHostService(nnb_joinhost_t *j, Game &g, nnb_joinlimits_t const &lim, uint32_t now)
{
    if (j->abort)
    {
        NNB_JoinHostForget(j, g, j->abort);
        return;
    }

    switch (j->phase)
    {
    case NNB_ADMIT_IDLE:
    {
        int const slot = g.pick(now);
        if (slot < 0)
            return;
        j->slot = slot;
        j->phase = NNB_ADMIT_OFFER;
        j->since = now;
        NNB_RetryStart(&j->say, now, lim.offerEvery, lim.offerLimit);
    }
    // fall through: offer at once
    case NNB_ADMIT_OFFER:
    {
        int const r = g.answered(j->slot, now - j->since);
        if (r > 0)
        {
            g.prepare(j->slot);
            NNB_JoinHostPrepare(j, g, lim, now);
        }
        else if (r == -1)
            NNB_JoinHostForget(j, g, nullptr);
        else if (r < -1)
            NNB_JoinHostForget(j, g, g.why());
        else if (NNB_RetryExpired(&j->say, now))
            NNB_JoinHostForget(j, g, "it does not answer");
        else if (NNB_RetryDue(&j->say, now))
            g.offer(j->slot);
        break;
    }

    case NNB_ADMIT_PREPARE:
    {
        int const r = g.prepared(j->slot, now);
        if (r > 0)
        {
            g.freeze();
            j->phase = NNB_ADMIT_FREEZE;
            j->since = now;
        }
        else if (r < 0)
            NNB_JoinHostForget(j, g, g.why());
        else if (lim.prepareLimit && now - j->since > lim.prepareLimit)
            NNB_JoinHostForget(j, g, "it did not get ready in time");
        else if (lim.keepAliveEvery && NNB_RetryDue(&j->say, now))
            g.keepAlive(j->slot);
        break;
    }

    case NNB_ADMIT_FREEZE:
    {
        int const r = g.frozen(now - j->since);
        if (r < 0 || (r == 0 && lim.freezeLimit && now - j->since > lim.freezeLimit))
        {
            NNB_JoinHostForget(j, g, r < 0 ? g.why() : "the match did not stop in time");
            break;
        }
        if (r == 0)
            break;
        int const slot = j->slot;
        switch (g.finish(slot))
        {
        case NNB_FINISH_IN:
            NNB_JoinHostReset(j);
            break;
        case NNB_FINISH_AGAIN:
            NNB_JoinHostPrepare(j, g, lim, now);
            break;
        default:
            NNB_JoinHostForget(j, g, g.why());
            break;
        }
        break;
    }
    }
}

// ---------------------------------------------------------------------------
// The newcomer's side, one step at a time.
//
//   WAIT     until offered(): the host has offered it a place; then answer()
//            (it listens, and gets ready: files, the level).
//   COMING   until here(): the state of the match and the host's "go" are in;
//            then enter() (read the state, step in; false: it failed).
// heard() is when the host was last heard from; after idleLimit ms of silence
// (or waitLimit ms in all before an offer) fail(why) and it is over.
// Returns 1 while going on, 0 when in the match, -1 when it failed.
// ---------------------------------------------------------------------------
enum { NNB_COMING_WAIT, NNB_COMING_ON };

typedef struct
{
    int      phase;
    uint32_t start;
} nnb_joining_t;

static inline void NNB_JoiningStart(nnb_joining_t *j, uint32_t now)
{
    j->phase = NNB_COMING_WAIT;
    j->start = now;
}

template <typename Game>
static inline int NNB_JoiningService(nnb_joining_t *j, Game &g, uint32_t waitLimit, uint32_t idleLimit, uint32_t now)
{
    if (j->phase == NNB_COMING_WAIT)
    {
        if (g.offered())
        {
            g.answer();
            j->phase = NNB_COMING_ON;
        }
        else if (waitLimit && now - j->start > waitLimit)
        {
            g.fail("the host did not offer a place");
            return -1;
        }
        return 1;
    }
    if (g.here())
        return g.enter() ? 0 : -1;
    if (idleLimit && now - g.heard() > idleLimit)
    {
        g.fail("the host stopped answering");
        return -1;
    }
    return 1;
}

#endif
