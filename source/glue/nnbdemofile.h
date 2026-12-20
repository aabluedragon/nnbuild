// A recorded match on disk (.dmo): one format for every game (Duke Nukem 3D /
// Ion Fury, Shadow Warrior, Blood, Redneck Rampage, Exhumed / PowerSlave).
//
// This header is the file alone: writing it, finding one's way in it, and the
// maps and mods it carries. The recorder and the player are in nnbdemo.h.
//
// What is in a demo:
//   - the whole state of the match every few seconds (the one a player who
//     joins it gets, nnbstate.h), so that any moment is reached by loading the
//     state before it and playing the few seconds since;
//   - the inputs of every tick in between, with a check value of the world each
//     tick started in: a player that finds another one takes the next state;
//   - who plays, the level played, and the files that were used: name, size and
//     MD5 of each. Of maps and other small files that are not the games' own
//     data it has the bytes too, so that the maps can be saved out of it; a
//     big mod is only named, and whoever watches the demo without having it
//     gets it from NukemNet (nnbdemofiles.h).
//
// One demo is of one level with one set of mods: when the level changes the
// recording goes on in another file, the next part of the same match ("match"
// and "part" in the HEAD; NNB_DemoPartName).
//
// The file:
//   "NNBDEMO" 0x1a | version 4
//   chunks: type 4 (four letters) | size 4 | tick 4 | CRC-32 of the bytes 4 | bytes
// Numbers little-endian. <tick> counts the recorded ticks from 0. There is no
// table at the end: opening a demo walks the chunks' heads, so a recording that
// was cut short (a crash, a full disk) plays up to there, and one that is still
// being written can be watched while it grows.
//
//   HEAD  text, one "name=value" a line (NNB_DemoHeadGet)
//   FILE  flags 1 (NNB_DEMOFILE_*) | size 4 | MD5 16 | order 2 | name, text
//   FDAT  MD5 16 | offset 4 | raw size 4 | LZ4 of a piece of that file
//   PLAY  the roster from this tick on: the game's own bytes
//   MAPS  the level: file name, 0, title, 0, text
//   STAT  flags 1 (NNB_DEMOSTATE_*) | raw size 4 | packed size 4 | tick of the
//         state it is a difference from 4 | LZ4 of the state with its runs of
//         zeros as counts, whole or as the difference from that earlier one
//         (the newest one of that tick; nnbstream.h: NNB_StreamDiff)
//   TICK  ticks 2 | raw size 4 | back 4 | back 4 | size 4 | LZ4 of, for each:
//         check value 4, size of the inputs (7 bits a byte), the inputs XOR those
//         of the tick before. "back" is how many bytes before this chunk the last
//         INDX stands, and the last one before a whole state; "size" how many
//         bytes it is from there to the end of that whole state
//   INDX  where the states are: NNB_DemoPutIndex. Before every whole state, before
//         every difference from one, and before DONE
//   DONE  the recording was ended as it should be; <tick>: how many it has.
//         back 4: the last INDX, which has all states | the part of the match it
//         goes on in 4, or 0
//
// What was read by the first tick (HEAD, FILE, FDAT) comes before the first
// STAT. MAPS and PLAY stand before every whole state, again if nothing changed,
// and a change of the roster makes a whole state. So the beginning, one whole
// state and the few differences from there to any state are all it takes to watch
// from that one.
//
// That makes the file its own live stream. It is only ever added to; it can be
// read from a web server while it is written, and whoever comes late reads its
// beginning, the last few KB, and what the last TICK points back to, however long
// the match has been going on (nnbdemofeed.h).
//
// Header-only. Needs lz4.h and crc32.h from the engine (include build.h first).
#pragma once
#ifndef nnbdemofile_h_
#define nnbdemofile_h_

#include "crc32.h"
#include "lz4.h"
#include "nnbstate.h"
#include "vfs.h"

#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>

typedef std::vector<uint8_t> nnb_bytes;

enum
{
    NNB_DEMO_VERSION = 3,
    NNB_DEMO_HEAD = 12,
    NNB_DEMO_CHUNK = 16,
    NNB_DEMO_MOST = 1 << 30,           // a recording that has grown to this goes on in the next part
    NNB_DEMOTICK_HEAD = 18,
    NNB_DEMODONE_SIZE = 8,
    NNB_DEMOSTATE_HEAD = 13,
    NNB_DEMOSTATE_WHOLE = 1,           // not a difference
    NNB_DEMOSTATE_CUT = 2,             // the world changed here by something other than a tick: it has to be taken
    NNB_DEMOSTATE_BAD = 0x80,          // (never in a file) it turned out to be damaged
    NNB_DEMOFILE_GROUP = 1,            // a group file (GRP, ZIP, SSI...), else a loose file
    NNB_DEMOFILE_GAME = 2,             // the game's own data: named only
    NNB_DEMOFILE_INSIDE = 4,           // its bytes are in the demo
    NNB_DEMOFILE_PIECE = 256 << 10,
    NNB_DEMOFILE_MOST = 4 << 20,       // a file larger than this is named only
    NNB_DEMOFILE_MOST_ALL = 8 << 20,   // and so is what comes after this much
};

