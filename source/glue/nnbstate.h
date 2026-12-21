// The state of a match, as it goes to a player who joins it while it runs: one
// format for every game (Duke Nukem 3D / Ion Fury, Shadow Warrior, Blood,
// Redneck Rampage, Exhumed).
//
// A container of tagged sections behind one header:
//
//   header   "NNBS" | version 2 | game 2 | format 4 | tick 4 | sections 2 |
//            flags 2 | raw size 4 | packed size 4 | CRC-32 of the body 4    (32 bytes)
//   body     (LZ4 when NNB_STATE_PACKED) sections, one after another:
//            tag 4 (four letters) | size 4 | the section's bytes
//
// Numbers little-endian. <format> is the game's own identification of what its
// sections hold (a build's savegame layout, sizes of its tables): a newcomer
// whose format differs is told so instead of reading the wrong thing. <tick>
// is the tick the match stopped at for it. What is inside a section (a
// savegame, a player's choices, random seeds) is each game's own; the
// container, its checks, its compression and how it is put together and taken
// apart are this. It goes in pieces with NNB_ChunkSend (nnblatejoin.h).
//
// Header-only. Needs lz4.h and crc32.h from the engine (include build.h first).
#pragma once
#ifndef nnbstate_h_
#define nnbstate_h_

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "crc32.h"
#include "lz4.h"

enum
{
    NNB_STATE_VERSION = 1,
    NNB_STATE_HEAD = 32,
    NNB_STATE_PACKED = 1,             // flags: the body is LZ4
    NNB_STATE_NOCHECK = 2,            // flags: not packed and with no CRC (it never leaves the program that made it)
    NNB_STATE_MAXSECTIONS = 32,
};

// Which game wrote it.
enum { NNB_GAME_DUKE = 1, NNB_GAME_SW, NNB_GAME_BLOOD, NNB_GAME_RR, NNB_GAME_EXHUMED };

static inline uint32_t NNB_StateTag(const char *t)
{
    return (uint8_t)t[0] | ((uint32_t)(uint8_t)t[1] << 8) | ((uint32_t)(uint8_t)t[2] << 16) | ((uint32_t)(uint8_t)t[3] << 24);
}

