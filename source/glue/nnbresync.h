// State sync: the host's state of the match is the truth, for every game
// (Duke Nukem 3D / Ion Fury, Shadow Warrior, Blood, Redneck Rampage, Exhumed).
//
// Every machine still runs the game's logic on the inputs the host sends, so
// between two states from the host a player's machine works the next state
// out by itself (that is what keeps the traffic small and the sounds and
// effects where they are). What changed is what happens when a player's state
// is not the host's any more, or the player has fallen far behind: the host
// writes its state down at a tick, sends it to that player alone, and the
// player's machine takes it in place and plays on from it. The match does not
// stop for it, and nobody else notices.
//
//   the player asks       ASK    [why 1][tick 4][base tick 4]
//                         (lost sync at <tick>; far behind; the last state
//                         could not be used). The host also starts by itself
//                         when its own check finds the player differs.
//   the host sends        STATE  in pieces (NNB_ChunkSend's layout): the
//                         message NNB_ResyncWrite makes
//   the player answers    DONE   [tick 4][at 4][ok 1]: it holds the state of
//                         <tick> and has simulated on to <at>; compare from
//                         there. ok 0: it could not use it (the host then
//                         forgets what the player holds and sends a whole one).
//
// The message: the state as the game writes it for a newcomer (nnbstate.h),
// either whole or as its difference from the last state this player got from
// the host (the two bodies XORed, which is mostly zeros, then LZ4):
//
//   "NNBR" | version 2 | flags 2 | game 2 | sections 2 | format 4 | tick 4 |
//   base tick 4 | raw size 4 | packed size 4 | CRC-32 of the raw body 4   (36 bytes)
//   LZ4 of the body; or, for a difference (flags & 1), [size 4] and the LZ4
//   of <size> bytes that are the body XOR the base's body with its runs of
//   zeros written as counts (NNB_ResyncZeroPack; LZ4 alone packs zeros 255
//   to 1 at best, which left 24 KB of a 6 MB state in which nothing changed)
//
// Both ends keep the last state's body (LZ4) as the base of the next one. A
// player whose game goes its own way again and again (other game data, a
// faulty mod) then gets small differences; one that lost sync once gets one
// whole state.
//
// What the game passes: how its state is written (unpacked: NNB_StateFinish
// with pack false) and taken in place, its packets, and its tick loop.
//
// Header-only. Needs lz4.h and crc32.h from the engine (include build.h first).
#pragma once
#ifndef nnbresync_h_
#define nnbresync_h_

#include "nnbstate.h"

enum
{
    NNB_RESYNC_VERSION = 1,
    NNB_RESYNC_HEAD = 36,
    NNB_RESYNC_DELTA = 1,          // flags: the payload is the difference from the base
    NNB_RESYNC_MAXPLAYERS = 16,
};

// Why a player asks.
enum
{
    NNB_RESYNC_WHY_SYNC = 1,       // its state is not the host's
    NNB_RESYNC_WHY_BEHIND = 2,     // it is far behind the match
    NNB_RESYNC_WHY_AGAIN = 3,      // the state it got could not be used
    NNB_RESYNC_WHY_HOST = 4,       // (the host's own check found it)
    NNB_RESYNC_WHY_TEST = 5,
};

static inline const char *NNB_ResyncWhy(int why)
{
    switch (why)
    {
    case NNB_RESYNC_WHY_SYNC: return "its state differed";
    case NNB_RESYNC_WHY_BEHIND: return "it fell behind";
    case NNB_RESYNC_WHY_AGAIN: return "the last state could not be used";
    case NNB_RESYNC_WHY_HOST: return "its state differed";
    case NNB_RESYNC_WHY_TEST: return "a test asked";
    }
    return "?";
}

// ---------------------------------------------------------------------------
// A state's body, kept packed: the base of the next difference.
// ---------------------------------------------------------------------------
typedef struct
{
    uint8_t *lz;          // LZ4 of the body
    int32_t  raw, packed;
    int32_t  tick;
    bool     have;
} nnb_resyncimage_t;

static inline void NNB_ResyncImageFree(nnb_resyncimage_t *im)
{
    free(im->lz);
    memset(im, 0, sizeof(*im));
}

static inline void NNB_ResyncImageMove(nnb_resyncimage_t *to, nnb_resyncimage_t *from)
{
    NNB_ResyncImageFree(to);
    *to = *from;
    memset(from, 0, sizeof(*from));
}

static inline uint8_t *NNB_ResyncImageBody(const nnb_resyncimage_t *im)
{
    if (!im->have || im->raw <= 0)
        return nullptr;
    uint8_t *const body = (uint8_t *)malloc(im->raw);
    if (body && LZ4_decompress_safe((const char *)im->lz, (char *)body, im->packed, im->raw) != im->raw)
    {
        free(body);
        return nullptr;
    }
    return body;
}

// ---------------------------------------------------------------------------
// Runs of zeros as counts: [zeros][bytes][that many bytes] again and again,
// the two counts as 7 bits a byte, low first, the high bit saying more follow.
// ---------------------------------------------------------------------------
static inline int32_t NNB_ResyncPutCount(uint8_t *out, uint32_t v)
{
    int32_t n = 0;
    while (v >= 0x80)
    {
        out[n++] = (uint8_t)(v | 0x80);
        v >>= 7;
    }
    out[n++] = (uint8_t)v;
    return n;
}

