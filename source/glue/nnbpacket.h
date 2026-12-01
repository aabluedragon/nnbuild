// Writing and reading the bytes of a network message: one implementation for
// every game (Duke Nukem 3D / Ion Fury, Shadow Warrior, Blood, Redneck Rampage,
// Exhumed). Numbers go little-endian; every read is checked against the end
// of the message, and a message that runs short marks the reader bad instead
// of reading past it. What a message says (its type byte, its fields) stays
// each game's own; how its bytes are laid down is this.
//
//   uint8_t buf[64];
//   nnb_writer_t w = NNB_Writer(buf, sizeof(buf));
//   NNB_Put8(&w, PACKET_TYPE_LATEJOIN_GO); NNB_Put16(&w, mask); NNB_Put32(&w, tick);
//   send(buf, w.len);            // w.ok false: it did not fit
//
//   nnb_reader_t r = NNB_Reader(pkt, len);
//   uint8_t type = NNB_Get8(&r); uint16_t mask = NNB_Get16(&r); uint32_t tick = NNB_Get32(&r);
//   if (!r.ok) break;            // short or broken message
//
// Header-only, no engine headers needed.
#pragma once
#ifndef nnbpacket_h_
#define nnbpacket_h_

#include <stdint.h>
#include <string.h>

typedef struct
{
    uint8_t *buf;
    int      cap, len;
    bool     ok;       // everything written fitted
} nnb_writer_t;

typedef struct
{
    const uint8_t *buf;
    int            len, pos;
    bool           ok; // everything read was there
} nnb_reader_t;

static inline nnb_writer_t NNB_Writer(void *buf, int cap)
{
    nnb_writer_t w = { (uint8_t *)buf, cap, 0, true };
    return w;
}

// Writing at <at> bytes into a message already begun (its type byte, say).
static inline nnb_writer_t NNB_WriterAt(void *buf, int cap, int at)
{
    nnb_writer_t w = { (uint8_t *)buf, cap, at, at <= cap };
    return w;
}

static inline bool NNB_PutBytes(nnb_writer_t *w, const void *data, int n)
{
    if (!w->ok || n < 0 || w->len + n > w->cap)
        return w->ok = false;
    if (n)
        memcpy(w->buf + w->len, data, n);
    w->len += n;
    return true;
}

static inline bool NNB_Put8(nnb_writer_t *w, uint32_t v)
{
    uint8_t b = (uint8_t)v;
    return NNB_PutBytes(w, &b, 1);
}

static inline bool NNB_Put16(nnb_writer_t *w, uint32_t v)
{
    uint8_t b[2] = { (uint8_t)v, (uint8_t)(v >> 8) };
    return NNB_PutBytes(w, b, 2);
}

static inline bool NNB_Put32(nnb_writer_t *w, uint32_t v)
{
    uint8_t b[4] = { (uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24) };
    return NNB_PutBytes(w, b, 4);
}

// A fixed-size text field: <n> bytes, the text cut to n - 1 and padded with 0.
static inline bool NNB_PutText(nnb_writer_t *w, const char *s, int n)
{
    if (!w->ok || n <= 0 || w->len + n > w->cap)
        return w->ok = false;
    int i = 0;
    for (; s && s[i] && i < n - 1; i++)
        w->buf[w->len + i] = (uint8_t)s[i];
    memset(w->buf + w->len + i, 0, n - i);
    w->len += n;
    return true;
}

static inline nnb_reader_t NNB_Reader(const void *buf, int len)
{
    nnb_reader_t r = { (const uint8_t *)buf, len, 0, len >= 0 };
    return r;
}

static inline nnb_reader_t NNB_ReaderAt(const void *buf, int len, int at)
{
    nnb_reader_t r = { (const uint8_t *)buf, len, at, at >= 0 && at <= len };
    return r;
}

static inline int NNB_ReadLeft(const nnb_reader_t *r) { return r->ok ? r->len - r->pos : 0; }

static inline bool NNB_GetBytes(nnb_reader_t *r, void *out, int n)
{
    if (!r->ok || n < 0 || r->pos + n > r->len)
    {
        r->ok = false;
        if (out && n > 0)
            memset(out, 0, n);
        return false;
    }
    if (out && n)
        memcpy(out, r->buf + r->pos, n);
    r->pos += n;
    return true;
}

static inline uint8_t NNB_Get8(nnb_reader_t *r)
{
    uint8_t b = 0;
    NNB_GetBytes(r, &b, 1);
    return b;
}

static inline uint16_t NNB_Get16(nnb_reader_t *r)
{
    uint8_t b[2] = {};
    NNB_GetBytes(r, b, 2);
    return (uint16_t)(b[0] | (b[1] << 8));
}

static inline uint32_t NNB_Get32(nnb_reader_t *r)
{
    uint8_t b[4] = {};
    NNB_GetBytes(r, b, 4);
    return b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
}

// A fixed-size text field into <out> (<n> bytes; always ends with 0).
static inline bool NNB_GetText(nnb_reader_t *r, char *out, int n)
{
    if (!NNB_GetBytes(r, out, n))
        return false;
    out[n - 1] = 0;
    return true;
}

// The rest of the message, without copying it.
static inline const uint8_t *NNB_GetRest(nnb_reader_t *r, int *n)
{
    *n = NNB_ReadLeft(r);
    const uint8_t *p = r->ok ? r->buf + r->pos : r->buf;
    if (r->ok)
        r->pos = r->len;
    return p;
}

#endif