#define NNB_DEMO_MAGIC "NNBDEMO\x1a"

static inline bool NNB_DemoIs(uint32_t type, const char *t) { return type == NNB_StateTag(t); }

// ---------------------------------------------------------------------------
// MD5 (RFC 1321): what a map or mod is told apart by in a demo.
// ---------------------------------------------------------------------------
struct nnb_md5_t { uint32_t s[4]; uint64_t n; uint8_t b[64]; };

static inline void NNB_Md5Block(nnb_md5_t *m, const uint8_t *p)
{
    static const uint8_t R[16] = { 7, 12, 17, 22, 5, 9, 14, 20, 4, 11, 16, 23, 6, 10, 15, 21 };
    static const uint32_t K[64] = {
        0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501, 0x698098d8, 0x8b44f7af, 0xffff5bb1,
        0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821, 0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453,
        0xd8a1e681, 0xe7d3fbc8, 0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a, 0xfffa3942,
        0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70, 0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05,
        0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665, 0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d,
        0x85845dd1, 0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391 };
    uint32_t w[16], a = m->s[0], b = m->s[1], c = m->s[2], d = m->s[3];
    for (int i = 0; i < 16; i++)
        w[i] = NNB_StateGet32(p + i * 4);
    for (int i = 0; i < 64; i++)
    {
        uint32_t f;
        int g;
        if (i < 16)      { f = (b & c) | (~b & d); g = i; }
        else if (i < 32) { f = (d & b) | (~d & c); g = (5 * i + 1) & 15; }
        else if (i < 48) { f = b ^ c ^ d;          g = (3 * i + 5) & 15; }
        else             { f = c ^ (b | ~d);       g = (7 * i) & 15; }
        uint32_t const t = a + f + K[i] + w[g];
        int const r = R[(i >> 4) * 4 + (i & 3)];
        a = d;
        d = c;
        c = b;
        b += (t << r) | (t >> (32 - r));
    }
    m->s[0] += a;
    m->s[1] += b;
    m->s[2] += c;
    m->s[3] += d;
}

static inline void NNB_Md5Begin(nnb_md5_t *m)
{
    *m = {};
    m->s[0] = 0x67452301;
    m->s[1] = 0xefcdab89;
    m->s[2] = 0x98badcfe;
    m->s[3] = 0x10325476;
}

static inline void NNB_Md5Add(nnb_md5_t *m, const void *data, size_t n)
{
    auto p = (const uint8_t *)data;
    size_t have = (size_t)(m->n & 63);
    m->n += n;
    while (n)
    {
        if (!have && n >= 64)
        {
            NNB_Md5Block(m, p);
            p += 64;
            n -= 64;
            continue;
        }
        size_t const k = n < 64 - have ? n : 64 - have;
        memcpy(m->b + have, p, k);
        p += k;
        n -= k;
        have += k;
        if (have == 64)
        {
            NNB_Md5Block(m, m->b);
            have = 0;
        }
    }
}

static inline void NNB_Md5End(nnb_md5_t *m, uint8_t *out)
{
    uint64_t const bits = m->n * 8;
    static const uint8_t pad[64] = { 0x80 };
    size_t const have = (size_t)(m->n & 63);
    NNB_Md5Add(m, pad, have < 56 ? 56 - have : 120 - have);
    uint8_t len[8];
    NNB_StatePut32(len, (uint32_t)bits);
    NNB_StatePut32(len + 4, (uint32_t)(bits >> 32));
    NNB_Md5Add(m, len, 8);
    for (int i = 0; i < 4; i++)
        NNB_StatePut32(out + i * 4, m->s[i]);
}

static inline std::string NNB_Md5Text(const uint8_t *md5)
{
    char t[33];
    for (int i = 0; i < 16; i++)
        snprintf(t + i * 2, 3, "%02x", md5[i]);
    return t;
}

// The size and MD5 of a file of the file system.
static inline bool NNB_DemoIdentify(const char *path, uint32_t *size, uint8_t *md5)
{
    FILE *const f = fopen(path, "rb");
    if (!f)
        return false;
    std::vector<uint8_t> buf(1 << 18);
    nnb_md5_t m;
    NNB_Md5Begin(&m);
    uint64_t all = 0;
    for (size_t n; (n = fread(buf.data(), 1, buf.size(), f)) > 0; all += n)
        NNB_Md5Add(&m, buf.data(), n);
    fclose(f);
    NNB_Md5End(&m, md5);
    *size = (uint32_t)all;
    return all <= 0xffffffffu;
}

// ---------------------------------------------------------------------------
// Names.
// ---------------------------------------------------------------------------
static inline const char *NNB_DemoBaseName(const char *path)
{
    const char *base = path;
    for (const char *p = path; *p; p++)
        if (*p == '/' || *p == '\\' || *p == ':')
            base = p + 1;
    return base;
}