// Returns the packed size; <out> has room for size + size / 64 + 16 bytes.
static inline int32_t NNB_ResyncZeroPack(const uint8_t *in, int32_t size, uint8_t *out)
{
    int32_t pos = 0, o = 0;
    while (pos < size)
    {
        int32_t z = pos;
        while (z < size && !in[z])
            z++;
        // The bytes up to the next run of zeros worth a count (8 or more).
        int32_t e = z, run = 0;
        while (e < size)
        {
            if (in[e])
                run = 0;
            else if (++run >= 8)
            {
                e -= run - 1;
                break;
            }
            e++;
        }
        if (e > size)
            e = size;
        o += NNB_ResyncPutCount(out + o, (uint32_t)(z - pos));
        o += NNB_ResyncPutCount(out + o, (uint32_t)(e - z));
        memcpy(out + o, in + z, e - z);
        o += e - z;
        pos = e;
    }
    return o;
}

// False if <in> is not <outSize> bytes packed that way.
static inline bool NNB_ResyncZeroUnpack(const uint8_t *in, int32_t size, uint8_t *out, int32_t outSize)
{
    int32_t pos = 0, o = 0;
    while (pos < size)
    {
        uint32_t count[2];
        for (auto &c : count)
        {
            c = 0;
            int shift = 0;
            for (;;)
            {
                if (pos >= size || shift > 28)
                    return false;
                uint8_t const b = in[pos++];
                c |= (uint32_t)(b & 0x7f) << shift;
                shift += 7;
                if (!(b & 0x80))
                    break;
            }
        }
        if (count[0] > (uint32_t)(outSize - o) || count[1] > (uint32_t)(outSize - o) - count[0] || count[1] > (uint32_t)(size - pos))
            return false;
        memset(out + o, 0, count[0]);
        o += (int32_t)count[0];
        memcpy(out + o, in + pos, count[1]);
        o += (int32_t)count[1];
        pos += (int32_t)count[1];
    }
    return o == outSize;
}

// ---------------------------------------------------------------------------
// Host: the message for one player from the state just written.
//
// <container> is what NNB_StateFinish gave (packed or not). <base> is the
// state that player holds (NULL or not .have: send it whole). <made> becomes
// this state's image: the player's base once it says it took it. Returns the
// message (free()), NULL if it could not be made.
// ---------------------------------------------------------------------------
static inline uint8_t *NNB_ResyncWrite(const uint8_t *container, int32_t size, const nnb_resyncimage_t *base,
                                       nnb_resyncimage_t *made, int32_t *outSize, bool *wasDelta)
{
    *outSize = 0;
    if (wasDelta)
        *wasDelta = false;
    memset(made, 0, sizeof(*made));
    if (!container || size < NNB_STATE_HEAD || memcmp(container, "NNBS", 4))
        return nullptr;
    uint32_t const game = NNB_StateGet16(container + 6);
    uint32_t const format = NNB_StateGet32(container + 8);
    uint32_t const tick = NNB_StateGet32(container + 12);
    uint32_t const sections = NNB_StateGet16(container + 16);
    uint32_t const cflags = NNB_StateGet16(container + 18);
    int32_t const raw = (int32_t)NNB_StateGet32(container + 20);
    int32_t const cpacked = (int32_t)NNB_StateGet32(container + 24);
    if (raw <= 0 || cpacked <= 0 || NNB_STATE_HEAD + cpacked != size)
        return nullptr;

    // The body, and its LZ4 (the whole message's payload and the next base).
    uint8_t *body = nullptr;
    if (cflags & NNB_STATE_PACKED)
    {
        body = (uint8_t *)malloc(raw);
        if (!body || LZ4_decompress_safe((const char *)container + NNB_STATE_HEAD, (char *)body, cpacked, raw) != raw)
        {
            free(body);
            return nullptr;
        }
        made->lz = (uint8_t *)malloc(cpacked);
        if (made->lz)
        {
            memcpy(made->lz, container + NNB_STATE_HEAD, cpacked);
            made->packed = cpacked;
        }
    }
    else
    {
        body = (uint8_t *)malloc(raw);
        if (!body)
            return nullptr;
        memcpy(body, container + NNB_STATE_HEAD, raw);
        int32_t const bound = LZ4_compressBound(raw);
        made->lz = (uint8_t *)malloc(bound);
        if (made->lz)
            made->packed = LZ4_compress_default((const char *)body, (char *)made->lz, raw, bound);
    }
    if (!made->lz || made->packed <= 0)
    {
        free(body);
        NNB_ResyncImageFree(made);
        return nullptr;
    }
    made->raw = raw;
    made->tick = (int32_t)tick;
    made->have = true;
    uint32_t const crc = Bcrc32(body, raw, 0);

    // The difference from the base, when it is the smaller one.
    uint8_t *delta = nullptr;
    int32_t deltaPacked = 0;
    if (base && base->have)
    {
        uint8_t *const old = NNB_ResyncImageBody(base);
        if (old)
        {
            int32_t const n = raw < base->raw ? raw : base->raw;
            for (int32_t i = 0; i < n; i++)
                body[i] ^= old[i];
            free(old);
            uint8_t *const runs = (uint8_t *)malloc((size_t)raw + raw / 64 + 16);
            if (runs)
            {
                int32_t const runsSize = NNB_ResyncZeroPack(body, raw, runs);
                int32_t const bound = LZ4_compressBound(runsSize);
                delta = (uint8_t *)malloc(4 + bound);
                if (delta)
                {
                    NNB_StatePut32(delta, (uint32_t)runsSize);
                    deltaPacked = runsSize > 0 ? LZ4_compress_default((const char *)runs, (char *)delta + 4, runsSize, bound) : 0;
                    deltaPacked = deltaPacked > 0 ? deltaPacked + 4 : 0;
                }
                free(runs);
            }
            if (deltaPacked <= 0 || deltaPacked >= made->packed)
            {
                free(delta);
                delta = nullptr;
            }
        }
    }
    free(body);

    int32_t const packed = delta ? deltaPacked : made->packed;
    uint8_t *const msg = (uint8_t *)malloc(NNB_RESYNC_HEAD + packed);
    if (!msg)
    {
        free(delta);
        NNB_ResyncImageFree(made);
        return nullptr;
    }
    memcpy(msg, "NNBR", 4);
    NNB_StatePut16(msg + 4, NNB_RESYNC_VERSION);
    NNB_StatePut16(msg + 6, delta ? NNB_RESYNC_DELTA : 0);
    NNB_StatePut16(msg + 8, game);
    NNB_StatePut16(msg + 10, sections);
    NNB_StatePut32(msg + 12, format);
    NNB_StatePut32(msg + 16, tick);
    NNB_StatePut32(msg + 20, delta ? (uint32_t)base->tick : 0xffffffffu);
    NNB_StatePut32(msg + 24, (uint32_t)raw);
    NNB_StatePut32(msg + 28, (uint32_t)packed);
    NNB_StatePut32(msg + 32, crc);
    memcpy(msg + NNB_RESYNC_HEAD, delta ? delta : made->lz, packed);
    if (wasDelta)
        *wasDelta = delta != nullptr;
    free(delta);
    *outSize = NNB_RESYNC_HEAD + packed;
    return msg;
}