static inline void NNB_StatePut32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static inline uint32_t NNB_StateGet32(const uint8_t *p) { return p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static inline void NNB_StatePut16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static inline uint32_t NNB_StateGet16(const uint8_t *p) { return p[0] | ((uint32_t)p[1] << 8); }

// ---------------------------------------------------------------------------
// Writing: begin, add sections, finish.
// ---------------------------------------------------------------------------
typedef struct
{
    uint8_t *body;        // the sections, not packed yet (NNB_STATE_HEAD bytes into its block)
    int32_t  size, cap;
    int      sections;
    bool     ok;
} nnb_statewriter_t;

static inline void NNB_StateBegin(nnb_statewriter_t *w)
{
    memset(w, 0, sizeof(*w));
    w->ok = true;
}

// Begins in a block the caller wrote the first section's <size> bytes into
// already, behind NNB_STATE_HEAD + 8 free bytes (a big state written straight
// to memory is not copied again). <block> is malloc()ed, <cap> bytes in all,
// and belongs to the writer from here on.
static inline void NNB_StateBeginIn(nnb_statewriter_t *w, uint8_t *block, int32_t cap, const char *tag, int32_t size)
{
    memset(w, 0, sizeof(*w));
    w->body = block + NNB_STATE_HEAD;
    w->cap = cap - NNB_STATE_HEAD;
    w->size = 8 + size;
    w->sections = 1;
    w->ok = size >= 0 && w->size <= w->cap;
    NNB_StatePut32(w->body, NNB_StateTag(tag));
    NNB_StatePut32(w->body + 4, (uint32_t)size);
}

// Adds section <tag> with <size> bytes from <data> (or room for them, filled
// by the caller, when data is NULL: the return value points at the room).
static inline uint8_t *NNB_StateAdd(nnb_statewriter_t *w, const char *tag, const void *data, int32_t size)
{
    if (!w->ok || size < 0 || w->sections >= NNB_STATE_MAXSECTIONS)
    {
        w->ok = false;
        return nullptr;
    }
    int32_t const need = w->size + 8 + size;
    if (need > w->cap)
    {
        int32_t cap = w->cap ? w->cap : 65536;
        while (cap < need)
            cap *= 2;
        // Room for the header in front, so that a state that is not packed
        // is finished in place.
        uint8_t *const grown = (uint8_t *)realloc(w->body ? w->body - NNB_STATE_HEAD : nullptr, (size_t)NNB_STATE_HEAD + cap);
        if (!grown)
        {
            w->ok = false;
            return nullptr;
        }
        w->body = grown + NNB_STATE_HEAD;
        w->cap = cap;
    }
    if (!w->body)
    {
        w->ok = false;
        return nullptr;
    }
    uint8_t *const p = w->body + w->size;
    NNB_StatePut32(p, NNB_StateTag(tag));
    NNB_StatePut32(p + 4, (uint32_t)size);
    if (data && size)
        memcpy(p + 8, data, size);
    w->size = need;
    w->sections++;
    return p + 8;
}

// A state's block given back to be written over by the next state of its kind
// (NNB_SpareGive, NNB_SpareTake). The match run ahead (glue/nnbahead.h)
// writes the match's state many times a second: a new block each time costs
// pages new to the system (a third of a state's time in Ion Fury), and where
// freed memory does not go back to the system (the web build's heap) small
// things take pieces of the old blocks in between, and the heap grows until
// the page runs out of memory.
typedef struct
{
    uint8_t *data;
    size_t   cap;
} nnb_spare_t;

// <block> (<cap> bytes, from malloc()) is no longer the caller's: kept for the
// next state, or freed.
static inline void NNB_SpareGive(nnb_spare_t *s, void *block, size_t cap)
{
    if (!block)
        return;
    if (s->data && s->cap >= cap)
    {
        free(block);
        return;
    }
    free(s->data);
    s->data = (uint8_t *)block;
    s->cap = cap;
}

// A block of at least <need> bytes, from malloc() (<cap>: how big it is): the
// one given back, when it is big enough.
static inline uint8_t *NNB_SpareTake(nnb_spare_t *s, size_t need, size_t *cap)
{
    if (s->data && s->cap >= need)
    {
        uint8_t *const d = s->data;
        *cap = s->cap;
        s->data = nullptr;
        s->cap = 0;
        return d;
    }
    uint8_t *const d = (uint8_t *)malloc(need);
    *cap = d ? need : 0;
    return d;
}

// Memory for a copy made while a state is written or read (structures in the
// form of the file, for 32-bit and 64-bit programs alike), kept for the next
// state: a new block each time left the web build's heap in pieces, as above.
// NULL when there is no memory.
typedef struct
{
    uint8_t *data;
    size_t   cap;
} nnb_scratch_t;

static inline uint8_t *NNB_Scratch(nnb_scratch_t *s, size_t n)
{
    if (n > s->cap || !s->data)
    {
        free(s->data);
        s->data = (uint8_t *)malloc(n ? n : 1);
        s->cap = s->data ? n : 0;
    }
    return s->data;
}

// The size of the block NNB_StateFinish will return when it is not packed
// (the block written in): for NNB_SpareGive.
static inline int32_t NNB_StateBlockCap(const nnb_statewriter_t *w) { return w->body ? NNB_STATE_HEAD + w->cap : 0; }

// The whole state, header and body, in one block the caller frees (free());
// NULL if writing failed. <pack>: compress the body with LZ4, for sending.
// Not packed, it is for use in this program (NNB_STATE_NOCHECK: no CRC, and
// the block it was written in is the one returned).
static inline uint8_t *NNB_StateFinish(nnb_statewriter_t *w, int game, uint32_t format, uint32_t tick, bool pack, int32_t *outSize)
{
    uint8_t *out = nullptr;
    *outSize = 0;
    if (w->ok)
    {
        int32_t packed = w->size;
        if (!pack && w->body)
        {
            out = w->body - NNB_STATE_HEAD;
            w->body = nullptr;
        }
        else
        {
            int32_t const bound = pack ? LZ4_compressBound(w->size) : 0;
            out = (uint8_t *)malloc(NNB_STATE_HEAD + (bound > 0 ? bound : 0));
            if (out && pack)
                packed = LZ4_compress_default((const char *)w->body, (char *)out + NNB_STATE_HEAD, w->size, bound);
            if (out && packed <= 0 && w->size > 0)
            {
                free(out);
                out = nullptr;
            }
        }
        if (out)
        {
            memcpy(out, "NNBS", 4);
            NNB_StatePut16(out + 4, NNB_STATE_VERSION);
            NNB_StatePut16(out + 6, (uint32_t)game);
            NNB_StatePut32(out + 8, format);
            NNB_StatePut32(out + 12, tick);
            NNB_StatePut16(out + 16, (uint32_t)w->sections);
            NNB_StatePut16(out + 18, pack ? NNB_STATE_PACKED : NNB_STATE_NOCHECK);
            NNB_StatePut32(out + 20, (uint32_t)w->size);
            NNB_StatePut32(out + 24, (uint32_t)packed);
            NNB_StatePut32(out + 28, pack ? Bcrc32(out + NNB_STATE_HEAD, packed, 0) : 0);
            *outSize = NNB_STATE_HEAD + packed;
        }
    }
    if (w->body)
        free(w->body - NNB_STATE_HEAD);
    memset(w, 0, sizeof(*w));
    return out;
}

// ---------------------------------------------------------------------------
// Reading: open (checks everything, unpacks), then find sections.
// ---------------------------------------------------------------------------
typedef struct
{
    uint8_t *body;        // unpacked sections (owned, unless <view>)
    int32_t  size;
    int      game, sections;
    uint32_t format, tick;
    const char *error;    // why it could not be opened
    bool     view;        // the sections are read where the caller's block holds them
} nnb_state_t;

static inline void NNB_StateFree(nnb_state_t *s)
{
    if (!s->view)
        free(s->body);
    memset(s, 0, sizeof(*s));
}

// Opens <size> bytes at <data> written by game <game> in format <format>.
// False, with s->error saying why, if anything is off. <view>: a state that
// is not packed is read where it lies (a big one is not copied); <data> then
// has to stay until NNB_StateFree.
static inline bool NNB_StateOpenEx(nnb_state_t *s, const uint8_t *data, int32_t size, int game, uint32_t format, bool view)
{
    memset(s, 0, sizeof(*s));
    if (size < NNB_STATE_HEAD || memcmp(data, "NNBS", 4))
        return s->error = "it is not the state of a match", false;
    if (NNB_StateGet16(data + 4) != NNB_STATE_VERSION)
        return s->error = "it was written by another version", false;
    s->game = (int)NNB_StateGet16(data + 6);
    s->format = NNB_StateGet32(data + 8);
    s->tick = NNB_StateGet32(data + 12);
    s->sections = (int)NNB_StateGet16(data + 16);
    uint32_t const flags = NNB_StateGet16(data + 18);
    int32_t const raw = (int32_t)NNB_StateGet32(data + 20);
    int32_t const packed = (int32_t)NNB_StateGet32(data + 24);
    if (s->game != game)
        return s->error = "it is the state of another game", false;
    if (s->format != format)
        return s->error = "the host runs another build or other game data", false;
    if (packed < 0 || raw < 0 || NNB_STATE_HEAD + packed != size || raw > (256 << 20))
        return s->error = "it arrived incomplete", false;
    if ((flags & (NNB_STATE_PACKED | NNB_STATE_NOCHECK)) != NNB_STATE_NOCHECK
        && Bcrc32(data + NNB_STATE_HEAD, packed, 0) != NNB_StateGet32(data + 28))
        return s->error = "it arrived damaged", false;
    if (view && !(flags & NNB_STATE_PACKED) && packed == raw)
    {
        s->body = (uint8_t *)data + NNB_STATE_HEAD;
        s->view = true;
    }
    else
        s->body = (uint8_t *)malloc(raw > 0 ? raw : 1);
    if (!s->body)
        return s->error = "there is not enough memory for it", false;
    if (s->view)
        ;
    else if (flags & NNB_STATE_PACKED)
    {
        if (LZ4_decompress_safe((const char *)data + NNB_STATE_HEAD, (char *)s->body, packed, raw) != raw)
        {
            NNB_StateFree(s);
            return s->error = "it could not be unpacked", false;
        }
    }
    else if (packed != raw)
    {
        NNB_StateFree(s);
        return s->error = "it arrived incomplete", false;
    }
    else if (raw)
        memcpy(s->body, data + NNB_STATE_HEAD, raw);
    s->size = raw;

    // Every section must fit.
    int32_t pos = 0;
    for (int i = 0; i < s->sections; i++)
    {
        if (pos + 8 > raw || pos + 8 + (int32_t)NNB_StateGet32(s->body + pos + 4) > raw)
        {
            NNB_StateFree(s);
            return s->error = "its sections do not fit", false;
        }
        pos += 8 + (int32_t)NNB_StateGet32(s->body + pos + 4);
    }
    return true;
}

static inline bool NNB_StateOpen(nnb_state_t *s, const uint8_t *data, int32_t size, int game, uint32_t format)
{
    return NNB_StateOpenEx(s, data, size, game, format, false);
}

// Section <tag>: its bytes and size; NULL if the state has none.
static inline const uint8_t *NNB_StateFind(const nnb_state_t *s, const char *tag, int32_t *size)
{
    uint32_t const want = NNB_StateTag(tag);
    int32_t pos = 0;
    for (int i = 0; i < s->sections; i++)
    {
        uint32_t const t = NNB_StateGet32(s->body + pos);
        int32_t const n = (int32_t)NNB_StateGet32(s->body + pos + 4);
        if (t == want)
        {
            if (size)
                *size = n;
            return s->body + pos + 8;
        }
        pos += 8 + n;
    }
    if (size)
        *size = 0;
    return nullptr;
}

#endif
