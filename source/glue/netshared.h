#pragma once
//
// NNBuild shared netcode glue for the non-Duke games (Shadow Warrior, Blood,
// Redneck Rampage) linked into the unified binary.
//
// The masterserver-client + file-transfer support was originally copy-pasted into
// each game's netcode; this header is the single source of truth for the pieces
// that were identical everywhere:
//   - the weak Masterserver_* client API (Duke's masterserver.cpp provides the
//     strong implementation; declared weak so a standalone game build links with
//     them null and guards every call),
//   - the msserver_t record returned by Masterserver_QueryList (layout must match
//     masterserver.h exactly),
//   - the FNV-1a file CRC and little-endian byte pack/unpack helpers (must match
//     Duke's), and
//   - the host->joiner file-transfer wire constants.
//
// Everything here is header-only (weak decls + static inline), so it adds no new
// linker symbols and each game keeps its own thin transport glue.
//
#include "compat.h"
#include "nnbdefaults.h"   // NNB_DEFAULT_MASTERSERVER, the public lobby

#ifdef __GNUC__
# define MS_WEAK __attribute__((weak))
#else
# define MS_WEAK
#endif

// Duke's game-agnostic masterserver API (masterserver.cpp). Weak: binds to Duke's
// implementation in the combined binary, stays null in a standalone game build.
extern "C" {
    void    Masterserver_SetAdvertise(const char *addr) MS_WEAK;
    int32_t Masterserver_IsAdvertising(void) MS_WEAK;
    void    Masterserver_AdvertisePulse(const char *name, int32_t gameport, int32_t players, int32_t maxplayers, const char *map) MS_WEAK;
    void    Masterserver_AdvertiseStop(void) MS_WEAK;
    void    Masterserver_SetPunchFn(void (*fn)(const char *)) MS_WEAK;
    void    Masterserver_HostPump(void) MS_WEAK;
    int32_t Masterserver_QueryList(const char *masterAddr, void *out, int32_t maxout, int32_t timeoutMs) MS_WEAK;
    void    Masterserver_SetGame(const char *game) MS_WEAK;
    void    Masterserver_QueryListBegin(const char *masterAddr) MS_WEAK;
    int32_t Masterserver_QueryListPoll(void *out, int32_t maxout, int32_t *count) MS_WEAK;
    int32_t Masterserver_JoinBegin(const void *server, const char *masterAddr, int32_t localPort, int32_t preferIPv6) MS_WEAK;
    int32_t Masterserver_JoinPoll(void *status) MS_WEAK;
    void    Masterserver_JoinCancel(void) MS_WEAK;
    int32_t Masterserver_MakePunchReq(const char *masterAddr, const char *targetAddr,
                                      char *outMasterEp, int32_t outcap, void *buf, int32_t cap) MS_WEAK;
    void    Masterserver_SetInfo(const char *key, const char *value) MS_WEAK;
    const char *Masterserver_Info(const void *server, const char *key, char *out, int32_t outsize) MS_WEAK;
}

// One advertised server from Masterserver_QueryList. MUST match masterserver.h's
// msserver_t layout byte-for-byte (the Duke side memcpys into an array of these).
struct nnb_msserver_t
{
    char    addr[128];
    char    addr6[128];
    char    name[32];
    char    map[48];
    int32_t players, maxplayers;
    char    game[24];
    char    info[480];   // "key=value" lines: what the match says about itself (masterserver.h)
};

// The progress of reaching a listed server (Masterserver_JoinPoll). MUST match
// masterserver.h's msjoin_t and MSJOIN_* byte-for-byte; see there for the meaning.
enum { NNB_JOIN_IDLE = 0, NNB_JOIN_TRYING, NNB_JOIN_CONNECTED, NNB_JOIN_FAILED, NNB_JOIN_FULL };
struct nnb_msjoin_t
{
    int32_t state;
    int32_t have4, have6;
    int32_t ok4, ok6;
    int32_t ms4, ms6;
    int32_t elapsedMs;
    int32_t graceLeftMs;
    int32_t lobbyRequests;
    char    addr4[128], addr6[128];
    char    chosen[128];
};

// The UDP port a player's game uses after joining from a server list; the list
// screen asks the server from the same port first. Matches Duke's NET_JOIN_PORT.
#define NNB_JOIN_PORT 23530

