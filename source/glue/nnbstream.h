// The state stream: the host sends the state of the match to every player all
// the time, for every game (Duke Nukem 3D / Ion Fury, Shadow Warrior, Blood,
// Redneck Rampage, Exhumed).
//
// State sync (nnbresync.h, 1.0.39) sent the host's state to a player whose
// check values differed, on asking. The stream runs without requests:
// several times a second the host writes its state down and every player
// gets what changed in it. A player's machine still runs the game's logic on
// the inputs the host sends (that is where its sounds, its messages and the
// ticks between two states come from: the games decide inside their logic
// what the local player hears and sees), but whatever that works out is
// replaced by the host's state as soon as the next one is applied. A
// difference in the checks can bring that state forward when writing or
// sending large states has slowed the stream down.
//
// Two lanes:
//
//   keys       A key is a whole state both ends hold. It travels in order and
//              with acknowledgement, in the pieces of a state sync message
//              on a separate reliable channel when available. Whole at first and at
//              a new count of ticks, and as its difference from the key
//              before otherwise. The player answers with
//              DONE [tick][NNB_STREAM_ACK | capabilities | epoch << 8 | id][ok].
//              A player can also keep an offered, verified snapshot as
//              the next key and answer before the reliable copy is needed.
//   snapshots  The state of a tick as its difference from a key the player
//              has acknowledged: one to a few datagrams that go once and may
//              get lost (the game's lossy lane: enet's channel 1). A lost one
//              is not sent again: the next one says the same and more. Both
//              ends XOR against the same key, so no snapshot depends on
//              another one having arrived.
//
// A key is renewed when the snapshots against it have grown (the world has
// moved away from it), and at every new count of ticks (a level, a newcomer
// taken in): the count's number, the epoch, is in every key and snapshot, and
// a player takes no snapshot of a count it has not been given a key in.
//
// A player takes a snapshot at the tick it is of: when its own game has run
// to that tick, the state replaces what the game worked out, and the tick
// loop goes on. The host sends a state right after it has run a tick and
// before it sends the next tick's inputs, so that is the usual case. One
// that comes after the game has passed its tick (the two lanes do not keep
// their order on the way) is taken all the same: the game goes back to it
// and runs the few ticks since again, silently, as state sync did. A player
// far behind the match jumps to the newest one.
//
// Taking a state costs a player's machine time: next to nothing in most of
// the games, but ten milliseconds and more in Ion Fury (its state is 20 MB),
// which at ten a second would be felt as a stutter. So a player takes the
// states as often as costs it no more than a twentieth of its time, and lets
// the ones in between go by. That is for when nothing is wrong: as soon as
// its own check values differ from the host's for any tick, the next state
// is taken whatever it costs.
//
// Every state carries a sum of all its bytes that can be brought up to date
// from the bytes that change, so a player knows that a difference put on its
// key came out as the host's state without reading megabytes for it.
//
// Header-only. Needs lz4.h and crc32.h from the engine (include build.h first).
#pragma once
#ifndef nnbstream_h_
#define nnbstream_h_

#include "nnbresync.h"
#include "nnbsynccheck.h"
#include "nnbstreamtiming.h"
#include "nnbzpledger.h"
#include "miniz_tdef.h"
#include "miniz_tinfl.h"

enum
{
    NNB_STREAM_VERSION = 1,
    NNB_STREAM_KEY_HEAD = 48,
    // Key flags (offset 6). Older readers test only the low delta bit.
    NNB_STREAM_KEY_DELTA = 1,
    NNB_STREAM_KEY_RESUME = 2,        // host accepts a range of already confirmed idle ticks
    NNB_STREAM_SNAP_HEAD = 32,
    NNB_STREAM_FRAG = 1000,            // bytes of a snapshot in one datagram
    NNB_STREAM_FRAG_HEAD = 4,          // [number 2][piece 1][pieces 1]
    NNB_STREAM_MAXFRAGS = 48,          // a snapshot larger than these is not sent (a new key is due)
    NNB_STREAM_SPARE = 0x80,           // this bit in a datagram's piece: a spare piece, of the group numbered by the rest
    NNB_STREAM_SPARE_GROUP = 8,        // pieces a spare piece stands in for (any one of them that is lost)
    NNB_STREAM_SPARE_FROM = 6,         // a snapshot of fewer pieces is sent without spares
    NNB_STREAM_MAXSPARES = 6,          // (NNB_STREAM_MAXFRAGS in groups)
    NNB_STREAM_HZ = 10,                // states a second, unless the host says otherwise
    NNB_STREAM_MAXHZ = 60,
    NNB_STREAM_KB = 48,                // KB a second to one player at most, unless the host says otherwise
    NNB_STREAM_REKEY_BYTES = 500,      // snapshots grown by this much at least (and by half) since their key: a new key,
    NNB_STREAM_REKEY_PAYS_MS = 3000,   // ... if what it saves in this long is more than it costs,
    NNB_STREAM_REKEY_MS = 1000,        // ... but not sooner than this after the last
    NNB_STREAM_KEY_PATIENCE_MS = 5000, // a player that has not taken the last key for this long does not hold up the next
    NNB_STREAM_KEY_ANSWER_MS = 8000,   // a key sent and not answered for this long is sent again
    NNB_STREAM_KEY_PIECES = 16,        // maximum pieces of one key queued in a single frame
    NNB_STREAM_KEY_HISTORY = 4,        // compressed key-to-key changes shared by slow joiners
    NNB_STREAM_KEY_SAVE_MAX = 192 * 1024,  // retain large changes such as a newly active layer in Aftershock
    NNB_STREAM_QUEUE = 8,              // snapshots a player keeps until its game gets to their tick
    NNB_STREAM_BACK_TICKS = 6,         // a snapshot of a tick this far gone by is taken, and the ticks since run again
    NNB_STREAM_STALE_MS = 1000,        // nothing taken for this long: an older one is taken too
    NNB_STREAM_STALE_TICKS = 24,       // ... if not older than this
    NNB_STREAM_QUIET_MS = 3000,        // no snapshot taken for this long: the stream is not feeding this player
    NNB_STREAM_ACK = 0x4b000000,       // DONE's second number for a key: this | capabilities | epoch << 8 | id
    NNB_STREAM_CAN_REUSE = 1 << 16,    // can retain a checked snapshot as the next key
    NNB_STREAM_CAN_DEFLATE = 1 << 17,  // can unpack raw DEFLATE on the lossy lane
    NNB_STREAM_FEATURES = NNB_STREAM_CAN_REUSE | NNB_STREAM_CAN_DEFLATE,
    NNB_STREAM_REUSE = 1,              // snapshot flag in byte 3
    NNB_STREAM_DEFLATE = 2,
    NNB_STREAM_DEFLATE_LIMIT = 256 << 10,
    NNB_STREAM_REUSE_MS = 450,         // no ACK by then: send the ordinary reliable key
};

// For NNB_STREAMLOG, with the line of every second: how many small reliable
// packets (the tick inputs, mostly) this program sent again before anybody
// could know they were lost (enet.h: enet_protocol_send_reliable_copies).
unsigned mmulti_netcopies(void);   // mmulti.cpp

template <typename Game>
static inline void NNB_StreamSayCopies(Game &g)
{
    static unsigned said;
    unsigned const sent = mmulti_netcopies();
    if (sent == said)
        return;
    char text[120];
    snprintf(text, sizeof(text), "Net: %u small packets sent again early, in all %u", sent - said, sent);
    said = sent;
    g.say(NNB_RESYNC_SAY_INFO, text);
}

// ---------------------------------------------------------------------------
// The sum of a state's bytes: every 8 bytes as a number times a weight of
// their place. A changed byte changes it by a known amount, so the sum of a
// state follows from the sum of the key and the bytes that differ.
// ---------------------------------------------------------------------------
static inline uint64_t NNB_StreamWeight(uint32_t word) { return ((uint64_t)word * 0x9E3779B97F4A7C15ull) | 1ull; }

static inline uint64_t NNB_StreamSum(const uint8_t *body, int32_t size)
{
    uint64_t sum = 0;
    int32_t i = 0;
    for (; i + 8 <= size; i += 8)
    {
        uint64_t w;
        memcpy(&w, body + i, 8);
        sum += B_LITTLE64(w) * NNB_StreamWeight((uint32_t)i >> 3);
    }
    for (; i < size; i++)
        sum += ((uint64_t)body[i] << (8 * (i & 7))) * NNB_StreamWeight((uint32_t)i >> 3);
    return sum;
}

// What changing the byte at <at> from <was> to <is> adds to the sum.
static inline uint64_t NNB_StreamSumByte(uint32_t at, uint8_t was, uint8_t is)
{
    return (((uint64_t)is - (uint64_t)was) << (8 * (at & 7))) * NNB_StreamWeight(at >> 3);
}

// Reads the two counts of a run (NNB_ResyncZeroPackXor's form) at in[*pos].
static inline bool NNB_StreamCounts(const uint8_t *in, int32_t size, int32_t *pos, uint32_t *count)
{
    for (int k = 0; k < 2; k++)
    {
        uint32_t c = 0;
        int shift = 0;
        for (;;)
        {
            if (*pos >= size || shift > 28)
                return false;
            uint8_t const b = in[(*pos)++];
            c |= (uint32_t)(b & 0x7f) << shift;
            shift += 7;
            if (!(b & 0x80))
                break;
        }
        count[k] = c;
    }
    return true;
}

// XORs a difference (<in>, in that form, of <n> bytes) onto <body> and adds
// to *sum what that changes of it. XORing the same difference on again takes
// it off. False if <in> is not a difference of <n> bytes (the body is spoiled
// then).
static inline bool NNB_StreamXor(const uint8_t *in, int32_t size, uint8_t *body, int32_t n, uint64_t *sum)
{
    int32_t pos = 0, o = 0;
    uint64_t s = sum ? *sum : 0;
    while (pos < size)
    {
        uint32_t count[2];
        if (!NNB_StreamCounts(in, size, &pos, count))
            return false;
        if (count[0] > (uint32_t)(n - o) || count[1] > (uint32_t)(n - o) - count[0] || count[1] > (uint32_t)(size - pos))
            return false;
        o += (int32_t)count[0];
        for (uint32_t i = 0; i < count[1]; i++)
        {
            uint8_t const d = in[pos + i];
            if (!d)
                continue;
            uint8_t const was = body[o + i], is = (uint8_t)(was ^ d);
            body[o + i] = is;
            s += NNB_StreamSumByte((uint32_t)o + i, was, is);
        }
        o += (int32_t)count[1];
        pos += (int32_t)count[1];
    }
    if (sum)
        *sum = s;
    return o == n;
}

// The sum of the state whose difference from <key> (<keyRaw> bytes, sum
// <keySum>) is <in>, without touching the key.
static inline uint64_t NNB_StreamSumAfter(const uint8_t *in, int32_t size, const uint8_t *key, int32_t keyRaw, uint64_t keySum)
{
    int32_t pos = 0;
    uint32_t o = 0;
    uint64_t s = keySum;
    while (pos < size)
    {
        uint32_t count[2];
        if (!NNB_StreamCounts(in, size, &pos, count) || count[1] > (uint32_t)(size - pos))
            break;
        o += count[0];
        for (uint32_t i = 0; i < count[1]; i++)
        {
            uint8_t const d = in[pos + i];
            if (!d)
                continue;
            uint8_t const was = o + i < (uint32_t)keyRaw ? key[o + i] : 0;
            s += NNB_StreamSumByte(o + i, was, (uint8_t)(was ^ d));
        }
        o += count[1];
        pos += (int32_t)count[1];
    }
    return s;
}