static inline bool NNB_DemoSameText(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if (tolower((uint8_t)*a) != tolower((uint8_t)*b))
            return false;
    return *a == *b;
}

static inline bool NNB_DemoEndsWith(const char *name, const char *end)
{
    size_t const n = strlen(name), e = strlen(end);
    return n >= e && NNB_DemoSameText(name + n - e, end);
}

// The name a file goes by in a demo: as the game asked for it, without what
// would lead out of the folder it is unpacked to.
static inline std::string NNB_DemoSafeName(const char *name)
{
    if (name[0] == '/' || name[0] == '\\' || strchr(name, ':'))
        return NNB_DemoBaseName(name);
    std::string out, part;
    for (const char *p = name;; p++)
    {
        if (*p && *p != '/' && *p != '\\')
        {
            part += (uint8_t)*p < 32 || strchr("\"*<>?|", *p) ? '_' : *p;
            continue;
        }
        if (!part.empty() && part != "." && part != "..")
            out += (out.empty() ? "" : "/") + part;
        part.clear();
        if (!*p)
            break;
    }
    return out.empty() ? "file" : out;
}

// The games' own data, which a demo names and never carries: they are bought.
// (Beside the group the game was started with, which the game says itself.)
// <path>: where the file is.
static inline bool NNB_DemoIsGameData(const char *name, const char *path)
{
    static const char *const own[] = {
        "DUKE3D.GRP", "DUKEDC.GRP", "DUKE!ZON.GRP", "VACATION.GRP", "NWINTER.GRP", "NVACATION.GRP", "DUKE.RTS", "NAM.GRP", "NAPALM.GRP",
        "NAM.RTS", "WW2GI.GRP", "PLATOONL.DAT", "PLATOONL.DEF", "WW2GI.RTS", "FURY.GRP", "FURY.DEF", "FURY.GRPINFO", "AFTERSHOCK.GRP", "SW.GRP", "WT.GRP", "TD.GRP", "SW.RTS",
        "SWDARTS.GRP", "REDNECK.GRP", "RIDES.GRP", "REDNECK.RTS", "RRTILE.ART", "ROUTE66.GRP", "CARNAGE.GRP", "BLOOD.RFF", "GUI.RFF", "SOUNDS.RFF", "BLOOD.INI",
        "SURFACE.DAT", "VOXEL.DAT", "CRYPTIC.INI", "CPART07.AR_", "CPART15.AR_", "CPSL.MAP", "CPBB01.MAP", "CPBB02.MAP", "CPBB03.MAP",
        "CPBB04.MAP", "STUFF.DAT", "BOOK.MOV", "DEMO.VCR", "EDUKE32.DAT", "NETDUKE32.DAT", "NBLOOD.PK3", "NOTBLOOD.PK3", "DN64WIDESCREEN.PK3", "EXHUMED.KPF" };
    char const *const base = NNB_DemoBaseName(name);
    for (auto const o : own)
        if (NNB_DemoSameText(base, o))
            return true;
    // Cryptic Passage's levels, and Blood's own pictures: those in the folder
    // of its data (a mod has its own, with the same names, in its own).
    char up[16] = {};
    for (int i = 0; i < 15 && base[i]; i++)
        up[i] = (char)toupper((uint8_t)base[i]);
    if ((!strncmp(up, "CP0", 3) && strlen(up) == 8 && !strcmp(up + 4, ".MAP")) || !strcmp(up, "CP10.MAP"))
        return true;
    if (strcmp(up, "SHARE000.ART") && (strncmp(up, "TILES0", 6) || strlen(up) != 12 || strcmp(up + 8, ".ART") || atoi(up + 5) > 17))
        return false;
    std::string const folder(path, (size_t)(NNB_DemoBaseName(path) - path));
    for (auto const rff : { "BLOOD.RFF", "blood.rff", "Blood.rff" })
        if (FILE *const f = fopen((folder + rff).c_str(), "rb"))
        {
            fclose(f);
            return true;
        }
    return false;
}

// What a program writes for itself and reads again: no part of a match.
static inline bool NNB_DemoIsOwnFile(const char *name)
{
    static const char *const end[] = { ".cfg", ".sav", ".esv", ".svg", ".dmo", ".dem", ".edm", ".log", ".exe", ".dll", ".so", ".desktop", "textures", "textures.cache", "grpfiles.cache", "gamestate.bin", "tengame.ini" };
    for (auto const e : end)
        if (NNB_DemoEndsWith(name, e))
            return true;
    return false;
}

// Pictures, models and music: a match runs the same without them.
static inline bool NNB_DemoIsDecor(const char *name)
{
    static const char *const end[] = { ".png", ".jpg", ".jpeg", ".dds", ".tga", ".md2", ".md3", ".kvx", ".ogg", ".flac", ".mp3", ".xm", ".mod", ".it", ".s3m" };
    for (auto const e : end)
        if (NNB_DemoEndsWith(name, e))
            return true;
    return false;
}