// FNV-1a over the file bytes; must match Duke's masterserver/file-transfer CRC.
static inline uint32_t NNB_FileCrc(const char *data, int len)
{
    uint32_t h = 2166136261u;
    for (int i = 0; i < len; i++) h = (h ^ (uint8_t)data[i]) * 16777619u;
    return h;
}
static inline void     NNB_put32(char *p, uint32_t v) { p[0]=(char)v; p[1]=(char)(v>>8); p[2]=(char)(v>>16); p[3]=(char)(v>>24); }
static inline void     NNB_put16(char *p, uint16_t v) { p[0]=(char)v; p[1]=(char)(v>>8); }
static inline uint32_t NNB_get32(const uint8_t *p) { return p[0]|(p[1]<<8)|(p[2]<<16)|((uint32_t)p[3]<<24); }
static inline uint16_t NNB_get16(const uint8_t *p) { return (uint16_t)(p[0]|(p[1]<<8)); }

// Host->joiner file-transfer wire protocol: a HEADER packet (size, crc, chunk
// count, name, file index/total) followed by CHUNK packets of up to CHUNK_SIZE.
#define NNB_FILE_HEADER      240
#define NNB_FILE_CHUNK       241
#define NNB_FILE_CHUNK_SIZE  1024
#define NNB_MAX_NETFILES     8

// Receiver state for one incoming file. The transport (enet for Blood/RR, mmulti
// for SW) only decides how bytes arrive; reassembly, CRC check, safe write and
// group-mount are identical, so they live here.
struct nnb_filerecv_t
{
    char    *buf;                                    // reassembly buffer (owned; freed when done/reset)
    int      chunkTotal, chunksGot, lastLen;
    uint32_t crc;
    char     name[64];
};

// NOTE: the three functions below call engine services (kopen4loadfrommod, buildvfs_*,
// initgroupfile, LOG_F, Xmalloc, ...), so include this header AFTER the engine/game
// headers that declare them (it is, in every game's netcode TU).

// --- masterserver client helpers (identical logic across the games) -----------

// Tell the lobby code which game this is ("sw", "blood", "rr", ...). One lobby
// serves every game: matches are reported with this name, and Masterserver_QueryList
// returns only matches that carry the same one. Call it before reporting or asking.
static inline void NNB_SetLobbyGame(const char *game)
{
    if (Masterserver_SetGame) Masterserver_SetGame(game);
}
static inline void NNB_AdvertiseStopAtExit(void) { if (Masterserver_AdvertiseStop) Masterserver_AdvertiseStop(); }

// What this match says about itself in the lobby's list, one fact at a time:
// the keys and their meaning are in masterserver.h (Masterserver_SetInfo). Every
// game reports the same keys so that one list can show them all.
static inline void NNB_SetInfo(const char *key, const char *value)
{
    if (Masterserver_SetInfo) Masterserver_SetInfo(key, value);
}
static inline void NNB_SetInfoInt(const char *key, int value)
{
    char text[16];
    Bsnprintf(text, sizeof(text), "%d", value);
    NNB_SetInfo(key, text);
}
// One fact out of a listed match's info, "" when it does not say. Returns out.
static inline const char *NNB_Info(const nnb_msserver_t *server, const char *key, char *out, int32_t outsize)
{
    if (outsize > 0) out[0] = 0;
    if (Masterserver_Info) Masterserver_Info(server, key, out, outsize);
    return out;
}

// -advertise <masteraddr>: register this listen server with a masterserver, and
// arrange to withdraw it at exit. No-op if Duke's masterserver isn't linked in.
static inline void NNB_SetAdvertise(const char *addr)
{
    if (!Masterserver_SetAdvertise) return;
    Masterserver_SetAdvertise(addr);
    static int reg = 0;
    if (!reg) { atexit(NNB_AdvertiseStopAtExit); reg = 1; }
}

// -lobbylist <masteraddr>: query a masterserver and log its advertised servers.
// <tag> names the game for the log lines. Returns the server count (-1 if unsupported).
static inline int NNB_QueryLobby(const char *masterAddr, const char *tag)
{
    if (!Masterserver_QueryList) { LOG_F(WARNING, "%s lobby query unavailable", tag); return -1; }
    nnb_msserver_t list[16];
    int32_t const n = Masterserver_QueryList(masterAddr, list, 16, 1500);
    LOG_F(INFO, "%s lobby: %d server(s) at %s", tag, (int)n, masterAddr);
    for (int i = 0; i < n; i++)
        LOG_F(INFO, "  [%d] %s  \"%s\"  map=%s  %d/%d",
              i, list[i].addr[0] ? list[i].addr : list[i].addr6, list[i].name, list[i].map, list[i].players, list[i].maxplayers);
    return n;
}

