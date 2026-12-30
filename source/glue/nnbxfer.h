// Sending a file from the host to a player: one protocol and one implementation
// for every game (Duke Nukem 3D / Ion Fury in netcontent.cpp, the others through
// netshared.h's NNB_SendFile / NNB_RecvFile*).
//
// Three messages, each led by the game's own packet-type byte:
//   offer  [type][id 4][kind 1][size 4][crc 4][index 1][total 1][bundle crc 4][bundle size 4][name]
//   chunk  [type][id 4][offset 4][up to NNB_XFER_CHUNK bytes]
//   reply  [type][id 4][NNB_XFER_NEED | HAVE | SAVED | REJECTED]
// A joiner checks its local files, then NukemNet. Only NEED requests bytes
// from the game server. In the four formerly push-only games the new channel
// for replies is negotiated at connect. Legacy peers still use a pushed file.
// Never publish a temporary file until its size and CRC-32 both check out.
//
// Header-only. The game includes its engine headers (build.h, cache1d) first.
#pragma once
#ifndef nnbxfer_h_
#define nnbxfer_h_

#include "compat.h"
#include "nnbscriptpath.h"
#include "crc32.h"
#include "vfs.h"
#ifdef __EMSCRIPTEN__
# include "nnbwebjoin.h"
#endif
#ifndef _WIN32
# include <unistd.h>
#endif

enum
{
    NNB_XFER_OFFER_HEAD = 24,     // the offer before its name
    NNB_XFER_NAME_MAX   = 200,
    NNB_XFER_CHUNK_HEAD = 9,
    NNB_XFER_CHUNK      = 1024,   // bytes of the file in one chunk
};

enum { NNB_XFER_NEED, NNB_XFER_HAVE, NNB_XFER_SAVED, NNB_XFER_REJECTED };
enum { NNB_XFER_ASK = 0x80 }; // offer.kind in the four games using netshared.h

typedef struct
{
    uint32_t id;
    uint8_t  kind;                // the game's own (Duke: pack, user map, loose file)
    int32_t  size;
    uint32_t crc;
    uint8_t  index, total;        // file <index> of <total> the host sends now
    uint32_t bundleCrc;           // Duke: map bundle. Blood: map data before its CRC footer.
    int32_t  bundleSize;
    char     name[NNB_XFER_NAME_MAX + 1];
} nnb_xferoffer_t;

static inline int NNB_XferPackOffer(uint8_t type, const nnb_xferoffer_t *o, uint8_t *out)
{
    int const namelen = (int)min<size_t>(Bstrlen(o->name), NNB_XFER_NAME_MAX);
    out[0] = type;
    B_BUF32(out + 1, o->id);
    out[5] = o->kind;
    B_BUF32(out + 6, (uint32_t)o->size);
    B_BUF32(out + 10, o->crc);
    out[14] = o->index;
    out[15] = o->total;
    B_BUF32(out + 16, o->bundleCrc);
    B_BUF32(out + 20, (uint32_t)o->bundleSize);
    Bmemcpy(out + NNB_XFER_OFFER_HEAD, o->name, namelen);
    return NNB_XFER_OFFER_HEAD + namelen;
}

static inline bool NNB_XferParseOffer(const uint8_t *pkt, int len, nnb_xferoffer_t *o)
{
    if (len <= NNB_XFER_OFFER_HEAD || len > NNB_XFER_OFFER_HEAD + NNB_XFER_NAME_MAX)
        return false;
    o->id = B_UNBUF32(pkt + 1);
    o->kind = pkt[5];
    o->size = (int32_t)B_UNBUF32(pkt + 6);
    o->crc = B_UNBUF32(pkt + 10);
    o->index = pkt[14];
    o->total = pkt[15];
    o->bundleCrc = B_UNBUF32(pkt + 16);
    o->bundleSize = (int32_t)B_UNBUF32(pkt + 20);
    Bmemcpy(o->name, pkt + NNB_XFER_OFFER_HEAD, len - NNB_XFER_OFFER_HEAD);
    o->name[len - NNB_XFER_OFFER_HEAD] = 0;
    return o->size > 0 && o->index > 0 && o->index <= o->total &&
           Bstrlen(o->name) == (size_t)(len - NNB_XFER_OFFER_HEAD);
}