// The tick a message is of, before it is read (-1: not a message).
static inline int32_t NNB_ResyncTickOf(const uint8_t *msg, int32_t size)
{
    if (size < NNB_RESYNC_HEAD || memcmp(msg, "NNBR", 4))
        return -1;
    return (int32_t)NNB_StateGet32(msg + 16);
}

// ---------------------------------------------------------------------------
// Player: the state from a message, as an unpacked container the game's own
// reader of a newcomer's state opens (NNB_StateOpen). <have> is the last state
// it got from the host and becomes this one. Returns NULL and the container
// (free()), or why it could not be read.
// ---------------------------------------------------------------------------
static inline const char *NNB_ResyncRead(const uint8_t *msg, int32_t size, nnb_resyncimage_t *have, uint8_t **container,
                                         int32_t *containerSize, int32_t *tick)
{
    *container = nullptr;
    *containerSize = 0;
    if (size < NNB_RESYNC_HEAD || memcmp(msg, "NNBR", 4))
        return "it is not a state of the match";
    if (NNB_StateGet16(msg + 4) != NNB_RESYNC_VERSION)
        return "it was written by another version";
    uint32_t const flags = NNB_StateGet16(msg + 6);
    uint32_t const game = NNB_StateGet16(msg + 8);
    uint32_t const sections = NNB_StateGet16(msg + 10);
    uint32_t const format = NNB_StateGet32(msg + 12);
    uint32_t const stateTick = NNB_StateGet32(msg + 16);
    int32_t const baseTick = (int32_t)NNB_StateGet32(msg + 20);
    int32_t const raw = (int32_t)NNB_StateGet32(msg + 24);
    int32_t const packed = (int32_t)NNB_StateGet32(msg + 28);
    uint32_t const crc = NNB_StateGet32(msg + 32);
    if (raw <= 0 || raw > (256 << 20) || packed <= 0 || NNB_RESYNC_HEAD + packed != size)
        return "it arrived incomplete";

    uint8_t *const out = (uint8_t *)malloc(NNB_STATE_HEAD + raw);
    if (!out)
        return "there is not enough memory for it";
    uint8_t *const body = out + NNB_STATE_HEAD;
    if (flags & NNB_RESYNC_DELTA)
    {
        if (!have->have || have->tick != baseTick)
        {
            free(out);
            return "it builds on a state this computer does not hold";
        }
        int32_t const runsSize = packed > 4 ? (int32_t)NNB_StateGet32(msg + NNB_RESYNC_HEAD) : -1;
        uint8_t *const runs = runsSize > 0 && runsSize <= raw + raw / 64 + 16 ? (uint8_t *)malloc(runsSize) : nullptr;
        bool const ok = runs
                        && LZ4_decompress_safe((const char *)msg + NNB_RESYNC_HEAD + 4, (char *)runs, packed - 4, runsSize) == runsSize
                        && NNB_ResyncZeroUnpack(runs, runsSize, body, raw);
        free(runs);
        if (!ok)
        {
            free(out);
            return "it could not be unpacked";
        }
        uint8_t *const old = NNB_ResyncImageBody(have);
        if (!old)
        {
            free(out);
            return "the state it builds on could not be unpacked";
        }
        int32_t const n = raw < have->raw ? raw : have->raw;
        for (int32_t i = 0; i < n; i++)
            body[i] ^= old[i];
        free(old);
    }
    else if (LZ4_decompress_safe((const char *)msg + NNB_RESYNC_HEAD, (char *)body, packed, raw) != raw)
    {
        free(out);
        return "it could not be unpacked";
    }
    if (Bcrc32(body, raw, 0) != crc)
    {
        free(out);
        return "it arrived damaged";
    }

    // This state is the base of the next difference.
    nnb_resyncimage_t next;
    memset(&next, 0, sizeof(next));
    if (flags & NNB_RESYNC_DELTA)
    {
        int32_t const bound = LZ4_compressBound(raw);
        next.lz = (uint8_t *)malloc(bound);
        if (next.lz)
            next.packed = LZ4_compress_default((const char *)body, (char *)next.lz, raw, bound);
    }
    else
    {
        next.lz = (uint8_t *)malloc(packed);
        if (next.lz)
        {
            memcpy(next.lz, msg + NNB_RESYNC_HEAD, packed);
            next.packed = packed;
        }
    }
    if (next.lz && next.packed > 0)
    {
        next.raw = raw;
        next.tick = (int32_t)stateTick;
        next.have = true;
        NNB_ResyncImageMove(have, &next);
    }
    else
    {
        free(next.lz);
        NNB_ResyncImageFree(have);   // no base: the next one comes whole
    }

    memcpy(out, "NNBS", 4);
    NNB_StatePut16(out + 4, NNB_STATE_VERSION);
    NNB_StatePut16(out + 6, game);
    NNB_StatePut32(out + 8, format);
    NNB_StatePut32(out + 12, stateTick);
    NNB_StatePut16(out + 16, sections);
    NNB_StatePut16(out + 18, 0);
    NNB_StatePut32(out + 20, (uint32_t)raw);
    NNB_StatePut32(out + 24, (uint32_t)raw);
    NNB_StatePut32(out + 28, Bcrc32(body, raw, 0));
    *container = out;
    *containerSize = NNB_STATE_HEAD + raw;
    if (tick)
        *tick = (int32_t)stateTick;
    return nullptr;
}