// The difference of the state <s> from the key <k> (either may be the longer
// one: what the shorter lacks counts as zeros), in NNB_ResyncZeroPackXor's
// form. <out> has room for NNB_StreamDiffBound(the longer) bytes.
static inline int32_t NNB_StreamDiffBound(int32_t n) { return NNB_ResyncZeroBound(n) + 32; }

static inline int32_t NNB_StreamDiff(const uint8_t *s, int32_t sRaw, const uint8_t *k, int32_t kRaw, uint8_t *out)
{
    int32_t const common = sRaw < kRaw ? sRaw : kRaw;
    int32_t o = NNB_ResyncZeroPackXor(s, k, common, out);
    if (sRaw > common)
        o += NNB_ResyncZeroPack(s + common, sRaw - common, out + o);
    else if (kRaw > common)
        o += NNB_ResyncZeroPack(k + common, kRaw - common, out + o);
    return o;
}

// ---------------------------------------------------------------------------
// A key: a whole state both ends hold, not packed, in a block with room for a
// container's head before it (the player hands the block to the game's loader
// as it is).
// ---------------------------------------------------------------------------
typedef struct
{
    uint8_t *buf;         // NNB_STATE_HEAD bytes, then the body
    int32_t  raw;         // the body's size
    int32_t  cap;         // bytes of body the block has room for; those past <raw> are zeros
    int32_t  tick;
    uint64_t sum;
    uint32_t madeMs;
    uint8_t  id, epoch;
    bool     have;
} nnb_streamkey_t;

static inline uint8_t *NNB_StreamKeyBody(const nnb_streamkey_t *k) { return k->buf + NNB_STATE_HEAD; }

static inline void NNB_StreamKeyFree(nnb_streamkey_t *k)
{
    free(k->buf);
    memset(k, 0, sizeof(*k));
}

// Room for a body of <n> bytes, what is new of it zeros. False: no memory
// (the key is gone then).
static inline bool NNB_StreamKeyRoom(nnb_streamkey_t *k, int32_t n)
{
    if (k->buf && n <= k->cap)
        return true;
    int32_t const cap = n + n / 16 + 65536;
    uint8_t *const grown = (uint8_t *)realloc(k->buf, (size_t)NNB_STATE_HEAD + cap);
    if (!grown)
    {
        NNB_StreamKeyFree(k);
        return false;
    }
    int32_t const had = k->buf ? k->cap : 0;
    memset(grown + NNB_STATE_HEAD + had, 0, cap - had);
    k->buf = grown;
    k->cap = cap;
    return true;
}

// ---------------------------------------------------------------------------
// The two messages.
//
// A key (through the pieces of a state sync message):
//   "NNBK" | version 2 | flags 2 (1: a difference) | game 2 | sections 2 |
//   format 4 | tick 4 | raw 4 | n 4 (bytes the difference covers) | zsize 4 |
//   id 1 | base id 1 | epoch 1 | 0 | sum 8 | 0 (8)        (48 bytes)
//   then the LZ4 of <zsize> bytes: the body with its runs of zeros as counts,
//   or its difference from the key <base id> in that form.
//
// A snapshot (in datagrams of [number 2][piece 1][pieces 1][bytes]):
//   version 1 | key id 1 | epoch 1 | flags 1 | tick 4 | raw 4 | n 4 | zsize 4 |
//   sum 8 | length 4                                       (32 bytes)
//   then the LZ4 of <zsize> bytes: its difference from that key.
// ---------------------------------------------------------------------------
static inline void NNB_StreamPut64(uint8_t *p, uint64_t v)
{
    NNB_StatePut32(p, (uint32_t)v);
    NNB_StatePut32(p + 4, (uint32_t)(v >> 32));
}
static inline uint64_t NNB_StreamGet64(const uint8_t *p) { return NNB_StateGet32(p) | ((uint64_t)NNB_StateGet32(p + 4) << 32); }

static inline void NNB_StreamSnapshotHeader(uint8_t *msg, int32_t len, nnb_streamkey_t const *key,
                                            int32_t tick, int32_t raw, int32_t n, int32_t zsize, uint64_t sum)
{
    msg[0] = NNB_STREAM_VERSION;
    msg[1] = key->id;
    msg[2] = key->epoch;
    msg[3] = 0;
    NNB_StatePut32(msg + 4, tick);
    NNB_StatePut32(msg + 8, raw);
    NNB_StatePut32(msg + 12, n);
    NNB_StatePut32(msg + 16, zsize);
    NNB_StreamPut64(msg + 20, sum);
    NNB_StatePut32(msg + 28, len);   // length including a last piece rebuilt from a spare
}

// LZ4 of <z> behind a head of <head> bytes (free()); NULL if it could not be
// made.
static inline uint8_t *NNB_StreamPack(const uint8_t *z, int32_t zsize, int32_t head, int32_t *outSize)
{
    *outSize = 0;
    int32_t const bound = LZ4_compressBound(zsize);
    if (bound <= 0)
        return nullptr;
    uint8_t *const msg = (uint8_t *)malloc((size_t)head + bound);
    if (!msg)
        return nullptr;
    int32_t const packed = LZ4_compress_default((const char *)z, (char *)msg + head, zsize, bound);
    if (packed <= 0)
    {
        free(msg);
        return nullptr;
    }
    memset(msg, 0, head);
    *outSize = head + packed;
    return msg;
}

// A busy map can change several tens of KB between states. Spend a little
// time once per state to send fewer datagrams to all capable peers. Bound
// both work and output, keeping the LZ4 copy for old peers and reliable keys.
static inline uint8_t *NNB_StreamDeflate(const uint8_t *snapshot, int32_t len, const uint8_t *z, int32_t zsize)
{
    if (len < 2 * NNB_STREAM_FRAG || zsize > NNB_STREAM_DEFLATE_LIMIT)
        return nullptr;
    int32_t const cap = len - NNB_STREAM_SNAP_HEAD - 128;
    uint8_t *const msg = (uint8_t *)malloc(NNB_STREAM_SNAP_HEAD + cap);
    if (!msg)
        return nullptr;
    auto const flags = tdefl_create_comp_flags_from_zip_params(3, -15, 0);
    auto const packed = tdefl_compress_mem_to_mem(msg + NNB_STREAM_SNAP_HEAD, cap, z, zsize, flags);
    if (!packed)
    {
        free(msg);
        return nullptr;
    }
    memcpy(msg, snapshot, NNB_STREAM_SNAP_HEAD);
    msg[3] = NNB_STREAM_DEFLATE;
    NNB_StatePut32(msg + 28, (uint32_t)packed + NNB_STREAM_SNAP_HEAD);
    return msg;
}

// ---------------------------------------------------------------------------
// Host.
// ---------------------------------------------------------------------------
typedef struct
{
    bool     holds;                   // the player has acknowledged a key ...
    uint8_t  heldId;                  // ... this one
    bool     sending, sent;           // a key is on its way: its pieces are going; all went
    bool     canReuse, canDeflate, offered;
    uint8_t  sendId;
    uint8_t *msg;
    int32_t  msgLen, msgNext, msgTotal, chunk;
    uint32_t since;                   // ms: when its most recent batch went
    nnb_streamwrite_t updates;         // this player's bandwidth clock
    uint32_t chargedBytes;            // snapshots and incremental key traffic on this connection
    bool     said;                    // the log has said that this player is fed
    bool     unheard;                 // waiting for an async player's first input after loading
    bool     hadInput;                // this peer sends async input, unlike lockstep or a spectator
} nnb_streampeer_t;

typedef struct
{
    uint8_t *msg;
    int32_t size;
} nnb_streamdelta_t;

typedef struct
{
    nnb_streamkey_t key[2];           // [0] the newest, [1] the one before
    nnb_streamdelta_t history[NNB_STREAM_KEY_HISTORY]; // newest first, consecutive within one level
    uint8_t  nextId, epoch;
    bool     mustKey;                 // a new count of ticks: the next state is a key
    nnb_streampeer_t peer[NNB_RESYNC_MAXPLAYERS];
    nnb_streamwrite_t writes;
    uint32_t costMs;                  // what the last round cost
    uint32_t firstBytes;              // first snapshot size against the newest key
    uint32_t lastKeyBytes;            // largest recent snapshot against that key
    uint16_t number;                  // the next snapshot's
    int      hz;                      // states a second the game was told (0: not told; < 0: none)
    int      kb;                      // KB a second to one player at most, as the game was told (0: not told)
    uint8_t *runs;                    // scratch: a difference
    int32_t  runsCap;
    // For NNB_STREAMLOG: since the last line.
    uint32_t statMs, statStates, statKeys, statDatagrams;
    int64_t  statBytes, statKeyBytes;
    double   statCost, statWrite;     // ms: all of it; the game's writing alone
} nnb_streamhost_t;

static inline void NNB_StreamPeerDrop(nnb_streampeer_t *pe)
{
    free(pe->msg);
    pe->msg = nullptr;
    pe->sending = pe->sent = pe->offered = false;
    pe->msgLen = pe->msgNext = pe->msgTotal = 0;
}

static inline void NNB_StreamPeerReset(nnb_streampeer_t *pe)
{
    NNB_StreamPeerDrop(pe);
    memset(pe, 0, sizeof(*pe));
}

static inline void NNB_StreamClearHistory(nnb_streamhost_t *h)
{
    for (auto &step : h->history)
    {
        free(step.msg);
        step = {};
    }
}

// A large initial key can still be in transit when both raw slots have
// rotated. Keep the small reliable updates we already made for the other
// players, so an ACK for that key can still lead to the current one. The
// whole host keeps at most 768 KiB here, regardless of the number of peers.
static inline void NNB_StreamRememberDelta(nnb_streamhost_t *h, uint8_t const *msg, int32_t size)
{
    if (!msg || size <= NNB_STREAM_KEY_HEAD || size > NNB_STREAM_KEY_SAVE_MAX)
    {
        NNB_StreamClearHistory(h);
        return;
    }
    auto *const copy = (uint8_t *)malloc(size);
    if (!copy)
    {
        NNB_StreamClearHistory(h);
        return;
    }
    memcpy(copy, msg, size);
    auto *const last = h->history[0].msg;
    if (last && (last[32] != msg[33] || last[34] != msg[34]))
        NNB_StreamClearHistory(h);
    free(h->history[NNB_STREAM_KEY_HISTORY - 1].msg);
    for (int i = NNB_STREAM_KEY_HISTORY - 1; i > 0; --i)
        h->history[i] = h->history[i-1];
    h->history[0] = {copy, size};
}

static inline nnb_streamdelta_t const *NNB_StreamNextDelta(nnb_streamhost_t const *h, uint8_t base)
{
    for (auto const &step : h->history)
        if (step.msg && step.msg[33] == base)
            return &step;
    return nullptr;
}

// A player taken into a running match (every game's no-stop late join, on the
// host, when it is named): nothing is streamed to it until its own input
// comes (NNB_StreamHostHeard), the sign that it has loaded the state it came
// in with. That load drops whatever pieces of a key had come before it
// (NNB_ResyncPlayerNewCount): a key sent as the newcomer was named, which
// over a line that loses packets was still on its way then, never came
// whole, and the player went without the stream until the host gave up
// waiting for its answer, eight seconds later (Blood, 1.0.60).
static inline void NNB_StreamHostNewcomer(nnb_streamhost_t *h, int p)
{
    if (p < 0 || p >= NNB_RESYNC_MAXPLAYERS)
        return;
    NNB_StreamPeerReset(&h->peer[p]);
    h->peer[p].unheard = true;
}