// The chunk's head; the bytes of the file follow it in the same packet.
static inline int NNB_XferPackChunkHead(uint8_t type, uint32_t id, uint32_t offset, uint8_t *out)
{
    out[0] = type;
    B_BUF32(out + 1, id);
    B_BUF32(out + 5, offset);
    return NNB_XFER_CHUNK_HEAD;
}

static inline bool NNB_XferParseChunk(const uint8_t *pkt, int len, uint32_t *id, uint32_t *offset,
                                      const uint8_t **data, int *bytes)
{
    if (len <= NNB_XFER_CHUNK_HEAD || len > NNB_XFER_CHUNK_HEAD + NNB_XFER_CHUNK)
        return false;
    *id = B_UNBUF32(pkt + 1);
    *offset = B_UNBUF32(pkt + 5);
    *data = pkt + NNB_XFER_CHUNK_HEAD;
    *bytes = len - NNB_XFER_CHUNK_HEAD;
    return true;
}

static inline int NNB_XferPackReply(uint8_t type, uint32_t id, uint8_t reply, uint8_t *out)
{
    out[0] = type;
    B_BUF32(out + 1, id);
    out[5] = reply;
    return 6;
}

static inline const char *NNB_XferBaseName(const char *path)
{
    const char *base = path;
    for (const char *p = path; *p; ++p)
        if (*p == '/' || *p == '\\')
            base = p + 1;
    return base;
}

// A name a player may write: no folders, nothing hidden, no special characters.
static inline bool NNB_XferValidName(const char *name)
{
    // Scripts belong to local mods or the host's administration. Archives
    // are mounted as game data and are never searched by the JS loader.
    if (nnbjs::isSource(name)) return false;
    size_t const len = Bstrlen(name);
    if (len == 0 || len > NNB_XFER_NAME_MAX || name[0] == '.' || name[len - 1] == '.' ||
        name[len - 1] == ' ' || Bstrstr(name, ".."))
        return false;
    for (const unsigned char *c = (const unsigned char *)name; *c; ++c)
        if (*c < 32 || *c == 127 || strchr("/\\:*?\"<>|", *c))
            return false;
    return true;
}

// Opens a file of the file system (not one inside a group file).
static inline buildvfs_kfd NNB_XferOpen(const char *path)
{
    int const previousMode = pathsearchmode;
    pathsearchmode = 1;
    buildvfs_kfd const handle = kopen4loadfrommod(path, 0);
    pathsearchmode = previousMode;
    return handle;
}

// Size and CRC-32 of an open file; leaves it at its start.
static inline bool NNB_XferIdentify(buildvfs_kfd handle, int32_t *size, uint32_t *crc, uint32_t *mapCrc = nullptr)
{
    auto const length = kfilelength(handle);
    if (length <= 0 || length > INT32_MAX || (mapCrc && length <= 4))
        return false;
    *size = (int32_t)length;
    *crc = 0;
    char block[16384];
    for (int32_t remaining = *size; remaining > 0;)
    {
        int const count = min<int32_t>(remaining, (int32_t)sizeof(block));
        if (kread(handle, block, count) != count)
            return false;
        if (mapCrc && remaining >= 4 && remaining - count < 4)
            *mapCrc = Bcrc32(block, remaining - 4, *crc);
        *crc = Bcrc32(block, count, *crc);
        remaining -= count;
    }
    return klseek(handle, 0, BSEEK_SET) == 0;
}

static inline bool NNB_XferMatches(const char *path, int32_t size, uint32_t crc, uint32_t const *mapCrc = nullptr)
{
    buildvfs_kfd const handle = NNB_XferOpen(path);
    if (handle == buildvfs_kfd_invalid)
        return false;
    int32_t haveSize;
    uint32_t haveCrc, haveMapCrc;
    bool const match = kfilelength(handle) == size &&
                       NNB_XferIdentify(handle, &haveSize, &haveCrc, mapCrc ? &haveMapCrc : nullptr) &&
                       haveCrc == crc && (!mapCrc || *mapCrc == haveMapCrc);
    kclose(handle);
    return match;
}