// ---------------------------------------------------------------------------
// Writing.
// ---------------------------------------------------------------------------
struct nnb_demowriter_t
{
    FILE *f = nullptr;
    uint64_t bytes = 0;
    bool failed = false;
    bool live = false;                 // <copy> is to be had of what is written, for a live stream
    nnb_bytes copy;
};

static inline void NNB_DemoPut(nnb_demowriter_t *w, const char *type, int32_t tick, const uint8_t *data, size_t size, const uint8_t *more = nullptr,
                               size_t moreSize = 0)
{
    if (!w->f || w->failed)
        return;
    uint8_t h[NNB_DEMO_CHUNK];
    memcpy(h, type, 4);
    NNB_StatePut32(h + 4, (uint32_t)(size + moreSize));
    NNB_StatePut32(h + 8, (uint32_t)tick);
    uint32_t crc = Bcrc32(data, (int)size, 0);
    if (moreSize)
        crc = Bcrc32(more, (int)moreSize, crc);
    NNB_StatePut32(h + 12, crc);
    w->failed = fwrite(h, 1, sizeof(h), w->f) != sizeof(h) || (size && fwrite(data, 1, size, w->f) != size)
                || (moreSize && fwrite(more, 1, moreSize, w->f) != moreSize) || fflush(w->f);
    w->bytes += sizeof(h) + size + moreSize;
    if (w->live)
    {
        w->copy.insert(w->copy.end(), h, h + sizeof(h));
        w->copy.insert(w->copy.end(), data, data + size);
        w->copy.insert(w->copy.end(), more, more + moreSize);
    }
}

// The file of part <part> of a match whose first is in <path>: demo0001.dmo,
// demo0001-02.dmo, demo0001-03.dmo and on.
static inline std::string NNB_DemoPartName(const std::string &path, int part)
{
    if (part < 2)
        return path;
    char n[16];
    snprintf(n, sizeof(n), "-%02d", part);
    size_t const dot = path.rfind('.');
    return dot == std::string::npos ? path + n : path.substr(0, dot) + n + path.substr(dot);
}

// The same of a web address, which may have a "?..." behind the name. <is>: the
// part that <path> is.
static inline std::string NNB_DemoPartAddress(const std::string &path, int is, int part)
{
    size_t const cut = path.find('?');
    std::string name = path.substr(0, cut);
    char n[16];
    snprintf(n, sizeof(n), "-%02d.", is);
    size_t const at = is > 1 ? name.rfind(n) : std::string::npos;
    if (at != std::string::npos)
        name.erase(at, strlen(n) - 1);
    else if (is > 1)
        return std::string();          // (it was given another name)
    return NNB_DemoPartName(name, part) + (cut == std::string::npos ? std::string() : path.substr(cut));
}

static inline nnb_bytes NNB_DemoLz(const uint8_t *data, size_t size)
{
    nnb_bytes out((size_t)LZ4_compressBound((int)size));
    out.resize((size_t)LZ4_compress_default((const char *)data, (char *)out.data(), (int)size, (int)out.size()));
    return out;
}

static inline bool NNB_DemoUnLz(const uint8_t *data, size_t size, uint8_t *out, size_t outSize)
{
    return LZ4_decompress_safe((const char *)data, (char *)out, (int)size, (int)outSize) == (int)outSize;
}

static inline void NNB_DemoPutCount(nnb_bytes &b, uint32_t v)
{
    for (; v >= 0x80; v >>= 7)
        b.push_back((uint8_t)(v | 0x80));
    b.push_back((uint8_t)v);
}

static inline bool NNB_DemoGetCount(const uint8_t *p, size_t n, size_t *at, uint32_t *v)
{
    *v = 0;
    for (int shift = 0; shift < 32; shift += 7)
    {
        if (*at >= n)
            return false;
        uint8_t const b = p[(*at)++];
        *v |= (uint32_t)(b & 0x7f) << shift;
        if (!(b & 0x80))
            return true;
    }
    return false;
}

// Where a state is: <at> is where what belongs to it begins (its INDX, MAPS and
// PLAY, if it has them); the next one's is where its ticks end. <base>: the
// number of the state it is the difference from, or its own.
struct nnb_demoplace_t { int32_t tick; uint32_t at; int base; };
struct nnb_demospan_t { uint32_t at, size; };

// The bytes of an INDX: first number 4 | how many 4 | each: ticks since the one
// before, bytes since the one before, how many states back its base is | files
// that came later than the beginning: how many, each: where, how many bytes.
// (All but the first two 7 bits a byte.)
static inline nnb_bytes NNB_DemoPutIndex(const std::vector<nnb_demoplace_t> &all, int first, const std::vector<nnb_demospan_t> &late)
{
    nnb_bytes b(8);
    NNB_StatePut32(&b[0], (uint32_t)first);
    NNB_StatePut32(&b[4], (uint32_t)((int)all.size() - first));
    nnb_demoplace_t last = { 0, 0, 0 };
    for (int i = first; i < (int)all.size(); i++)
    {
        auto const &e = all[(size_t)i];
        NNB_DemoPutCount(b, (uint32_t)(e.tick - last.tick));
        NNB_DemoPutCount(b, e.at - last.at);
        NNB_DemoPutCount(b, (uint32_t)(i - e.base));
        last = e;
    }
    NNB_DemoPutCount(b, (uint32_t)late.size());
    for (auto const &e : late)
    {
        NNB_DemoPutCount(b, e.at);
        NNB_DemoPutCount(b, e.size);
    }
    return b;
}