// Host: an input of player <p> came.
static inline void NNB_StreamHostHeard(nnb_streamhost_t *h, int p)
{
    if (p >= 0 && p < NNB_RESYNC_MAXPLAYERS)
    {
        h->peer[p].unheard = false;
        h->peer[p].hadInput = true;
    }
}

// Whether the host streams to player <p> now.
template <typename Game>
static inline bool NNB_StreamHostFeeds(nnb_streamhost_t const *h, Game &g, int p)
{
    return g.there(p) && !h->peer[p].unheard;
}

static inline void NNB_StreamHostReset(nnb_streamhost_t *h)
{
    NNB_StreamClearHistory(h);
    for (auto &pe : h->peer)
        NNB_StreamPeerReset(&pe);
    NNB_StreamKeyFree(&h->key[0]);
    NNB_StreamKeyFree(&h->key[1]);
    free(h->runs);
    int const hz = h->hz, kb = h->kb;
    memset(h, 0, sizeof(*h));
    h->hz = hz;
    h->kb = kb;
}

// A new count of ticks on the host (a level, a newcomer taken in): the next
// state is a key of the new count, and nothing of the old count is sent any
// more. The first key of a new level is always sent whole.
static inline void NNB_StreamHostNewCount(nnb_streamhost_t *h)
{
    h->epoch++;
    h->mustKey = true;
    NNB_StreamClearHistory(h);
    for (auto &pe : h->peer)
    {
        NNB_StreamPeerDrop(&pe);
        // A background tab can finish the level handshake while still
        // clearing packets from the old level. Sending its first key
        // then can lose that whole transfer and cost an eight-second
        // ACK timeout. As for a new arrival, wait for the first input
        // of this count. Other players continue receiving states.
        pe.unheard |= pe.hadInput;
        pe.hadInput = false;
        pe.holds = false;
        pe.updates = {};
        pe.chargedBytes = 0;
    }
}

// How many states a second the host sends: what the game was told
// (--staterate), else NNB_STREAM_HZ of the environment, else the default.
static inline int NNB_StreamHz(const nnb_streamhost_t *h)
{
    static int env = -2;
    if (env == -2)
    {
        const char *e = getenv("NNB_STREAM_HZ");
        env = e ? atoi(e) : -1;
    }
    int const hz = h->hz > 0 ? h->hz : h->hz < 0 ? 0 : env >= 0 ? env : NNB_STREAM_HZ;
    return hz > NNB_STREAM_MAXHZ ? NNB_STREAM_MAXHZ : hz;
}

// How many bytes a second the snapshots to one player may come to: what the
// game was told (--statekb), else NNB_STREAM_KB of the environment, else the
// default. A state larger than its share of that makes the next one later.
static inline int32_t NNB_StreamBytesASecond(const nnb_streamhost_t *h)
{
    static int env = -2;
    if (env == -2)
    {
        const char *e = getenv("NNB_STREAM_KB");
        env = e ? atoi(e) : -1;
    }
    int const kb = h->kb > 0 ? h->kb : env > 0 ? env : NNB_STREAM_KB;
    return (kb > 100000 ? 100000 : kb) * 1000;
}

// Whether the host's states reach player <p> (it holds a key): its check
// values are not acted on then.
static inline bool NNB_StreamHostFeeds(const nnb_streamhost_t *h, int p)
{
    return p >= 0 && p < NNB_RESYNC_MAXPLAYERS && h->peer[p].holds && h->key[0].have
           && (h->peer[p].heldId == h->key[0].id || (h->key[1].have && h->peer[p].heldId == h->key[1].id));
}

// The host got DONE from player <p>. True if it was the answer to a key.
static inline bool NNB_StreamHostAck(nnb_streamhost_t *h, int p, int32_t at, bool ok)
{
    if (p < 0 || p >= NNB_RESYNC_MAXPLAYERS || ((uint32_t)at & 0xff000000u) != (uint32_t)NNB_STREAM_ACK)
        return false;
    nnb_streampeer_t *const pe = &h->peer[p];
    uint8_t const id = (uint8_t)at;
    // An answer to a previous level, a duplicate, or a late answer to
    // a timed-out transfer must not move this peer's baseline backwards.
    if ((uint8_t)(at >> 8) != h->epoch)
        return true;
    if ((!pe->sent && !pe->offered) || pe->sendId != id)
    {
        // A snapshot can also invalidate the key the player already has.
        if (!ok && pe->holds && pe->heldId == id)
            pe->holds = false;
        return true;
    }
    NNB_StreamPeerDrop(pe);
    if (!ok)
        pe->holds = false;   // it holds nothing of use: the next key goes whole
    else
    {
        if (!pe->holds)
        {
            pe->updates = {};
            pe->chargedBytes = 0;
        }
        pe->holds = true;
        pe->heldId = id;
        pe->canReuse = (at & NNB_STREAM_CAN_REUSE) != 0;
        pe->canDeflate = (at & NNB_STREAM_CAN_DEFLATE) != 0;
    }
    return true;
}

// The message that brings a player to key[0]: whole, or (<from>) as its
// difference from that key.
static inline uint8_t *NNB_StreamKeyMessage(nnb_streamhost_t *h, const nnb_streamkey_t *from, uint32_t game, uint32_t format,
                                            uint32_t sections, int32_t *outSize, const uint8_t *snapshot = nullptr)
{
    *outSize = 0;
    nnb_streamkey_t const *const k = &h->key[0];
    int32_t const n = from && from->raw > k->raw ? from->raw : k->raw;
    if (h->runsCap < NNB_StreamDiffBound(n))
    {
        free(h->runs);
        h->runsCap = NNB_StreamDiffBound(n);
        h->runs = (uint8_t *)malloc(h->runsCap);
        if (!h->runs)
        {
            h->runsCap = 0;
            return nullptr;
        }
    }
    uint8_t *msg;
    int32_t zsize;
    if (snapshot)
    {
        // Same base and state, different envelope. Keep the compressed
        // bytes instead of scanning two entire worlds a second time.
        zsize = (int32_t)NNB_StateGet32(snapshot + 16);
        int32_t const packed = (int32_t)NNB_StateGet32(snapshot + 28) - NNB_STREAM_SNAP_HEAD;
        msg = (uint8_t *)malloc(NNB_STREAM_KEY_HEAD + packed);
        if (!msg)
            return nullptr;
        *outSize = NNB_STREAM_KEY_HEAD + packed;
        memset(msg, 0, NNB_STREAM_KEY_HEAD);
        memcpy(msg + NNB_STREAM_KEY_HEAD, snapshot + NNB_STREAM_SNAP_HEAD, packed);
    }
    else
    {
        zsize = from ? NNB_StreamDiff(NNB_StreamKeyBody(k), k->raw, NNB_StreamKeyBody(from), from->raw, h->runs)
                     : NNB_ResyncZeroPack(NNB_StreamKeyBody(k), k->raw, h->runs);
        msg = NNB_StreamPack(h->runs, zsize, NNB_STREAM_KEY_HEAD, outSize);
    }
    if (!msg)
        return nullptr;
    memcpy(msg, "NNBK", 4);
    NNB_StatePut16(msg + 4, NNB_STREAM_VERSION);
    NNB_StatePut16(msg + 6, NNB_STREAM_KEY_RESUME | (from ? NNB_STREAM_KEY_DELTA : 0));
    NNB_StatePut16(msg + 8, game);
    NNB_StatePut16(msg + 10, sections);
    NNB_StatePut32(msg + 12, format);
    NNB_StatePut32(msg + 16, (uint32_t)k->tick);
    NNB_StatePut32(msg + 20, (uint32_t)k->raw);
    NNB_StatePut32(msg + 24, (uint32_t)(from ? n : k->raw));
    NNB_StatePut32(msg + 28, (uint32_t)zsize);
    msg[32] = k->id;
    msg[33] = from ? from->id : 0;
    msg[34] = k->epoch;
    NNB_StreamPut64(msg + 36, k->sum);
    return msg;
}

// The host's side, in two parts. The game (as NNB_ResyncHostRun's, and the
// lossy lane):
//   bool there(int p)            p is another machine's player in the match
//   const char *name(int p)
//   bool mayWrite()              the state can be written down now
//   uint8_t *write(int32_t *size, int32_t *tick)
//                                the state at the tick the host has run to,
//                                not packed; free()d here. NULL: not now.
//                                (Called many times a second: it says nothing.)
//   int chunk()                  bytes of a piece of a key
//   int keyBudget(int p, int bytes)  pieces that fit the reliable window to p
//   void send(int p, int id, const uint8_t *piece, int len, bool key)
//   void stream(int p, const uint8_t *datagram, int len)        a datagram of a snapshot (the lossy lane)
//   void say(int level, const char *text)
//
// NNB_StreamHostPump, once a frame: the players that came and went, and the
// pieces of the keys on their way. Returns whether anyone is there to feed.
template <typename Game>
static inline bool NNB_StreamHostPump(nnb_streamhost_t *h, int count, Game &g, uint32_t now)
{
    char text[256];
    if (count > NNB_RESYNC_MAXPLAYERS)
        count = NNB_RESYNC_MAXPLAYERS;

    bool anyone = false, waiting = false;
    for (int p = 0; p < NNB_RESYNC_MAXPLAYERS; p++)
    {
        nnb_streampeer_t *const pe = &h->peer[p];
        if (p >= count || !g.there(p))
        {
            if (pe->holds || pe->sending || pe->sent || pe->said)
                NNB_StreamPeerReset(pe);
            continue;
        }
        if (pe->unheard)
        {
            waiting = true;
            continue;
        }
        anyone = true;
        if (pe->sent && now - pe->since > NNB_STREAM_KEY_ANSWER_MS)
        {
            snprintf(text, sizeof(text), "State stream: %s never answered the key it was sent", g.name(p));
            g.say(NNB_RESYNC_SAY_WARN, text);
            NNB_StreamPeerDrop(pe);
            pe->holds = false;
        }
        // A missing piece of a large key must not block later game inputs.
        // The host waits for a verified key ACK before sending deltas, so
        // these pieces can use a separate reliable ENet channel. Actual
        // resyncs still follow the inputs on the game channel.
        if (!pe->sending || pe->sent)
            continue;
        if (pe->offered)
        {
            if (now - pe->since < NNB_STREAM_REUSE_MS)
                continue;
            // The snapshot or its answer was lost, late or skipped. Finish
            // the reliable transfer once started, even if an ACK crosses it.
            pe->offered = false;
            h->statKeyBytes += pe->msgLen;
            pe->chargedBytes += (uint32_t)pe->msgLen;
        }
        // A 30 Hz host used to need over six seconds for an 800 KiB
        // baseline even on a LAN. Pace at one piece every two milliseconds
        // and cap bursts, independent of render speed or catch-up frames.
        uint32_t const elapsed = now - pe->since;
        int const burst = !pe->msgNext || elapsed >= 2 * NNB_STREAM_KEY_PIECES
                        ? NNB_STREAM_KEY_PIECES : (int)(elapsed / 2);
        if (!burst)
            continue;
        int const budget = g.keyBudget(p, pe->chunk);
        if (budget <= 0)
            continue;
        pe->since = now;
        uint8_t piece[NNB_RESYNC_PIECE_HEAD + NNB_RESYNC_PIECE_MAX];
        for (int n = 0; !pe->sent && n < burst && n < budget; n++)
        {
            int32_t const off = pe->msgNext * pe->chunk;
            int32_t const len = (pe->msgLen - off) < pe->chunk ? (pe->msgLen - off) : pe->chunk;
            NNB_StatePut16(piece, (uint32_t)pe->msgNext);
            NNB_StatePut16(piece + 2, (uint32_t)pe->msgTotal);
            NNB_StatePut16(piece + 4, (uint32_t)len);
            memcpy(piece + NNB_RESYNC_PIECE_HEAD, pe->msg + off, len);
            g.send(p, pe->sendId, piece, NNB_RESYNC_PIECE_HEAD + len, true);
            if (++pe->msgNext >= pe->msgTotal)
            {
                free(pe->msg);
                pe->msg = nullptr;
                pe->sent = true;
            }
        }
    }
    // A connected player awaiting its first input still owns a slot.
    // Clearing the host here would also clear the epoch and the wait.
    if (!anyone && !waiting && h->key[0].have)
        NNB_StreamHostReset(h);
    return anyone;
}