// Puts a finished temporary file in its place, over an older one.
static inline bool NNB_XferPublish(const char *temp, const char *path)
{
    if (rename(temp, path) == 0)
        return true;
#ifdef _WIN32
    return MoveFileExA(temp, path, MOVEFILE_REPLACE_EXISTING) != 0;
#else
    return false;
#endif
}

// A temporary name next to <path> (so publishing it is one rename).
static inline void NNB_XferTempName(const char *path, char *out, size_t size)
{
    static unsigned serial;
#ifdef _WIN32
    unsigned long const pid = (unsigned long)GetCurrentProcessId();
#else
    unsigned long const pid = (unsigned long)getpid();
#endif
    char const *base = NNB_XferBaseName(path);
    Bsnprintf(out, size, "%.*s.%lu-%u.part", (int)(base - path), path, pid, ++serial);
}

// The file a player is receiving. Keep rendering outside the packet
// handler, including when a server pushes the next map during play.
using nnb_xferreport_t = void (*)(char const *, int32_t, int32_t, uint32_t);
typedef struct
{
    uint32_t      id;          // 0: none
    int32_t       size, offset;
    uint32_t      want, crc, started;
    // The compressed bytes actually being downloaded, separate from the
    // uncompressed size and checksum required by the server.
    bool          catalogue, checkMap;
    uint32_t      mapCrc;
    int32_t       received, archiveSize;
    buildvfs_FILE stream;
    nnb_xferreport_t report;
    char          path[BMAX_PATH], temp[BMAX_PATH];
} nnb_xferin_t;

static inline void NNB_XferTitle(nnb_xferin_t const *in, char *out, size_t capacity)
{
    char const *source = !in->catalogue ? "Game server" : in->archiveSize ? "NukemNet" : "Checking NukemNet";
    char const *name = NNB_XferBaseName(in->path);
    int const room = int(capacity) - int(Bstrlen(source)) - 4;
    int const len = (int)Bstrlen(name);
    // Keep the extension and the part that often identifies a revision.
    if (room >= 12 && len > room)
        Bsnprintf(out, capacity, "%s - %.*s...%s", source, room - 10, name, name + len - 7);
    else
        Bsnprintf(out, capacity, "%s - %.*s", source, max(0, room), name);
}

static inline int NNB_XferPercent(nnb_xferin_t const *in)
{
    if (in->catalogue)
        return in->archiveSize ? int(100LL * in->received / in->archiveSize) : 0;
    return in->size ? int(100LL * in->offset / in->size) : 0;
}

// A display string for a live download. Short transfers finish before a
// meaningful bandwidth sample, so only show their byte percentage.
static inline bool NNB_XferProgress(nnb_xferin_t const *in, char *out, size_t capacity, uint32_t now)
{
    if (in->size <= 0 || (!in->stream && in->offset != in->size))
        return false;
    char meter[64] = {};
    int const percent = NNB_XferPercent(in);
    int const done = in->catalogue ? in->received : in->offset;
    int const size = in->catalogue ? in->archiveSize : in->size;
    uint32_t const elapsed = now - in->started;
    if (size && (elapsed < 250 || !done))
        Bsnprintf(meter, sizeof(meter), " %d%%", percent);
    else if (size)
    {
        double const bytesPerSecond = double(done) * 1000 / elapsed;
        unsigned const seconds = unsigned(min(ceil((size - done) / bytesPerSecond), double(UINT32_MAX)));
        bool const slow = bytesPerSecond < 1024;
        Bsnprintf(meter, sizeof(meter), " %d%% %.0f %s/s ETA %us", percent,
                  slow ? bytesPerSecond : bytesPerSecond / 1024, slow ? "B" : "KiB", seconds);
    }
    if (capacity < 32 + Bstrlen(meter))
        Bsnprintf(meter, sizeof(meter), " %d%%", percent);
    size_t const suffix = Bstrlen(meter);
    NNB_XferTitle(in, out, capacity > suffix ? capacity - suffix : capacity);
    if (capacity > suffix)
        Bstrcat(out, meter);
    return true;
}