// Host advertise heartbeat: pulse this listen server to the masterserver. The game
// supplies isServer + its name/port/player-count/map; the guards are shared.
static inline void NNB_HostAdvertisePulse(int isServer, const char *name, int port, int players, int maxplayers, const char *map)
{
    if (!Masterserver_IsAdvertising || !Masterserver_IsAdvertising()) return;
    if (!isServer) return;  // only the listen host advertises
    // What every game says the same way: which program hosts the match, and
    // which kind of program it is. The game adds its own facts with
    // NNB_SetInfo before calling this (edition, mode, monsters, map type, ...).
    NNB_SetInfo("port", NNB_SOURCE_PORT);
    NNB_SetInfo("portver", NNB_VERSION);
    NNB_SetInfo("bits", sizeof(void *) == 8 ? "64" : "32");
    if (Masterserver_AdvertisePulse) Masterserver_AdvertisePulse(name, port, players, maxplayers, map);
}

// Query a masterserver and hand back the first advertised server's endpoint ("ip:port",
// v4 preferred) and name. Backs -joinlobby for every game (each connects its own way).
static inline int NNB_QueryFirstServer(const char *masterAddr, char *outEp, int epCap, char *outName, int nameCap)
{
    if (!Masterserver_QueryList) { LOG_F(WARNING, "joinlobby: no masterserver support"); return 0; }
    nnb_msserver_t list[16];
    int32_t const n = Masterserver_QueryList(masterAddr, list, 16, 1500);
    if (n <= 0) { LOG_F(WARNING, "joinlobby: no servers advertised at %s", masterAddr); return 0; }
    const char *ep = list[0].addr[0] ? list[0].addr : list[0].addr6;
    Bstrncpyz(outEp, ep, epCap);
    if (outName) Bstrncpyz(outName, list[0].name, nameCap);
    return 1;
}

// Host-side file sender. Builds the HEADER + CHUNK packets and hands each to <send>
// (the game's transport: enet for Blood/RR, mmulti for SW). hdrType/chunkType are the
// leading packet-type bytes (NNB_FILE_HEADER/CHUNK for the enet games; SW passes its
// own mmulti packet types). <ctx> is passed through to the callback (a peer, a slot).
typedef void (*nnb_sendfn)(void *ctx, const void *buf, int len);
static inline void NNB_SendFile(nnb_sendfn send, void *ctx, const char *name,
                               int fileIndex, int fileTotal, uint8_t hdrType, uint8_t chunkType,
                               const char *tag)
{
    int fil = kopen4loadfrommod(name, 0);
    if (fil == -1) { LOG_F(WARNING, "%s: can't open %s to send", tag, name); return; }
    int const size = kfilelength(fil);
    char *data = (char *)Xmalloc(size + 1);
    kread(fil, data, size); kclose(fil);
    uint32_t const crc = NNB_FileCrc(data, size);
    int const total = (size + NNB_FILE_CHUNK_SIZE - 1) / NNB_FILE_CHUNK_SIZE;
    LOG_F(INFO, "%s: sending %s (%d bytes, %d chunks) to joiner(s)", tag, name, size, total);

    char hdr[80]; int hl = 0;
    hdr[hl++] = (char)hdrType;
    NNB_put32(&hdr[hl], (uint32_t)size); hl += 4;
    NNB_put32(&hdr[hl], crc); hl += 4;
    NNB_put16(&hdr[hl], (uint16_t)total); hl += 2;
    int const namelen = min((int)Bstrlen(name), 63);
    hdr[hl++] = (char)namelen;
    Bmemcpy(&hdr[hl], name, namelen); hl += namelen;
    hdr[hl++] = (char)clamp(fileIndex, 1, 255);
    hdr[hl++] = (char)clamp(fileTotal, 1, 255);
    send(ctx, hdr, hl);

    char chunk[NNB_FILE_CHUNK_SIZE + 8];
    for (int seq = 0; seq < total; seq++)
    {
        int const len = min(NNB_FILE_CHUNK_SIZE, size - seq * NNB_FILE_CHUNK_SIZE);
        chunk[0] = (char)chunkType;
        NNB_put16(&chunk[1], (uint16_t)seq);
        NNB_put16(&chunk[3], (uint16_t)total);
        NNB_put16(&chunk[5], (uint16_t)len);
        Bmemcpy(&chunk[7], &data[seq * NNB_FILE_CHUNK_SIZE], len);
        send(ctx, chunk, len + 7);
    }
    Xfree(data);
}

