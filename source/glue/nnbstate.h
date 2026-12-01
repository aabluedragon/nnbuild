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
    uint8_t *body;        // the sections, not packed yet
    int32_t  size, cap;
    int      sections;
    bool     ok;
} nnb_statewriter_t;

static inline void NNB_StateBegin(nnb_statewriter_t *w)
{
    memset(w, 0, sizeof(*w));
    w->ok = true;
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
        uint8_t *const grown = (uint8_t *)realloc(w->body, cap);
        if (!grown)
        {
            w->ok = false;
            return nullptr;
        }
        w->body = grown;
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

// The whole state, header and body, in one block the caller frees (free());
// NULL if writing failed. <pack>: compress the body with LZ4.
static inline uint8_t *NNB_StateFinish(nnb_statewriter_t *w, int game, uint32_t format, uint32_t tick, bool pack, int32_t *outSize)
{
    uint8_t *out = nullptr;
    *outSize = 0;
    if (w->ok)
    {
        int32_t const bound = pack ? LZ4_compressBound(w->size) : w->size;
        out = (uint8_t *)malloc(NNB_STATE_HEAD + (bound > 0 ? bound : 0));
        if (out)
        {
            int32_t packed = w->size;
            if (pack)
                packed = LZ4_compress_default((const char *)w->body, (char *)out + NNB_STATE_HEAD, w->size, bound);
            else if (w->size)
                memcpy(out + NNB_STATE_HEAD, w->body, w->size);
            if (packed <= 0 && w->size > 0)
            {
                free(out);
                out = nullptr;
            }
            else
            {
                memcpy(out, "NNBS", 4);
                NNB_StatePut16(out + 4, NNB_STATE_VERSION);
                NNB_StatePut16(out + 6, (uint32_t)game);
                NNB_StatePut32(out + 8, format);
                NNB_StatePut32(out + 12, tick);
                NNB_StatePut16(out + 16, (uint32_t)w->sections);
                NNB_StatePut16(out + 18, pack ? NNB_STATE_PACKED : 0);
                NNB_StatePut32(out + 20, (uint32_t)w->size);
                NNB_StatePut32(out + 24, (uint32_t)packed);
                NNB_StatePut32(out + 28, Bcrc32(out + NNB_STATE_HEAD, packed, 0));
                *outSize = NNB_STATE_HEAD + packed;
            }
        }
    }
    free(w->body);
    memset(w, 0, sizeof(*w));
    return out;
}

// ---------------------------------------------------------------------------
// Reading: open (checks everything, unpacks), then find sections.
// ---------------------------------------------------------------------------
typedef struct
{
    uint8_t *body;        // unpacked sections (owned)
    int32_t  size;
    int      game, sections;
    uint32_t format, tick;
    const char *error;    // why it could not be opened
} nnb_state_t;

static inline void NNB_StateFree(nnb_state_t *s)
{
    free(s->body);
    memset(s, 0, sizeof(*s));
}

// Opens <size> bytes at <data> written by game <game> in format <format>.
// False, with s->error saying why, if anything is off.
static inline bool NNB_StateOpen(nnb_state_t *s, const uint8_t *data, int32_t size, int game, uint32_t format)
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
    if (Bcrc32(data + NNB_STATE_HEAD, packed, 0) != NNB_StateGet32(data + 28))
        return s->error = "it arrived damaged", false;
    s->body = (uint8_t *)malloc(raw > 0 ? raw : 1);
    if (!s->body)
        return s->error = "there is not enough memory for it", false;
    if (flags & NNB_STATE_PACKED)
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