static inline void NNB_XferReport(nnb_xferin_t *in, bool updateWeb = true)
{
    if (in->report)
    {
        char title[38]; // 37 columns on the in-game meter
        NNB_XferTitle(in, title, sizeof(title));
        in->report(title, in->catalogue ? in->received : in->offset,
                   in->catalogue ? max(1, in->archiveSize) : in->size, in->started);
    }
#ifdef __EMSCRIPTEN__
    if (g_webJoining && updateWeb)
    {
        char status[NNB_XFER_NAME_MAX + 80];
        if (NNB_XferProgress(in, status, sizeof(status), timerGetTicks()))
            nnb_webJoinProgress(NNB_XferPercent(in), status);
    }
#else
    (void)updateWeb;
#endif
}

static inline void NNB_XferInClear(nnb_xferin_t *in)
{
    if (in->report)
        in->report(nullptr, 0, 0, 0);
    if (in->stream)
        buildvfs_fclose(in->stream);
    if (in->temp[0])
        remove(in->temp);
    Bmemset(in, 0, sizeof(*in));
}

// Starts writing the file of <offer> to <path>.
static inline bool NNB_XferInBegin(nnb_xferin_t *in, const nnb_xferoffer_t *offer, const char *path, uint32_t now,
                                   nnb_xferreport_t report = nullptr, bool catalogue = false)
{
    NNB_XferInClear(in);
    Bstrncpyz(in->path, path, sizeof(in->path));
    NNB_XferTempName(path, in->temp, sizeof(in->temp));
    in->stream = buildvfs_fopen_write(in->temp);
    if (!in->stream)
    {
        in->temp[0] = 0;
        return false;
    }
    in->id = offer->id;
    in->size = offer->size;
    in->want = offer->crc;
    in->checkMap = (offer->kind == NNB_XFER_ASK || !offer->kind) &&
                   offer->size > 4 && offer->bundleSize == offer->size - 4;
    in->mapCrc = offer->bundleCrc;
    in->started = now;
    in->report = report;
    in->catalogue = catalogue;
    NNB_XferReport(in);
    return true;
}

// Both sources publish through the same checked, atomic write.
static inline int NNB_XferInWrite(nnb_xferin_t *in, uint32_t offset, const uint8_t *data, int bytes)
{
    int32_t const remaining = in->size - in->offset;
    if (!in->stream || offset != (uint32_t)in->offset || bytes <= 0 || bytes > remaining ||
        (in->checkMap && remaining >= 4 && remaining - bytes < 4 &&
         Bcrc32(data, remaining - 4, in->crc) != in->mapCrc) ||
        buildvfs_fwrite(data, 1, bytes, in->stream) != (size_t)bytes)
    {
        NNB_XferInClear(in);
        return -1;
    }
    in->offset += bytes;
    if (in->offset < in->size)
        NNB_XferReport(in, in->offset == bytes || 100LL * in->offset / in->size != 100LL * (in->offset - bytes) / in->size);
    in->crc = Bcrc32(data, bytes, in->crc);
    if (in->offset < in->size)
        return 0;

    bool const closed = buildvfs_fclose(in->stream) == 0;
    in->stream = nullptr;
    bool const saved = closed && in->crc == in->want && NNB_XferPublish(in->temp, in->path);
    if (saved)
    {
        in->temp[0] = 0;   // nothing to remove
        NNB_XferReport(in);
        in->report = nullptr;
    }
    int const result = saved ? 1 : -1;
    char path[BMAX_PATH];
    Bstrncpyz(path, in->path, sizeof(path));
    NNB_XferInClear(in);
    Bstrncpyz(in->path, path, sizeof(in->path));   // for the caller to name
    return result;
}

// One chunk. 0: more to come; 1: the whole file is here, checked and in its
// place (in->path); -1: it went wrong (the file is dropped); -2: not for the
// file being received (a pushed file the player had: let it go by).
static inline int NNB_XferInChunk(nnb_xferin_t *in, const uint8_t *pkt, int len)
{
    uint32_t id, offset;
    const uint8_t *data;
    int bytes;
    if (!NNB_XferParseChunk(pkt, len, &id, &offset, &data, &bytes) || !in->stream || in->catalogue || id != in->id)
        return -2;
    return NNB_XferInWrite(in, offset, data, bytes);
}

#endif