// NNB_StreamHostState, right after the host has run a tick and before it
// sends the next tick's inputs: the state of the tick to come goes out when
// one is due. (That order is what lets a player take it at its tick: the
// player has run the tick before from the inputs sent earlier, and cannot
// run this one before the inputs sent after.) Returns whether datagrams
// went out (the game flushes its lane then). The optional sync check counts
// differences and can advance the next scheduled update.
template <typename Game>
static inline bool NNB_StreamHostState(nnb_streamhost_t *h, int count, Game &g, uint32_t now, const nnb_synccheck_t *sc = nullptr)
{
    static int logEvery = -1;
    if (logEvery < 0)
        logEvery = NNB_ResyncEnvInt("NNB_STREAMLOG", 0) > 0 ? 1 : 0;
    char text[400];
    if (count > NNB_RESYNC_MAXPLAYERS)
        count = NNB_RESYNC_MAXPLAYERS;
    int const hz = NNB_StreamHz(h);
    if (hz <= 0)
        return false;
    // State capture is shared. Limit how often the host does that work,
    // then check each player's bandwidth independently. A large delta
    // against an old key or a reliable retry costs only its recipient.
    uint32_t const period = (uint32_t)(1000 / hz);
    uint32_t const forCost = (uint32_t)NNB_StreamBudgetGap(h->costMs, NNB_STREAM_BUDGET);
    uint32_t const every = forCost > period ? forCost : period;
    uint32_t const diffs = sc ? sc->streamDiffs : 0;
    int32_t const diffTick = sc ? sc->streamDiffTick : -1;
    if (!h->writes.due(now, period, every, diffs, diffTick))
        return false;

    struct { uint32_t gap, bytes; bool due, mayOffer; } round[NNB_RESYNC_MAXPLAYERS] = {};
    uint32_t const rate = (uint32_t)NNB_StreamBytesASecond(h);
    bool anyone = false;
    for (int p = 0; p < count; ++p)
    {
        if (!NNB_StreamHostFeeds(h, g, p))
            continue;
        auto const &pe = h->peer[p];
        auto &out = round[p];
        uint64_t const ms = (uint64_t)pe.chargedBytes * 1000 / rate;
        out.gap = ms < period ? period : ms > NNB_STREAM_LOAD_GAP_MS ? (uint32_t)NNB_STREAM_LOAD_GAP_MS : (uint32_t)ms;
        out.due = !pe.holds || pe.updates.due(now, period, out.gap, diffs, diffTick);
        // A newcomer can take seconds to receive the initial key. Measure
        // once during that transfer. For routine key changes wait for the
        // next send instead of serializing an entire unused game state.
        anyone |= pe.holds ? out.due : (!pe.sending || !h->firstBytes);
        // Once another player needs a capture, combine sends due within
        // one period. A reusable key can go one update early to save a
        // separate reliable copy. wrote() charges the advance to this peer.
        if (!out.due)
        {
            uint32_t const elapsed = now - pe.updates.lastMs;
            if (elapsed >= period && elapsed >= pe.updates.earlyMs)
            {
                out.due = elapsed + period >= out.gap + pe.updates.earlyMs;
                out.mayOffer = pe.canReuse && !pe.sending && pe.heldId == h->key[0].id;
            }
        }
    }
    if (!anyone)
        return false;
    if (!g.mayWrite())
        return false;

    auto const began = std::chrono::steady_clock::now();
    int32_t size = 0, tick = 0;
    uint8_t *const state = g.write(&size, &tick);
    h->statWrite += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
    h->writes.wrote(now, every, diffs, tick);
    if (!state || size <= NNB_STATE_HEAD || memcmp(state, "NNBS", 4) || (NNB_StateGet16(state + 18) & NNB_STATE_PACKED))
    {
        free(state);
        return false;
    }
    uint32_t const game = NNB_StateGet16(state + 6), format = NNB_StateGet32(state + 8), sections = NNB_StateGet16(state + 16);
    const uint8_t *const body = state + NNB_STATE_HEAD;
    int32_t const raw = size - NNB_STATE_HEAD;
    h->statStates++;

    // Testing aid: NNB_STREAMDUMP=<folder>. The 100th state the host writes
    // and the ones 1, 3 and 10 states after it go there as files (a.bin, b1.bin,
    // b3.bin, b10.bin), to see what of a state changes from one to the next.
    {
        static const char *dump = getenv("NNB_STREAMDUMP");
        static uint32_t count;
        if (dump && *dump)
        {
            count++;
            const char *name = count == 100 ? "a" : count == 101 ? "b1" : count == 103 ? "b3" : count == 110 ? "b10" : nullptr;
            if (name)
            {
                snprintf(text, sizeof(text), "%s/%s.bin", dump, name);
                if (FILE *const f = fopen(text, "wb"))
                {
                    fwrite(body, 1, raw, f);
                    fclose(f);
                }
            }
        }
    }

    // The differences from the keys in use, each made when the first player
    // needs it.
    uint8_t *snap[2] = { nullptr, nullptr };
    uint8_t *deflated[2] = {};
    bool useDeflate = false;
    for (int p = 0; p < count; ++p)
        useDeflate |= h->peer[p].holds && h->peer[p].canDeflate;
    int32_t snapLen[2] = { 0, 0 };
    bool tried[2] = { false, false };
    uint64_t stateSum = 0;
    bool haveSum = false;
    auto const snapshot = [&](int which) -> bool {
        if (tried[which])
            return snap[which] != nullptr;
        tried[which] = true;
        nnb_streamkey_t const *const k = &h->key[which];
        int32_t const n = raw > k->raw ? raw : k->raw;
        if (h->runsCap < NNB_StreamDiffBound(n))
        {
            free(h->runs);
            h->runsCap = NNB_StreamDiffBound(n);
            h->runs = (uint8_t *)malloc(h->runsCap);
            if (!h->runs)
            {
                h->runsCap = 0;
                return false;
            }
        }
        int32_t const zsize = NNB_StreamDiff(body, raw, NNB_StreamKeyBody(k), k->raw, h->runs);
        uint64_t const sum = NNB_StreamSumAfter(h->runs, zsize, NNB_StreamKeyBody(k), k->raw, k->sum);
        if (which == 0)
        {
            stateSum = sum;
            haveSum = true;
        }
        uint8_t *const msg = NNB_StreamPack(h->runs, zsize, NNB_STREAM_SNAP_HEAD, &snapLen[which]);
        if (!msg)
            return false;
        NNB_StreamSnapshotHeader(msg, snapLen[which], k, tick, raw, n, zsize, sum);
        snap[which] = msg;
        if (useDeflate)
            deflated[which] = NNB_StreamDeflate(msg, snapLen[which], h->runs, zsize);
        return true;
    };

    // A first key, or a new one: the count of ticks began again, or the
    // snapshots against the last one have grown and everyone holds it (or
    // has had long enough to).
    bool newKey = !h->key[0].have || h->mustKey;
    bool offered[NNB_RESYNC_MAXPLAYERS] = {};
    // Some of a state changes every tick, whatever the key: a snapshot is
    // never smaller than the one right after a key (firstBytes, which the
    // host measures itself in the round after it made the key). What has
    // been added to that since is what a new key takes away again, from
    // every snapshot after it, and a new key costs what a snapshot does now
    // (it goes as its difference from the key before, which is what a
    // snapshot is). So: a new key when the snapshots have grown by half and
    // by NNB_STREAM_REKEY_BYTES at least, and the bytes it saves in
    // NNB_STREAM_REKEY_PAYS_MS are more than it costs. And always when a snapshot has become too large to send
    // in half the datagrams one may take.
    // (It used to be "twice the first one and 1500 bytes more", and the
    // first one was the first a player was SENT, a second or two after the
    // key: Duke's snapshots stayed at 5 KB each for the first six seconds of
    // a level, where 0.9 KB is what they cost after a key; over a slow or
    // lossy line, where the "first one" was one against the key before, no
    // key was made for half a minute while they grew to seven datagrams.)
    // All of this is about the snapshots against the NEWEST key: the ones
    // that still go to a player who holds the key before do not count.
    bool pays = false;
    if (h->firstBytes && h->lastKeyBytes > h->firstBytes)
    {
        uint32_t const grown = h->lastKeyBytes - h->firstBytes;
        uint32_t const least = h->firstBytes / 2 > (uint32_t)NNB_STREAM_REKEY_BYTES ? h->firstBytes / 2 : (uint32_t)NNB_STREAM_REKEY_BYTES;
        // (how many states a second go out: fewer than asked for when they are large)
        uint32_t rate10 = (uint32_t)hz * 10;
        uint32_t const afford10 = (uint32_t)((uint64_t)NNB_StreamBytesASecond(h) * 10 / h->lastKeyBytes);
        if (rate10 > afford10)
            rate10 = afford10 > 10 ? afford10 : 10;
        pays = grown >= least && (uint64_t)grown * rate10 * NNB_STREAM_REKEY_PAYS_MS / 10000 >= h->lastKeyBytes;
    }
    else if (!h->firstBytes)
        pays = h->lastKeyBytes > 2 * (uint32_t)NNB_STREAM_REKEY_BYTES + 2000;
    if (!newKey && now - h->key[0].madeMs >= NNB_STREAM_REKEY_MS
        && (pays || h->lastKeyBytes > (uint32_t)(NNB_STREAM_MAXFRAGS * NNB_STREAM_FRAG / 2)))
    {
        newKey = true;
        if (now - h->key[0].madeMs < NNB_STREAM_KEY_PATIENCE_MS)
            for (int p = 0; p < count; p++)
                if (NNB_StreamHostFeeds(h, g, p) && !(h->peer[p].holds && h->peer[p].heldId == h->key[0].id))
                    newKey = false;
    }

    // Decide before sending to anyone. A snapshot can fit for a peer
    // using DEFLATE yet exceed the fragment limit for an older peer. Both
    // should get the same key regardless of which slot comes first.
    if (!newKey && now - h->key[0].madeMs >= NNB_STREAM_REUSE_MS)
    {
        bool ready = true, sendNewest = false, needPlain = false;
        for (int p = 0; p < count; ++p)
        {
            if (!round[p].gap)
                continue;
            auto const &pe = h->peer[p];
            bool const current = pe.holds && pe.heldId == h->key[0].id;
            ready &= current && pe.canReuse;
            if (current && round[p].due)
            {
                sendNewest = true;
                needPlain |= !pe.canDeflate;
            }
        }
        bool const checkLimit = sendNewest && now - h->key[0].madeMs >= NNB_STREAM_REKEY_MS;
        if ((ready || checkLimit) && snapshot(0))
        {
            int32_t const len = deflated[0] ? (int32_t)NNB_StateGet32(deflated[0] + 28) : snapLen[0];
            int32_t const limit = NNB_STREAM_FRAG * NNB_STREAM_MAXFRAGS;
            // Keep the stream live even if a newcomer still needs the old
            // key. On busy maps rebase sooner when everybody can reuse it.
            newKey = (checkLimit && (needPlain ? snapLen[0] : len) > limit)
                  || (ready && len >= 8 * NNB_STREAM_FRAG && len <= limit);
        }
    }
    bool sentAny = false;
    uint32_t largestNewest = 0;
    uint8_t datagram[NNB_STREAM_FRAG_HEAD + NNB_STREAM_FRAG];
    if (h->key[0].have && !h->mustKey)
    {
        uint16_t const number = h->number++;
        for (int p = 0; p < count; p++)
        {
            nnb_streampeer_t *const pe = &h->peer[p];
            round[p].due |= newKey && round[p].mayOffer;
            if (!round[p].due || !pe->holds)
                continue;
            int const which = pe->heldId == h->key[0].id ? 0
                              : (h->key[1].have && pe->heldId == h->key[1].id && h->key[1].epoch == h->epoch) ? 1 : -1;
            if (which < 0 || !snapshot(which))
                continue;
            uint8_t *const msg = pe->canDeflate && deflated[which] ? deflated[which] : snap[which];
            int32_t const len = (int32_t)NNB_StateGet32(msg + 28);
            int32_t const pieces = (len + NNB_STREAM_FRAG - 1) / NNB_STREAM_FRAG;
            // A snapshot of many pieces is lost when any one of them is: at
            // 5 of 100 datagrams lost, one of 25 pieces (Ion Fury) arrives
            // whole 28 times in 100. So such a snapshot is sent with a spare
            // piece for every NNB_STREAM_SPARE_GROUP pieces: all of them laid
            // over one another (xor), from which the player rebuilds any one
            // of them that did not come. An eighth more bytes, and 80 of 100
            // arrive. (Not for a small one: it would cost a third or half
            // as much again, and three pieces mostly arrive as they are.)
            int32_t const spares = pieces >= NNB_STREAM_SPARE_FROM ? (pieces + NNB_STREAM_SPARE_GROUP - 1) / NNB_STREAM_SPARE_GROUP : 0;
            if (which == 0 && (uint32_t)len > largestNewest)
                largestNewest = (uint32_t)len;
            if (pieces > NNB_STREAM_MAXFRAGS)
                continue;
            uint32_t const sent = (uint32_t)len + (uint32_t)spares * NNB_STREAM_FRAG;   // (what it costs the line)
            round[p].bytes = sent;
            sentAny = true;
            // On a rekey this snapshot and the reliable difference contain
            // exactly the same bytes. Only offer a sequential key, to a peer
            // that has already acknowledged its base and this capability.
            offered[p] = newKey && which == 0 && pe->canReuse && !pe->sending
                && h->nextId == (uint8_t)(pe->heldId + 1) && len >= 2 * NNB_STREAM_FRAG;
            msg[3] = (msg[3] & NNB_STREAM_DEFLATE) | (offered[p] ? NNB_STREAM_REUSE : 0);
            for (int32_t i = 0; i < pieces; i++)
            {
                int32_t const off = i * NNB_STREAM_FRAG;
                int32_t const n = len - off < NNB_STREAM_FRAG ? len - off : NNB_STREAM_FRAG;
                NNB_StatePut16(datagram, number);
                datagram[2] = (uint8_t)i;
                datagram[3] = (uint8_t)pieces;
                memcpy(datagram + NNB_STREAM_FRAG_HEAD, msg + off, n);
                g.stream(p, datagram, NNB_STREAM_FRAG_HEAD + n);
                h->statDatagrams++;
                h->statBytes += NNB_STREAM_FRAG_HEAD + n;
            }
            for (int32_t s = 0; s < spares; s++)
            {
                int32_t const from = s * NNB_STREAM_SPARE_GROUP;
                int32_t const to = from + NNB_STREAM_SPARE_GROUP < pieces ? from + NNB_STREAM_SPARE_GROUP : pieces;
                uint8_t *const over = datagram + NNB_STREAM_FRAG_HEAD;
                int32_t longest = 0;
                memset(over, 0, NNB_STREAM_FRAG);
                for (int32_t i = from; i < to; i++)
                {
                    int32_t const off = i * NNB_STREAM_FRAG;
                    int32_t const n = len - off < NNB_STREAM_FRAG ? len - off : NNB_STREAM_FRAG;
                    const uint8_t *const piece = msg + off;
                    for (int32_t k = 0; k < n; k++)
                        over[k] ^= piece[k];
                    if (n > longest)
                        longest = n;
                }
                NNB_StatePut16(datagram, number);
                datagram[2] = (uint8_t)(NNB_STREAM_SPARE | s);
                datagram[3] = (uint8_t)pieces;
                g.stream(p, datagram, NNB_STREAM_FRAG_HEAD + longest);
                h->statDatagrams++;
                h->statBytes += NNB_STREAM_FRAG_HEAD + longest;
            }
            if (!pe->said)
            {
                pe->said = true;
                snprintf(text, sizeof(text), "State stream: %s gets the state of the match %d times a second", g.name(p), hz);
                g.say(NNB_RESYNC_SAY_INFO, text);
            }
        }
        if (largestNewest)
            h->lastKeyBytes = largestNewest;
        // Measure even while the initial key is in flight. Waiting for
        // its ACK inflates the estimate of the smallest possible snapshot
        // and can prevent useful key changes for the rest of the level.
        if (!h->firstBytes && !newKey && snapshot(0))
            h->firstBytes = deflated[0] ? NNB_StateGet32(deflated[0] + 28) : (uint32_t)snapLen[0];
    }

    if (newKey)
    {
        // This state becomes the key; the one before stays for the players
        // that have not been given this one yet.
        uint64_t sum = 0;
        if (h->key[0].have && (haveSum || snapshot(0)))
            sum = stateSum;
        else
            sum = NNB_StreamSum(body, raw);
        // The game hands us ownership of this buffer. Keep it as the key
        // without allocating and copying another full state.
        NNB_StreamKeyFree(&h->key[1]);
        h->key[1] = h->key[0];
        h->key[0] = { state, raw, raw, tick, sum, now ? now : 1, h->nextId++, h->epoch, true };
        h->mustKey = false;
        h->firstBytes = h->lastKeyBytes = 0;
        h->statKeys++;
    }
    else
        free(state);
    free(snap[1]);
    free(deflated[0]);
    free(deflated[1]);

    // Each player takes one reliable step at a time. Never send a delta
    // until the player has acknowledged its base, even on an ordered link.
    if (h->key[0].have)
    {
        nnb_streamdelta_t full = {}, latest = {};
        bool const sameLevel = h->key[1].have && h->key[1].epoch == h->key[0].epoch;
        if (newKey && sameLevel)
        {
            latest.msg = NNB_StreamKeyMessage(h, &h->key[1], game, format, sections, &latest.size, snap[0]);
            NNB_StreamRememberDelta(h, latest.msg, latest.size);
        }
        for (int p = 0; p < count; p++)
        {
            nnb_streampeer_t *const pe = &h->peer[p];
            if (!round[p].due || pe->sending || (pe->holds && pe->heldId == h->key[0].id))
                continue;
            auto const *step = pe->holds ? NNB_StreamNextDelta(h, pe->heldId) : nullptr;
            bool const current = pe->holds && sameLevel && pe->heldId == h->key[1].id;
            if (!step && current)
            {
                // Large changes need not fit the small history buffer.
                if (!latest.msg)
                    latest.msg = NNB_StreamKeyMessage(h, &h->key[1], game, format, sections, &latest.size);
                step = &latest;
            }
            if (!step)
            {
                if (!full.msg)
                    full.msg = NNB_StreamKeyMessage(h, nullptr, game, format, sections, &full.size);
                step = &full;
            }
            if (!step->msg)
                continue;
            int const chunk = g.chunk() < NNB_RESYNC_PIECE_MAX ? g.chunk() : NNB_RESYNC_PIECE_MAX;
            int32_t const total = (step->size + chunk - 1) / chunk;
            pe->msg = total > 0 && total <= 65535 ? (uint8_t *)malloc(step->size) : nullptr;
            if (!pe->msg)
                continue;
            memcpy(pe->msg, step->msg, step->size);
            pe->msgLen = step->size;
            pe->msgNext = 0;
            pe->msgTotal = total;
            pe->chunk = chunk;
            pe->sending = true;
            pe->sent = false;
            pe->sendId = step->msg[32];
            pe->since = now;
            pe->offered = offered[p] && current && pe->sendId == (uint8_t)(pe->heldId + 1);
            if (pe->offered)
                continue; // Only the snapshot went. A fallback is charged when it starts.
            h->statKeyBytes += step->size;
            // Do not charge a new player's initial key to regular updates.
            if (current)
                round[p].bytes += (uint32_t)step->size;
            if (logEvery)
            {
                snprintf(text, sizeof(text), "State stream: %s is sent key %u of tick %d: %d bytes%s", g.name(p),
                         (unsigned)pe->sendId, (int)NNB_StateGet32(step->msg + 16), (int)step->size,
                         step == &full ? "" : " as a difference");
                g.say(NNB_RESYNC_SAY_INFO, text);
            }
        }
        free(full.msg);
        free(latest.msg);
    }
    free(snap[0]);
    for (int p = 0; p < count; ++p)
    {
        if (!round[p].bytes)
            continue;
        auto &pe = h->peer[p];
        pe.updates.wrote(now, round[p].gap, diffs, tick);
        pe.chargedBytes = round[p].bytes;
    }

    double const cost = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
    h->costMs = (uint32_t)(cost + 0.5);
    h->statCost += cost;
    if (logEvery && now - h->statMs >= 1000)
    {
        if (h->statMs)
        {
            snprintf(text, sizeof(text),
                     "State stream: %u states (%u keys) in %u ms: %.1f ms each (%.1f writing it), %lld bytes in %u datagrams, keys %lld bytes; state %d bytes; %u ticks of players differed, the last one tick %d",
                     (unsigned)h->statStates, (unsigned)h->statKeys, (unsigned)(now - h->statMs),
                     h->statStates ? h->statCost / h->statStates : 0.0, h->statStates ? h->statWrite / h->statStates : 0.0,
                     (long long)h->statBytes, (unsigned)h->statDatagrams,
                     (long long)h->statKeyBytes, (int)raw, sc ? (unsigned)sc->streamDiffs : 0u,
                     sc && sc->streamDiffs ? (int)sc->streamDiffTick : -1);
            g.say(NNB_RESYNC_SAY_INFO, text);
            NNB_StreamSayCopies(g);
        }
        h->statMs = now ? now : 1;
        h->statStates = h->statKeys = h->statDatagrams = 0;
        h->statBytes = h->statKeyBytes = 0;
        h->statCost = h->statWrite = 0;
    }
    return sentAny;
}

