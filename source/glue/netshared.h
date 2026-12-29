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
#include "nnbendpoint.h"
#include "nnbdefaults.h"   // NNB_DEFAULT_MASTERSERVER, the public lobby
#include "nnblobby.h"      // what a match says about itself in the lobby
#include "timer.h"
#include "nnbloadui.h"
#include "nnbdownload.h"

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
    const char *Masterserver_DescribeMatch(const void *server, int32_t line, char *out, int32_t outsize) MS_WEAK;
    int32_t Masterserver_Ping(const void *server) MS_WEAK;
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

// The files a host offers joiners (--netfile: a mod's group file, a user map),
// in the order given. Every game keeps one of these.
typedef struct
{
    char path[NNB_MAX_NETFILES][BMAX_PATH];
    int  count;
} nnb_netfiles_t;

static inline void NNB_NetFilesAdd(nnb_netfiles_t *l, const char *path)
{
    if (l->count < NNB_MAX_NETFILES)
        Bstrncpyz(l->path[l->count++], path, BMAX_PATH);
}

// Receiver state for one incoming file. The transport (enet for Blood/RR, mmulti
// for SW) only decides how bytes arrive; reassembly, CRC check, safe write and
// group-mount are identical, so they live here.
struct nnb_filerecv_t
{
    nnb_download_t download;
    void (*answer)(uint32_t, uint8_t);    // null for a legacy push
    nnb_xferoffer_t offer;

    // An older host has already queued the chunks. Keep them on the
    // transport until the catalogue resolves, preserving packet order.
    bool holdPush() const { return !answer && download.in.catalogue; }

    void reset()
    {
        download.clear();
        answer = nullptr;
        vfsClearReadPaths();
    }

    struct { char name[NNB_XFER_NAME_MAX + 1]; int32_t size; uint32_t crc; } mounted[NNB_MAX_NETFILES];
    int numMounted;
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

// A menu query is asynchronous so input and drawing continue during lookup.
struct nnb_menubrowser_t
{
    nnb_msserver_t servers[16];
    bool pending;