// ---------------------------------------------------------------------------
// Host: one player's repair, from wanting it to the player's answer.
// ---------------------------------------------------------------------------
enum { NNB_RESYNC_IDLE, NNB_RESYNC_WANTED, NNB_RESYNC_SENDING, NNB_RESYNC_SENT };

enum
{
    NNB_RESYNC_EVERY_MS = 1000,       // at least this long between two repairs of one player
    NNB_RESYNC_ANSWER_MS = 20000,     // a state sent and not answered for this long is forgotten
};

typedef struct
{
    int      stage;
    int      why;
    int32_t  whyTick;
    uint32_t since;                   // ms: when this stage began
    uint32_t last;                    // ms: when the last repair began (0: never)
    uint32_t count, deltas;           // repairs, and how many went as a difference
    int64_t  bytes;                   // sent in all
    nnb_resyncimage_t base, pend;     // what the player holds; what is on its way
    uint8_t *msg;
    int32_t  msgLen, msgNext, msgTotal, chunk;
    int32_t  quiet;                   // differences in ticks before this one are of before the repair
    bool     whole;                   // the player holds no usable base
    bool     delta;                   // the state on its way went as a difference
} nnb_resynchost_t;

static inline void NNB_ResyncHostDrop(nnb_resynchost_t *h)
{
    free(h->msg);
    h->msg = nullptr;
    h->msgLen = h->msgNext = h->msgTotal = 0;
    NNB_ResyncImageFree(&h->pend);
    h->stage = NNB_RESYNC_IDLE;
}

// The player is gone, or a new count of ticks began (a level, a newcomer):
// nothing it held is of use.
static inline void NNB_ResyncHostReset(nnb_resynchost_t *h)
{
    NNB_ResyncHostDrop(h);
    NNB_ResyncImageFree(&h->base);
    memset(h, 0, sizeof(*h));
}

// A repair is wanted (the host's check, or the player asked). <base>: the
// tick of the state the player says it holds, -1: none, -2: not said.
static inline void NNB_ResyncHostWant(nnb_resynchost_t *h, int why, int32_t tick, int32_t base, uint32_t now)
{
    if (base != -2 && (!h->base.have || h->base.tick != base))
        h->whole = true;
    if (why == NNB_RESYNC_WHY_AGAIN)
    {
        // What was sent was of no use: start over, whole.
        NNB_ResyncHostDrop(h);
        h->whole = true;
    }
    if (h->stage != NNB_RESYNC_IDLE)
        return;
    h->stage = NNB_RESYNC_WANTED;
    h->why = why;
    h->whyTick = tick;
    h->since = now ? now : 1;
}

// Whether to write the state down for it now.
static inline bool NNB_ResyncHostDue(const nnb_resynchost_t *h, uint32_t now, uint32_t every)
{
    return h->stage == NNB_RESYNC_WANTED && (!h->last || now - h->last >= every);
}