// ---------------------------------------------------------------------------
// Player.
// ---------------------------------------------------------------------------
typedef struct
{
    uint8_t *msg;         // a whole snapshot as it came
    int32_t  len;
    int32_t  tick;
} nnb_streamsnap_t;

typedef struct
{
    nnb_streamkey_t key;              // the key held; its body may have a snapshot's difference on it (<on>)
    uint8_t *runs;                    // that difference, to take it off again
    int32_t  runsSize, runsCap, runsN;
    bool     on;
    // Until the host receives our ACK it is still sending snapshots based
    // on the preceding key. Keep just the reversible change between them,
    // not another copy of the entire world. Never carried across epochs.
    struct
    {
        uint8_t *runs;
        int32_t size, n, raw;
        uint64_t sum;
        uint8_t id;
        bool on;
    } previous;
    bool     waitKey;                 // a new count of ticks: no snapshot until a key of it is here
    bool     canResume;               // advertised by a verified key from this host
    bool     oldHave;                 // (whether a key was held when that count began,
    uint8_t  oldEpoch;                //  and its epoch)
    uint32_t game, format, sections;

    // The datagrams of the snapshot coming in.
    uint16_t number;
    uint8_t  pieces, got;
    bool     collecting;
    bool     whole;                   // the snapshot numbered <number> came whole (its late pieces are not a new one)
    uint8_t  seen[NNB_STREAM_MAXFRAGS];
    uint16_t pieceLen[NNB_STREAM_MAXFRAGS];
    uint8_t  spareSeen[NNB_STREAM_MAXSPARES];
    uint16_t spareLen[NNB_STREAM_MAXSPARES];
    uint8_t *data;                    // (NNB_STREAM_MAXFRAGS + NNB_STREAM_MAXSPARES) * NNB_STREAM_FRAG bytes: the pieces, then the spares
    uint32_t mended;                  // snapshots that came whole only because a spare piece stood in for a lost one

    nnb_streamsnap_t queue[NNB_STREAM_QUEUE];   // whole ones, waiting for the game to get to their tick

    uint32_t lastTakenMs;             // when a snapshot was last taken (0: never)
    int32_t  lastTakenTick;
    int32_t  floor;                   // no state of a tick before this one is taken (NNB_StreamPlayerFloor)
    double   loadGapMs;               // time between loads within the client's budget
    uint32_t seenDiffs;               // the sync check's count of differing ticks when the last one was taken
    uint32_t spared;                  // snapshots let go by because taking one costs too much to do it every time
    // Counts, for the log and the tests.
    uint32_t came, taken, late, jumped, again, noKey, bad, keys;
    uint32_t statMs, statCame, statTaken, statLate;
    double   statLoadMs, statTakeMs;  // ms: all of a load; the game's taking it alone
} nnb_streamplayer_t;