// Takes it over into <all> (<at> 0: not known). The number of its last state, or
// -1: it is damaged.
static inline int NNB_DemoGetIndex(const uint8_t *p, size_t size, std::vector<nnb_demoplace_t> &all, std::vector<nnb_demospan_t> &late)
{
    if (size < 8)
        return -1;
    uint32_t const first = NNB_StateGet32(p), n = NNB_StateGet32(p + 4);
    if (first > (1u << 24) || n > size)
        return -1;
    size_t at = 8;
    nnb_demoplace_t last = { 0, 0, 0 };
    if (all.size() < first + n)
        all.resize(first + n, last);
    for (uint32_t i = first; i < first + n; i++)
    {
        uint32_t t, o, b;
        if (!NNB_DemoGetCount(p, size, &at, &t) || !NNB_DemoGetCount(p, size, &at, &o) || !NNB_DemoGetCount(p, size, &at, &b) || b > i)
            return -1;
        last.tick += (int32_t)t;
        last.at += o;
        last.base = (int)(i - b);
        all[i] = last;
    }
    uint32_t files;
    if (!NNB_DemoGetCount(p, size, &at, &files) || files > size)
        return -1;
    std::vector<nnb_demospan_t> found;
    for (; files--; )
    {
        nnb_demospan_t e;
        if (!NNB_DemoGetCount(p, size, &at, &e.at) || !NNB_DemoGetCount(p, size, &at, &e.size))
            return -1;
        found.push_back(e);
    }
    if (found.size() > late.size())
        late.swap(found);
    return (int)(first + n) - 1;
}

// ---------------------------------------------------------------------------
// Reading: the index of a demo, and its chunks.
// ---------------------------------------------------------------------------
struct nnb_demochunk_t { uint32_t type, size; int32_t tick; uint32_t crc; int64_t at; int piece; };   // piece: in memory, or -1: in the file
struct nnb_demofile_t
{
    std::string name;
    uint8_t flags, md5[16];
    uint32_t size;
    int order;
};
struct nnb_demostate_t { int32_t tick; int chunk, base; uint8_t flags; };   // base: the state it is the difference from, an earlier one (itself if whole)
struct nnb_demolevel_t { int32_t tick; std::string file, title; };
struct nnb_demoblock_t { int32_t tick, count; int chunk; };

struct nnb_demopiece_t { uint32_t from; nnb_bytes data; };     // <from>: its place in the file
struct nnb_demorun_t { int32_t from, to; };    // ticks that are here, one after the other

// A demo is read from its file, or from pieces of it in memory, each of whole
// chunks (nnbdemofeed.h).
struct nnb_demoread_t
{
    FILE *f = nullptr;
    std::vector<nnb_demopiece_t> mem;      // in the order of the file
    int walkPiece = 0;                     // how far the chunks are known
    int64_t walkAt = 0;
    const char *wrong = nullptr;
    std::string path, head;
    std::vector<nnb_demorun_t> runs;
    std::vector<nnb_demochunk_t> chunks;
    std::vector<nnb_demofile_t> files;
    std::vector<nnb_demostate_t> states;
    std::vector<nnb_demolevel_t> levels;
    std::vector<nnb_demoblock_t> blocks;
    std::vector<int> rosters;              // chunks
    std::vector<int> pieces;               // FDAT chunks
    std::vector<nnb_demoplace_t> places;   // of the states, also of those that are not here
    std::vector<nnb_demospan_t> late;      // files that stand behind the first state
    int place = 0;                         // the number of the next state walked to, or -1: not known
    uint32_t placeAt = 0;                  // where its INDX stands, or 0
    int32_t ticks = 0;
    bool ended = false;
    int goesOn = 0;                        // the part it goes on in, if it <ended> with one
};

static inline bool NNB_DemoBytes(nnb_demoread_t *r, int piece, int64_t at, void *out, size_t n)
{
    if (piece < 0)
        return !fseek(r->f, (long)at, SEEK_SET) && (!n || fread(out, 1, n, r->f) == n);
    auto const &d = r->mem[(size_t)piece].data;
    if (at < 0 || (size_t)at > d.size() || n > d.size() - (size_t)at)
        return false;
    if (n)
        memcpy(out, d.data() + at, n);
    return true;
}