    void refresh(const char *game, const char *master)
    {
        NNB_SetLobbyGame(game);
        pending = true;
        if (Masterserver_QueryListBegin && Masterserver_QueryListPoll)
            Masterserver_QueryListBegin(master);
    }
    int poll(bool &failed)
    {
        // A missing optional lobby client is an immediate error. Only a
        // running request may leave the menu waiting for the next frame.
        int32_t count = -1;
        if (!pending)
            return -1;
        if (Masterserver_QueryListBegin && Masterserver_QueryListPoll
            && !Masterserver_QueryListPoll(servers, ARRAY_SIZE(servers), &count))
            return -1;
        pending = false;
        failed = count < 0;
        return clamp(count, 0, (int)ARRAY_SIZE(servers));
    }
    const char *entry(int row, bool address) const
    {
        auto const &server = servers[row];
        return address ? (server.addr[0] ? server.addr : server.addr6) : server.name;
    }
};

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
static inline void NNB_HostAdvertisePulse(int isServer, const char *name, int port, int players, int maxplayers,
                                          const char *map, bool hostSpectates)
{
    if (!Masterserver_IsAdvertising || !Masterserver_IsAdvertising()) return;
    if (!isServer) return;  // only the listen host advertises
    // Transport slot zero stays connected to run a dedicated match. Neither
    // the player count nor the number of playable slots includes it.
    players = NNB_PlayableSlots(players, hostSpectates);
    maxplayers = NNB_PlayableSlots(maxplayers, hostSpectates);
    // What every game says the same way: which program hosts the match, and
    // which kind of program it is. The game adds its own facts with
    // NNB_SetInfo before calling this (edition, mode, monsters, map type, ...).
    NNB_SetHostInfo(NNB_SetInfo);   // nnblobby.h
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

// Host-side offers and chunks share the game's ordered lane. A negotiated
// client asks only for the files it could not get locally or from NukemNet.
typedef void (*nnb_sendfn)(void *ctx, const void *buf, int len);

static inline bool NNB_SendChunks(nnb_sendfn send, void *ctx, buildvfs_kfd fil, nnb_xferoffer_t const &offer,
                                  uint8_t chunkType, char const *tag)
{
    LOG_F(INFO, "%s: sending %s (%d bytes) to joiner", tag, offer.name, offer.size);
    uint8_t packet[NNB_XFER_CHUNK_HEAD + NNB_XFER_CHUNK];
    for (int32_t offset = 0; offset < offer.size;)
    {
        int const count = min<int32_t>(NNB_XFER_CHUNK, offer.size - offset);
        int const head = NNB_XferPackChunkHead(chunkType, offer.id, (uint32_t)offset, packet);
        if (kread(fil, packet + head, count) != count)
            return false;
        send(ctx, packet, head + count);
        offset += count;
    }
    return true;
}

// Blood appends its own CRC to the map. A CRC over that combined file is
// the same for every valid map. Carry the game's checksum as well.
static inline bool NNB_BloodMap(char const *game, char const *name)
{
    auto const *ext = Bstrrchr(name, '.');
    return ext && !Bstrcasecmp(ext, ".map") && !Bstrcasecmp(game, "blood");
}

static inline bool NNB_SendFile(nnb_sendfn send, void *ctx, const char *name,
                               int fileIndex, int fileTotal, uint8_t hdrType, uint8_t chunkType,
                               const char *tag, nnb_xferoffer_t *description = nullptr, bool ask = false)
{
    buildvfs_kfd const fil = kopen4loadfrommod(name, 0);
    if (fil == buildvfs_kfd_invalid) { LOG_F(WARNING, "%s: can't open %s to send", tag, name); return false; }

    static uint32_t s_nextId;
    nnb_xferoffer_t offer = {};
    offer.id = ++s_nextId;
    offer.kind = ask ? NNB_XFER_ASK : 0;
    offer.index = (uint8_t)clamp(fileIndex, 1, 255);
    offer.total = (uint8_t)clamp(fileTotal, 1, 255);
    Bstrncpyz(offer.name, NNB_XferBaseName(name), sizeof(offer.name));
    bool const bloodMap = NNB_BloodMap(tag, name);
    if (!NNB_XferValidName(NNB_XferBaseName(name)) ||
        !NNB_XferIdentify(fil, &offer.size, &offer.crc, bloodMap ? &offer.bundleCrc : nullptr))
    {
        LOG_F(WARNING, "%s: can't send %s", tag, name);
        kclose(fil);
        return false;
    }
    if (bloodMap)
        offer.bundleSize = offer.size - 4;
    if (description)
        *description = offer;
    uint8_t packet[NNB_XFER_OFFER_HEAD + NNB_XFER_NAME_MAX];
    send(ctx, packet, NNB_XferPackOffer(hdrType, &offer, packet));
    bool const ok = ask || NNB_SendChunks(send, ctx, fil, offer, chunkType, tag);
    kclose(fil);
    return ok;
}

// Do we already have <name> at this size and CRC-32 (nnbxfer.h)? Searches the
// mounted groups and the working folder.
static inline int NNB_HaveFile(const char *name, int size, uint32_t crc)
{
    buildvfs_kfd const fil = kopen4loadfrommod(name, 0);
    if (fil == buildvfs_kfd_invalid) return 0;
    int32_t haveSize = 0;
    uint32_t haveCrc = 0;
    bool const same = kfilelength(fil) == size && NNB_XferIdentify(fil, &haveSize, &haveCrc) && haveCrc == crc;
    kclose(fil);
    return same;
}

// Host->joiner file receiver (transport-independent). <pkt> and <len> are the
// whole packet, with its type byte; <tag> names the game for logs. Only bind
// a cache entry to the name used by the game after it passes both checks.
static inline bool NNB_UseReceivedFile(nnb_filerecv_t *r, char const *cached, char const *tag)
{
    auto const &o = r->offer;
    auto const *name = o.name;
    vfsBindReadPath(name, cached ? cached : name);
    const char *ext = Bstrrchr(name, '.');
    if (!ext || (Bstrcasecmp(ext, ".grp") && Bstrcasecmp(ext, ".zip") && Bstrcasecmp(ext, ".pk3")
             && Bstrcasecmp(ext, ".pk4") && Bstrcasecmp(ext, ".rff")))
        return true;

    int slot = 0;
    while (slot < r->numMounted && Bstrcasecmp(r->mounted[slot].name, name))
        ++slot;
    if (slot < r->numMounted && r->mounted[slot].size == o.size && r->mounted[slot].crc == o.crc)
        return true;

    if (initgroupfile(cached ? cached : name) == -1)
    {
        LOG_F(ERROR, "%s: could not mount %s", tag, name);
        vfsBindReadPath(name, nullptr);
        return false;
    }
    LOG_F(INFO, "%s: mounted %s", tag, name);
    if (slot < (int)ARRAY_SIZE(r->mounted))
    {
        auto &group = r->mounted[slot];
        Bstrncpyz(group.name, name, sizeof(group.name));
        group.size = o.size;
        group.crc = o.crc;
        if (slot == r->numMounted) ++r->numMounted;
    }
    return true;
}

static inline void NNB_RecvFileAnswer(nnb_filerecv_t *r, uint8_t status)
{
    auto const answer = r->answer;
    if (status != NNB_XFER_NEED)
        r->answer = nullptr;
    if (answer)
        answer(r->offer.id, status);
}

static inline void NNB_RecvFilePoll(nnb_filerecv_t *r, const char *tag)
{
    int status = r->download.poll();
    if (status < 0)
        return;

    auto const &o = r->offer;
    if (status == NNB_XFER_HAVE && !NNB_UseReceivedFile(r, r->download.in.path, tag))
        status = NNB_XFER_REJECTED;
    else if (status == NNB_XFER_REJECTED)
        LOG_F(ERROR, "%s: could not save %s", tag, o.name);
    NNB_RecvFileAnswer(r, (uint8_t)status);
}

static inline void NNB_RecvFileHeader(nnb_filerecv_t *r, const uint8_t *pkt, int len, const char *tag,
                                      const char *game, void (*reply)(uint32_t, uint8_t),
                                      nnb_xferoffer_t *description = nullptr)
{
    r->download.clear();
    r->answer = nullptr;
    if (description)
        *description = {};
    auto &offer = r->offer;
    if (!NNB_XferParseOffer(pkt, len, &offer) || !NNB_XferValidName(offer.name) ||
        (offer.kind != 0 && offer.kind != NNB_XFER_ASK))
    {
        LOG_F(ERROR, "%s: refused a file offer", tag);
        return;
    }
    if (offer.kind == NNB_XFER_ASK)
        r->answer = reply;
    if (description)
        *description = offer;
    // Drop a previous version's binding before checking the actual files.
    // The local file stays exactly where it was, even if the transfer fails.
    vfsBindReadPath(offer.name, nullptr);
    bool const bloodMap = NNB_BloodMap(tag, offer.name);
    bool const identified = !bloodMap || (offer.size > 4 && offer.bundleSize == offer.size - 4);
    auto const *mapCrc = bloodMap && identified ? &offer.bundleCrc : nullptr;
    uint32_t const key = mapCrc ? *mapCrc : offer.crc;
    std::string const path = NNB_CacheDirectory(key, offer.size) + "/" + offer.name;
    bool const local = identified && NNB_XferMatches(offer.name, offer.size, offer.crc, mapCrc);
    if (local || (identified && NNB_XferMatches(path.c_str(), offer.size, offer.crc, mapCrc)))
    {
        bool const ready = NNB_UseReceivedFile(r, local ? nullptr : path.c_str(), tag);
        if (ready)
            LOG_F(INFO, "%s: already have %s, skipping", tag, offer.name);
        NNB_RecvFileAnswer(r, ready ? NNB_XFER_HAVE : NNB_XFER_REJECTED);
        return;
    }
    NNB_CacheDirectory(key, offer.size, true);
    if (!r->download.begin(offer, path.c_str(), game, bloodMap))
    {
        LOG_F(ERROR, "%s: couldn't write %s", tag, offer.name);
        NNB_RecvFileAnswer(r, NNB_XFER_REJECTED);
        return;
    }
}

static inline void NNB_RecvFileChunk(nnb_filerecv_t *r, const uint8_t *pkt, int len, const char *tag)
{
    int const result = NNB_XferInChunk(&r->download.in, pkt, len);
    auto const &o = r->offer;
    if (result == -1)
    {
        LOG_F(ERROR, "%s: %s did not arrive intact, discarding", tag, o.name);
        NNB_RecvFileAnswer(r, NNB_XFER_REJECTED);
        return;
    }
    if (result != 1)
        return;
    LOG_F(INFO, "%s: wrote %s from game server", tag, o.name);
    bool const ready = NNB_UseReceivedFile(r, r->download.in.path, tag);
    NNB_RecvFileAnswer(r, ready ? NNB_XFER_SAVED : NNB_XFER_REJECTED);
}