static inline void NNB_StreamPlayerDropQueue(nnb_streamplayer_t *pl)
{
    for (auto &q : pl->queue)
    {
        free(q.msg);
        q.msg = nullptr;
        q.len = 0;
    }
    pl->collecting = false;
}

static inline int NNB_StreamResumeEpoch(nnb_streamplayer_t const *pl)
{
    return pl->key.have && !pl->waitKey && pl->canResume ? (int)pl->key.epoch : -1;
}

static inline void NNB_StreamPlayerReset(nnb_streamplayer_t *pl)
{
    NNB_StreamPlayerDropQueue(pl);
    NNB_StreamKeyFree(&pl->key);
    free(pl->previous.runs);
    free(pl->runs);
    free(pl->data);
    memset(pl, 0, sizeof(*pl));
}

// A new count of ticks on the player: snapshots of the old count are of no
// use, and none is taken until a key of the new count is here. Once for each
// count: called again after a key of the new count has come, it would wait
// for another one.
static inline void NNB_StreamPlayerNewCount(nnb_streamplayer_t *pl)
{
    NNB_StreamPlayerDropQueue(pl);
    if (!pl->waitKey)
    {
        pl->oldEpoch = pl->key.epoch;
        pl->oldHave = pl->key.have;
    }
    pl->waitKey = true;
    pl->lastTakenMs = 0;   // (the ticks count from the start again)
    pl->floor = 0;
}

// A player came into the match at tick <tick> without the match stopping
// (every game's no-stop late join): a state of a tick before it, one that came
// late, is of a match without that player, and the ticks run again from it
// would be run without it. None is taken.
static inline void NNB_StreamPlayerFloor(nnb_streamplayer_t *pl, int32_t tick)
{
    if (tick > pl->floor)
        pl->floor = tick;
}

// Whether the host's states reach this player: its check values are not
// acted on then, and it asks for nothing.
static inline bool NNB_StreamPlayerFed(const nnb_streamplayer_t *pl, uint32_t now)
{
    return pl->lastTakenMs && now - pl->lastTakenMs < NNB_STREAM_QUIET_MS;
}

// Takes the difference that is on the key's body off again.
static inline void NNB_StreamPlayerBare(nnb_streamplayer_t *pl)
{
    if (pl->on && pl->key.have)
        NNB_StreamXor(pl->runs, pl->runsSize, NNB_StreamKeyBody(&pl->key), pl->runsN, nullptr);
    pl->on = false;
    if (pl->previous.on && pl->key.have)
        NNB_StreamXor(pl->previous.runs, pl->previous.size, NNB_StreamKeyBody(&pl->key), pl->previous.n, nullptr);
    pl->previous.on = false;
}

static inline bool NNB_StreamPlayerHasBase(nnb_streamplayer_t const *pl, uint8_t id, uint8_t epoch)
{
    return pl->key.have && !pl->waitKey && epoch == pl->key.epoch &&
           (id == pl->key.id || (pl->previous.runs && id == pl->previous.id));
}

// Rebuilds the pieces that did not come, where a group lacks one piece only
// and its spare is here: the spare is the group's pieces laid over one
// another, so taking the others off it leaves the one. (The last piece of a
// snapshot is shorter than the rest; how long, the snapshot's head says, and
// the head is in the first piece, which is rebuilt first if it is the one.)
// Returns whether any was rebuilt.
static inline bool NNB_StreamPlayerMend(nnb_streamplayer_t *pl)
{
    bool any = false;
    int const groups = (pl->pieces + NNB_STREAM_SPARE_GROUP - 1) / NNB_STREAM_SPARE_GROUP;
    for (int s = 0; s < groups && s < NNB_STREAM_MAXSPARES; s++)
    {
        if (!pl->spareSeen[s])
            continue;
        int const from = s * NNB_STREAM_SPARE_GROUP;
        int const to = from + NNB_STREAM_SPARE_GROUP < pl->pieces ? from + NNB_STREAM_SPARE_GROUP : pl->pieces;
        int lost = -1, lacking = 0;
        for (int i = from; i < to; i++)
            if (!pl->seen[i])
            {
                lost = i;
                lacking++;
            }
        if (lacking != 1)
            continue;
        int32_t bytes = NNB_STREAM_FRAG;
        if (lost == pl->pieces - 1)
        {
            if (!pl->seen[0] || pl->pieceLen[0] < NNB_STREAM_SNAP_HEAD)
                continue;   // (the head is not here yet)
            int32_t const total = (int32_t)NNB_StateGet32(pl->data + 28);
            bytes = total - (pl->pieces - 1) * NNB_STREAM_FRAG;
            if (bytes <= 0 || bytes > NNB_STREAM_FRAG)
                continue;   // (not a length this many pieces can have: a damaged or foreign datagram)
        }
        if (bytes > pl->spareLen[s])
            continue;
        uint8_t *const out = pl->data + (size_t)lost * NNB_STREAM_FRAG;
        memcpy(out, pl->data + (size_t)(NNB_STREAM_MAXFRAGS + s) * NNB_STREAM_FRAG, bytes);
        for (int i = from; i < to; i++)
        {
            if (i == lost)
                continue;
            const uint8_t *const other = pl->data + (size_t)i * NNB_STREAM_FRAG;
            int32_t const n = pl->pieceLen[i] < bytes ? pl->pieceLen[i] : bytes;
            for (int32_t k = 0; k < n; k++)
                out[k] ^= other[k];
        }
        pl->seen[lost] = 1;
        pl->pieceLen[lost] = (uint16_t)bytes;
        pl->got++;
        any = true;
    }
    return any;
}

static inline void NNB_StreamQueueSnapshot(nnb_streamplayer_t *pl, const uint8_t *msg, int32_t total)
{
    int32_t const tick = (int32_t)NNB_StateGet32(msg + 4);
    nnb_streamsnap_t *slot = nullptr;
    for (auto &q : pl->queue)
    {
        if (q.msg && q.tick == tick)
            return;   // (a copy)
        if (!q.msg && !slot)
            slot = &q;
    }
    if (!slot)
    {
        slot = &pl->queue[0];
        for (auto &q : pl->queue)
            if (q.tick < slot->tick)
                slot = &q;
        if (tick <= slot->tick)
            return;
        free(slot->msg);
        slot->msg = nullptr;
    }
    slot->msg = (uint8_t *)malloc(total);
    if (!slot->msg)
        return;
    memcpy(slot->msg, msg, total);
    slot->len = total;
    slot->tick = tick;
}

// A datagram of the lossy lane came: [number 2][piece 1][pieces 1][bytes].
// (A piece with NNB_STREAM_SPARE set is the spare piece of a group.)
static inline void NNB_StreamPlayerDatagram(nnb_streamplayer_t *pl, const uint8_t *p, int len)
{
    if (len <= NNB_STREAM_FRAG_HEAD || len > NNB_STREAM_FRAG_HEAD + NNB_STREAM_FRAG)
        return;
    uint16_t const number = (uint16_t)NNB_StateGet16(p);
    bool const spare = (p[2] & NNB_STREAM_SPARE) != 0;
    int const piece = p[2] & (NNB_STREAM_SPARE - 1), pieces = p[3];
    int const bytes = len - NNB_STREAM_FRAG_HEAD;
    if (pieces <= 0 || pieces > NNB_STREAM_MAXFRAGS)
        return;
    if (spare ? piece >= NNB_STREAM_MAXSPARES || piece * NNB_STREAM_SPARE_GROUP >= pieces : piece >= pieces)
        return;
    if (!pl->data && !(pl->data = (uint8_t *)malloc((size_t)(NNB_STREAM_MAXFRAGS + NNB_STREAM_MAXSPARES) * NNB_STREAM_FRAG)))
        return;
    if (!pl->collecting && pl->whole && number == pl->number)
        return;   // (a late piece of the one that is whole already)
    if (!pl->collecting || (int16_t)(number - pl->number) > 0)
    {
        pl->collecting = true;
        pl->whole = false;
        pl->number = number;
        pl->pieces = (uint8_t)pieces;
        pl->got = 0;
        memset(pl->seen, 0, sizeof(pl->seen));
        memset(pl->spareSeen, 0, sizeof(pl->spareSeen));
    }
    else if (number != pl->number || pieces != pl->pieces)
        return;   // of an older one
    bool rebuilt = false;
    if (spare)
    {
        if (pl->spareSeen[piece])
            return;
        pl->spareSeen[piece] = 1;
        pl->spareLen[piece] = (uint16_t)bytes;
        memcpy(pl->data + (size_t)(NNB_STREAM_MAXFRAGS + piece) * NNB_STREAM_FRAG, p + NNB_STREAM_FRAG_HEAD, bytes);
    }
    else
    {
        if (pl->seen[piece])
            return;
        // Every piece but the last is full.
        if (piece < pieces - 1 && bytes != NNB_STREAM_FRAG)
            return;
        pl->seen[piece] = 1;
        pl->pieceLen[piece] = (uint16_t)bytes;
        memcpy(pl->data + (size_t)piece * NNB_STREAM_FRAG, p + NNB_STREAM_FRAG_HEAD, bytes);
        pl->got++;
    }
    // (Twice: the first piece, once rebuilt, says how long the last one is.)
    if (pl->got < pl->pieces && NNB_StreamPlayerMend(pl))
        rebuilt = true;
    if (pl->got < pl->pieces && rebuilt)
        NNB_StreamPlayerMend(pl);
    if (pl->got < pl->pieces)
        return;
    if (rebuilt)
        pl->mended++;

    // Whole: into the queue, in place of the oldest when it is full.
    pl->collecting = false;
    pl->whole = true;
    int32_t const total = (pl->pieces - 1) * NNB_STREAM_FRAG + pl->pieceLen[pl->pieces - 1];
    if (total <= NNB_STREAM_SNAP_HEAD || pl->data[0] != NNB_STREAM_VERSION)
        return;
    pl->came++;
    pl->statCame++;
    if (!NNB_StreamPlayerHasBase(pl, pl->data[1], pl->data[2]))
        return;
    NNB_StreamQueueSnapshot(pl, pl->data, total);
}