// Do we already have <name> at this size+crc? Searches mounted groups + the cwd.
static inline int NNB_HaveFile(const char *name, int size, uint32_t crc)
{
    int fil = kopen4loadfrommod(name, 0);
    if (fil == -1) return 0;
    int const len = kfilelength(fil);
    if (len != size) { kclose(fil); return 0; }
    char *tmp = (char *)Xmalloc(len + 1);
    kread(fil, tmp, len); kclose(fil);
    uint32_t const have = NNB_FileCrc(tmp, len);
    Xfree(tmp);
    return have == crc;
}

// Host->joiner file receiver (transport-independent). <tag> names the game for logs.
static inline void NNB_RecvFileHeader(nnb_filerecv_t *r, const uint8_t *pkt, const char *tag)
{
    int j = 1;
    int const size = (int)NNB_get32(&pkt[j]); j += 4;
    r->crc = NNB_get32(&pkt[j]); j += 4;
    r->chunkTotal = NNB_get16(&pkt[j]); j += 2;
    int const namelen = pkt[j++];
    Bmemcpy(r->name, &pkt[j], min(namelen, 63)); r->name[min(namelen, 63)] = 0; j += namelen;
    int const fileIndex = pkt[j++], fileTotal = pkt[j++];
    char ofY[24] = ""; if (fileTotal > 1) Bsnprintf(ofY, sizeof(ofY), " (file %d of %d)", fileIndex, fileTotal);
    DO_FREE_AND_NULL(r->buf); r->chunksGot = 0;
    if (NNB_HaveFile(r->name, size, r->crc)) { LOG_F(INFO, "%s: already have %s%s, skipping", tag, r->name, ofY); return; }
    if (r->chunkTotal > 0) r->buf = (char *)Xmalloc(r->chunkTotal * NNB_FILE_CHUNK_SIZE);
    LOG_F(INFO, "%s: receiving %s (%d bytes) from host%s", tag, r->name, size, ofY);
}

static inline void NNB_RecvFileChunk(nnb_filerecv_t *r, const uint8_t *pkt, const char *tag)
{
    if (!r->buf) return;
    int const seq = NNB_get16(&pkt[1]), total = NNB_get16(&pkt[3]), len = NNB_get16(&pkt[5]);
    if (total != r->chunkTotal || (unsigned)seq >= (unsigned)total || (unsigned)len > NNB_FILE_CHUNK_SIZE) return;
    Bmemcpy(&r->buf[seq * NNB_FILE_CHUNK_SIZE], &pkt[7], len);
    r->chunksGot++;
    if (seq == total - 1) r->lastLen = len;
    if (r->chunksGot < r->chunkTotal) return;
    int const filesize = (r->chunkTotal - 1) * NNB_FILE_CHUNK_SIZE + r->lastLen;
    if (NNB_FileCrc(r->buf, filesize) != r->crc) { LOG_F(ERROR, "%s: %s CRC mismatch, discarding", tag, r->name); DO_FREE_AND_NULL(r->buf); return; }
    const char *fslash = Bstrrchr(r->name, '/'), *bslash = Bstrrchr(r->name, '\\');
    const char *base = max(fslash, bslash); base = base ? base + 1 : r->name;
    if (base[0] == 0 || Bstrstr(base, "..")) { LOG_F(ERROR, "%s: unsafe recv name '%s'", tag, r->name); DO_FREE_AND_NULL(r->buf); return; }
    buildvfs_FILE fp = buildvfs_fopen_write(base);
    if (fp)
    {
        buildvfs_fwrite(r->buf, 1, filesize, fp); buildvfs_fclose(fp);
        LOG_F(INFO, "%s: wrote %s (%d bytes)", tag, base, filesize);
        const char *ext = Bstrrchr(r->name, '.');
        if (ext && (!Bstrcasecmp(ext, ".grp") || !Bstrcasecmp(ext, ".zip") || !Bstrcasecmp(ext, ".pk3")
                 || !Bstrcasecmp(ext, ".pk4") || !Bstrcasecmp(ext, ".rff")))
            if (initgroupfile(base) != -1) LOG_F(INFO, "%s: mounted %s", tag, base);
        // .map user maps are just written to the working dir; the game opens them by name.
    }
    else LOG_F(ERROR, "%s: couldn't write %s", tag, base);
    DO_FREE_AND_NULL(r->buf);
}