static inline bool NNB_DemoGet(nnb_demoread_t *r, int chunk, nnb_bytes &out)
{
    auto const &c = r->chunks[(size_t)chunk];
    out.resize(c.size);
    return NNB_DemoBytes(r, c.piece, c.at, out.data(), c.size) && Bcrc32(out.data(), (int)c.size, 0) == c.crc;
}

static inline std::string NNB_DemoHeadGet(const std::string &head, const char *name)
{
    std::string const want = std::string(name) + "=";
    for (size_t at = 0; at < head.size();)
    {
        size_t const end = head.find('\n', at), stop = end == std::string::npos ? head.size() : end;
        if (!head.compare(at, want.size(), want))
            return head.substr(at + want.size(), stop - at - want.size());
        at = stop + 1;
    }
    return std::string();
}

static inline void NNB_DemoClose(nnb_demoread_t *r)
{
    if (r->f)
        fclose(r->f);
    *r = nnb_demoread_t();
}

// In a file that is damaged where a chunk begins: the next one that is whole, or -1.
static inline int64_t NNB_DemoNextWhole(nnb_demoread_t *r, int64_t at, int64_t size)
{
    static const char types[][5] = { "STAT", "TICK", "INDX", "DONE", "PLAY", "MAPS", "FILE", "FDAT" };
    nnb_bytes b, d;
    for (; at < size; at += (int64_t)b.size() - 3)
    {
        b.resize((size_t)min<int64_t>(size - at, 1 << 20));
        if (b.size() < NNB_DEMO_CHUNK || !NNB_DemoBytes(r, -1, at, b.data(), b.size()))
            return -1;
        for (size_t i = 0; i + 4 <= b.size(); i++)
            for (auto const &type : types)
            {
                uint8_t h[NNB_DEMO_CHUNK];
                if (memcmp(&b[i], type, 4) || !NNB_DemoBytes(r, -1, at + (int64_t)i, h, sizeof(h)))
                    continue;
                int64_t const from = at + (int64_t)i + NNB_DEMO_CHUNK;
                uint32_t const n = NNB_StateGet32(h + 4);
                if (from + n > size)
                    continue;
                d.resize(n);
                if (NNB_DemoBytes(r, -1, from, d.data(), n) && Bcrc32(d.data(), (int)n, 0) == NNB_StateGet32(h + 12))
                    return at + (int64_t)i;
            }
        if (at + (int64_t)b.size() >= size)
            break;
    }
    return -1;
}