// A key came (a whole message of the reliable lane that begins "NNBK").
// Returns whether the player holds it now, and its tick and what to answer
// with (DONE's two numbers).
static inline bool NNB_StreamPlayerKey(nnb_streamplayer_t *pl, const uint8_t *msg, int32_t size, uint32_t now, int32_t *tick,
                                       int32_t *answer, const char **why)
{
    *tick = 0;
    *answer = NNB_STREAM_ACK;
    *why = nullptr;
    if (size <= NNB_STREAM_KEY_HEAD || memcmp(msg, "NNBK", 4))
    {
        *why = "it is not a key";
        return false;
    }
    uint16_t const flags = NNB_StateGet16(msg + 6);
    bool const delta = (flags & NNB_STREAM_KEY_DELTA) != 0;
    int32_t const raw = (int32_t)NNB_StateGet32(msg + 20), n = (int32_t)NNB_StateGet32(msg + 24);
    int32_t const zsize = (int32_t)NNB_StateGet32(msg + 28);
    uint8_t const id = msg[32], baseId = msg[33], epoch = msg[34];
    uint64_t const sum = NNB_StreamGet64(msg + 36);
    *tick = (int32_t)NNB_StateGet32(msg + 16);
    *answer = (int32_t)((uint32_t)NNB_STREAM_ACK | NNB_STREAM_FEATURES | ((uint32_t)epoch << 8) | id);
    if (NNB_StateGet16(msg + 4) != NNB_STREAM_VERSION)
        *why = "it was written by another version";
    else if (raw <= 0 || raw > (256 << 20) || n < raw || n > (256 << 20) || zsize <= 0 || zsize > NNB_StreamDiffBound(n))
        *why = "it arrived incomplete";
    else if (delta && pl->key.have && !pl->waitKey && pl->key.id == id && pl->key.epoch == epoch
             && pl->key.tick == *tick && pl->key.sum == sum && pl->key.raw == raw)
        return true;  // A reliable fallback crossed our ACK. Already verified and retained.
    else if (delta && (!pl->key.have || pl->key.id != baseId || pl->key.epoch != epoch || n < pl->key.raw))
        *why = "it builds on a key this computer does not hold";
    if (*why)
        return false;

    uint8_t *const z = (uint8_t *)malloc(zsize);
    if (!z)
    {
        *why = "there is not enough memory for it";
        return false;
    }
    if (LZ4_decompress_safe((const char *)msg + NNB_STREAM_KEY_HEAD, (char *)z, size - NNB_STREAM_KEY_HEAD, zsize) != zsize)
        *why = "it could not be unpacked";
    else if (!delta)
    {
        NNB_StreamKeyFree(&pl->key);
        pl->on = false;
        if (!NNB_StreamKeyRoom(&pl->key, raw))
            *why = "there is not enough memory for it";
        else if (!NNB_ResyncZeroUnpack(z, zsize, NNB_StreamKeyBody(&pl->key), raw))
            *why = "it could not be unpacked";
        else if (NNB_StreamSum(NNB_StreamKeyBody(&pl->key), raw) != sum)
            *why = "it arrived damaged";
    }
    else
    {
        NNB_StreamPlayerBare(pl);
        uint64_t s = pl->key.sum;
        if (!NNB_StreamKeyRoom(&pl->key, n))
            *why = "there is not enough memory for it";
        else if (!NNB_StreamXor(z, zsize, NNB_StreamKeyBody(&pl->key), n, &s))
            *why = "it could not be unpacked";
        else if (s != sum)
            *why = "it does not come out as the host's state";
    }
    free(pl->previous.runs);
    pl->previous = {};
    // Most key changes are a few KB. Bound the optional history even on
    // maps where an unusually large portion of the state changed at once.
    if (!*why && delta && !pl->waitKey && zsize <= (1 << 20))
        pl->previous = { z, zsize, n, pl->key.raw, pl->key.sum, pl->key.id, false };
    else
        free(z);
    if (*why)
    {
        NNB_StreamKeyFree(&pl->key);
        pl->on = false;
        return false;
    }
    pl->key.raw = raw;
    pl->key.tick = *tick;
    pl->key.sum = sum;
    pl->key.id = id;
    pl->key.epoch = epoch;
    pl->key.madeMs = now;
    pl->key.have = true;
    pl->canResume = (flags & NNB_STREAM_KEY_RESUME) != 0;
    pl->game = NNB_StateGet16(msg + 8);
    pl->sections = NNB_StateGet16(msg + 10);
    pl->format = NNB_StateGet32(msg + 12);
    pl->keys++;
    // A key of the new count: any key, if none was held when the count began.
    // (The epoch is one byte and comes round again on a host that runs for
    // days: a newcomer with no key must not take the number 0 it starts with
    // for a key it holds.)
    if (pl->waitKey && (!pl->oldHave || epoch != pl->oldEpoch))
        pl->waitKey = false;
    // A snapshot already queued for a future tick may use the previous
    // key too. Only discard snapshots we can no longer open.
    for (auto &q : pl->queue)
        if (q.msg && !NNB_StreamPlayerHasBase(pl, q.msg[1], q.msg[2]))
        {
            free(q.msg);
            q.msg = nullptr;
        }
    return true;
}

// Puts the snapshot <q> on the key's body and gives the container to load
// (the key's own block: it stays as it is until the next snapshot or key).
// NULL, and why, if it cannot be used; <lost> then says whether the key
// itself is of no use any more.
static inline const uint8_t *NNB_StreamPlayerOpen(nnb_streamplayer_t *pl, const nnb_streamsnap_t *q, int32_t *size, const char **why,
                                                  bool *lost)
{
    *size = 0;
    *why = nullptr;
    *lost = false;
    const uint8_t *const m = q->msg;
    int32_t const raw = (int32_t)NNB_StateGet32(m + 8), n = (int32_t)NNB_StateGet32(m + 12);
    int32_t const zsize = (int32_t)NNB_StateGet32(m + 16);
    uint64_t const sum = NNB_StreamGet64(m + 20);
    if (!NNB_StreamPlayerHasBase(pl, m[1], m[2]))
    {
        *why = "it builds on a key this computer does not hold";
        return nullptr;
    }
    bool const previous = m[1] != pl->key.id;
    int32_t const baseSize = previous ? pl->previous.raw : pl->key.raw;
    if (raw <= 0 || n < raw || n < baseSize || n > (256 << 20) || zsize <= 0 || zsize > NNB_StreamDiffBound(n)
        || ((m[3] & NNB_STREAM_DEFLATE) && zsize > NNB_STREAM_DEFLATE_LIMIT))
    {
        *why = "it arrived incomplete";
        return nullptr;
    }
    if (pl->runsCap < zsize)
    {
        // (The difference on the body now is needed to take it off: off first.)
        NNB_StreamPlayerBare(pl);
        free(pl->runs);
        pl->runsCap = zsize + zsize / 2 + 4096;
        pl->runs = (uint8_t *)malloc(pl->runsCap);
        if (!pl->runs)
        {
            pl->runsCap = 0;
            *why = "there is not enough memory for it";
            return nullptr;
        }
    }
    NNB_StreamPlayerBare(pl);
    int32_t const packed = q->len - NNB_STREAM_SNAP_HEAD;
    uint8_t const *const payload = m + NNB_STREAM_SNAP_HEAD;
    bool const unpacked = (m[3] & NNB_STREAM_DEFLATE)
        ? tinfl_decompress_mem_to_mem(pl->runs, zsize, payload, packed, 0) == (size_t)zsize
        : LZ4_decompress_safe((const char *)payload, (char *)pl->runs, packed, zsize) == zsize;
    if (!unpacked)
    {
        *why = "it could not be unpacked";
        return nullptr;
    }
    if (!NNB_StreamKeyRoom(&pl->key, n))
    {
        *why = "there is not enough memory for it";
        *lost = true;
        return nullptr;
    }
    uint64_t s = previous ? pl->previous.sum : pl->key.sum;
    uint8_t *const body = NNB_StreamKeyBody(&pl->key);
    if (previous)
    {
        // This change was already checked when the key arrived. Undo it
        // before applying the snapshot. Bare restores both layers in order.
        NNB_StreamXor(pl->previous.runs, pl->previous.size, body, pl->previous.n, nullptr);
        pl->previous.on = true;
    }
    if (!NNB_StreamXor(pl->runs, zsize, body, n, &s) || s != sum)
    {
        // Either the datagrams were damaged in a way their checksums missed,
        // or this key is not the host's: the body cannot be trusted any more.
        *why = "it does not come out as the host's state";
        *lost = true;
        NNB_StreamKeyFree(&pl->key);
        pl->on = false;
        return nullptr;
    }
    pl->on = true;
    pl->runsSize = zsize;
    pl->runsN = n;

    uint8_t *const out = pl->key.buf;
    memcpy(out, "NNBS", 4);
    NNB_StatePut16(out + 4, NNB_STATE_VERSION);
    NNB_StatePut16(out + 6, pl->game);
    NNB_StatePut32(out + 8, pl->format);
    NNB_StatePut32(out + 12, (uint32_t)q->tick);
    NNB_StatePut16(out + 16, pl->sections);
    NNB_StatePut16(out + 18, NNB_STATE_NOCHECK);
    NNB_StatePut32(out + 20, (uint32_t)raw);
    NNB_StatePut32(out + 24, (uint32_t)raw);
    NNB_StatePut32(out + 28, 0);
    *size = NNB_STATE_HEAD + raw;
    return out;
}

// After PlayerOpen the checked snapshot is already in the key's buffer.
// Retain the difference to open snapshots still in flight against the old
// key, just as when we receive a separate reliable key. A missed snapshot
// never reaches this point, so the host will send its reliable copy.
static inline bool NNB_StreamRetainSnapshot(nnb_streamplayer_t *pl, nnb_streamsnap_t const *q, uint32_t now)
{
    if (!(q->msg[3] & NNB_STREAM_REUSE) || !pl->on || pl->waitKey || pl->previous.on
        || q->msg[1] != pl->key.id || q->msg[2] != pl->key.epoch || q->tick <= pl->key.tick
        || pl->runsSize > (1 << 20))
        return false;
    auto *const saved = (uint8_t *)realloc(pl->previous.runs, pl->runsSize);
    if (!saved)
        return false;
    memcpy(saved, pl->runs, pl->runsSize);
    pl->previous = { saved, pl->runsSize, pl->runsN, pl->key.raw, pl->key.sum, pl->key.id, false };
    pl->on = false;
    pl->key.tick = q->tick;
    pl->key.raw = (int32_t)NNB_StateGet32(q->msg + 8);
    pl->key.sum = NNB_StreamGet64(q->msg + 20);
    pl->key.id++;
    pl->key.madeMs = now;
    pl->keys++;
    return true;
}

// A reliable key can arrive without its snapshot (loss, or a busy scene
// exceeding the datagram limit). Make the checked state available to the
// normal tick selector. A zero change relative to the key takes a few bytes
// and keeps all timing, effect and late-join guards on the same path.
static inline void NNB_StreamQueueKey(nnb_streamplayer_t *pl)
{
    auto const &k = pl->key;
    if (!k.have || pl->waitKey || k.tick <= pl->floor || (pl->lastTakenMs && k.tick <= pl->lastTakenTick))
        return;
    uint8_t runs[6];
    int const count = NNB_ResyncPutCount(runs, k.raw);
    runs[count] = 0;
    int32_t len = 0;
    uint8_t *const msg = NNB_StreamPack(runs, count + 1, NNB_STREAM_SNAP_HEAD, &len);
    if (!msg)
        return;
    NNB_StreamSnapshotHeader(msg, len, &k, k.tick, k.raw, k.raw, count + 1, k.sum);
    NNB_StreamQueueSnapshot(pl, msg, len);
    free(msg);
}