// The state is written (<container>): the message for this player. False if
// it could not be made.
static inline bool NNB_ResyncHostBegin(nnb_resynchost_t *h, const uint8_t *container, int32_t size, int chunk, uint32_t now)
{
    free(h->msg);
    h->msg = nullptr;
    bool delta = false;
    h->msg = NNB_ResyncWrite(container, size, h->whole ? nullptr : &h->base, &h->pend, &h->msgLen, &delta);
    if (!h->msg)
    {
        NNB_ResyncHostDrop(h);
        return false;
    }
    h->chunk = chunk;
    h->msgNext = 0;
    h->msgTotal = (h->msgLen + chunk - 1) / chunk;
    if (h->msgTotal <= 0 || h->msgTotal > 65535)
    {
        NNB_ResyncHostDrop(h);
        return false;
    }
    h->stage = NNB_RESYNC_SENDING;
    h->since = h->last = now ? now : 1;
    h->count++;
    h->delta = delta;
    h->deltas += delta;
    h->bytes += h->msgLen;
    return true;
}

// The next piece to send ([piece 2][pieces 2][bytes 2][data] at <out>, which
// has room for NNB_CHUNK_HEAD-like 6 bytes and the chunk); 0 when all went.
static inline int NNB_ResyncHostPiece(nnb_resynchost_t *h, uint8_t *out, uint32_t now)
{
    if (h->stage != NNB_RESYNC_SENDING)
        return 0;
    int32_t const off = h->msgNext * h->chunk;
    int32_t const len = (h->msgLen - off) < h->chunk ? (h->msgLen - off) : h->chunk;
    NNB_StatePut16(out, (uint32_t)h->msgNext);
    NNB_StatePut16(out + 2, (uint32_t)h->msgTotal);
    NNB_StatePut16(out + 4, (uint32_t)len);
    memcpy(out + 6, h->msg + off, len);
    if (++h->msgNext >= h->msgTotal)
    {
        free(h->msg);
        h->msg = nullptr;
        h->stage = NNB_RESYNC_SENT;
        h->since = now ? now : 1;
    }
    return 6 + len;
}

// The player's answer. True if it took the state: compare it again from <at>.
static inline bool NNB_ResyncHostDone(nnb_resynchost_t *h, int32_t tick, int32_t at, bool ok)
{
    if (h->stage != NNB_RESYNC_SENT && h->stage != NNB_RESYNC_SENDING)
        return false;
    if (!h->pend.have || h->pend.tick != tick)
        return false;
    if (!ok)
    {
        NNB_ResyncHostDrop(h);
        NNB_ResyncImageFree(&h->base);
        h->whole = true;
        return false;
    }
    free(h->msg);
    h->msg = nullptr;
    NNB_ResyncImageMove(&h->base, &h->pend);
    h->whole = false;
    h->quiet = at;
    h->stage = NNB_RESYNC_IDLE;
    return true;
}

// A state sent long ago and never answered: let go, so it can be asked again.
static inline bool NNB_ResyncHostStale(nnb_resynchost_t *h, uint32_t now)
{
    if (h->stage == NNB_RESYNC_SENT && now - h->since > NNB_RESYNC_ANSWER_MS)
    {
        NNB_ResyncHostDrop(h);
        NNB_ResyncImageFree(&h->base);
        h->whole = true;
        return true;
    }
    return false;
}

// ---------------------------------------------------------------------------
// Player: asking, and what came.
// ---------------------------------------------------------------------------
enum
{
    NNB_RESYNC_ASK_EVERY_MS = 4000,   // asked and nothing came: ask again
    NNB_RESYNC_BEHIND_TICKS = 90,     // this far behind the match's newest tick it asks for the state
    NNB_RESYNC_BEHIND_MS = 1500,      // ... having been so for this long
};

typedef struct
{
    nnb_resyncimage_t have;           // the last state from the host
    uint32_t asked;                   // ms: when it last asked (0: it is not waiting)
    uint32_t behindSince;             // ms: since when it is far behind (0: it is not)
    uint32_t count;
    bool     failed;                  // the last state could not be used
} nnb_resyncin_t;

static inline void NNB_ResyncInReset(nnb_resyncin_t *in)
{
    NNB_ResyncImageFree(&in->have);
    memset(in, 0, sizeof(*in));
}

// Whether to ask now (again). The game then sends ASK and calls NNB_ResyncInAsked.
static inline bool NNB_ResyncInMayAsk(const nnb_resyncin_t *in, uint32_t now)
{
    return !in->asked || now - in->asked >= NNB_RESYNC_ASK_EVERY_MS;
}

static inline void NNB_ResyncInAsked(nnb_resyncin_t *in, uint32_t now) { in->asked = now ? now : 1; }
static inline bool NNB_ResyncInWaiting(const nnb_resyncin_t *in) { return in->asked != 0; }
static inline int32_t NNB_ResyncInBase(const nnb_resyncin_t *in) { return in->have.have ? in->have.tick : -1; }