// Walks the chunks from where it stopped the last time: to the end, or to one
// that has not all been written (or has not come) yet. r->wrong: why this is no
// demo that can be played.
static inline void NNB_DemoWalk(nnb_demoread_t *r)
{
    int const pieces = r->f ? 1 : (int)r->mem.size();
    nnb_bytes b;
    while (!r->wrong && r->walkPiece < pieces)
    {
        int const piece = r->f ? -1 : r->walkPiece;
        int64_t size;
        if (r->f)
        {
            fseek(r->f, 0, SEEK_END);
            size = ftell(r->f);
        }
        else
            size = (int64_t)r->mem[(size_t)piece].data.size();
        uint8_t h[NNB_DEMO_CHUNK];
        if (!r->walkAt && r->chunks.empty())
        {
            // The file's own beginning.
            if (!NNB_DemoBytes(r, piece, 0, h, NNB_DEMO_HEAD))
            {
                if (r->f)
                    r->wrong = "it is not a demo of NNBuild (or one of a release before 1.0.56)";
                return;
            }
            if (memcmp(h, NNB_DEMO_MAGIC, 8))
                r->wrong = "it is not a demo of NNBuild (or one of a release before 1.0.56)";
            else if (NNB_StateGet32(h + 8) != NNB_DEMO_VERSION)
                r->wrong = "it was recorded by another version of NNBuild";
            r->walkAt = NNB_DEMO_HEAD;
            continue;
        }
        bool const head = NNB_DemoBytes(r, piece, r->walkAt, h, sizeof(h));
        nnb_demochunk_t const c = { NNB_StateGet32(h), NNB_StateGet32(h + 4), (int32_t)NNB_StateGet32(h + 8), NNB_StateGet32(h + 12),
                                    r->walkAt + NNB_DEMO_CHUNK, piece };
        bool known = false;
        for (char const *type : { "HEAD", "FILE", "FDAT", "PLAY", "MAPS", "STAT", "TICK", "INDX", "DONE" })
            known |= head && NNB_DemoIs(c.type, type);
        if (r->f && head && (!known || c.at + c.size > size))
        {
            // Cut short here, or damaged.
            int64_t const next = NNB_DemoNextWhole(r, r->walkAt + 1, size);
            if (next < 0)
                return;
            r->place = -1;
            r->walkAt = next;
            continue;
        }
        if (!head || c.at + c.size > size)
        {
            if (r->walkPiece + 1 >= pieces)
                return;
            auto const &here = r->mem[(size_t)r->walkPiece], &then = r->mem[(size_t)r->walkPiece + 1];
            if (here.from + r->walkAt != then.from)
                r->place = -1;
            r->walkPiece++;
            r->walkAt = 0;
            continue;
        }
        r->walkAt = c.at + c.size;
        r->chunks.push_back(c);
        int const k = (int)r->chunks.size() - 1;
        uint32_t const place = (uint32_t)(c.at - NNB_DEMO_CHUNK) + (r->f ? 0 : r->mem[(size_t)piece].from);
        if (NNB_DemoIs(c.type, "HEAD"))
        {
            if (!NNB_DemoGet(r, k, b))
                r->wrong = "it is damaged";
            else if (r->head.empty())
                r->head.assign(b.begin(), b.end());
        }
        else if (r->head.empty())
            r->wrong = "it is damaged";
        else if (NNB_DemoIs(c.type, "FILE"))
        {
            if (!NNB_DemoGet(r, k, b) || b.size() < 24)
                continue;
            nnb_demofile_t e;
            e.flags = b[0];
            e.size = NNB_StateGet32(&b[1]);
            memcpy(e.md5, &b[5], 16);
            e.order = (int)NNB_StateGet16(&b[21]);
            e.name = NNB_DemoSafeName(std::string(b.begin() + 23, b.end()).c_str());
            bool known = false;
            for (auto const &o : r->files)
                known |= o.order == e.order && o.name == e.name;
            if (!known)
                r->files.push_back(e);
        }
        else if (NNB_DemoIs(c.type, "FDAT"))
            r->pieces.push_back(k);
        else if (NNB_DemoIs(c.type, "PLAY"))
            r->rosters.push_back(k);
        else if (NNB_DemoIs(c.type, "MAPS"))
        {
            if (!NNB_DemoGet(r, k, b))
                continue;
            std::string const t(b.begin(), b.end());
            size_t const cut = t.find('\0');
            nnb_demolevel_t l;
            l.tick = c.tick;
            l.file = t.substr(0, cut);
            l.title = cut == std::string::npos ? std::string() : t.substr(cut + 1, t.find('\0', cut + 1) - cut - 1);
            if (r->levels.empty() || r->levels.back().file != l.file || r->levels.back().title != l.title)
                r->levels.push_back(l);
        }
        else if (NNB_DemoIs(c.type, "STAT"))
        {
            int const number = r->place;
            if (number >= 0)
            {
                // (One without an INDX is the difference from the one before.)
                if (!r->placeAt && (int)r->places.size() <= number)
                    r->places.push_back({ c.tick, place, number ? number - 1 : 0 });
                r->place++;
            }
            r->placeAt = 0;
            uint8_t s[NNB_DEMOSTATE_HEAD];
            if (c.size < sizeof(s) || !NNB_DemoBytes(r, piece, c.at, s, sizeof(s)))
                continue;
            int base = (int)r->states.size();
            if (!(s[0] & NNB_DEMOSTATE_WHOLE))
            {
                int32_t const from = (int32_t)NNB_StateGet32(s + 9);
                while (--base >= 0 && r->states[(size_t)base].tick > from) { }
                if (base < 0 || r->states[(size_t)base].tick != from)
                    continue;   // (what it is a difference from is not here)
            }
            r->states.push_back({ c.tick, k, base, s[0] });
        }
        else if (NNB_DemoIs(c.type, "TICK"))
        {
            uint8_t n[2];
            if (c.size < NNB_DEMOTICK_HEAD || !NNB_DemoBytes(r, piece, c.at, n, 2))
                continue;
            r->blocks.push_back({ c.tick, (int32_t)NNB_StateGet16(n), k });
            r->ticks = c.tick + r->blocks.back().count;
            if (r->runs.empty() || r->runs.back().to != c.tick)
                r->runs.push_back({ c.tick, c.tick });
            r->runs.back().to = r->ticks;
        }
        else if (NNB_DemoIs(c.type, "INDX"))
        {
            int const last = NNB_DemoGet(r, k, b) ? NNB_DemoGetIndex(b.data(), b.size(), r->places, r->late) : -1;
            if (last >= 0)
            {
                r->place = last;
                r->placeAt = place;
            }
        }
        else if (NNB_DemoIs(c.type, "DONE"))
        {
            r->ended = true;
            if (NNB_DemoGet(r, k, b) && b.size() >= NNB_DEMODONE_SIZE)
                r->goesOn = (int)NNB_StateGet32(&b[4]);
        }
    }
}

// All of what is in memory from the beginning, after a change other than that
// something was added to its end.
static inline void NNB_DemoWalkAgain(nnb_demoread_t *r)
{
    nnb_demoread_t again;
    again.path = r->path;
    again.mem.swap(r->mem);
    again.places.swap(r->places);
    again.late.swap(r->late);
    *r = std::move(again);
    NNB_DemoWalk(r);
}