// The player's side of the keys, once a frame between two ticks, before
// NNB_ResyncPlayerRun (which takes a state sync message; this one takes a
// key out of the same pieces). <rp> is the game's state sync record. The
// game (as NNB_ResyncPlayerRun's):
//   void done(int32_t tick, int32_t at, bool ok)
//   void say(int level, const char *text)
template <typename Game>
static inline void NNB_StreamPlayerRun(nnb_streamplayer_t *pl, nnb_resyncplayer_t *rp, Game &g, uint32_t now,
                                       void (*progress)(int, int, int, uint32_t) = nullptr)
{
    NNB_ResyncPlayerSetup(rp);
    if (progress && (pl->waitKey || !pl->key.have))
        progress(rp->id, rp->got, rp->total, now);
    // While the host's states come, this player asks for nothing.
    rp->streamed = NNB_StreamPlayerFed(pl, now);
    if (!rp->data || rp->got != rp->total || !rp->seen || !rp->seen[0] || memcmp(rp->data, "NNBK", 4))
        return;
    int32_t bytes = 0;
    uint8_t *const msg = NNB_ResyncPlayerMessage(rp, &bytes);
    if (!msg)
        return;
    // The host can queue a reliable fallback just before our ACK arrives.
    // Datagrams on the other channel can then advance us another key before
    // this copy arrives. Its base may already be gone. A negative ACK would
    // request an unnecessary full transfer, and an older full key would roll
    // us back. Compare ticks only within one epoch because key IDs wrap.
    if (pl->key.have && !pl->waitKey && bytes > NNB_STREAM_KEY_HEAD
        && NNB_StateGet16(msg + 4) == NNB_STREAM_VERSION && msg[34] == pl->key.epoch
        && (int32_t)NNB_StateGet32(msg + 16) < pl->key.tick)
    {
        free(msg);
        return;
    }
    int32_t tick = 0, answer = 0;
    const char *why = nullptr;
    uint32_t const keys = pl->keys;
    bool const ok = NNB_StreamPlayerKey(pl, msg, bytes, now, &tick, &answer, &why);
    if (ok && pl->keys != keys && pl->previous.runs)
        NNB_StreamQueueKey(pl);
    free(msg);
    if (!ok)
    {
        char text[256];
        snprintf(text, sizeof(text), "State stream: the host's key could not be used (%s); it is sent whole", why ? why : "?");
        g.say(NNB_RESYNC_SAY_WARN, text);
    }
    g.done(tick, answer, ok);
}

// A poll may be followed directly by drawing, with no simulation tick.
enum class nnb_streampass_t { poll, beforeTick };

// The player's side of the snapshots, before every tick the game runs (and
// once a frame when it runs none). Returns true when a state was taken: the
// game's next tick to run is then the state's. The game (the first three as
// NNB_ResyncPlayerRun's):
//   int32_t tick()               the next tick this machine runs
//   int32_t hostEnd()            one past the newest tick whose inputs the
//                                host has sent
//   void done(int32_t tick, int32_t at, bool ok)
//   const char *take(const uint8_t *container, int32_t size, int32_t *tick)
//                                take the state in place, as state sync's
//                                load() does, saying nothing; NULL, or why
//                                it could not
//   void quiet(bool on)          no sound while ticks are run again
//   void say(int level, const char *text)
// <sc>: the game's sync check, for the log (how many ticks this game had
// worked out differently from the host), or NULL.
template <typename Game>
static inline bool NNB_StreamPlayerTick(nnb_streamplayer_t *pl, nnb_resyncplayer_t *rp, Game &g, uint32_t now,
                                        nnb_streampass_t pass, const nnb_synccheck_t *sc = nullptr,
                                        nnb_zpledger_t *effects = nullptr)
{
    static int logEvery = -1;
    if (logEvery < 0)
        logEvery = NNB_ResyncEnvInt("NNB_STREAMLOG", 0) > 0 ? 1 : 0;
    char text[400];
    if (logEvery && now - pl->statMs >= 1000)
    {
        if (pl->statMs)
        {
            snprintf(text, sizeof(text),
                     "State stream: %u states came and %u were taken in %u ms (%u late), %.2f ms a load (%.2f the game's part); in all %u taken, %u late, %u spared, %u jumps, %u run again, %u without key, %u bad, %u keys; %u ticks differed from the host's, the last one tick %d",
                     (unsigned)pl->statCame, (unsigned)pl->statTaken, (unsigned)(now - pl->statMs), (unsigned)pl->statLate,
                     pl->statTaken ? pl->statLoadMs / pl->statTaken : 0.0, pl->statTaken ? pl->statTakeMs / pl->statTaken : 0.0,
                     (unsigned)pl->taken, (unsigned)pl->late, (unsigned)pl->spared,
                     (unsigned)pl->jumped, (unsigned)pl->again, (unsigned)pl->noKey, (unsigned)pl->bad, (unsigned)pl->keys,
                     sc ? (unsigned)sc->streamDiffs : 0u, sc && sc->streamDiffs ? (int)sc->streamDiffTick : -1);
            g.say(NNB_RESYNC_SAY_INFO, text);
            NNB_StreamSayCopies(g);
        }
        pl->statMs = now ? now : 1;
        pl->statCame = pl->statTaken = pl->statLate = 0;
        pl->statLoadMs = pl->statTakeMs = 0;
    }
    if (rp->catchUpTo >= 0)
    {
        // Running ticks again after a state: not in the middle of that. (A
        // state sync's ends in NNB_ResyncPlayerRun, which tells the host.)
        if (rp->tookTick >= 0 || g.tick() < rp->catchUpTo)
            return false;
        rp->catchUpTo = -1;   // they have been run again: the tick to come is a new one, with its sounds
        g.quiet(false);
        NNB_ResyncSettled(g);
    }

    int32_t const t = g.tick();
    // (The tick run next after a jump is the state's own, so its inputs must
    // be here: hostEnd() is one past the newest tick that has them. The
    // newest state that has them, then: on a connection that loses packets
    // the inputs, which are sent again until they arrive, are behind the
    // states, which are not.)
    int32_t const end = g.hostEnd();
    nnb_streamsnap_t *exact = nullptr, *newest = nullptr, *past = nullptr;
    for (auto &q : pl->queue)
    {
        if (!q.msg)
            continue;
        if (q.tick < pl->floor)
        {
            free(q.msg);    // (NNB_StreamPlayerFloor)
            q.msg = nullptr;
            pl->late++;
            pl->statLate++;
            continue;
        }
        if (q.tick == t)
            exact = &q;
        else if (q.tick < t)
        {
            if (!past || q.tick > past->tick)
                past = &q;
        }
        else if (q.tick < end && (!newest || q.tick > newest->tick))
            newest = &q;
    }
    nnb_streamsnap_t *use = exact;
    int how = 0;
    if (!use && newest && newest->tick - t >= NNB_STREAM_JUMP_TICKS)
    {
        // The snapshot includes sprites but has no prediction history.
        // Stepping over an unconfirmed impact would draw the host smoke
        // next to the local one. The inputs for these ticks are here.
        if (effects && effects->pendingImpact(t, newest->tick))
            return false;
        use = newest;   // far behind the match: on to its newest state
        how = 1;
    }
    if (!use && past && (!pl->lastTakenMs || past->tick > pl->lastTakenTick)
        && (t - past->tick <= NNB_STREAM_BACK_TICKS
            || (t - past->tick <= NNB_STREAM_STALE_TICKS && (!pl->lastTakenMs || now - pl->lastTakenMs >= NNB_STREAM_STALE_MS))))
    {
        // Keep this snapshot queued until the simulation can replay it.
        // A poll can run several pictures before the next input is due.
        // Loading here would display earlier ticks and rewind other players.
        if (pass == nnb_streampass_t::poll)
            return false;
        use = past;     // the game has passed its tick: back to it, and the ticks since again
        how = 2;
    }
    // Those of ticks gone by are of no use any more.
    for (auto &q : pl->queue)
        if (q.msg && &q != use && q.tick < t)
        {
            free(q.msg);
            q.msg = nullptr;
            pl->late++;
            pl->statLate++;
        }
    if (!use)
        return false;
    // Nothing is known to be wrong and the last one was taken a moment ago:
    // this one goes by, if taking them costs much on this machine.
    if (how != 1 && pl->lastTakenMs && !(sc && sc->streamDiffs != pl->seenDiffs))
    {
        if ((double)(now - pl->lastTakenMs) < pl->loadGapMs)
        {
            free(use->msg);
            use->msg = nullptr;
            pl->spared++;
            return false;
        }
    }

    int32_t size = 0, tick = use->tick;
    const char *why = nullptr;
    bool lost = false;
    auto const t0 = std::chrono::steady_clock::now();
    const uint8_t *const container = NNB_StreamPlayerOpen(pl, use, &size, &why, &lost);
    uint8_t const keyId = use->msg[1], keyEpoch = use->msg[2];
    if (container && NNB_StreamRetainSnapshot(pl, use, now))
        g.done(tick, NNB_STREAM_ACK | NNB_STREAM_FEATURES | ((int32_t)keyEpoch << 8) | pl->key.id, true);
    free(use->msg);
    use->msg = nullptr;
    if (!container)
    {
        if (lost)
        {
            pl->bad++;
            snprintf(text, sizeof(text), "State stream: the host's state could not be used (%s); asking for a whole key", why);
            g.say(NNB_RESYNC_SAY_WARN, text);
            g.done(tick, (int32_t)((uint32_t)NNB_STREAM_ACK | ((uint32_t)keyEpoch << 8) | keyId), false);
        }
        else
            pl->noKey++;
        return false;
    }
    auto const t1 = std::chrono::steady_clock::now();
    why = g.take(container, size, &tick);
    g_nnbStateLoads++;
    pl->statTakeMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count();
    if (why != nullptr)
    {
        pl->bad++;
        if (logEvery)
        {
            snprintf(text, sizeof(text), "State stream: the state of tick %d was not taken (%s)", (int)use->tick, why);
            g.say(NNB_RESYNC_SAY_INFO, text);
        }
        return false;
    }
    double const cost = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    pl->statLoadMs += cost;
    pl->loadGapMs = NNB_StreamNextLoadGap(pl->loadGapMs, pl->lastTakenMs, now, cost);
    if (sc)
        pl->seenDiffs = sc->streamDiffs;
    pl->taken++;
    pl->statTaken++;
    pl->lastTakenMs = now ? now : 1;
    pl->lastTakenTick = tick;
    rp->streamed = true;
    if (NNB_ResyncEnvInt("NNB_STREAMLOG", 0) >= 2)
    {
        snprintf(text, sizeof(text), "State stream: took the state of tick %d at tick %d (%s), host's inputs to %d", (int)tick, (int)t,
                 how == 0 ? "its tick" : how == 1 ? "jump" : "back", (int)g.hostEnd());
        g.say(NNB_RESYNC_SAY_INFO, text);
    }
    if (how == 1)
    {
        pl->jumped++;
        if (effects)
            effects->jumped(t, tick);
    }
    if (how == 2)
    {
        // The ticks since are run again from the inputs held, silently.
        pl->again++;
        rp->catchUpTo = t;
        g.quiet(true);
    }
    else
        NNB_ResyncSettled(g);
    return true;
}

#endif