// Far behind for long enough to ask for the state? <behind>: ticks the match
// is ahead of what this machine has simulated.
static inline bool NNB_ResyncInBehind(nnb_resyncin_t *in, int32_t behind, uint32_t now)
{
    if (behind < NNB_RESYNC_BEHIND_TICKS)
    {
        in->behindSince = 0;
        return false;
    }
    if (!in->behindSince)
        in->behindSince = now ? now : 1;
    return now - in->behindSince >= NNB_RESYNC_BEHIND_MS;
}

// ---------------------------------------------------------------------------
// The two sequencers every game runs, once a frame between two ticks of a
// running match. The game passes its own actions; the order, the times, the
// counting and the words in the log are these.
//
// The packets are the game's own (three types): ASK, DONE and the pieces. A
// piece's packet is [the game's type][id 1][piece 2][pieces 2][bytes 2][data]:
// <id> is the number of the state it belongs to, so a piece of a state given
// up is not taken for one of the next.
// ---------------------------------------------------------------------------
enum { NNB_RESYNC_SAY_INFO, NNB_RESYNC_SAY_WARN };
enum { NNB_RESYNC_PIECE_HEAD = 6, NNB_RESYNC_PIECE_MAX = 1400 };

static inline int NNB_ResyncEnvInt(const char *name, int fallback)
{
    const char *e = getenv(name);
    return e ? atoi(e) : fallback;
}

// The host's side. <hosts>: one record a player, <count> of them. The game:
//   bool there(int p)            p is another machine's player in the match
//   const char *name(int p)
//   bool differs(int p)          the host's check found p's values differ
//   int32_t firstTick()          ... at this tick first
//   bool mayWrite()              the state can be written down now (the match
//                                is not stopped for a newcomer, say)
//   uint8_t *write(int32_t *size, int32_t *tick)
//                                the state at the tick the host has run to,
//                                as NNB_StateFinish gives it (not packed);
//                                free()d here. NULL: not now.
//   int chunk()                  bytes of a piece (NNB_RESYNC_PIECE_MAX at most)
//   bool room(int p)             the reliable window to p takes another piece
//   void send(int p, int id, const uint8_t *piece, int len)
//   void say(int level, const char *text)
template <typename Game>
static inline void NNB_ResyncHostRun(nnb_resynchost_t *hosts, int count, Game &g, uint32_t now)
{
    static int every = -1;
    if (every < 0)
        every = NNB_ResyncEnvInt("NNB_RESYNC_EVERY", NNB_RESYNC_EVERY_MS);
    uint8_t *state = nullptr;
    int32_t stateSize = 0, stateTick = 0;
    bool tried = false;
    char text[256];
    for (int p = 0; p < count; p++)
    {
        nnb_resynchost_t *const h = &hosts[p];
        if (!g.there(p))
        {
            if (h->stage != NNB_RESYNC_IDLE || h->base.have || h->count)
                NNB_ResyncHostReset(h);
            continue;
        }
        if (NNB_ResyncHostStale(h, now))
        {
            snprintf(text, sizeof(text), "State sync: %s never answered the state it was sent", g.name(p));
            g.say(NNB_RESYNC_SAY_WARN, text);
        }
        if (h->stage == NNB_RESYNC_IDLE && g.differs(p))
            NNB_ResyncHostWant(h, NNB_RESYNC_WHY_HOST, g.firstTick(), -2, now);

        if (NNB_ResyncHostDue(h, now, (uint32_t)every) && g.mayWrite())
        {
            if (!tried)
            {
                tried = true;
                state = g.write(&stateSize, &stateTick);
            }
            int const why = h->why;
            if (!state)
                h->last = now ? now : 1;   // try again in a while
            else if (NNB_ResyncHostBegin(h, state, stateSize, g.chunk(), now))
            {
                snprintf(text, sizeof(text), "State sync: %s gets the state of tick %d (%s): %d bytes%s, its state number %u",
                         g.name(p), (int)stateTick, NNB_ResyncWhy(why), (int)h->msgLen, h->delta ? " as a difference" : "",
                         (unsigned)h->count);
                g.say(NNB_RESYNC_SAY_INFO, text);
            }
        }

        uint8_t piece[NNB_RESYNC_PIECE_HEAD + NNB_RESYNC_PIECE_MAX];
        while (h->stage == NNB_RESYNC_SENDING && h->chunk <= NNB_RESYNC_PIECE_MAX && g.room(p))
        {
            int const id = (int)(h->count & 0xff);
            int const n = NNB_ResyncHostPiece(h, piece, now);
            if (!n)
                break;
            g.send(p, id, piece, n);
        }
    }
    free(state);
}

// The host got ASK from player <p>.
static inline void NNB_ResyncHostAsked(nnb_resynchost_t *h, int why, int32_t tick, int32_t base, uint32_t now)
{
    // A difference of before the state it has just taken is settled.
    if (why == NNB_RESYNC_WHY_SYNC && tick < h->quiet)
        return;
    NNB_ResyncHostWant(h, why, tick, base, now);
}

// The host got DONE from a player. True: compare its values again from <at>
// (NNB_SyncForgive); the game says so in its log with <text>.
static inline bool NNB_ResyncHostAnswered(nnb_resynchost_t *h, const char *name, int32_t tick, int32_t at, bool ok, uint32_t now,
                                          char *text, size_t textSize)
{
    uint32_t const took = now - h->last;
    text[0] = 0;
    if (NNB_ResyncHostDone(h, tick, at, ok))
    {
        snprintf(text, textSize, "State sync: %s took the state of tick %d and plays on from tick %d (%u ms)", name, (int)tick,
                 (int)at, (unsigned)took);
        return true;
    }
    if (!ok)
        snprintf(text, textSize, "State sync: %s could not use the state of tick %d; it gets a whole one", name, (int)tick);
    return false;
}