// A piece of a demo that came, into its place. True: it belongs before others
// that were here, and the index was made again.
static inline bool NNB_DemoAddPiece(nnb_demoread_t *r, uint32_t from, nnb_bytes &data)
{
    size_t at = r->mem.size();
    while (at && r->mem[at - 1].from > from)
        at--;
    bool const before = at < r->mem.size();
    r->mem.insert(r->mem.begin() + (ptrdiff_t)at, nnb_demopiece_t());
    r->mem[at].from = from;
    r->mem[at].data.swap(data);
    if (before)
        NNB_DemoWalkAgain(r);
    else
        NNB_DemoWalk(r);
    return before;
}

// Whether the moment <tick> can be gone to with what is here.
static inline bool NNB_DemoHas(const nnb_demoread_t *r, int32_t tick)
{
    for (auto const &run : r->runs)
        if (tick >= run.from && tick <= run.to)
            return true;
    return false;
}

// Opens a demo and walks it. NULL, or what is wrong with it.
static inline const char *NNB_DemoOpen(nnb_demoread_t *r, const char *path)
{
    initcrc32table();
    NNB_DemoClose(r);
    r->f = fopen(path, "rb");
    if (!r->f)
        return "it could not be opened";
    r->path = path;
    NNB_DemoWalk(r);
    if (!r->wrong && r->head.empty())
        r->wrong = "it is damaged";
    const char *const wrong = r->wrong;
    if (wrong)
        NNB_DemoClose(r);
    return wrong;
}

// Writes one of the demo's files to <path>. False if it is not in the demo, or
// did not come out with its MD5.
static inline bool NNB_DemoExtract(nnb_demoread_t *r, const nnb_demofile_t &e, const char *path)
{
    if (!(e.flags & NNB_DEMOFILE_INSIDE))
        return false;
    std::string const temp = std::string(path) + ".tmp";
    FILE *const f = fopen(temp.c_str(), "wb");
    if (!f)
        return false;
    nnb_md5_t m;
    NNB_Md5Begin(&m);
    uint32_t at = 0;
    bool ok = true;
    nnb_bytes b, raw;
    for (int const k : r->pieces)
    {
        if (!ok || at >= e.size)
            break;
        uint8_t h[24];
        auto const &c = r->chunks[(size_t)k];
        if (!NNB_DemoBytes(r, c.piece, c.at, h, sizeof(h)) || memcmp(h, e.md5, 16))
            continue;
        if (NNB_StateGet32(h + 16) != at)
            continue;   // (the same file twice)
        uint32_t const n = NNB_StateGet32(h + 20);
        raw.resize(n);
        ok = n && n <= NNB_DEMOFILE_PIECE && NNB_DemoGet(r, k, b) && NNB_DemoUnLz(b.data() + 24, b.size() - 24, raw.data(), n)
             && fwrite(raw.data(), 1, n, f) == n;
        NNB_Md5Add(&m, raw.data(), n);
        at += n;
    }
    ok = !fclose(f) && ok && at == e.size;
    uint8_t md5[16];
    NNB_Md5End(&m, md5);
    ok = ok && !memcmp(md5, e.md5, 16);
    if (ok)
    {
        remove(path);
        ok = !rename(temp.c_str(), path);
    }
    if (!ok)
        remove(temp.c_str());
    return ok;
}

// The maps and mods a demo carries, unpacked to <folder> (made if need be, with
// the folders in their names). What is there already and is the same stays.
// Returns how many could not be.
static inline int NNB_DemoUnpack(nnb_demoread_t *r, const char *folder)
{
    int failed = 0;
    for (const char *p = folder; *p; p++)
        if ((*p == '/' || *p == '\\') && p != folder)
            buildvfs_mkdir(std::string(folder, (size_t)(p - folder)).c_str(), 0755);
    buildvfs_mkdir(folder, 0755);
    for (auto const &e : r->files)
    {
        if (!(e.flags & NNB_DEMOFILE_INSIDE))
            continue;
        std::string const path = std::string(folder) + "/" + e.name;
        for (size_t i = strlen(folder) + 1; i < path.size(); i++)
            if (path[i] == '/')
                buildvfs_mkdir(path.substr(0, i).c_str(), 0755);
        uint32_t size;
        uint8_t md5[16];
        if (NNB_DemoIdentify(path.c_str(), &size, md5) && size == e.size && !memcmp(md5, e.md5, 16))
            continue;
        failed += !NNB_DemoExtract(r, e, path.c_str());
    }
    return failed;
}

// A folder of its own for the maps and mods of a demo: the same one for demos
// that carry the same files.
static inline std::string NNB_DemoFolder(const nnb_demoread_t *r)
{
    nnb_md5_t m;
    NNB_Md5Begin(&m);
    for (auto const &e : r->files)
        if (e.flags & NNB_DEMOFILE_INSIDE)
        {
            NNB_Md5Add(&m, e.md5, 16);
            NNB_Md5Add(&m, e.name.c_str(), e.name.size() + 1);
        }
    uint8_t md5[16];
    NNB_Md5End(&m, md5);
    return "demofiles/" + NNB_Md5Text(md5).substr(0, 12);
}

#endif // nnbdemofile_h_