// A new count of ticks on the host (a level, a newcomer taken in): states on
// their way are of the old count.
static inline void NNB_ResyncHostNewCount(nnb_resynchost_t *hosts, int count)
{
    for (int p = 0; p < count; p++)
    {
        NNB_ResyncHostDrop(&hosts[p]);
        hosts[p].quiet = 0;
    }
}

// The player's side.
typedef struct
{
    nnb_resyncin_t in;
    uint8_t *data, *seen;             // the pieces of the state coming in
    int32_t  total, got, chunk, lastLen;
    int      id;                      // which state they are of (-1: none)
    int32_t  catchUpTo;               // ticks before this one are run again, silently (-1: none)
    int32_t  tookTick;                // the state taken and not answered yet (-1: none)
    uint32_t tookMs;
    int      fails;                   // states in a row that could not be used
    int32_t  testEvery, testNext;     // NNB_RESYNC_TEST
    bool     set;
} nnb_resyncplayer_t;

static inline void NNB_ResyncPlayerDropPieces(nnb_resyncplayer_t *pl)
{
    free(pl->data);
    free(pl->seen);
    pl->data = pl->seen = nullptr;
    pl->total = pl->got = pl->chunk = pl->lastLen = 0;
    pl->id = -1;
}

static inline void NNB_ResyncPlayerSetup(nnb_resyncplayer_t *pl)
{
    if (pl->set)
        return;
    pl->set = true;
    pl->id = -1;
    pl->catchUpTo = pl->tookTick = -1;
    pl->testEvery = NNB_ResyncEnvInt("NNB_RESYNC_TEST", 0);
    if (pl->testEvery < 0)
        pl->testEvery = 0;
}

// A piece came (the bytes after the game's type: [id 1][piece 2][pieces 2][bytes 2][data]).
static inline void NNB_ResyncPlayerPiece(nnb_resyncplayer_t *pl, const uint8_t *p, int len)
{
    NNB_ResyncPlayerSetup(pl);
    if (len < 1 + NNB_RESYNC_PIECE_HEAD)
        return;
    int const id = p[0];
    int32_t const seq = NNB_StateGet16(p + 1), total = NNB_StateGet16(p + 3), bytes = NNB_StateGet16(p + 5);
    if (total <= 0 || seq >= total || bytes <= 0 || bytes > NNB_RESYNC_PIECE_MAX || len < 1 + NNB_RESYNC_PIECE_HEAD + bytes)
        return;
    // Every piece but the last has the same size: the first one seen that is
    // not the last tells it.
    if (id != pl->id || total != pl->total)
    {
        NNB_ResyncPlayerDropPieces(pl);
        pl->data = (uint8_t *)malloc((size_t)total * NNB_RESYNC_PIECE_MAX);
        pl->seen = (uint8_t *)calloc(total, 1);
        if (!pl->data || !pl->seen)
        {
            NNB_ResyncPlayerDropPieces(pl);
            return;
        }
        pl->id = id;
        pl->total = total;
    }
    if (seq < total - 1)
    {
        if (pl->chunk && pl->chunk != bytes)
            return;
        pl->chunk = bytes;
    }
    // Pieces are laid at NNB_RESYNC_PIECE_MAX apart and closed up at the end.
    memcpy(pl->data + (size_t)seq * NNB_RESYNC_PIECE_MAX, p + 1 + NNB_RESYNC_PIECE_HEAD, bytes);
    if (seq == total - 1)
        pl->lastLen = bytes;
    if (!pl->seen[seq])
    {
        pl->seen[seq] = 1;
        pl->got++;
    }
}

// The whole message once every piece is here (free()), NULL before.
static inline uint8_t *NNB_ResyncPlayerMessage(nnb_resyncplayer_t *pl, int32_t *size)
{
    *size = 0;
    if (!pl->data || pl->got != pl->total || pl->lastLen <= 0)
        return nullptr;
    int32_t const chunk = pl->total > 1 ? pl->chunk : pl->lastLen;
    int32_t const bytes = (pl->total - 1) * chunk + pl->lastLen;
    uint8_t *const msg = (uint8_t *)malloc(bytes > 0 ? bytes : 1);
    if (msg)
    {
        for (int32_t i = 0; i < pl->total; i++)
            memcpy(msg + (size_t)i * chunk, pl->data + (size_t)i * NNB_RESYNC_PIECE_MAX, i == pl->total - 1 ? pl->lastLen : chunk);
        *size = bytes;
    }
    NNB_ResyncPlayerDropPieces(pl);
    return msg;
}

// A new count of ticks on the player: what is on its way is of the old one.
// True if it was running ticks again silently (the game puts its sound back).
static inline bool NNB_ResyncPlayerNewCount(nnb_resyncplayer_t *pl)
{
    NNB_ResyncPlayerSetup(pl);
    NNB_ResyncPlayerDropPieces(pl);
    pl->in.asked = 0;
    pl->in.behindSince = 0;
    pl->tookTick = -1;
    bool const quiet = pl->catchUpTo >= 0;
    pl->catchUpTo = -1;
    return quiet;
}

static inline bool NNB_ResyncPlayerQuiet(const nnb_resyncplayer_t *pl) { return pl->set && pl->catchUpTo >= 0; }

// The player's side, once a frame between two ticks. The game:
//   int32_t tick()               the next tick this machine runs
//   int32_t hostEnd()            one past the newest tick whose inputs the
//                                host has sent
//   bool differs(int32_t *tick)  this machine's values differ from the host's
//   void ask(int why, int32_t tick, int32_t base)        send ASK
//   void done(int32_t tick, int32_t at, bool ok)         send DONE
//   const char *load(const uint8_t *container, int32_t size, int32_t *tick)
//                                take the state in place: load it, and make
//                                <tick> (the state's) the next tick to run, so
//                                that the tick loop runs the ticks since again
//                                from the inputs it holds (NNB_SyncRewind and
//                                the game's own records of ticks with it).
//                                NULL, or why it could not; it must check
//                                first that those inputs are still here.
//   void quiet(bool on)          no sound while the ticks since are run again
//   void giveUp(const char *why) three states in a row were of no use: the
//                                game's way out of a lost sync from before
//   void say(int level, const char *text)
template <typename Game>
static inline void NNB_ResyncPlayerRun(nnb_resyncplayer_t *pl, Game &g, uint32_t now)
{
    NNB_ResyncPlayerSetup(pl);
    char text[256];

    // The ticks since the state have been run again: tell the host from
    // which tick to compare.
    if (pl->catchUpTo >= 0 && g.tick() >= pl->catchUpTo)
    {
        pl->catchUpTo = -1;
        g.quiet(false);
    }
    if (pl->catchUpTo < 0 && pl->tookTick >= 0)
    {
        snprintf(text, sizeof(text), "State sync: playing on from tick %d, %u ms after the state came", (int)g.tick(),
                 (unsigned)(now - pl->tookMs));
        g.say(NNB_RESYNC_SAY_INFO, text);
        g.done(pl->tookTick, g.tick(), true);
        pl->tookTick = -1;
    }

    // A state that came whole is taken.
    int32_t bytes = 0;
    if (uint8_t *const msg = NNB_ResyncPlayerMessage(pl, &bytes))
    {
        int32_t const msgTick = NNB_ResyncTickOf(msg, bytes);
        int32_t const was = g.tick();
        uint8_t *container = nullptr;
        int32_t size = 0, tick = -1;
        const char *err = NNB_ResyncRead(msg, bytes, &pl->in.have, &container, &size, &tick);
        free(msg);
        if (!err)
            err = g.load(container, size, &tick);
        free(container);
        if (err)
        {
            NNB_ResyncImageFree(&pl->in.have);
            g.done(msgTick, 0, false);
            if (++pl->fails >= 3)
            {
                snprintf(text, sizeof(text), "State sync: the host's state could not be used (%s)", err);
                g.say(NNB_RESYNC_SAY_WARN, text);
                pl->fails = 0;
                g.giveUp(err);
                return;
            }
            snprintf(text, sizeof(text), "State sync: the host's state could not be used (%s); asking again", err);
            g.say(NNB_RESYNC_SAY_WARN, text);
            g.ask(NNB_RESYNC_WHY_AGAIN, g.tick(), -1);
            NNB_ResyncInAsked(&pl->in, now);
            return;
        }
        pl->fails = 0;
        pl->in.asked = 0;
        pl->in.behindSince = 0;
        pl->in.count++;
        pl->tookTick = tick;
        pl->tookMs = now;
        snprintf(text, sizeof(text), "State sync: took the host's state of tick %d (%d bytes) at tick %d", (int)tick, (int)bytes,
                 (int)was);
        g.say(NNB_RESYNC_SAY_INFO, text);
        if (was > tick)
        {
            pl->catchUpTo = was;
            g.quiet(true);
        }
        return;
    }
    if (pl->catchUpTo >= 0)
        return;

    // Asking.
    int why = 0;
    int32_t whyTick = g.tick();
    if (g.differs(&whyTick))
        why = NNB_RESYNC_WHY_SYNC;
    else if (NNB_ResyncInBehind(&pl->in, g.hostEnd() - g.tick(), now))
        why = NNB_RESYNC_WHY_BEHIND;
    else if (pl->testEvery > 0 && (g.tick() < pl->testNext - pl->testEvery || g.tick() >= pl->testNext))
    {
        if (g.tick() >= pl->testEvery)
            why = NNB_RESYNC_WHY_TEST;
        pl->testNext = g.tick() + pl->testEvery;
    }
    if (why && NNB_ResyncInMayAsk(&pl->in, now))
    {
        snprintf(text, sizeof(text), "State sync: asking the host for the state of the match (%s, tick %d)", NNB_ResyncWhy(why),
                 (int)whyTick);
        g.say(NNB_RESYNC_SAY_INFO, text);
        g.ask(why, whyTick, NNB_ResyncInBase(&pl->in));
        NNB_ResyncInAsked(&pl->in, now);
    }
}

#endif
